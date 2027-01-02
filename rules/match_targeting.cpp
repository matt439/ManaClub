#include "rules/internal/match_internal.h"
#include "rules/match.h"
#include <algorithm>

namespace manaclub::rules
{
using namespace internal;

namespace
{
	bool is_attacking_creature(const MatchState& state, int perm_id) noexcept
	{
		return contains_id(state.combat.attackers, perm_id);
	}

	bool is_blocking_creature(const MatchState& state, int perm_id) noexcept
	{
		for (const BlockAssignment& block : state.combat.blocks)
		{
			if (block.blocker_id == perm_id)
			{
				return true;
			}
		}
		return false;
	}

	bool has_targetable_opposing_creature(const MatchState& state, const CardCatalog& catalog,
										  int controller, const CardDef* source_def) noexcept
	{
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller == controller ||
				!is_targetable_permanent_by(state, catalog, controller, perm, source_def))
			{
				continue;
			}
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef != nullptr && pdef->type == CardType::creature)
			{
				return true;
			}
		}
		return false;
	}

	bool is_targetable_creature_for_side(const MatchState& state, const CardCatalog& catalog,
										 int controller, bool want_friendly, const Target& target,
										 const CardDef* source_def,
										 int exclude_perm_id = 0) noexcept
	{
		if (target.kind != TargetKind::permanent ||
			(exclude_perm_id != 0 && target.id == exclude_perm_id))
		{
			return false;
		}
		const Permanent* perm = find_permanent(state, target.id);
		if (perm == nullptr)
		{
			return false;
		}
		const bool is_friendly = (perm->controller == controller);
		if (is_friendly != want_friendly ||
			!is_targetable_permanent_by(state, catalog, controller, *perm, source_def))
		{
			return false;
		}
		std::optional<CardDef> perm_def_buf;
		const CardDef* perm_def = resolve_permanent_def(*perm, catalog, perm_def_buf);
		return perm_def != nullptr && perm_def->type == CardType::creature;
	}
} // namespace

namespace internal
{
	bool has_legal_effect_target(const MatchState& state, const CardCatalog& catalog,
								 int controller, const SpellEffect& effect,
								 const CardDef* source_def) noexcept
	{
		if (!effect_requires_target(effect))
		{
			return true;
		}
		if (effect.kind == EffectKind::counter_spell)
		{
			for (const StackItem& item : state.stack)
			{
				if (item.kind == StackItemKind::spell)
				{
					return true;
				}
			}
			return false;
		}
		if (effect.kind == EffectKind::reanimate_creature)
		{
			const auto& gy = state.players[static_cast<std::size_t>(controller)].graveyard;
			for (const std::string& cid : gy)
			{
				const CardDef* def = catalog.find(cid);
				if (def != nullptr && def->type == CardType::creature)
				{
					return true;
				}
			}
			return false;
		}
		if (effect.kind == EffectKind::return_from_graveyard)
		{
			return !state.players[static_cast<std::size_t>(controller)].graveyard.empty();
		}
		if (effect.kind == EffectKind::destroy_support)
		{
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.def != nullptr && is_support_card(*entry.def) &&
					snap.is_targetable_by(entry, controller, source_def))
				{
					return true;
				}
			}
			return false;
		}
		if (effect.kind == EffectKind::add_charge_counters &&
			effect.target == EffectTarget::default_target)
		{
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.def != nullptr && snap.is_targetable_by(entry, controller, source_def))
				{
					return true;
				}
			}
			return false;
		}
		if (effect.kind == EffectKind::create_token_copy)
		{
			const EffectTarget t = effect.target;
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.def == nullptr || entry.is_aura)
				{
					continue;
				}
				if (t == EffectTarget::friendly_creature &&
					(entry.perm->controller != controller || !entry.is_creature))
				{
					continue;
				}
				if (t == EffectTarget::creature && !entry.is_creature)
				{
					continue;
				}
				if (t == EffectTarget::attacking_creature &&
					(!entry.is_creature || !is_attacking_creature(state, entry.perm->instance_id)))
				{
					continue;
				}
				if (t == EffectTarget::blocking_creature &&
					(!entry.is_creature || !is_blocking_creature(state, entry.perm->instance_id)))
				{
					continue;
				}
				if (snap.is_targetable_by(entry, controller, source_def))
				{
					return true;
				}
			}
			return false;
		}
		const EffectTarget resolved = resolve_effect_target(effect);
		if (resolved == EffectTarget::any)
		{
			return true;
		}
		if (resolved == EffectTarget::creature || resolved == EffectTarget::friendly_creature ||
			resolved == EffectTarget::attacking_creature ||
			resolved == EffectTarget::blocking_creature)
		{
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (resolved == EffectTarget::friendly_creature &&
					entry.perm->controller != controller)
				{
					continue;
				}
				if (resolved == EffectTarget::attacking_creature &&
					!is_attacking_creature(state, entry.perm->instance_id))
				{
					continue;
				}
				if (resolved == EffectTarget::blocking_creature &&
					!is_blocking_creature(state, entry.perm->instance_id))
				{
					continue;
				}
				if (entry.is_creature && snap.is_targetable_by(entry, controller, source_def))
				{
					return true;
				}
			}
			return false;
		}
		return true;
	}
	bool is_valid_effect_target_for_resolution(const MatchState& state, const CardCatalog& catalog,
											   int controller, const SpellEffect& effect,
											   const Target& target,
											   std::string_view expected_target_card_id,
											   const CardDef* source_def) noexcept
	{
		if (!effect_requires_target(effect))
		{
			return target.kind == TargetKind::none;
		}

		if (effect.kind == EffectKind::counter_spell)
		{
			if (target.kind != TargetKind::stack_item)
			{
				return false;
			}
			for (const StackItem& item : state.stack)
			{
				if (item.stack_id == target.id && item.kind == StackItemKind::spell)
				{
					return true;
				}
			}
			return false;
		}

		if (effect.kind == EffectKind::reanimate_creature ||
			effect.kind == EffectKind::return_from_graveyard)
		{
			if (target.kind != TargetKind::graveyard_card)
			{
				return false;
			}
			const PlayerState& ps = state.players[static_cast<std::size_t>(controller)];
			const std::optional<std::size_t> gy_idx = find_graveyard_index_by_target(ps, target.id);
			if (!gy_idx.has_value())
			{
				return false;
			}
			if (!expected_target_card_id.empty() &&
				ps.graveyard[*gy_idx] != expected_target_card_id)
			{
				return false;
			}
			if (effect.kind == EffectKind::reanimate_creature)
			{
				const CardDef* def = catalog.find(ps.graveyard[*gy_idx]);
				return def != nullptr && def->type == CardType::creature;
			}
			return true;
		}

		if (effect.kind == EffectKind::destroy_support)
		{
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			const Permanent* perm = find_permanent(state, target.id);
			if (perm == nullptr ||
				!is_targetable_permanent_by(state, catalog, controller, *perm, source_def))
			{
				return false;
			}
			std::optional<CardDef> perm_def_buf;
			const CardDef* perm_def = resolve_permanent_def(*perm, catalog, perm_def_buf);
			return perm_def != nullptr && is_support_card(*perm_def);
		}

		if (effect.kind == EffectKind::add_charge_counters &&
			effect.target == EffectTarget::default_target)
		{
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			const Permanent* perm = find_permanent(state, target.id);
			return perm != nullptr &&
				   is_targetable_permanent_by(state, catalog, controller, *perm, source_def);
		}

		if (effect.kind == EffectKind::create_token_copy)
		{
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			const Permanent* perm = find_permanent(state, target.id);
			if (perm == nullptr ||
				!is_targetable_permanent_by(state, catalog, controller, *perm, source_def))
			{
				return false;
			}
			std::optional<CardDef> perm_def_buf;
			const CardDef* perm_def = resolve_permanent_def(*perm, catalog, perm_def_buf);
			if (perm_def == nullptr || is_aura_card(*perm_def))
			{
				return false;
			}
			switch (effect.target)
			{
			case EffectTarget::friendly_creature:
				return perm->controller == controller && perm_def->type == CardType::creature;
			case EffectTarget::creature:
				return perm_def->type == CardType::creature;
			case EffectTarget::attacking_creature:
				return perm_def->type == CardType::creature &&
					   is_attacking_creature(state, perm->instance_id);
			case EffectTarget::blocking_creature:
				return perm_def->type == CardType::creature &&
					   is_blocking_creature(state, perm->instance_id);
			case EffectTarget::default_target:
			case EffectTarget::any:
				return true;
			case EffectTarget::self:
				return false;
			}
			return false;
		}

		const EffectTarget resolved = resolve_effect_target(effect);
		switch (resolved)
		{
		case EffectTarget::any:
			if (target.kind == TargetKind::player)
			{
				return target.id == 0 || target.id == 1;
			}
			if (target.kind == TargetKind::permanent)
			{
				const Permanent* perm = find_permanent(state, target.id);
				if (perm == nullptr ||
					!is_targetable_permanent_by(state, catalog, controller, *perm, source_def))
				{
					return false;
				}
				std::optional<CardDef> perm_def_buf;
				const CardDef* perm_def = resolve_permanent_def(*perm, catalog, perm_def_buf);
				return perm_def != nullptr &&
					   (perm_def->type == CardType::creature || perm_def->type == CardType::ally);
			}
			return false;
		case EffectTarget::creature:
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			{
				const Permanent* perm = find_permanent(state, target.id);
				if (perm == nullptr ||
					!is_targetable_permanent_by(state, catalog, controller, *perm, source_def))
				{
					return false;
				}
				std::optional<CardDef> perm_def_buf;
				const CardDef* perm_def = resolve_permanent_def(*perm, catalog, perm_def_buf);
				return perm_def != nullptr && perm_def->type == CardType::creature;
			}
		case EffectTarget::friendly_creature:
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			{
				const Permanent* perm = find_permanent(state, target.id);
				if (perm == nullptr || perm->controller != controller ||
					!is_targetable_permanent_by(state, catalog, controller, *perm, source_def))
				{
					return false;
				}
				std::optional<CardDef> perm_def_buf;
				const CardDef* perm_def = resolve_permanent_def(*perm, catalog, perm_def_buf);
				return perm_def != nullptr && perm_def->type == CardType::creature;
			}
		case EffectTarget::attacking_creature:
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			{
				const Permanent* perm = find_permanent(state, target.id);
				if (perm == nullptr ||
					!is_targetable_permanent_by(state, catalog, controller, *perm, source_def) ||
					!is_attacking_creature(state, perm->instance_id))
				{
					return false;
				}
				std::optional<CardDef> perm_def_buf;
				const CardDef* perm_def = resolve_permanent_def(*perm, catalog, perm_def_buf);
				return perm_def != nullptr && perm_def->type == CardType::creature;
			}
		case EffectTarget::blocking_creature:
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			{
				const Permanent* perm = find_permanent(state, target.id);
				if (perm == nullptr ||
					!is_targetable_permanent_by(state, catalog, controller, *perm, source_def) ||
					!is_blocking_creature(state, perm->instance_id))
				{
					return false;
				}
				std::optional<CardDef> perm_def_buf;
				const CardDef* perm_def = resolve_permanent_def(*perm, catalog, perm_def_buf);
				return perm_def != nullptr && perm_def->type == CardType::creature;
			}
		case EffectTarget::self:
		case EffectTarget::default_target:
			return false;
		}
		return false;
	}
} // namespace internal

bool effect_requires_target(EffectKind kind) noexcept
{
	switch (kind)
	{
	case EffectKind::deal_damage:
	case EffectKind::destroy_creature:
	case EffectKind::tap_creature:
	case EffectKind::buff_until_eot:
	case EffectKind::add_plus_counters:
	case EffectKind::add_shield_counters:
	case EffectKind::add_minus_counters:
	case EffectKind::add_keyword_counter:
	case EffectKind::add_stun_counters:
	case EffectKind::add_charge_counters:
	case EffectKind::exile_creature:
	case EffectKind::counter_spell:
	case EffectKind::bounce_creature:
	case EffectKind::destroy_support:
	case EffectKind::reanimate_creature:
	case EffectKind::return_from_graveyard:
	case EffectKind::fight:
	case EffectKind::create_token_copy:
		return true;
	case EffectKind::none:
	case EffectKind::draw_cards:
	case EffectKind::gain_life:
	case EffectKind::create_tokens:
	case EffectKind::deal_damage_all:
	case EffectKind::destroy_all_creatures:
	case EffectKind::scry:
	case EffectKind::mill:
	case EffectKind::discard_opponent:
	case EffectKind::add_mana:
	case EffectKind::opponent_sacrifices:
	case EffectKind::drain_life:
	case EffectKind::fetch_basic_land:
	case EffectKind::prevent_combat_damage:
	case EffectKind::transform_permanent:
		return false;
	}
	return false;
}

bool effect_requires_target(const SpellEffect& effect) noexcept
{
	if (effect.target == EffectTarget::self)
	{
		return false;
	}
	return effect_requires_target(effect.kind);
}

bool is_valid_effect_target(const MatchState& state, const CardCatalog& catalog, int controller,
							const SpellEffect& effect, const Target& target,
							const CardDef* source_def) noexcept
{
	return is_valid_effect_target_for_resolution(state, catalog, controller, effect, target, {},
												 source_def);
}

std::vector<Target> legal_targets_for_effect(const MatchState& state, const CardCatalog& catalog,
											 int controller, const SpellEffect& effect,
											 const CardDef* source_def)
{
	std::vector<Target> targets;
	if (!effect_requires_target(effect))
	{
		return targets;
	}

	if (effect.kind == EffectKind::counter_spell)
	{
		for (const StackItem& item : state.stack)
		{
			if (item.kind == StackItemKind::spell)
			{
				targets.push_back(Target{TargetKind::stack_item, item.stack_id});
			}
		}
		return targets;
	}

	if (effect.kind == EffectKind::reanimate_creature ||
		effect.kind == EffectKind::return_from_graveyard)
	{
		const PlayerState& ps = state.players[static_cast<std::size_t>(controller)];
		const bool use_ids = (ps.graveyard_ids.size() == ps.graveyard.size());
		for (std::size_t i = 0; i < ps.graveyard.size(); ++i)
		{
			if (effect.kind == EffectKind::reanimate_creature)
			{
				const CardDef* def = catalog.find(ps.graveyard[i]);
				if (def == nullptr || def->type != CardType::creature)
				{
					continue;
				}
			}
			const int id = use_ids ? ps.graveyard_ids[i] : static_cast<int>(i);
			targets.push_back(Target{TargetKind::graveyard_card, id});
		}
		return targets;
	}

	if (effect.kind == EffectKind::destroy_support)
	{
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		for (const SnapshotEntry& entry : snap.entries())
		{
			if (entry.def != nullptr && is_support_card(*entry.def) &&
				snap.is_targetable_by(entry, controller, source_def))
			{
				targets.push_back(Target{TargetKind::permanent, entry.perm->instance_id});
			}
		}
		return targets;
	}

	if (effect.kind == EffectKind::add_charge_counters &&
		effect.target == EffectTarget::default_target)
	{
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		for (const SnapshotEntry& entry : snap.entries())
		{
			if (entry.def != nullptr && snap.is_targetable_by(entry, controller, source_def))
			{
				targets.push_back(Target{TargetKind::permanent, entry.perm->instance_id});
			}
		}
		return targets;
	}

	if (effect.kind == EffectKind::create_token_copy)
	{
		const EffectTarget t = effect.target;
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		for (const SnapshotEntry& entry : snap.entries())
		{
			if (entry.def == nullptr || entry.is_aura)
			{
				continue;
			}
			if (t == EffectTarget::friendly_creature &&
				(entry.perm->controller != controller || !entry.is_creature))
			{
				continue;
			}
			if (t == EffectTarget::creature && !entry.is_creature)
			{
				continue;
			}
			if (t == EffectTarget::attacking_creature &&
				(!entry.is_creature || !is_attacking_creature(state, entry.perm->instance_id)))
			{
				continue;
			}
			if (t == EffectTarget::blocking_creature &&
				(!entry.is_creature || !is_blocking_creature(state, entry.perm->instance_id)))
			{
				continue;
			}
			if (snap.is_targetable_by(entry, controller, source_def))
			{
				targets.push_back(Target{TargetKind::permanent, entry.perm->instance_id});
			}
		}
		return targets;
	}

	const EffectTarget resolved = resolve_effect_target(effect);
	if (resolved == EffectTarget::any)
	{
		targets.push_back(Target{TargetKind::player, 0});
		targets.push_back(Target{TargetKind::player, 1});
	}
	const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
	for (const SnapshotEntry& entry : snap.entries())
	{
		if (resolved == EffectTarget::friendly_creature && entry.perm->controller != controller)
		{
			continue;
		}
		if (resolved == EffectTarget::attacking_creature &&
			!is_attacking_creature(state, entry.perm->instance_id))
		{
			continue;
		}
		if (resolved == EffectTarget::blocking_creature &&
			!is_blocking_creature(state, entry.perm->instance_id))
		{
			continue;
		}
		if ((entry.is_creature || (resolved == EffectTarget::any && entry.is_ally)) &&
			snap.is_targetable_by(entry, controller, source_def))
		{
			targets.push_back(Target{TargetKind::permanent, entry.perm->instance_id});
		}
	}
	return targets;
}

bool is_valid_target(const MatchState& state, const CardCatalog& catalog, const CardDef& card,
					 const Target& target) noexcept
{
	return is_valid_target(state, catalog, state.priority_player, card, target);
}

bool is_valid_target(const MatchState& state, const CardCatalog& catalog, int controller,
					 const CardDef& card, const Target& target) noexcept
{
	if (is_aura_card(card))
	{
		return is_valid_effect_target(state, catalog, controller, aura_target_effect(card), target,
									  &card);
	}
	if (spell_requires_secondary_target(card))
	{
		if (!has_targetable_opposing_creature(state, catalog, controller, &card))
		{
			return false;
		}
		return is_targetable_creature_for_side(state, catalog, controller, true, target, &card);
	}
	const SpellEffect* primary = primary_targeted_effect(card.effects);
	if (primary == nullptr)
	{
		return target.kind == TargetKind::none;
	}
	return is_valid_effect_target(state, catalog, controller, *primary, target, &card);
}

std::vector<Target> legal_targets_for_card(const MatchState& state, const CardCatalog& catalog,
										   const CardDef& card)
{
	return legal_targets_for_card(state, catalog, state.priority_player, card);
}

std::vector<Target> legal_targets_for_card(const MatchState& state, const CardCatalog& catalog,
										   int controller, const CardDef& card)
{
	if (is_aura_card(card))
	{
		return legal_targets_for_effect(state, catalog, controller, aura_target_effect(card),
										&card);
	}
	if (spell_requires_secondary_target(card))
	{
		if (!has_targetable_opposing_creature(state, catalog, controller, &card))
		{
			return {};
		}
		std::vector<Target> targets;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != controller ||
				!is_targetable_permanent_by(state, catalog, controller, perm, &card))
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def != nullptr && def->type == CardType::creature)
			{
				targets.push_back(Target{TargetKind::permanent, perm.instance_id});
			}
		}
		return targets;
	}
	const SpellEffect* primary = primary_targeted_effect(card.effects);
	if (primary == nullptr)
	{
		return {};
	}
	return legal_targets_for_effect(state, catalog, controller, *primary, &card);
}

bool spell_requires_secondary_target(const CardDef& card) noexcept
{
	if (card.type != CardType::sorcery && card.type != CardType::instant)
	{
		return false;
	}
	if (!card.modal_options.empty())
	{
		return false;
	}
	return card_effects_contain_fight(card);
}

bool mode_requires_secondary_target(const CardDef& card, int mode_index) noexcept
{
	if ((card.type != CardType::sorcery && card.type != CardType::instant) || mode_index < 0 ||
		static_cast<std::size_t>(mode_index) >= card.modal_options.size())
	{
		return false;
	}
	const ModalOption& opt = card.modal_options[static_cast<std::size_t>(mode_index)];
	for (const SpellEffect& eff : opt.effects)
	{
		if (eff.kind == EffectKind::fight)
		{
			return true;
		}
	}
	return false;
}

bool is_valid_target_for_mode(const MatchState& state, const CardCatalog& catalog, int controller,
							  const CardDef& card, int mode_index, const Target& target) noexcept
{
	if ((controller != 0 && controller != 1) || mode_index < 0 ||
		static_cast<std::size_t>(mode_index) >= card.modal_options.size())
	{
		return false;
	}
	if (mode_requires_secondary_target(card, mode_index))
	{
		if (!has_targetable_opposing_creature(state, catalog, controller, &card))
		{
			return false;
		}
		return is_targetable_creature_for_side(state, catalog, controller, true, target, &card);
	}
	const ModalOption& opt = card.modal_options[static_cast<std::size_t>(mode_index)];
	const SpellEffect* primary = primary_targeted_effect(opt.effects);
	if (primary == nullptr)
	{
		return target.kind == TargetKind::none;
	}
	return is_valid_effect_target(state, catalog, controller, *primary, target, &card);
}

bool is_valid_secondary_target(const MatchState& state, const CardCatalog& catalog, int controller,
							   const CardDef& card, const Target& primary_target,
							   const Target& secondary_target) noexcept
{
	if (!spell_requires_secondary_target(card))
	{
		return secondary_target.kind == TargetKind::none;
	}
	if (!is_valid_target(state, catalog, controller, card, primary_target))
	{
		return false;
	}
	return is_targetable_creature_for_side(state, catalog, controller, false, secondary_target,
										   &card, primary_target.id);
}

bool is_valid_secondary_target_for_mode(const MatchState& state, const CardCatalog& catalog,
										int controller, const CardDef& card, int mode_index,
										const Target& primary_target,
										const Target& secondary_target) noexcept
{
	if (!mode_requires_secondary_target(card, mode_index))
	{
		return secondary_target.kind == TargetKind::none;
	}
	if (!is_valid_target_for_mode(state, catalog, controller, card, mode_index, primary_target))
	{
		return false;
	}
	return is_targetable_creature_for_side(state, catalog, controller, false, secondary_target,
										   &card, primary_target.id);
}

std::vector<Target> legal_secondary_targets_for_card(const MatchState& state,
													 const CardCatalog& catalog, int controller,
													 const CardDef& card,
													 const Target& primary_target)
{
	std::vector<Target> targets;
	if (!spell_requires_secondary_target(card))
	{
		return targets;
	}
	if (!is_valid_target(state, catalog, controller, card, primary_target))
	{
		return targets;
	}
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller == controller || perm.instance_id == primary_target.id)
		{
			continue;
		}
		if (!is_targetable_permanent_by(state, catalog, controller, perm, &card))
		{
			continue;
		}
		std::optional<CardDef> def_buf;
		const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
		if (def != nullptr && def->type == CardType::creature)
		{
			targets.push_back(Target{TargetKind::permanent, perm.instance_id});
		}
	}
	return targets;
}

std::vector<Target> legal_secondary_targets_for_mode(const MatchState& state,
													 const CardCatalog& catalog, int controller,
													 const CardDef& card, int mode_index,
													 const Target& primary_target)
{
	std::vector<Target> targets;
	if (!mode_requires_secondary_target(card, mode_index))
	{
		return targets;
	}
	if (!is_valid_target_for_mode(state, catalog, controller, card, mode_index, primary_target))
	{
		return targets;
	}
	for (const Permanent& perm : state.battlefield)
	{
		if (perm.controller == controller || perm.instance_id == primary_target.id)
		{
			continue;
		}
		if (!is_targetable_permanent_by(state, catalog, controller, perm, &card))
		{
			continue;
		}
		std::optional<CardDef> def_buf;
		const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
		if (def != nullptr && def->type == CardType::creature)
		{
			targets.push_back(Target{TargetKind::permanent, perm.instance_id});
		}
	}
	return targets;
}

std::vector<Target> legal_targets_for_pending_trigger(const MatchState& state,
													  const CardCatalog& catalog,
													  const PendingTrigger& trigger)
{
	const SpellEffect* target_eff = pending_trigger_target_effect(trigger);
	if (target_eff == nullptr)
	{
		return {};
	}
	std::optional<CardDef> source_def_buf;
	const CardDef* source_def = nullptr;
	if (!trigger.is_emblem_source)
	{
		if (trigger.source_permanent_id > 0)
		{
			if (const Permanent* sp = find_permanent(state, trigger.source_permanent_id))
			{
				source_def = resolve_permanent_def(*sp, catalog, source_def_buf);
			}
		}
		if (source_def == nullptr)
		{
			source_def = catalog.find(trigger.source_card_id);
		}
	}
	std::vector<Target> targets =
		legal_targets_for_effect(state, catalog, trigger.controller, *target_eff, source_def);
	if (target_eff->kind == EffectKind::fight && trigger.source_permanent_id > 0)
	{
		targets.erase(std::remove_if(targets.begin(), targets.end(),
									 [src = trigger.source_permanent_id](const Target& t) noexcept
									 { return t.kind == TargetKind::permanent && t.id == src; }),
					  targets.end());
	}
	// Enforce effective_ward_cost (base + attached + static ward_delta) on
	// opponent permanent targets (both creatures and non-creature permanents).
	targets.erase(
		std::remove_if(
			targets.begin(), targets.end(),
			[&state, &catalog, ctrl = trigger.controller](const Target& t)
			{
				if (t.kind != TargetKind::permanent)
				{
					return false;
				}
				const Permanent* perm = find_permanent(state, t.id);
				if (perm == nullptr || perm->controller == ctrl)
				{
					return false;
				}
				const int ward = effective_ward_cost(state, *perm, catalog);
				if (ward <= 0)
				{
					return false;
				}
				ManaCost ward_cost;
				ward_cost.generic = ward;
				return !plan_auto_tap_detailed(state, catalog, ctrl, ward_cost).has_value();
			}),
		targets.end());
	return targets;
}

bool choose_trigger_target(MatchState& state, const CardCatalog& catalog, int player, Target target)
{
	validate_player_index(player);
	if (!needs_trigger_target(state))
	{
		return false;
	}
	const PendingTrigger front = state.pending_triggers.front();
	if (front.controller != player)
	{
		return false;
	}
	const SpellEffect* target_eff = pending_trigger_target_effect(front);
	if (target_eff == nullptr)
	{
		return false;
	}
	std::optional<CardDef> source_def_buf;
	const CardDef* source_def = nullptr;
	if (!front.is_emblem_source)
	{
		if (front.source_permanent_id > 0)
		{
			if (const Permanent* sp = find_permanent(state, front.source_permanent_id))
			{
				source_def = resolve_permanent_def(*sp, catalog, source_def_buf);
			}
		}
		if (source_def == nullptr)
		{
			source_def = catalog.find(front.source_card_id);
		}
	}
	if (!is_valid_effect_target(state, catalog, front.controller, *target_eff, target, source_def))
	{
		return false;
	}
	if (target_eff->kind == EffectKind::fight && front.source_permanent_id > 0 &&
		target.kind == TargetKind::permanent && target.id == front.source_permanent_id)
	{
		return false;
	}

	ManaCost ward_cost;
	std::optional<std::vector<PlannedLandTap>> ward_tap_plan;
	if (target.kind == TargetKind::permanent)
	{
		const Permanent* tperm = find_permanent(state, target.id);
		if (tperm != nullptr && tperm->controller != player)
		{
			const int ward = effective_ward_cost(state, *tperm, catalog);
			if (ward > 0)
			{
				ward_cost.generic = ward;
				ward_tap_plan = plan_auto_tap_detailed(state, catalog, player, ward_cost);
				if (!ward_tap_plan.has_value())
				{
					return false;
				}
				const PlayerState& current = state.players[static_cast<std::size_t>(player)];
				ManaPool sim_pool = current.mana_pool;
				for (const PlannedLandTap& tap : *ward_tap_plan)
				{
					const Permanent* land = find_permanent(state, tap.instance_id);
					if (land != nullptr && !land->tapped)
					{
						std::optional<CardDef> land_def_buf;
						const CardDef* land_def =
							resolve_permanent_def(*land, catalog, land_def_buf);
						if (land_def != nullptr && card_produces_color(*land_def, tap.color))
						{
							sim_pool.add(tap.color, 1);
						}
					}
				}
				if (!sim_pool.can_pay(ward_cost))
				{
					return false;
				}
			}
		}
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	const Target original_target = target;
	if (ward_cost.generic > 0 && ward_tap_plan.has_value())
	{
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const std::array<int, mana_color_count> preserve_demand =
			compute_future_demand(state, catalog, player);
		for (const PlannedLandTap& tap : *ward_tap_plan)
		{
			Permanent* land = find_permanent(state, tap.instance_id);
			if (land != nullptr && !land->tapped)
			{
				std::optional<CardDef> land_def_buf;
				const CardDef* land_def = resolve_permanent_def(*land, catalog, land_def_buf);
				if (land_def != nullptr && card_produces_color(*land_def, tap.color))
				{
					land->tapped = true;
					current.mana_pool.add(tap.color, 1);
				}
			}
		}
		if (!current.mana_pool.pay(ward_cost, preserve_demand))
		{
			return false;
		}
	}
	clear_all_undo_state(state);

	StackItem item;
	item.stack_id = state.next_stack_id++;
	item.card_id = front.source_card_id;
	item.controller = front.controller;
	item.target = target;
	item.kind = StackItemKind::triggered_ability;
	item.trigger_event = front.event;
	item.trigger_effect = front.effect;
	item.source_permanent_id = front.source_permanent_id;
	item.saga_chapter = front.saga_chapter;
	item.extra_effects = front.extra_effects;
	item.source_keywords = front.source_keywords;
	item.is_emblem_source = front.is_emblem_source;
	item.source_label = front.source_label;
	if (target.kind == TargetKind::graveyard_card)
	{
		const PlayerState& ps = state.players[static_cast<std::size_t>(front.controller)];
		const std::optional<std::size_t> gy_idx = find_graveyard_index_by_target(ps, target.id);
		if (gy_idx.has_value())
		{
			ensure_graveyard_ids(state, front.controller);
			item.target_card_id = ps.graveyard[*gy_idx];
			item.target.id = ps.graveyard_ids[*gy_idx];
		}
	}
	if (item.saga_chapter > 0)
	{
		++state.stats.total_saga_chapters[static_cast<std::size_t>(item.controller)];
	}
	state.stack.push_back(std::move(item));
	state.pending_triggers.erase(state.pending_triggers.begin());
	if (state.pending_trigger_target() != nullptr)
	{
		state.clear_pending_choice();
	}

	flush_pending_triggers(state, catalog, true);
	if (!match_over(state))
	{
		check_state_based_actions(state, catalog);
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::choose_trigger_target;
	cmd.player = player;
	cmd.target = original_target;
	record_command(state, std::move(cmd));
	return true;
}

std::vector<Target> legal_targets_for_mode(const MatchState& state, const CardCatalog& catalog,
										   int player, const CardDef& def, int mode_index)
{
	if (player < 0 || player > 1 || mode_index < 0 ||
		static_cast<std::size_t>(mode_index) >= def.modal_options.size())
	{
		return {};
	}
	const std::vector<SpellEffect> eff_list = mode_effects(def, mode_index);
	if (effects_contain_fight(eff_list))
	{
		if (!has_targetable_opposing_creature(state, catalog, player, &def))
		{
			return {};
		}
		std::vector<Target> targets;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player ||
				!is_targetable_permanent_by(state, catalog, player, perm, &def))
			{
				continue;
			}
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef != nullptr && pdef->type == CardType::creature)
			{
				targets.push_back(Target{TargetKind::permanent, perm.instance_id});
			}
		}
		return targets;
	}
	const SpellEffect* primary = primary_targeted_effect_in_list(eff_list);
	if (primary == nullptr)
	{
		return {};
	}
	return legal_targets_for_effect(state, catalog, player, *primary, &def);
}
} // namespace manaclub::rules
