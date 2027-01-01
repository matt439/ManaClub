#include "rules/internal/match_internal.h"
#include "rules/match.h"
#include <algorithm>

namespace manaclub::rules
{
	using namespace internal;

	namespace internal
	{
		bool has_legal_effect_target(
			const MatchState& state,
			const CardCatalog& catalog,
			int controller,
			const SpellEffect& effect) noexcept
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
						snap.is_targetable_by(entry, controller))
					{
						return true;
					}
				}
				return false;
			}
			if (effect.kind == EffectKind::fight)
			{
				const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
				for (const SnapshotEntry& entry : snap.entries())
				{
					if (entry.is_creature && snap.is_targetable_by(entry, controller))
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
			if (resolved == EffectTarget::creature || resolved == EffectTarget::friendly_creature)
			{
				const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
				for (const SnapshotEntry& entry : snap.entries())
				{
					if (resolved == EffectTarget::friendly_creature &&
						entry.perm->controller != controller)
					{
						continue;
					}
					if (entry.is_creature && snap.is_targetable_by(entry, controller))
					{
						return true;
					}
				}
				return false;
			}
			return true;
		}
		bool is_valid_effect_target_for_resolution(
			const MatchState& state,
			const CardCatalog& catalog,
			int controller,
			const SpellEffect& effect,
			const Target& target,
			std::string_view expected_target_card_id) noexcept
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
				const std::optional<std::size_t> gy_idx =
					find_graveyard_index_by_target(ps, target.id);
				if (!gy_idx.has_value())
				{
					return false;
				}
				if (!expected_target_card_id.empty() && ps.graveyard[*gy_idx] != expected_target_card_id)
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
				if (perm == nullptr || !is_targetable_permanent_by(state, catalog, controller, *perm))
				{
					return false;
				}
				const CardDef* perm_def = catalog.find(perm->card_id);
				return perm_def != nullptr && is_support_card(*perm_def);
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
					if (perm == nullptr || !is_targetable_permanent_by(state, catalog, controller, *perm))
					{
						return false;
					}
					const CardDef* perm_def = catalog.find(perm->card_id);
					return perm_def != nullptr && perm_def->type == CardType::creature;
				}
				return false;
			case EffectTarget::creature:
				if (target.kind != TargetKind::permanent)
				{
					return false;
				}
				{
					const Permanent* perm = find_permanent(state, target.id);
					if (perm == nullptr || !is_targetable_permanent_by(state, catalog, controller, *perm))
					{
						return false;
					}
					const CardDef* perm_def = catalog.find(perm->card_id);
					return perm_def != nullptr && perm_def->type == CardType::creature;
				}
			case EffectTarget::friendly_creature:
				if (target.kind != TargetKind::permanent)
				{
					return false;
				}
				{
					const Permanent* perm = find_permanent(state, target.id);
					if (perm == nullptr || perm->controller != controller)
					{
						return false;
					}
					const CardDef* perm_def = catalog.find(perm->card_id);
					return perm_def != nullptr && perm_def->type == CardType::creature;
				}
			case EffectTarget::self:
			case EffectTarget::default_target:
				return false;
			}
			return false;
		}
	}

	bool effect_requires_target(EffectKind kind) noexcept
	{
		switch (kind)
		{
		case EffectKind::deal_damage:
		case EffectKind::destroy_creature:
		case EffectKind::tap_creature:
		case EffectKind::buff_until_eot:
		case EffectKind::add_plus_counters:
		case EffectKind::exile_creature:
		case EffectKind::counter_spell:
		case EffectKind::bounce_creature:
		case EffectKind::destroy_support:
		case EffectKind::reanimate_creature:
		case EffectKind::return_from_graveyard:
		case EffectKind::fight:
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

	bool is_valid_effect_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const SpellEffect& effect,
		const Target& target) noexcept
	{
		return is_valid_effect_target_for_resolution(
			state, catalog, controller, effect, target, {});
	}

	std::vector<Target> legal_targets_for_effect(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const SpellEffect& effect)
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
					targets.push_back(Target{ TargetKind::stack_item, item.stack_id });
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
				targets.push_back(Target{ TargetKind::graveyard_card, id });
			}
			return targets;
		}

		if (effect.kind == EffectKind::destroy_support)
		{
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (entry.def != nullptr && is_support_card(*entry.def) &&
					snap.is_targetable_by(entry, controller))
				{
					targets.push_back(Target{ TargetKind::permanent, entry.perm->instance_id });
				}
			}
			return targets;
		}

		const EffectTarget resolved = resolve_effect_target(effect);
		if (resolved == EffectTarget::any)
		{
			targets.push_back(Target{ TargetKind::player, 0 });
			targets.push_back(Target{ TargetKind::player, 1 });
		}
		const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
		for (const SnapshotEntry& entry : snap.entries())
		{
			if (resolved == EffectTarget::friendly_creature &&
				entry.perm->controller != controller)
			{
				continue;
			}
			if (entry.is_creature && snap.is_targetable_by(entry, controller))
			{
				targets.push_back(Target{ TargetKind::permanent, entry.perm->instance_id });
			}
		}
		return targets;
	}

	bool is_valid_target(
		const MatchState& state,
		const CardCatalog& catalog,
		const CardDef& card,
		const Target& target) noexcept
	{
		return is_valid_target(state, catalog, state.priority_player, card, target);
	}

	bool is_valid_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card,
		const Target& target) noexcept
	{
		if (is_aura_card(card))
		{
			return is_valid_effect_target(
				state, catalog, controller, aura_target_effect(card), target);
		}
		if (spell_requires_secondary_target(card))
		{
			if (target.kind != TargetKind::permanent)
			{
				return false;
			}
			const Permanent* perm = find_permanent(state, target.id);
			if (perm == nullptr || perm->controller != controller)
			{
				return false;
			}
			const CardDef* perm_def = catalog.find(perm->card_id);
			return perm_def != nullptr && perm_def->type == CardType::creature;
		}
		const SpellEffect* primary = primary_targeted_effect(card.effect, card.effects);
		if (primary == nullptr)
		{
			return target.kind == TargetKind::none;
		}
		return is_valid_effect_target(state, catalog, controller, *primary, target);
	}

	std::vector<Target> legal_targets_for_card(
		const MatchState& state,
		const CardCatalog& catalog,
		const CardDef& card)
	{
		return legal_targets_for_card(state, catalog, state.priority_player, card);
	}

	std::vector<Target> legal_targets_for_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card)
	{
		if (is_aura_card(card))
		{
			return legal_targets_for_effect(
				state, catalog, controller, aura_target_effect(card));
		}
		if (spell_requires_secondary_target(card))
		{
			std::vector<Target> targets;
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != controller)
				{
					continue;
				}
				const CardDef* def = catalog.find(perm.card_id);
				if (def != nullptr && def->type == CardType::creature)
				{
					targets.push_back(Target{ TargetKind::permanent, perm.instance_id });
				}
			}
			return targets;
		}
		const SpellEffect* primary = primary_targeted_effect(card.effect, card.effects);
		if (primary == nullptr)
		{
			return {};
		}
		return legal_targets_for_effect(state, catalog, controller, *primary);
	}

	bool spell_requires_secondary_target(const CardDef& card) noexcept
	{
		if (card.type != CardType::sorcery && card.type != CardType::instant)
		{
			return false;
		}
		if (card_effects_contain_fight(card))
		{
			return true;
		}
		for (const ModalOption& opt : card.modal_options)
		{
			if (opt.effect.kind == EffectKind::fight)
			{
				return true;
			}
			for (const SpellEffect& e : opt.effects)
			{
				if (e.kind == EffectKind::fight)
				{
					return true;
				}
			}
		}
		return false;
	}

	bool is_valid_secondary_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
		const CardDef& card,
		const Target& primary_target,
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
		if (secondary_target.kind != TargetKind::permanent || secondary_target.id == primary_target.id)
		{
			return false;
		}
		const Permanent* perm = find_permanent(state, secondary_target.id);
		if (perm == nullptr || perm->controller == controller)
		{
			return false;
		}
		if (!is_targetable_permanent_by(state, catalog, controller, *perm))
		{
			return false;
		}
		const CardDef* perm_def = catalog.find(perm->card_id);
		return perm_def != nullptr && perm_def->type == CardType::creature;
	}

	std::vector<Target> legal_secondary_targets_for_card(
		const MatchState& state,
		const CardCatalog& catalog,
		int controller,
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
			if (!is_targetable_permanent_by(state, catalog, controller, perm))
			{
				continue;
			}
			const CardDef* def = catalog.find(perm.card_id);
			if (def != nullptr && def->type == CardType::creature)
			{
				targets.push_back(Target{ TargetKind::permanent, perm.instance_id });
			}
		}
		return targets;
	}

	std::vector<Target> legal_targets_for_pending_trigger(
		const MatchState& state,
		const CardCatalog& catalog,
		const PendingTrigger& trigger)
	{
		std::vector<Target> targets =
			legal_targets_for_effect(state, catalog, trigger.controller, trigger.effect);
		if (trigger.effect.kind == EffectKind::fight && trigger.source_permanent_id > 0)
		{
			targets.erase(
				std::remove_if(targets.begin(), targets.end(),
					[src = trigger.source_permanent_id](const Target& t) noexcept
					{
						return t.kind == TargetKind::permanent && t.id == src;
					}),
				targets.end());
		}
		return targets;
	}

	bool choose_trigger_target(
		MatchState& state,
		const CardCatalog& catalog,
		int player,
		Target target)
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
		if (!is_valid_effect_target(state, catalog, front.controller, front.effect, target))
		{
			return false;
		}
		if (front.effect.kind == EffectKind::fight && front.source_permanent_id > 0 &&
			target.kind == TargetKind::permanent && target.id == front.source_permanent_id)
		{
			return false;
		}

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
		if (target.kind == TargetKind::graveyard_card)
		{
			const PlayerState& ps = state.players[static_cast<std::size_t>(front.controller)];
			const std::optional<std::size_t> gy_idx =
				find_graveyard_index_by_target(ps, target.id);
			if (gy_idx.has_value())
			{
				ensure_graveyard_ids(state, front.controller);
				item.target_card_id = ps.graveyard[*gy_idx];
				item.target.id = ps.graveyard_ids[*gy_idx];
			}
		}
		if (item.saga_chapter > 0)
		{
			++state.total_saga_chapters[static_cast<std::size_t>(item.controller)];
		}
		state.stack.push_back(std::move(item));
		state.pending_triggers.erase(state.pending_triggers.begin());

		flush_pending_triggers(state, catalog, true);
		if (!match_over(state))
		{
			check_state_based_actions(state, catalog);
		}
		return true;
	}

	std::vector<Target> legal_targets_for_mode(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		const CardDef& def,
		int mode_index)
	{
		if (player < 0 || player > 1 ||
			mode_index < 0 ||
			static_cast<std::size_t>(mode_index) >= def.modal_options.size())
		{
			return {};
		}
		const std::vector<SpellEffect> eff_list = mode_effects(def, mode_index);
		if (effects_contain_fight(eff_list))
		{
			std::vector<Target> targets;
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != player)
				{
					continue;
				}
				const CardDef* pdef = catalog.find(perm.card_id);
				if (pdef != nullptr && pdef->type == CardType::creature)
				{
					targets.push_back(Target{ TargetKind::permanent, perm.instance_id });
				}
			}
			return targets;
		}
		const SpellEffect* primary = primary_targeted_effect_in_list(eff_list);
		if (primary == nullptr)
		{
			return {};
		}
		return legal_targets_for_effect(state, catalog, player, *primary);
	}
}
