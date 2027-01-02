#include "game/duel_target_flow.h"

#include "game/duel_hud.h"
#include "game/ui_theme.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>

namespace manaclub::game
{
namespace
{
	bool contains_id(const std::vector<int>& ids, int id) noexcept
	{
		return std::find(ids.begin(), ids.end(), id) != ids.end();
	}

	bool contains_target(const std::vector<rules::Target>& targets,
						 const rules::Target& target) noexcept
	{
		return std::find(targets.begin(), targets.end(), target) != targets.end();
	}

	bool is_valid_modal_index(const rules::CardDef& def, int chosen_mode) noexcept
	{
		return !def.modal_options.empty() && chosen_mode >= 0 &&
			   static_cast<std::size_t>(chosen_mode) < def.modal_options.size();
	}

	bool spell_or_mode_needs_secondary_target(const rules::CardDef& def, int chosen_mode) noexcept
	{
		if (is_valid_modal_index(def, chosen_mode))
		{
			return rules::mode_requires_secondary_target(def, chosen_mode);
		}
		return rules::spell_requires_secondary_target(def);
	}

	std::vector<rules::Target> legal_secondary_targets_for_active(
		const rules::MatchState& match, const rules::CardCatalog& catalog, int player,
		const rules::CardDef& def, int chosen_mode, const rules::Target& primary)
	{
		if (is_valid_modal_index(def, chosen_mode))
		{
			return rules::legal_secondary_targets_for_mode(match, catalog, player, def, chosen_mode,
														   primary);
		}
		return rules::legal_secondary_targets_for_card(match, catalog, player, def, primary);
	}

	const rules::SpellEffect* pending_trigger_effect(const rules::PendingTrigger& trigger) noexcept
	{
		if (rules::effect_requires_target(trigger.effect))
		{
			return &trigger.effect;
		}
		for (const rules::SpellEffect& extra : trigger.extra_effects)
		{
			if (rules::effect_requires_target(extra))
			{
				return &extra;
			}
		}
		return nullptr;
	}

	bool is_support_permanent(const rules::MatchState& match, const rules::CardCatalog& catalog,
							  int perm_id, int expected_controller = -1) noexcept
	{
		const rules::Permanent* perm = rules::find_permanent(match, perm_id);
		if (perm == nullptr ||
			(expected_controller >= 0 && perm->controller != expected_controller))
		{
			return false;
		}
		const rules::CardDef* pdef = catalog.find(perm->card_id);
		return pdef != nullptr && (pdef->type == rules::CardType::artifact ||
								   pdef->type == rules::CardType::enchantment);
	}

	bool is_land_permanent(const rules::MatchState& match, const rules::CardCatalog& catalog,
						   int perm_id, int expected_controller = -1) noexcept
	{
		const rules::Permanent* perm = rules::find_permanent(match, perm_id);
		if (perm == nullptr ||
			(expected_controller >= 0 && perm->controller != expected_controller))
		{
			return false;
		}
		const rules::CardDef* pdef = catalog.find(perm->card_id);
		return pdef != nullptr && pdef->type == rules::CardType::land;
	}

	struct TargetComposition
	{
		bool has_support = false;
		bool has_land = false;
		bool has_creature = false;
		bool has_non_support = false;
		bool has_player_support = false;
		bool has_opp_support = false;
		bool support_only() const noexcept
		{
			return has_support && !has_non_support;
		}
	};

	TargetComposition classify_legal_targets(const rules::MatchState& match,
											 const rules::CardCatalog& catalog, int player,
											 const std::vector<rules::Target>& legal) noexcept
	{
		TargetComposition comp;
		const int opp = 1 - player;
		for (const rules::Target& t : legal)
		{
			if (t.kind != rules::TargetKind::permanent)
			{
				comp.has_non_support = true;
				continue;
			}
			const rules::Permanent* perm = rules::find_permanent(match, t.id);
			const rules::CardDef* pdef = (perm != nullptr) ? catalog.find(perm->card_id) : nullptr;
			if (perm == nullptr || pdef == nullptr)
			{
				comp.has_non_support = true;
				continue;
			}
			if (pdef->type == rules::CardType::artifact ||
				pdef->type == rules::CardType::enchantment)
			{
				comp.has_support = true;
				if (perm->controller == player)
					comp.has_player_support = true;
				else if (perm->controller == opp)
					comp.has_opp_support = true;
			}
			else if (pdef->type == rules::CardType::land)
			{
				comp.has_land = true;
				comp.has_non_support = true;
			}
			else if (pdef->type == rules::CardType::creature)
			{
				comp.has_creature = true;
				comp.has_non_support = true;
			}
			else if (pdef->type == rules::CardType::ally)
			{
				comp.has_non_support = true;
			}
			else
			{
				comp.has_non_support = true;
			}
		}
		return comp;
	}

	int choose_preferred_support_tab(const TargetComposition& comp, rules::EffectKind kind) noexcept
	{
		const bool prefer_self = kind == rules::EffectKind::add_charge_counters ||
								 kind == rules::EffectKind::create_token_copy ||
								 kind == rules::EffectKind::add_plus_counters ||
								 kind == rules::EffectKind::add_shield_counters ||
								 kind == rules::EffectKind::add_keyword_counter ||
								 kind == rules::EffectKind::buff_until_eot;
		if (prefer_self)
		{
			if (comp.has_player_support)
				return 0;
			if (comp.has_opp_support)
				return 1;
			return 0;
		}
		if (comp.has_opp_support)
			return 1;
		if (comp.has_player_support)
			return 0;
		return 1;
	}

	bool effect_targets_non_creature_permanent(const rules::SpellEffect& eff) noexcept
	{
		if (eff.kind == rules::EffectKind::destroy_support)
		{
			return true;
		}
		if (eff.kind == rules::EffectKind::add_charge_counters &&
			eff.target == rules::EffectTarget::default_target)
		{
			return true;
		}
		if (eff.kind == rules::EffectKind::create_token_copy &&
			(eff.target == rules::EffectTarget::default_target ||
			 eff.target == rules::EffectTarget::any))
		{
			return true;
		}
		return false;
	}

	const char* spell_target_prompt(const rules::SpellEffect& eff) noexcept
	{
		if (eff.kind == rules::EffectKind::deal_damage &&
			(eff.target == rules::EffectTarget::default_target ||
			 eff.target == rules::EffectTarget::any))
		{
			return "Tap creature or player";
		}
		if (eff.target == rules::EffectTarget::attacking_creature)
		{
			return "Tap attacking creature";
		}
		if (eff.target == rules::EffectTarget::blocking_creature)
		{
			return "Tap blocking creature";
		}
		if ((eff.kind == rules::EffectKind::add_charge_counters &&
			 eff.target == rules::EffectTarget::default_target) ||
			(eff.kind == rules::EffectKind::create_token_copy &&
			 (eff.target == rules::EffectTarget::default_target ||
			  eff.target == rules::EffectTarget::any)))
		{
			return "Tap target permanent";
		}
		return "Tap target creature";
	}

	bool is_harmful_effect(const rules::SpellEffect& eff) noexcept
	{
		switch (eff.kind)
		{
		case rules::EffectKind::deal_damage:
		case rules::EffectKind::destroy_creature:
		case rules::EffectKind::exile_creature:
		case rules::EffectKind::bounce_creature:
		case rules::EffectKind::tap_creature:
		case rules::EffectKind::destroy_support:
		case rules::EffectKind::counter_spell:
		case rules::EffectKind::add_minus_counters:
		case rules::EffectKind::add_stun_counters:
			return true;
		case rules::EffectKind::buff_until_eot:
			return eff.power_delta < 0 || eff.toughness_delta < 0;
		default:
			return false;
		}
	}

	bool is_harmful_self_target(const rules::MatchState& match, int player,
								const std::vector<rules::SpellEffect>& effs,
								const rules::Target& target) noexcept
	{
		const bool harmful =
			std::any_of(effs.begin(), effs.end(),
						[](const rules::SpellEffect& e) noexcept { return is_harmful_effect(e); });
		if (!harmful)
		{
			return false;
		}
		if (target.kind == rules::TargetKind::player)
		{
			return target.id == player;
		}
		if (target.kind == rules::TargetKind::permanent)
		{
			const rules::Permanent* p = rules::find_permanent(match, target.id);
			return p != nullptr && p->controller == player;
		}
		if (target.kind == rules::TargetKind::stack_item)
		{
			for (const rules::StackItem& item : match.stack)
			{
				if (item.stack_id == target.id)
				{
					return item.controller == player;
				}
			}
		}
		return false;
	}

	void exclude_self_graveyard_target(std::vector<rules::Target>& targets,
									   const rules::MatchState& match, int player,
									   const PendingCastState& state) noexcept
	{
		if (!state.active || !state.from_graveyard)
		{
			return;
		}
		targets.erase(
			std::remove_if(
				targets.begin(), targets.end(),
				[&match, player, self_idx = state.zone_index](const rules::Target& t) noexcept
				{
					if (t.kind != rules::TargetKind::graveyard_card)
					{
						return false;
					}
					const auto gy_idx = rules::find_graveyard_target_index(match, player, t.id);
					return gy_idx.has_value() && *gy_idx == self_idx;
				}),
			targets.end());
	}

	bool land_matches_badge(const rules::CardDef& def, const DuelLandBadge& badge) noexcept
	{
		const rules::ManaColorList colors = rules::card_mana_colors(def);
		if (!badge.is_colorless)
		{
			if (colors.contains(badge.color))
			{
				return true;
			}
		}
		else if (colors.empty())
		{
			return true;
		}
		for (const rules::ActivatedAbilityDef& ab : def.activated_abilities)
		{
			if (!rules::is_pure_mana_ability(ab) || !ab.mana_cost.empty())
			{
				continue;
			}
			auto matches_eff = [&](const rules::SpellEffect& eff) noexcept
			{
				if (eff.kind != rules::EffectKind::add_mana || eff.amount <= 0)
				{
					return false;
				}
				if (badge.is_colorless)
				{
					return !eff.mana_color.has_value();
				}
				return eff.mana_color.has_value() && *eff.mana_color == badge.color;
			};
			for (const rules::SpellEffect& eff : ab.effects)
			{
				if (matches_eff(eff))
					return true;
			}
		}
		return false;
	}

	std::vector<int> matching_land_ids(const rules::MatchState& match,
									   const rules::CardCatalog& catalog,
									   const std::vector<rules::Target>& legal, int controller,
									   const DuelLandBadge& badge)
	{
		std::vector<int> ids;
		for (const rules::Target& t : legal)
		{
			if (t.kind != rules::TargetKind::permanent ||
				!is_land_permanent(match, catalog, t.id, controller))
			{
				continue;
			}
			const rules::Permanent* perm = rules::find_permanent(match, t.id);
			const rules::CardDef* def = (perm != nullptr) ? catalog.find(perm->card_id) : nullptr;
			if (def != nullptr && land_matches_badge(*def, badge))
			{
				ids.push_back(t.id);
			}
		}
		return ids;
	}

	std::optional<rules::Target> single_legal_support(const rules::MatchState& match,
													  const rules::CardCatalog& catalog,
													  const std::vector<rules::Target>& legal,
													  int controller) noexcept
	{
		std::optional<rules::Target> found;
		for (const rules::Target& t : legal)
		{
			if (t.kind != rules::TargetKind::permanent ||
				!is_support_permanent(match, catalog, t.id, controller))
			{
				continue;
			}
			if (found.has_value())
			{
				return std::nullopt;
			}
			found = t;
		}
		return found;
	}

	TargetingMode active_mode_with_catalog(const DuelTargetFlow& flow,
										   const rules::MatchState& match,
										   const rules::CardCatalog& catalog, int player) noexcept
	{
		if (rules::needs_trigger_target(match) &&
			match.pending_triggers.front().controller == player)
		{
			return TargetingMode::trigger_target;
		}
		if (rules::needs_forced_sacrifice(match, catalog))
		{
			if (const rules::PendingSacrifice* sac = match.pending_sacrifice();
				sac != nullptr && sac->player == player)
			{
				return TargetingMode::forced_sacrifice;
			}
		}
		if (flow.state().active)
		{
			return flow.state().mode;
		}
		return TargetingMode::none;
	}

	int unaffordable_trigger_ward_tax(const DuelTargetFlow& flow, const rules::MatchState& match,
									  const rules::CardCatalog& catalog, int player,
									  const rules::Target& candidate) noexcept
	{
		if (candidate.kind != rules::TargetKind::permanent || match.pending_triggers.empty())
		{
			return 0;
		}
		const rules::PendingTrigger& front = match.pending_triggers.front();
		if (front.controller != player)
		{
			return 0;
		}
		const rules::SpellEffect* eff = pending_trigger_effect(front);
		if (eff == nullptr)
		{
			return 0;
		}
		if (eff->kind == rules::EffectKind::fight && front.source_permanent_id > 0 &&
			candidate.id == front.source_permanent_id)
		{
			return 0;
		}
		const rules::CardDef* source_def = catalog.find(front.source_card_id);
		if (!rules::is_valid_effect_target(match, catalog, front.controller, *eff, candidate,
										   source_def))
		{
			return 0;
		}
		const int ward_tax = flow.ward_cost_for_target(match, catalog, player, candidate);
		if (ward_tax <= 0)
		{
			return 0;
		}
		rules::ManaCost ward_cost;
		ward_cost.generic = ward_tax;
		try
		{
			if (!rules::plan_auto_tap(match, catalog, player, ward_cost).has_value())
			{
				return ward_tax;
			}
		}
		catch (...)
		{
			return ward_tax;
		}
		return 0;
	}

	const char* support_target_toast(bool is_destroy_support) noexcept
	{
		return is_destroy_support ? "Tap a support to destroy" : "Tap a target support";
	}

	bool active_flow_is_destroy_support(const DuelTargetFlow& flow, const rules::MatchState& match,
										const rules::CardCatalog& catalog, int player,
										TargetingMode mode) noexcept
	{
		if (mode == TargetingMode::trigger_target && !match.pending_triggers.empty())
		{
			const rules::SpellEffect* eff = pending_trigger_effect(match.pending_triggers.front());
			return eff != nullptr && eff->kind == rules::EffectKind::destroy_support;
		}
		if (mode == TargetingMode::activated_ability)
		{
			const PendingCastState& st = flow.state();
			const rules::Permanent* src = rules::find_permanent(match, st.source_perm_id);
			const rules::CardDef* def = (src != nullptr) ? catalog.find(src->card_id) : nullptr;
			if (def == nullptr || st.ability_index >= def->activated_abilities.size())
			{
				return false;
			}
			const rules::ActivatedAbilityDef& ab = def->activated_abilities[st.ability_index];
			for (const rules::SpellEffect& e : ab.effects)
			{
				if (rules::effect_requires_target(e))
				{
					return e.kind == rules::EffectKind::destroy_support;
				}
			}
			return false;
		}
		const rules::CardDef* def = flow.active_card_def(match, catalog, player);
		if (def == nullptr)
		{
			return false;
		}
		const auto effs = flow.active_spell_effects(*def);
		for (const rules::SpellEffect& e : effs)
		{
			if (rules::effect_requires_target(e))
			{
				return e.kind == rules::EffectKind::destroy_support;
			}
		}
		return false;
	}

	bool match_has_modifier_badge(const rules::MatchState& match) noexcept
	{
		return !match.config.effective_modifiers().empty() ||
			   !match.config.overrides.sides[0].emblems.empty() ||
			   !match.config.overrides.sides[1].emblems.empty();
	}

	std::optional<rules::Target> single_target_of_kind(const std::vector<rules::Target>& legal,
													   rules::TargetKind kind) noexcept
	{
		std::optional<rules::Target> found;
		for (const rules::Target& t : legal)
		{
			if (t.kind != kind)
				continue;
			if (found.has_value())
			{
				return std::nullopt;
			}
			found = t;
		}
		return found;
	}

	StackPickerMode picker_mode_for(TargetingMode mode) noexcept
	{
		switch (mode)
		{
		case TargetingMode::trigger_target:
			return StackPickerMode::trigger_target;
		case TargetingMode::forced_sacrifice:
			return StackPickerMode::sacrifice_target;
		case TargetingMode::equip_ability:
			return StackPickerMode::equip_target;
		case TargetingMode::activated_ability:
			return StackPickerMode::ability_target;
		case TargetingMode::spell_from_hand:
		case TargetingMode::flashback_from_graveyard:
			return StackPickerMode::spell_target;
		case TargetingMode::none:
			return StackPickerMode::none;
		}
		return StackPickerMode::none;
	}
} // namespace

TargetingMode DuelTargetFlow::active_mode(const rules::MatchState& match, int player) const noexcept
{
	if (rules::needs_trigger_target(match) && match.pending_triggers.front().controller == player)
	{
		return TargetingMode::trigger_target;
	}
	if (rules::needs_forced_sacrifice(match))
	{
		if (const rules::PendingSacrifice* sac = match.pending_sacrifice();
			sac != nullptr && sac->player == player)
		{
			return TargetingMode::forced_sacrifice;
		}
	}
	if (this->state_.active)
	{
		return this->state_.mode;
	}
	return TargetingMode::none;
}

bool DuelTargetFlow::is_targeting(const rules::MatchState& match, int player,
								  std::optional<std::size_t> drag_hand_index) const noexcept
{
	const TargetingMode mode = this->active_mode(match, player);
	if (mode == TargetingMode::trigger_target)
	{
		return true;
	}
	if (this->state_.active && this->state_.awaiting_target)
	{
		return true;
	}
	return drag_hand_index.has_value();
}

bool DuelTargetFlow::is_busy(const rules::MatchState& match, int player) const noexcept
{
	const rules::PendingSacrifice* sac = match.pending_sacrifice();
	const rules::PendingLandFetch* fetch = match.pending_land_fetch();
	return this->state_.active ||
		   (rules::needs_trigger_target(match) &&
			match.pending_triggers.front().controller == player) ||
		   (rules::needs_forced_sacrifice(match) && sac != nullptr && sac->player == player) ||
		   (rules::needs_land_fetch(match) && fetch != nullptr && fetch->player == player);
}

bool DuelTargetFlow::awaits_modal_overlay() const noexcept
{
	return this->state_.active && (this->state_.awaiting_mode || this->state_.awaiting_x);
}

void DuelTargetFlow::reset() noexcept
{
	this->state_ = {};
}

TargetFlowResult DuelTargetFlow::cancel(std::string_view toast_msg)
{
	const bool had_counter = this->state_.counter_target_mode;
	const bool had_gy = this->state_.graveyard_target_mode;
	const bool had_sup = this->state_.support_target_mode;
	this->state_ = {};
	TargetFlowResult res;
	res.status = TargetFlowStatus::cancelled;
	res.toast = std::string(toast_msg);
	res.close_stack_popup = had_counter;
	res.close_graveyard_modal = had_gy;
	res.close_support_modal = had_sup;
	return res;
}

const rules::CardDef* DuelTargetFlow::active_card_def(const rules::MatchState& match,
													  const rules::CardCatalog& catalog,
													  int player) const noexcept
{
	if (!this->state_.active || (this->state_.mode != TargetingMode::spell_from_hand &&
								 this->state_.mode != TargetingMode::flashback_from_graveyard))
	{
		return nullptr;
	}
	const auto& zone = this->state_.from_graveyard
						   ? match.players[static_cast<std::size_t>(player)].graveyard
						   : match.players[static_cast<std::size_t>(player)].hand;
	if (this->state_.zone_index >= zone.size())
	{
		return nullptr;
	}
	return catalog.find(zone[this->state_.zone_index]);
}

std::vector<rules::SpellEffect>
DuelTargetFlow::active_spell_effects(const rules::CardDef& def) const
{
	if (!def.modal_options.empty() && this->state_.chosen_mode >= 0 &&
		static_cast<std::size_t>(this->state_.chosen_mode) < def.modal_options.size())
	{
		const rules::ModalOption& opt =
			def.modal_options[static_cast<std::size_t>(this->state_.chosen_mode)];
		return opt.effects;
	}
	return def.effects;
}

std::vector<rules::Target>
DuelTargetFlow::legal_targets(const rules::MatchState& match, const rules::CardCatalog& catalog,
							  int player, std::optional<std::size_t> drag_hand_index) const
{
	const TargetingMode mode = active_mode_with_catalog(*this, match, catalog, player);
	if (mode == TargetingMode::trigger_target)
	{
		return rules::legal_targets_for_pending_trigger(match, catalog,
														match.pending_triggers.front());
	}
	if (mode == TargetingMode::forced_sacrifice)
	{
		std::vector<rules::Target> targets;
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (perm.controller != player)
				continue;
			const rules::CardDef* pdef = catalog.find(perm.card_id);
			if (pdef != nullptr && pdef->type == rules::CardType::creature)
			{
				targets.push_back(rules::Target{rules::TargetKind::permanent, perm.instance_id});
			}
		}
		return targets;
	}
	if (this->state_.active && this->state_.mode == TargetingMode::activated_ability)
	{
		return rules::legal_targets_for_ability(match, catalog, player, this->state_.source_perm_id,
												this->state_.ability_index);
	}
	if (this->state_.active && this->state_.mode == TargetingMode::equip_ability)
	{
		std::vector<rules::Target> targets;
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (rules::can_activate_equip(match, catalog, player, this->state_.source_perm_id,
										  perm.instance_id))
			{
				targets.push_back(rules::Target{rules::TargetKind::permanent, perm.instance_id});
			}
		}
		return targets;
	}
	if (this->state_.active && this->state_.awaiting_sac_perm)
	{
		std::vector<rules::Target> targets;
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (perm.controller != player)
				continue;
			const rules::CardDef* pdef = catalog.find(perm.card_id);
			if (pdef != nullptr && pdef->type == rules::CardType::creature)
			{
				targets.push_back(rules::Target{rules::TargetKind::permanent, perm.instance_id});
			}
		}
		return targets;
	}
	if (this->state_.active && this->state_.awaiting_target)
	{
		const rules::CardDef* def = this->active_card_def(match, catalog, player);
		if (def != nullptr)
		{
			std::vector<rules::Target> targets;
			if (is_valid_modal_index(*def, this->state_.chosen_mode))
			{
				if (this->state_.primary_target.kind != rules::TargetKind::none &&
					rules::mode_requires_secondary_target(*def, this->state_.chosen_mode))
				{
					targets = rules::legal_secondary_targets_for_mode(match, catalog, player, *def,
																	  this->state_.chosen_mode,
																	  this->state_.primary_target);
				}
				else
				{
					targets = rules::legal_targets_for_mode(match, catalog, player, *def,
															this->state_.chosen_mode);
				}
			}
			else if (this->state_.primary_target.kind != rules::TargetKind::none &&
					 rules::spell_requires_secondary_target(*def))
			{
				targets = rules::legal_secondary_targets_for_card(match, catalog, player, *def,
																  this->state_.primary_target);
			}
			else
			{
				targets = rules::legal_targets_for_card(match, catalog, player, *def);
			}
			exclude_self_graveyard_target(targets, match, player, this->state_);
			return targets;
		}
	}
	if (drag_hand_index.has_value())
	{
		const auto& hand = match.players[static_cast<std::size_t>(player)].hand;
		if (*drag_hand_index < hand.size())
		{
			const rules::CardDef* def = catalog.find(hand[*drag_hand_index]);
			if (def != nullptr)
			{
				return rules::legal_targets_for_card(match, catalog, player, *def);
			}
		}
	}
	return {};
}

TargetPromptInfo DuelTargetFlow::active_prompt_text(const rules::MatchState& match,
													const rules::CardCatalog& catalog,
													int player) const
{
	const TargetingMode mode = active_mode_with_catalog(*this, match, catalog, player);
	if (mode == TargetingMode::trigger_target)
	{
		const auto& front = match.pending_triggers.front();
		const rules::CardDef* sdef = catalog.find(front.source_card_id);
		const std::string src_name = sdef != nullptr ? sdef->name : front.source_card_id;
		if (const rules::SpellEffect* eff = pending_trigger_effect(front))
		{
			if (eff->kind == rules::EffectKind::counter_spell)
			{
				return TargetPromptInfo{"TRIGGER: " + src_name + " - tap stack spell", false, true};
			}
			if (eff->kind == rules::EffectKind::reanimate_creature ||
				eff->kind == rules::EffectKind::return_from_graveyard)
			{
				return TargetPromptInfo{"TRIGGER: " + src_name + " - tap graveyard card", false,
										true};
			}
			if (eff->kind == rules::EffectKind::destroy_support)
			{
				return TargetPromptInfo{"TRIGGER: " + src_name + " - tap support", false, true};
			}
			if (effect_targets_non_creature_permanent(*eff))
			{
				return TargetPromptInfo{"TRIGGER: " + src_name + " - tap permanent", false, true};
			}
		}
		return TargetPromptInfo{"TRIGGER: " + src_name + " - tap target", false, true};
	}
	if (mode == TargetingMode::forced_sacrifice)
	{
		const rules::PendingSacrifice* sac = match.pending_sacrifice();
		const int rem = sac != nullptr ? sac->remaining : 0;
		return TargetPromptInfo{
			"SACRIFICE " + std::to_string(rem) + " - tap your creature",
			true,
			false,
		};
	}
	if (!this->state_.active)
	{
		return {};
	}
	if (this->state_.awaiting_sac_perm)
	{
		return TargetPromptInfo{"Sacrifice a creature (CANCEL refunds)", false, true};
	}
	if (this->state_.awaiting_discard_hand)
	{
		return TargetPromptInfo{"Tap card in hand to discard", false, true};
	}
	if (this->state_.mode == TargetingMode::equip_ability)
	{
		return TargetPromptInfo{"Tap a creature to equip", false, true};
	}
	if (this->state_.awaiting_target)
	{
		if (this->state_.counter_target_mode)
		{
			return TargetPromptInfo{"Tap a spell to counter", false, true};
		}
		if (this->state_.graveyard_target_mode)
		{
			return TargetPromptInfo{"Tap card in graveyard", false, true};
		}
		if (this->state_.support_only_target_mode)
		{
			const bool is_destroy =
				active_flow_is_destroy_support(*this, match, catalog, player, this->state_.mode);
			return TargetPromptInfo{
				is_destroy ? "Tap support to destroy" : "Tap target support",
				false,
				true,
			};
		}
		if (this->state_.support_target_mode || this->state_.land_target_mode)
		{
			return TargetPromptInfo{"Tap target permanent", false, true};
		}
		if (this->state_.mode == TargetingMode::activated_ability)
		{
			return TargetPromptInfo{"Tap target for ability", false, true};
		}
		const rules::CardDef* def = this->active_card_def(match, catalog, player);
		if (def != nullptr)
		{
			if (!this->state_.from_graveyard && def->type == rules::CardType::enchantment &&
				def->is_aura)
			{
				return TargetPromptInfo{"Tap creature to enchant", false, true};
			}
			if (spell_or_mode_needs_secondary_target(*def, this->state_.chosen_mode))
			{
				return TargetPromptInfo{
					this->state_.primary_target.kind != rules::TargetKind::none
						? "FIGHT 2/2: tap enemy creature"
						: "FIGHT 1/2: tap your creature",
					false,
					true,
				};
			}
			const std::vector<rules::SpellEffect> effs = this->active_spell_effects(*def);
			for (const rules::SpellEffect& e : effs)
			{
				if (rules::effect_requires_target(e))
				{
					return TargetPromptInfo{spell_target_prompt(e), false, true};
				}
			}
		}
		return TargetPromptInfo{"Tap a highlighted target", false, true};
	}
	return {};
}

int DuelTargetFlow::ward_cost_for_target(const rules::MatchState& match,
										 const rules::CardCatalog& catalog, int player,
										 const rules::Target& target) const noexcept
{
	if (target.kind != rules::TargetKind::permanent)
	{
		return 0;
	}
	const rules::Permanent* perm = rules::find_permanent(match, target.id);
	if (perm == nullptr || perm->controller == player)
	{
		return 0;
	}
	return rules::effective_ward_cost(match, *perm, catalog);
}

rules::ManaCost DuelTargetFlow::compute_total_cast_cost(const rules::MatchState& match,
														const rules::CardCatalog& catalog,
														int player, const rules::CardDef& def,
														const rules::Target& primary,
														const rules::Target& secondary) const
{
	const bool use_flashback = this->state_.from_graveyard && def.flashback_cost.has_value();
	const int extra_x = std::max(0, this->state_.chosen_x);
	if (!use_flashback && extra_x == 0)
	{
		return rules::effective_cast_cost(match, catalog, player, def, primary, secondary);
	}
	rules::CardDef effective_def = def;
	if (use_flashback)
	{
		effective_def.cost = *def.flashback_cost;
	}
	if (extra_x > 0)
	{
		const std::int64_t generic_sum = static_cast<std::int64_t>(effective_def.cost.generic) +
										 static_cast<std::int64_t>(extra_x);
		effective_def.cost.generic =
			static_cast<int>(std::min<std::int64_t>(generic_sum, std::numeric_limits<int>::max()));
	}
	return rules::effective_cast_cost(match, catalog, player, effective_def, primary, secondary);
}

std::vector<int>
DuelTargetFlow::auto_tap_preview(const rules::MatchState& match, const rules::CardCatalog& catalog,
								 int player, std::optional<std::size_t> selected_hand_index) const
{
	if (this->state_.active && (this->state_.mode == TargetingMode::spell_from_hand ||
								this->state_.mode == TargetingMode::flashback_from_graveyard))
	{
		const rules::CardDef* def = this->active_card_def(match, catalog, player);
		if (def == nullptr)
		{
			return {};
		}
		rules::ManaCost preview_cost =
			this->compute_total_cast_cost(match, catalog, player, *def, this->state_.primary_target,
										  this->state_.secondary_target);
		if (this->state_.awaiting_target && !this->state_.awaiting_x)
		{
			if (this->state_.primary_target.kind != rules::TargetKind::none &&
				spell_or_mode_needs_secondary_target(*def, this->state_.chosen_mode))
			{
				const auto sec_targets = legal_secondary_targets_for_active(
					match, catalog, player, *def, this->state_.chosen_mode,
					this->state_.primary_target);
				bool found_best = false;
				int best_total = 0;
				for (const rules::Target& t2 : sec_targets)
				{
					const rules::ManaCost c = this->compute_total_cast_cost(
						match, catalog, player, *def, this->state_.primary_target, t2);
					if (rules::plan_auto_tap(match, catalog, player, c).has_value() &&
						(!found_best || c.total() < best_total))
					{
						found_best = true;
						best_total = c.total();
						preview_cost = c;
					}
				}
			}
			else
			{
				const auto legal = this->legal_targets(match, catalog, player);
				bool found_best = false;
				int best_total = 0;
				for (const rules::Target& t : legal)
				{
					const rules::ManaCost c =
						this->compute_total_cast_cost(match, catalog, player, *def, t, {});
					if (rules::plan_auto_tap(match, catalog, player, c).has_value() &&
						(!found_best || c.total() < best_total))
					{
						found_best = true;
						best_total = c.total();
						preview_cost = c;
					}
				}
			}
		}
		const auto plan = rules::plan_auto_tap(match, catalog, player, preview_cost);
		return plan.has_value() ? *plan : std::vector<int>{};
	}

	if (!selected_hand_index.has_value())
	{
		return {};
	}
	const auto& hand = match.players[static_cast<std::size_t>(player)].hand;
	if (*selected_hand_index >= hand.size())
	{
		return {};
	}
	const rules::CardDef* def = catalog.find(hand[*selected_hand_index]);
	if (def == nullptr || def->type == rules::CardType::land)
	{
		return {};
	}
	if (!rules::can_cast_card(match, catalog, player, *selected_hand_index))
	{
		return {};
	}

	rules::ManaCost preview_cost = rules::effective_cast_cost(match, catalog, player, *def, {}, {});
	if (!rules::spell_requires_secondary_target(*def))
	{
		const auto legal = rules::legal_targets_for_card(match, catalog, player, *def);
		bool found_best = false;
		int best_total = 0;
		for (const rules::Target& t : legal)
		{
			const rules::ManaCost c = rules::effective_cast_cost(match, catalog, player, *def, t);
			if (rules::plan_auto_tap(match, catalog, player, c).has_value() &&
				(!found_best || c.total() < best_total))
			{
				found_best = true;
				best_total = c.total();
				preview_cost = c;
			}
		}
	}

	const auto plan = rules::plan_auto_tap(match, catalog, player, preview_cost);
	return plan.has_value() ? *plan : std::vector<int>{};
}

bool DuelTargetFlow::tokens_have_mixed_state(
	const rules::MatchState& match, const std::vector<int>& ids,
	const std::vector<rules::BlockAssignment>& pending_blocks) noexcept
{
	if (ids.size() <= 1)
	{
		return false;
	}
	const rules::Permanent* first = rules::find_permanent(match, ids.front());
	if (first == nullptr)
	{
		return false;
	}
	auto blocked_attacker_id = [&](int perm_id) noexcept -> int
	{
		for (const auto& b : match.combat.blocks)
		{
			if (b.blocker_id == perm_id)
				return b.attacker_id;
		}
		for (const auto& b : pending_blocks)
		{
			if (b.blocker_id == perm_id)
				return b.attacker_id;
		}
		return 0;
	};
	auto is_blocked_attacker = [&](int perm_id) noexcept -> bool
	{
		if (contains_id(match.combat.blocked_attackers, perm_id))
		{
			return true;
		}
		for (const auto& b : match.combat.blocks)
		{
			if (b.attacker_id == perm_id)
				return true;
		}
		for (const auto& b : pending_blocks)
		{
			if (b.attacker_id == perm_id)
				return true;
		}
		return false;
	};
	auto blockers_match = [&](int a_id, int b_id) noexcept -> bool
	{
		if (a_id == b_id)
		{
			return true;
		}
		int a_count = 0;
		int b_count = 0;
		for (const auto& b : match.combat.blocks)
		{
			if (b.attacker_id == a_id)
				++a_count;
			else if (b.attacker_id == b_id)
				++b_count;
		}
		for (const auto& b : pending_blocks)
		{
			if (b.attacker_id == a_id)
				++a_count;
			else if (b.attacker_id == b_id)
				++b_count;
		}
		if (a_count != b_count)
		{
			return false;
		}
		if (a_count == 0)
		{
			return true;
		}
		auto has_blocker = [&](int atk_id, int blk_id) noexcept -> bool
		{
			for (const auto& b : match.combat.blocks)
			{
				if (b.attacker_id == atk_id && b.blocker_id == blk_id)
					return true;
			}
			for (const auto& b : pending_blocks)
			{
				if (b.attacker_id == atk_id && b.blocker_id == blk_id)
					return true;
			}
			return false;
		};
		for (const auto& b : match.combat.blocks)
		{
			if (b.attacker_id == a_id && !has_blocker(b_id, b.blocker_id))
				return false;
		}
		for (const auto& b : pending_blocks)
		{
			if (b.attacker_id == a_id && !has_blocker(b_id, b.blocker_id))
				return false;
		}
		return true;
	};
	const bool first_atk = contains_id(match.combat.attackers, first->instance_id);
	const bool first_blocked_atk = is_blocked_attacker(first->instance_id);
	const int first_blk_target = blocked_attacker_id(first->instance_id);
	auto count_attachments = [&](int perm_id) noexcept -> int
	{
		int count = 0;
		for (const rules::Permanent& att : match.battlefield)
		{
			if (att.attached_to == perm_id)
			{
				++count;
			}
		}
		return count;
	};
	auto attachments_match = [&](int a_id, int b_id) noexcept -> bool
	{
		if (a_id == b_id)
		{
			return true;
		}
		const int a_count = count_attachments(a_id);
		if (a_count != count_attachments(b_id))
		{
			return false;
		}
		if (a_count == 0)
		{
			return true;
		}
		for (const rules::Permanent& att : match.battlefield)
		{
			if (att.attached_to != a_id)
				continue;
			int ca = 0;
			int cb = 0;
			for (const rules::Permanent& other : match.battlefield)
			{
				if (other.card_id == att.card_id)
				{
					if (other.attached_to == a_id)
						++ca;
					else if (other.attached_to == b_id)
						++cb;
				}
			}
			if (ca != cb)
			{
				return false;
			}
		}
		return true;
	};

	for (std::size_t i = 1; i < ids.size(); ++i)
	{
		const rules::Permanent* p = rules::find_permanent(match, ids[i]);
		if (p == nullptr)
		{
			continue;
		}
		if (p->tapped != first->tapped || p->summoning_sick != first->summoning_sick ||
			p->damage != first->damage || p->plus_one_counters != first->plus_one_counters ||
			p->minus_one_counters != first->minus_one_counters ||
			p->shield_counters != first->shield_counters ||
			p->keyword_counters != first->keyword_counters ||
			p->stun_counters != first->stun_counters ||
			p->charge_counters != first->charge_counters || p->temp_power != first->temp_power ||
			p->temp_toughness != first->temp_toughness ||
			p->temp_keywords != first->temp_keywords ||
			p->sacrifice_at_end_step != first->sacrifice_at_end_step ||
			p->activated_mask_this_turn != first->activated_mask_this_turn ||
			p->attached_to != first->attached_to ||
			p->dealt_deathtouch_damage != first->dealt_deathtouch_damage ||
			p->replacements != first->replacements ||
			!attachments_match(p->instance_id, first->instance_id) ||
			contains_id(match.combat.attackers, p->instance_id) != first_atk ||
			is_blocked_attacker(p->instance_id) != first_blocked_atk ||
			!blockers_match(p->instance_id, first->instance_id) ||
			blocked_attacker_id(p->instance_id) != first_blk_target)
		{
			return true;
		}
	}
	return false;
}

TargetFlowResult DuelTargetFlow::begin_cast_from_hand(rules::MatchState& match,
													  const rules::CardCatalog& catalog, int player,
													  std::size_t hand_index)
{
	this->state_ = {};
	this->state_.active = true;
	this->state_.mode = TargetingMode::spell_from_hand;
	this->state_.from_graveyard = false;
	this->state_.zone_index = hand_index;
	return this->advance_pending_cast(match, catalog, player);
}

TargetFlowResult DuelTargetFlow::begin_flashback_from_graveyard(rules::MatchState& match,
																const rules::CardCatalog& catalog,
																int player, std::size_t gy_index)
{
	if (!rules::can_cast_flashback(match, catalog, player, gy_index))
	{
		TargetFlowResult res;
		res.status = TargetFlowStatus::failed;
		res.toast = "Can't flashback now";
		return res;
	}
	this->state_ = {};
	this->state_.active = true;
	this->state_.mode = TargetingMode::flashback_from_graveyard;
	this->state_.from_graveyard = true;
	this->state_.zone_index = gy_index;
	TargetFlowResult res = this->advance_pending_cast(match, catalog, player);
	res.close_graveyard_modal = true;
	res.clear_hand_selection = true;
	return res;
}

TargetFlowResult DuelTargetFlow::begin_equip(const rules::MatchState& match,
											 const rules::CardCatalog& catalog, int player,
											 int equipment_perm_id)
{
	bool has_target = false;
	for (const rules::Permanent& cand : match.battlefield)
	{
		if (rules::can_activate_equip(match, catalog, player, equipment_perm_id, cand.instance_id))
		{
			has_target = true;
			break;
		}
	}
	if (!has_target)
	{
		TargetFlowResult res;
		res.status = TargetFlowStatus::failed;
		res.toast = "No legal creature to equip";
		return res;
	}
	this->state_ = {};
	this->state_.active = true;
	this->state_.mode = TargetingMode::equip_ability;
	this->state_.source_perm_id = equipment_perm_id;
	this->state_.awaiting_target = true;

	TargetFlowResult res;
	res.status = TargetFlowStatus::advanced;
	res.toast = "Tap a creature to equip";
	res.toast_duration = 3.0f;
	res.clear_hand_selection = true;
	res.close_support_modal = true;
	return res;
}

TargetFlowResult DuelTargetFlow::begin_ability(rules::MatchState& match,
											   const rules::CardCatalog& catalog, int player,
											   int perm_id, std::size_t ability_index)
{
	const rules::Permanent* perm = rules::find_permanent(match, perm_id);
	const rules::CardDef* def = (perm != nullptr) ? catalog.find(perm->card_id) : nullptr;
	if (perm == nullptr || def == nullptr || perm->controller != player ||
		ability_index >= def->activated_abilities.size())
	{
		return TargetFlowResult{};
	}
	if (!rules::can_activate_ability(match, catalog, player, perm_id, ability_index))
	{
		TargetFlowResult res;
		res.status = TargetFlowStatus::failed;
		res.toast = "Can't activate now";
		return res;
	}

	const rules::ActivatedAbilityDef& ab = def->activated_abilities[ability_index];
	const auto& effs = ab.effects;
	const rules::SpellEffect* primary_eff = nullptr;
	for (const rules::SpellEffect& eff : effs)
	{
		if (rules::effect_requires_target(eff))
		{
			primary_eff = &eff;
			break;
		}
	}

	if (primary_eff == nullptr)
	{
		if (rules::activate_ability(match, catalog, player, perm_id, ability_index, {}))
		{
			this->state_ = {};
			TargetFlowResult res;
			res.status = TargetFlowStatus::committed_ability;
			res.clear_hand_selection = true;
			res.toast = ab.label.empty() ? "Activated!" : ab.label;
			res.trigger_ai_delay = true;
			res.checkpoint_needed = true;
			res.check_match_over = true;
			res.close_support_modal = true;
			return res;
		}
		TargetFlowResult res;
		res.status = TargetFlowStatus::failed;
		res.toast = "Can't activate";
		return res;
	}

	const std::vector<rules::Target> targets =
		rules::legal_targets_for_ability(match, catalog, player, perm_id, ability_index);
	if (targets.empty())
	{
		TargetFlowResult res;
		res.status = TargetFlowStatus::failed;
		res.toast = "No legal target";
		return res;
	}

	if (targets.size() == 1 && !is_harmful_self_target(match, player, effs, targets.front()))
	{
		this->state_ = {};
		this->state_.active = true;
		this->state_.mode = TargetingMode::activated_ability;
		this->state_.source_perm_id = perm_id;
		this->state_.ability_index = ability_index;
		this->state_.awaiting_target = true;
		TargetFlowResult res = this->resolve_target_choice(match, catalog, player, targets.front());
		if (res.status == TargetFlowStatus::ward_mana_shortfall ||
			res.status == TargetFlowStatus::invalid_target ||
			res.status == TargetFlowStatus::failed || res.status == TargetFlowStatus::noop)
		{
			this->state_ = {};
		}
		res.clear_hand_selection = true;
		res.close_support_modal = true;
		return res;
	}

	this->state_ = {};
	this->state_.active = true;
	this->state_.mode = TargetingMode::activated_ability;
	this->state_.source_perm_id = perm_id;
	this->state_.ability_index = ability_index;
	this->state_.awaiting_target = true;

	TargetFlowResult res;
	res.clear_hand_selection = true;
	res.close_support_modal = true;
	res.toast_duration = 3.0f;
	if (primary_eff->kind == rules::EffectKind::counter_spell)
	{
		this->state_.counter_target_mode = true;
		res.status = TargetFlowStatus::open_stack_popup;
		res.toast = "Tap a spell to counter";
		return res;
	}
	if (primary_eff->kind == rules::EffectKind::reanimate_creature ||
		primary_eff->kind == rules::EffectKind::return_from_graveyard)
	{
		this->state_.graveyard_target_mode = true;
		res.status = TargetFlowStatus::open_graveyard_picker;
		res.toast = "Tap a card in graveyard";
		return res;
	}
	const TargetComposition comp = classify_legal_targets(match, catalog, player, targets);
	this->state_.support_target_mode = comp.has_support;
	this->state_.support_only_target_mode = comp.support_only();
	this->state_.land_target_mode = comp.has_land;
	this->state_.preferred_support_tab = choose_preferred_support_tab(comp, primary_eff->kind);
	res.support_picker_tab = this->state_.preferred_support_tab;
	if (comp.support_only() ||
		(primary_eff->kind == rules::EffectKind::add_charge_counters && comp.has_support))
	{
		res.status = TargetFlowStatus::open_support_picker;
		res.toast = (primary_eff->kind == rules::EffectKind::destroy_support)
						? "Tap a support to destroy"
						: (comp.support_only() ? "Tap a target support" : "Tap a target permanent");
		return res;
	}
	res.status = TargetFlowStatus::advanced;
	res.toast =
		(comp.has_support || comp.has_land) ? "Tap target permanent" : "Tap target for ability";
	return res;
}

TargetFlowResult DuelTargetFlow::advance_pending_cast(rules::MatchState& match,
													  const rules::CardCatalog& catalog, int player)
{
	const rules::CardDef* def = this->active_card_def(match, catalog, player);
	if (def == nullptr)
	{
		return this->cancel();
	}

	this->state_.awaiting_mode = false;
	this->state_.awaiting_x = false;
	this->state_.awaiting_sac_perm = false;
	this->state_.awaiting_discard_hand = false;
	this->state_.awaiting_target = false;
	this->state_.counter_target_mode = false;
	this->state_.graveyard_target_mode = false;
	this->state_.support_target_mode = false;
	this->state_.support_only_target_mode = false;
	this->state_.land_target_mode = false;
	this->state_.preferred_support_tab = 1;

	// Step 1: Modal ("Choose One") picker.
	if (!def->modal_options.empty() && this->state_.chosen_mode < 0)
	{
		this->state_.awaiting_mode = true;
		TargetFlowResult res;
		res.status = TargetFlowStatus::advanced;
		return res;
	}

	// Step 2: Additional Cost (creature sacrifice or hand discard).
	if (def->additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature &&
		this->state_.additional_cost_perm_id == 0)
	{
		bool has_creature = false;
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (perm.controller != player)
				continue;
			const rules::CardDef* pdef = catalog.find(perm.card_id);
			if (pdef != nullptr && pdef->type == rules::CardType::creature)
			{
				has_creature = true;
				break;
			}
		}
		if (!has_creature)
		{
			return this->cancel("Need a creature to sacrifice");
		}
		this->state_.awaiting_sac_perm = true;
		TargetFlowResult res;
		res.status = TargetFlowStatus::advanced;
		res.toast = "Sacrifice a creature (CANCEL refunds)";
		res.toast_duration = 3.0f;
		return res;
	}

	if (def->additional_cost.kind == rules::AdditionalCostKind::discard_card &&
		!this->state_.additional_cost_hand_index.has_value())
	{
		const auto& hand = match.players[static_cast<std::size_t>(player)].hand;
		bool has_other = false;
		for (std::size_t i = 0; i < hand.size(); ++i)
		{
			if (this->state_.from_graveyard || i != this->state_.zone_index)
			{
				has_other = true;
				break;
			}
		}
		if (!has_other)
		{
			return this->cancel("Need another card to discard");
		}
		this->state_.awaiting_discard_hand = true;
		TargetFlowResult res;
		res.status = TargetFlowStatus::advanced;
		res.toast = "Tap card in hand to discard";
		res.toast_duration = 3.0f;
		return res;
	}

	// Step 3: Targeting BEFORE X-cost stepper so Ward taxes on chosen
	// targets are priced into max_affordable_x().
	if (!this->state_.from_graveyard && def->type == rules::CardType::enchantment && def->is_aura &&
		this->state_.primary_target.kind == rules::TargetKind::none)
	{
		this->state_.awaiting_target = true;
		TargetFlowResult res;
		res.status = TargetFlowStatus::advanced;
		res.toast = "Tap creature to enchant";
		res.toast_duration = 3.0f;
		return res;
	}

	const std::vector<rules::SpellEffect> effs = this->active_spell_effects(*def);
	const rules::SpellEffect* primary_eff = nullptr;
	for (const rules::SpellEffect& e : effs)
	{
		if (rules::effect_requires_target(e))
		{
			primary_eff = &e;
			break;
		}
	}
	if (primary_eff == nullptr && !effs.empty())
	{
		primary_eff = &effs.front();
	}

	if (primary_eff != nullptr && this->state_.primary_target.kind == rules::TargetKind::none)
	{
		if (primary_eff->kind == rules::EffectKind::counter_spell)
		{
			this->state_.awaiting_target = true;
			this->state_.counter_target_mode = true;
			TargetFlowResult res;
			res.status = TargetFlowStatus::open_stack_popup;
			res.toast = "Tap a spell to counter";
			res.toast_duration = 3.0f;
			return res;
		}

		if (primary_eff->kind == rules::EffectKind::reanimate_creature ||
			primary_eff->kind == rules::EffectKind::return_from_graveyard)
		{
			std::vector<rules::Target> legal =
				(!def->modal_options.empty() && this->state_.chosen_mode >= 0)
					? rules::legal_targets_for_mode(match, catalog, player, *def,
													this->state_.chosen_mode)
					: rules::legal_targets_for_card(match, catalog, player, *def);
			exclude_self_graveyard_target(legal, match, player, this->state_);
			if (legal.empty())
			{
				return this->cancel("No legal card in graveyard");
			}
			this->state_.awaiting_target = true;
			this->state_.graveyard_target_mode = true;
			TargetFlowResult res;
			res.status = TargetFlowStatus::open_graveyard_picker;
			res.toast = "Tap a card in graveyard";
			res.toast_duration = 3.0f;
			return res;
		}
		else if (primary_eff->kind == rules::EffectKind::destroy_support)
		{
			const auto legal = (!def->modal_options.empty() && this->state_.chosen_mode >= 0)
								   ? rules::legal_targets_for_mode(match, catalog, player, *def,
																   this->state_.chosen_mode)
								   : rules::legal_targets_for_card(match, catalog, player, *def);
			if (legal.empty())
			{
				return this->cancel("No target support");
			}
			const TargetComposition comp = classify_legal_targets(match, catalog, player, legal);
			this->state_.awaiting_target = true;
			this->state_.support_target_mode = true;
			this->state_.support_only_target_mode = true;
			this->state_.preferred_support_tab =
				choose_preferred_support_tab(comp, primary_eff->kind);
			TargetFlowResult res;
			res.status = TargetFlowStatus::open_support_picker;
			res.support_picker_tab = this->state_.preferred_support_tab;
			res.toast = "Tap a support to destroy";
			res.toast_duration = 3.0f;
			return res;
		}
		else if (spell_or_mode_needs_secondary_target(*def, this->state_.chosen_mode))
		{
			this->state_.awaiting_target = true;
			TargetFlowResult res;
			res.status = TargetFlowStatus::advanced;
			res.toast = "Fight 1/2: tap your creature";
			res.toast_duration = 3.0f;
			return res;
		}
		else if (rules::effect_requires_target(*primary_eff))
		{
			const auto legal = (!def->modal_options.empty() && this->state_.chosen_mode >= 0)
								   ? rules::legal_targets_for_mode(match, catalog, player, *def,
																   this->state_.chosen_mode)
								   : rules::legal_targets_for_card(match, catalog, player, *def);
			const TargetComposition comp = classify_legal_targets(match, catalog, player, legal);
			this->state_.awaiting_target = true;
			this->state_.support_target_mode = comp.has_support;
			this->state_.support_only_target_mode = comp.support_only();
			this->state_.land_target_mode = comp.has_land;
			this->state_.preferred_support_tab =
				choose_preferred_support_tab(comp, primary_eff->kind);
			TargetFlowResult res;
			res.support_picker_tab = this->state_.preferred_support_tab;
			res.status = (comp.support_only() ||
						  (primary_eff->kind == rules::EffectKind::add_charge_counters &&
						   !comp.has_creature && comp.has_support))
							 ? TargetFlowStatus::open_support_picker
							 : TargetFlowStatus::advanced;
			res.toast = spell_target_prompt(*primary_eff);
			res.toast_duration = 3.0f;
			return res;
		}
	}
	else if (spell_or_mode_needs_secondary_target(*def, this->state_.chosen_mode) &&
			 this->state_.secondary_target.kind == rules::TargetKind::none)
	{
		this->state_.awaiting_target = true;
		TargetFlowResult res;
		res.status = TargetFlowStatus::advanced;
		res.toast = "Fight 2/2: tap enemy creature";
		res.toast_duration = 3.0f;
		return res;
	}

	// Step 4: X-cost stepper modal (now prices Ward taxes from chosen targets).
	if (def->has_x_cost && !this->state_.x_confirmed)
	{
		this->state_.max_x = rules::max_affordable_x(
			match, catalog, player, this->state_.zone_index, this->state_.primary_target,
			this->state_.from_graveyard, this->state_.secondary_target);
		this->state_.chosen_x = std::clamp(this->state_.chosen_x, 0, this->state_.max_x);
		this->state_.awaiting_x = true;
		TargetFlowResult res;
		res.status = TargetFlowStatus::advanced;
		return res;
	}

	// Step 5: All choices gathered -> commit cast.
	return this->commit_pending_cast(match, catalog, player);
}

TargetFlowResult DuelTargetFlow::select_modal_mode(rules::MatchState& match,
												   const rules::CardCatalog& catalog, int player,
												   int mode_index)
{
	const rules::CardDef* def = this->active_card_def(match, catalog, player);
	if (def == nullptr || def->modal_options.empty())
	{
		return this->cancel();
	}
	if (mode_index < 0 || static_cast<std::size_t>(mode_index) >= def->modal_options.size())
	{
		return this->cancel("Cast cancelled");
	}
	const auto& opt = def->modal_options[static_cast<std::size_t>(mode_index)];
	const auto& effs = opt.effects;
	for (const auto& e : effs)
	{
		if (e.kind == rules::EffectKind::create_tokens &&
			!rules::has_slot_for_token(match, catalog, player, e.token_card_id))
		{
			TargetFlowResult res;
			res.status = TargetFlowStatus::invalid_target;
			res.toast = "No open slot for token";
			return res;
		}
	}
	bool needs_tgt = false;
	for (const auto& e : effs)
	{
		if (rules::effect_requires_target(e))
			needs_tgt = true;
	}
	if (needs_tgt)
	{
		std::vector<rules::Target> legal =
			rules::legal_targets_for_mode(match, catalog, player, *def, mode_index);
		exclude_self_graveyard_target(legal, match, player, this->state_);
		bool has_legal_mode_target = !legal.empty();
		if (has_legal_mode_target && rules::mode_requires_secondary_target(*def, mode_index))
		{
			has_legal_mode_target =
				std::any_of(legal.begin(), legal.end(),
							[&](const rules::Target& primary)
							{
								return !rules::legal_secondary_targets_for_mode(
											match, catalog, player, *def, mode_index, primary)
											.empty();
							});
		}
		if (!has_legal_mode_target)
		{
			TargetFlowResult res;
			res.status = TargetFlowStatus::invalid_target;
			res.toast = "No legal target for mode";
			return res;
		}
	}
	this->state_.chosen_mode = mode_index;
	this->state_.awaiting_mode = false;
	return this->advance_pending_cast(match, catalog, player);
}

void DuelTargetFlow::adjust_x(int delta) noexcept
{
	if (!this->state_.active || !this->state_.awaiting_x)
	{
		return;
	}
	this->state_.chosen_x = std::clamp(this->state_.chosen_x + delta, 0, this->state_.max_x);
}

void DuelTargetFlow::set_x_to_max() noexcept
{
	if (!this->state_.active || !this->state_.awaiting_x)
	{
		return;
	}
	this->state_.chosen_x = this->state_.max_x;
}

TargetFlowResult DuelTargetFlow::confirm_x(rules::MatchState& match,
										   const rules::CardCatalog& catalog, int player)
{
	if (!this->state_.active || !this->state_.awaiting_x)
	{
		return TargetFlowResult{};
	}
	this->state_.x_confirmed = true;
	this->state_.awaiting_x = false;
	return this->advance_pending_cast(match, catalog, player);
}

TargetFlowResult DuelTargetFlow::select_additional_cost_sac(rules::MatchState& match,
															const rules::CardCatalog& catalog,
															int player, int perm_id)
{
	if (!this->state_.active || !this->state_.awaiting_sac_perm)
	{
		return TargetFlowResult{};
	}
	const rules::Permanent* perm = rules::find_permanent(match, perm_id);
	const rules::CardDef* def = perm != nullptr ? catalog.find(perm->card_id) : nullptr;
	if (perm == nullptr || def == nullptr || perm->controller != player ||
		def->type != rules::CardType::creature)
	{
		TargetFlowResult res;
		res.status = TargetFlowStatus::invalid_target;
		res.toast = "Pick one of your creatures";
		return res;
	}
	this->state_.additional_cost_perm_id = perm_id;
	this->state_.awaiting_sac_perm = false;
	return this->advance_pending_cast(match, catalog, player);
}

TargetFlowResult DuelTargetFlow::select_additional_cost_discard(rules::MatchState& match,
																const rules::CardCatalog& catalog,
																int player, std::size_t hand_index)
{
	if (!this->state_.active || !this->state_.awaiting_discard_hand)
	{
		return TargetFlowResult{};
	}
	const auto& hand = match.players[static_cast<std::size_t>(player)].hand;
	if (hand_index >= hand.size())
	{
		return this->cancel("Cast cancelled");
	}
	if (!this->state_.from_graveyard && hand_index == this->state_.zone_index)
	{
		TargetFlowResult res;
		res.status = TargetFlowStatus::invalid_target;
		res.toast = "Pick a different card";
		return res;
	}
	this->state_.additional_cost_hand_index = hand_index;
	this->state_.awaiting_discard_hand = false;
	return this->advance_pending_cast(match, catalog, player);
}

namespace
{
	// Avatar-edge Loyalty Ally chip hit-test derived from the match (first two allies per
	// controller in battlefield order, matching DuelViewModel's chip build).
	std::optional<int> hit_test_ally_chip_from_match(const rules::MatchState& match,
													 const rules::CardCatalog& catalog, int player,
													 const labrador::Vector2F& pos,
													 const DuelLayoutRects& layout)
	{
		for (int side = 0; side < 2; ++side)
		{
			const int controller = (side == 0) ? (1 - player) : player;
			const auto& rects = (side == 0) ? layout.opp_ally_rects : layout.player_ally_rects;
			if (!contains(rects[0], pos) && !contains(rects[1], pos))
			{
				continue;
			}
			std::size_t slot = 0;
			for (const rules::Permanent& perm : match.battlefield)
			{
				if (perm.controller != controller ||
					rules::effective_card_def(perm, catalog).type != rules::CardType::ally)
				{
					continue;
				}
				if (slot >= rects.size())
				{
					break;
				}
				if (contains(rects[slot], pos))
				{
					return perm.instance_id;
				}
				++slot;
			}
		}
		return std::nullopt;
	}
} // namespace

TargetFlowResult DuelTargetFlow::resolve_target_tap(
	rules::MatchState& match, const rules::CardCatalog& catalog, int player,
	const labrador::Vector2F& pos, const DuelLayoutRects& layout,
	const std::vector<BoardSlotHit>& opp_slots, const std::vector<BoardSlotHit>& plr_slots,
	const std::vector<rules::BlockAssignment>& pending_blocks)
{
	const TargetingMode mode = active_mode_with_catalog(*this, match, catalog, player);
	if (mode == TargetingMode::none)
	{
		return TargetFlowResult{};
	}

	const std::vector<rules::Target> legal = this->legal_targets(match, catalog, player);
	const int opp_player = 1 - player;
	rules::Target chosen{};

	const bool allow_player_targets =
		mode != TargetingMode::equip_ability && mode != TargetingMode::forced_sacrifice;

	const std::optional<int> ally_hit =
		hit_test_ally_chip_from_match(match, catalog, player, pos, layout);
	if (ally_hit.has_value())
	{
		const rules::Target cand{rules::TargetKind::permanent, *ally_hit};
		if (!contains_target(legal, cand))
		{
			TargetFlowResult res;
			res.status = TargetFlowStatus::invalid_target;
			res.toast = (mode == TargetingMode::trigger_target)
							? "Invalid trigger target"
							: (mode == TargetingMode::forced_sacrifice
								   ? "Can't sacrifice that"
								   : (mode == TargetingMode::equip_ability ? "Cannot equip there"
																		   : "Invalid target"));
			return res;
		}
		chosen = cand;
	}
	else if (allow_player_targets && contains(layout.opp_life_rect, pos))
	{
		chosen = rules::Target{rules::TargetKind::player, opp_player};
	}
	else if (allow_player_targets && contains(layout.player_life_rect, pos))
	{
		chosen = rules::Target{rules::TargetKind::player, player};
	}
	else
	{
		const BoardSlotHit* hit_slot = nullptr;
		if (mode != TargetingMode::equip_ability && mode != TargetingMode::forced_sacrifice)
		{
			for (const BoardSlotHit& slot : opp_slots)
			{
				if (contains(slot.rect, pos))
				{
					hit_slot = &slot;
					break;
				}
			}
		}
		if (hit_slot == nullptr)
		{
			for (const BoardSlotHit& slot : plr_slots)
			{
				if (contains(slot.rect, pos))
				{
					hit_slot = &slot;
					break;
				}
			}
		}
		if (hit_slot != nullptr)
		{
			std::vector<int> legal_ids;
			for (const int id : hit_slot->instance_ids)
			{
				const rules::Target cand{rules::TargetKind::permanent, id};
				if (contains_target(legal, cand))
				{
					legal_ids.push_back(id);
				}
			}
			if (legal_ids.empty())
			{
				if (mode == TargetingMode::trigger_target)
				{
					for (const int id : hit_slot->instance_ids)
					{
						const int ward_tax = unaffordable_trigger_ward_tax(
							*this, match, catalog, player,
							rules::Target{rules::TargetKind::permanent, id});
						if (ward_tax > 0)
						{
							TargetFlowResult res;
							res.status = TargetFlowStatus::ward_mana_shortfall;
							res.ward_tax = ward_tax;
							res.toast = "Need +" + std::to_string(ward_tax) + " mana for Ward";
							return res;
						}
					}
				}
				TargetFlowResult res;
				res.status = TargetFlowStatus::invalid_target;
				if (mode == TargetingMode::trigger_target)
				{
					res.toast = "Invalid trigger target";
				}
				else if (mode == TargetingMode::forced_sacrifice)
				{
					res.toast = "Can't sacrifice that";
				}
				else if (mode == TargetingMode::equip_ability)
				{
					res.toast = "Cannot equip there";
				}
				else
				{
					const rules::CardDef* def = this->active_card_def(match, catalog, player);
					const bool picking_second =
						def != nullptr &&
						spell_or_mode_needs_secondary_target(*def, this->state_.chosen_mode) &&
						this->state_.primary_target.kind != rules::TargetKind::none;
					res.toast = picking_second ? "Pick an enemy creature" : "Invalid target";
				}
				return res;
			}
			if (hit_slot->is_token_stack && legal_ids.size() > 1)
			{
				// Exclude a token already committed as the additional-cost sacrifice
				// so targeting the same uniform stack picks a surviving copy (or opens
				// the picker if the remaining tokens differ).
				const int pending_sac_id =
					(this->state_.active && this->state_.additional_cost_perm_id != 0)
						? this->state_.additional_cost_perm_id
						: 0;
				if (pending_sac_id != 0)
				{
					std::vector<int> surviving_ids;
					surviving_ids.reserve(legal_ids.size());
					for (const int id : legal_ids)
					{
						if (id != pending_sac_id)
						{
							surviving_ids.push_back(id);
						}
					}
					if (!surviving_ids.empty())
					{
						legal_ids = std::move(surviving_ids);
					}
				}
				if (legal_ids.size() > 1 &&
					tokens_have_mixed_state(match, legal_ids, pending_blocks))
				{
					TargetFlowResult res;
					res.status = TargetFlowStatus::needs_stack_picker;
					res.stack_picker_mode = picker_mode_for(mode);
					res.stack_picker_card_id = hit_slot->card_id;
					res.stack_picker_ids = std::move(legal_ids);
					return res;
				}
			}
			chosen = rules::Target{rules::TargetKind::permanent, legal_ids.front()};
		}
		else if (mode == TargetingMode::trigger_target || this->state_.counter_target_mode ||
				 this->state_.graveyard_target_mode || this->state_.support_target_mode ||
				 this->state_.land_target_mode)
		{
			const bool allow_stack =
				mode == TargetingMode::trigger_target || this->state_.counter_target_mode;
			const bool allow_gy =
				mode == TargetingMode::trigger_target || this->state_.graveyard_target_mode;
			const bool allow_sup =
				mode == TargetingMode::trigger_target || this->state_.support_target_mode;
			const bool allow_land =
				mode == TargetingMode::trigger_target || this->state_.land_target_mode;
			const bool is_destroy_sup =
				active_flow_is_destroy_support(*this, match, catalog, player, mode);

			if (allow_stack && contains(layout.stack_badge_rect, pos))
			{
				std::vector<rules::Target> stack_targets;
				for (const rules::Target& t : legal)
				{
					if (t.kind == rules::TargetKind::stack_item)
					{
						stack_targets.push_back(t);
					}
				}
				if (stack_targets.size() == 1)
				{
					return this->resolve_target_choice(match, catalog, player,
													   stack_targets.front());
				}
				if (stack_targets.size() > 1)
				{
					TargetFlowResult res;
					res.status = TargetFlowStatus::open_stack_popup;
					res.toast = "Tap a spell to counter";
					res.toast_duration = 3.0f;
					return res;
				}
			}
			else if (allow_gy && contains(layout.player_gy_btn_rect, pos))
			{
				std::vector<rules::Target> gy_targets;
				for (const rules::Target& t : legal)
				{
					if (t.kind == rules::TargetKind::graveyard_card)
					{
						gy_targets.push_back(t);
					}
				}
				if (gy_targets.size() == 1)
				{
					return this->resolve_target_choice(match, catalog, player, gy_targets.front());
				}
				if (gy_targets.size() > 1)
				{
					TargetFlowResult res;
					res.status = TargetFlowStatus::open_graveyard_picker;
					res.toast = "Tap a card in graveyard";
					res.toast_duration = 3.0f;
					return res;
				}
			}
			else if (allow_sup &&
					 contains(duel_opp_sup_rect(layout, match_has_modifier_badge(match)), pos))
			{
				std::vector<rules::Target> opp_sup_targets;
				for (const rules::Target& t : legal)
				{
					if (t.kind == rules::TargetKind::permanent &&
						is_support_permanent(match, catalog, t.id, opp_player))
					{
						opp_sup_targets.push_back(t);
					}
				}
				if (opp_sup_targets.size() == 1)
				{
					return this->resolve_target_choice(match, catalog, player,
													   opp_sup_targets.front());
				}
				if (opp_sup_targets.size() > 1)
				{
					TargetFlowResult res;
					res.status = TargetFlowStatus::open_support_picker;
					res.support_picker_tab = 1;
					res.toast = support_target_toast(is_destroy_sup);
					res.toast_duration = 3.0f;
					return res;
				}
			}
			else if (allow_sup && contains(layout.player_sup_btn_rect, pos))
			{
				std::vector<rules::Target> plr_sup_targets;
				for (const rules::Target& t : legal)
				{
					if (t.kind == rules::TargetKind::permanent &&
						is_support_permanent(match, catalog, t.id, player))
					{
						plr_sup_targets.push_back(t);
					}
				}
				if (plr_sup_targets.size() == 1)
				{
					return this->resolve_target_choice(match, catalog, player,
													   plr_sup_targets.front());
				}
				if (plr_sup_targets.size() > 1)
				{
					TargetFlowResult res;
					res.status = TargetFlowStatus::open_support_picker;
					res.support_picker_tab = 0;
					res.toast = support_target_toast(is_destroy_sup);
					res.toast_duration = 3.0f;
					return res;
				}
			}
			else if (allow_land &&
					 (contains(layout.player_land_bar, pos) || contains(layout.opp_bar, pos)))
			{
				const int land_owner = contains(layout.player_land_bar, pos) ? player : opp_player;
				const std::vector<DuelLandBadge> badges =
					compute_duel_land_badges(match, catalog, land_owner, player, layout);
				for (const DuelLandBadge& badge : badges)
				{
					if (!contains(badge.rect, pos))
					{
						continue;
					}
					std::vector<int> land_ids =
						matching_land_ids(match, catalog, legal, land_owner, badge);
					if (land_ids.size() == 1)
					{
						return this->resolve_target_choice(
							match, catalog, player,
							rules::Target{rules::TargetKind::permanent, land_ids.front()});
					}
					if (land_ids.size() > 1)
					{
						const rules::Permanent* first_land =
							rules::find_permanent(match, land_ids.front());
						TargetFlowResult res;
						res.status = TargetFlowStatus::needs_stack_picker;
						res.stack_picker_mode = picker_mode_for(mode);
						res.stack_picker_card_id =
							(first_land != nullptr) ? first_land->card_id : std::string{};
						res.stack_picker_ids = std::move(land_ids);
						return res;
					}
				}
			}
		}
	}

	if (chosen.kind == rules::TargetKind::none)
	{
		if (mode == TargetingMode::trigger_target)
		{
			TargetFlowResult res;
			res.status = TargetFlowStatus::invalid_target;
			res.toast = "Tap a highlighted target";
			return res;
		}
		if (mode == TargetingMode::forced_sacrifice)
		{
			return TargetFlowResult{};
		}
		if (mode == TargetingMode::equip_ability)
		{
			return this->cancel("Equip cancelled");
		}
		if (mode == TargetingMode::activated_ability)
		{
			return this->cancel("Ability cancelled");
		}
		return this->cancel("Targeting cancelled");
	}

	return this->resolve_target_choice(match, catalog, player, chosen);
}

TargetFlowResult DuelTargetFlow::resolve_target_choice(rules::MatchState& match,
													   const rules::CardCatalog& catalog,
													   int player, const rules::Target& target)
{
	const TargetingMode mode = active_mode_with_catalog(*this, match, catalog, player);
	if (mode == TargetingMode::none)
	{
		return TargetFlowResult{};
	}

	if (mode == TargetingMode::forced_sacrifice)
	{
		if (target.kind != rules::TargetKind::permanent)
		{
			TargetFlowResult res;
			res.status = TargetFlowStatus::invalid_target;
			res.toast = "Can't sacrifice that";
			return res;
		}
		if (rules::resolve_forced_sacrifice(match, catalog, player, target.id))
		{
			TargetFlowResult res;
			res.status = TargetFlowStatus::committed_sacrifice;
			res.toast = "Creature sacrificed";
			res.trigger_ai_delay = true;
			res.checkpoint_needed = true;
			res.check_match_over = true;
			return res;
		}
		TargetFlowResult res;
		res.status = TargetFlowStatus::invalid_target;
		res.toast = "Can't sacrifice that";
		return res;
	}

	if (mode == TargetingMode::trigger_target)
	{
		const bool is_sup = target.kind == rules::TargetKind::permanent &&
							is_support_permanent(match, catalog, target.id);
		if (!rules::choose_trigger_target(match, catalog, player, target))
		{
			const int ward_tax =
				unaffordable_trigger_ward_tax(*this, match, catalog, player, target);
			if (ward_tax > 0)
			{
				TargetFlowResult res;
				res.status = TargetFlowStatus::ward_mana_shortfall;
				res.ward_tax = ward_tax;
				res.toast = "Need +" + std::to_string(ward_tax) + " mana for Ward";
				return res;
			}
			TargetFlowResult res;
			res.status = TargetFlowStatus::invalid_target;
			res.toast = "Invalid trigger target";
			return res;
		}
		TargetFlowResult res;
		res.status = TargetFlowStatus::committed_trigger;
		res.toast = "Trigger queued";
		res.flash_perm_id = (target.kind == rules::TargetKind::permanent) ? target.id : 0;
		res.trigger_ai_delay = true;
		res.checkpoint_needed = true;
		res.check_match_over = true;
		res.close_stack_popup = (target.kind == rules::TargetKind::stack_item);
		res.close_graveyard_modal = (target.kind == rules::TargetKind::graveyard_card);
		res.close_support_modal = is_sup;
		return res;
	}

	if (mode == TargetingMode::equip_ability)
	{
		const int equip_id = this->state_.source_perm_id;
		if (target.kind == rules::TargetKind::permanent &&
			rules::activate_equip(match, catalog, player, equip_id, target.id))
		{
			this->state_ = {};
			TargetFlowResult res;
			res.status = TargetFlowStatus::committed_equip;
			res.toast = "Equipping...";
			res.flash_perm_id = target.id;
			res.checkpoint_needed = true;
			return res;
		}
		TargetFlowResult res;
		res.status = TargetFlowStatus::invalid_target;
		res.toast = "Cannot equip now";
		return res;
	}

	if (mode == TargetingMode::activated_ability)
	{
		const int perm_id = this->state_.source_perm_id;
		const std::size_t ab_idx = this->state_.ability_index;
		const std::vector<rules::Target> legal =
			rules::legal_targets_for_ability(match, catalog, player, perm_id, ab_idx);
		if (!contains_target(legal, target))
		{
			TargetFlowResult res;
			res.status = TargetFlowStatus::invalid_target;
			res.toast = "Invalid target";
			return res;
		}
		const int ward_tax = this->ward_cost_for_target(match, catalog, player, target);
		const rules::Permanent* src = rules::find_permanent(match, perm_id);
		const rules::CardDef* src_def = src != nullptr ? catalog.find(src->card_id) : nullptr;
		if (ward_tax > 0 && src_def != nullptr && ab_idx < src_def->activated_abilities.size())
		{
			const rules::ManaCost total_cost = rules::effective_ability_cost(
				match, catalog, player, src_def->activated_abilities[ab_idx], target, src_def);
			if (!rules::plan_auto_tap(match, catalog, player, total_cost).has_value())
			{
				TargetFlowResult res;
				res.status = TargetFlowStatus::ward_mana_shortfall;
				res.ward_tax = ward_tax;
				res.toast = "Need +" + std::to_string(ward_tax) + " mana for Ward";
				return res;
			}
		}
		const bool had_counter = this->state_.counter_target_mode;
		const bool had_gy = this->state_.graveyard_target_mode;
		const bool had_sup = this->state_.support_target_mode;
		if (rules::activate_ability(match, catalog, player, perm_id, ab_idx, target))
		{
			this->state_ = {};
			TargetFlowResult res;
			res.status = TargetFlowStatus::committed_ability;
			res.toast = "Ability activated!";
			res.flash_perm_id = (target.kind == rules::TargetKind::permanent) ? target.id : 0;
			res.trigger_ai_delay = true;
			res.checkpoint_needed = true;
			res.check_match_over = true;
			res.close_stack_popup = had_counter;
			res.close_graveyard_modal = had_gy;
			res.close_support_modal = had_sup;
			return res;
		}
		this->state_ = {};
		TargetFlowResult res;
		res.status = TargetFlowStatus::failed;
		res.toast = "Can't activate";
		res.close_stack_popup = had_counter;
		res.close_graveyard_modal = had_gy;
		res.close_support_modal = had_sup;
		return res;
	}

	// Spell from hand or Flashback from graveyard.
	if (!this->state_.awaiting_target)
	{
		return TargetFlowResult{};
	}
	const rules::CardDef* def = this->active_card_def(match, catalog, player);
	if (def == nullptr)
	{
		return this->cancel();
	}

	const bool needs_second = spell_or_mode_needs_secondary_target(*def, this->state_.chosen_mode);
	const bool picking_second =
		needs_second && this->state_.primary_target.kind != rules::TargetKind::none;

	const std::vector<rules::Target> legal = this->legal_targets(match, catalog, player);
	if (!contains_target(legal, target))
	{
		TargetFlowResult res;
		res.status = TargetFlowStatus::invalid_target;
		res.toast =
			(needs_second && !picking_second) ? "Pick your creature first" : "Invalid target";
		return res;
	}

	if (needs_second && !picking_second)
	{
		this->state_.primary_target = target;
		TargetFlowResult res;
		res.status = TargetFlowStatus::advanced;
		res.toast = "Fight 2/2: tap enemy creature";
		res.toast_duration = 3.0f;
		return res;
	}

	const rules::Target primary = picking_second ? this->state_.primary_target : target;
	const rules::Target secondary = picking_second ? target : rules::Target{};

	const int ward_tax =
		this->ward_cost_for_target(match, catalog, player, picking_second ? secondary : primary);
	const int total_ward_tax =
		this->ward_cost_for_target(match, catalog, player, primary) +
		(secondary != primary ? this->ward_cost_for_target(match, catalog, player, secondary) : 0);
	if (total_ward_tax > 0)
	{
		const rules::ManaCost total_cost =
			this->compute_total_cast_cost(match, catalog, player, *def, primary, secondary);
		if (!rules::plan_auto_tap(match, catalog, player, total_cost).has_value())
		{
			TargetFlowResult res;
			res.status = TargetFlowStatus::ward_mana_shortfall;
			res.ward_tax = ward_tax > 0 ? ward_tax : total_ward_tax;
			res.toast = "Need +" + std::to_string(res.ward_tax) + " mana for Ward";
			return res;
		}
	}

	if (picking_second)
	{
		this->state_.secondary_target = target;
	}
	else
	{
		this->state_.primary_target = target;
	}
	this->state_.awaiting_target = false;
	if (def->has_x_cost && !this->state_.x_confirmed)
	{
		return this->advance_pending_cast(match, catalog, player);
	}
	return this->commit_pending_cast(match, catalog, player);
}

bool DuelTargetFlow::hand_card_needs_drag_target(const rules::MatchState& match,
												 const rules::CardCatalog& catalog, int player,
												 std::size_t hand_index) const noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	const auto& hand = match.players[static_cast<std::size_t>(player)].hand;
	if (hand_index >= hand.size())
	{
		return false;
	}
	const rules::CardDef* def = catalog.find(hand[hand_index]);
	if (def == nullptr || def->type == rules::CardType::land)
	{
		return false;
	}
	if (!rules::can_cast_card(match, catalog, player, hand_index))
	{
		return false;
	}
	const bool uses_v3_pipeline = !def->modal_options.empty() || def->has_x_cost ||
								  def->additional_cost.kind != rules::AdditionalCostKind::none;
	if (uses_v3_pipeline)
	{
		return false;
	}
	if (def->type == rules::CardType::enchantment && def->is_aura)
	{
		return true;
	}
	const rules::SpellEffect* primary_eff = def->effects.empty() ? nullptr : &def->effects.front();
	for (const rules::SpellEffect& e : def->effects)
	{
		if (rules::effect_requires_target(e))
		{
			primary_eff = &e;
			break;
		}
	}
	if (primary_eff == nullptr)
	{
		return false;
	}
	if (primary_eff->kind == rules::EffectKind::counter_spell ||
		primary_eff->kind == rules::EffectKind::reanimate_creature ||
		primary_eff->kind == rules::EffectKind::return_from_graveyard ||
		effect_targets_non_creature_permanent(*primary_eff))
	{
		return false;
	}
	return rules::spell_requires_secondary_target(*def) ||
		   rules::effect_requires_target(*primary_eff);
}

std::optional<rules::Target>
DuelTargetFlow::hit_test_legal_target(const labrador::Vector2F& pos, const DuelLayoutRects& layout,
									  const std::vector<BoardSlotHit>& opp_slots,
									  const std::vector<BoardSlotHit>& plr_slots,
									  const std::vector<rules::Target>& legal, int player)
{
	const int opp = 1 - player;
	if (contains(layout.opp_life_rect, pos))
	{
		const rules::Target cand{rules::TargetKind::player, opp};
		if (contains_target(legal, cand))
			return cand;
	}
	if (contains(layout.player_life_rect, pos))
	{
		const rules::Target cand{rules::TargetKind::player, player};
		if (contains_target(legal, cand))
			return cand;
	}
	for (const BoardSlotHit& slot : opp_slots)
	{
		if (!contains(slot.rect, pos))
			continue;
		for (const int id : slot.instance_ids)
		{
			const rules::Target cand{rules::TargetKind::permanent, id};
			if (contains_target(legal, cand))
				return cand;
		}
	}
	for (const BoardSlotHit& slot : plr_slots)
	{
		if (!contains(slot.rect, pos))
			continue;
		for (const int id : slot.instance_ids)
		{
			const rules::Target cand{rules::TargetKind::permanent, id};
			if (contains_target(legal, cand))
				return cand;
		}
	}
	if (contains(layout.stack_badge_rect, pos))
	{
		if (const auto stack_tgt = single_target_of_kind(legal, rules::TargetKind::stack_item))
		{
			return stack_tgt;
		}
	}
	if (contains(layout.player_gy_btn_rect, pos))
	{
		if (const auto gy_tgt = single_target_of_kind(legal, rules::TargetKind::graveyard_card))
		{
			return gy_tgt;
		}
	}
	return std::nullopt;
}

std::optional<rules::Target> DuelTargetFlow::hit_test_legal_target(
	const labrador::Vector2F& pos, const DuelLayoutRects& layout,
	const std::vector<BoardSlotHit>& opp_slots, const std::vector<BoardSlotHit>& plr_slots,
	const std::vector<rules::Target>& legal, int player, const rules::MatchState& match,
	const rules::CardCatalog& catalog, std::span<const int> opp_ally_ids,
	std::span<const int> plr_ally_ids)
{
	const std::size_t opp_ally_n = std::min<std::size_t>(opp_ally_ids.size(), 2u);
	for (std::size_t i = 0; i < opp_ally_n; ++i)
	{
		if (contains(layout.opp_ally_rects[i], pos))
		{
			const rules::Target cand{rules::TargetKind::permanent, opp_ally_ids[i]};
			if (contains_target(legal, cand))
			{
				return cand;
			}
		}
	}
	const std::size_t plr_ally_n = std::min<std::size_t>(plr_ally_ids.size(), 2u);
	for (std::size_t i = 0; i < plr_ally_n; ++i)
	{
		if (contains(layout.player_ally_rects[i], pos))
		{
			const rules::Target cand{rules::TargetKind::permanent, plr_ally_ids[i]};
			if (contains_target(legal, cand))
			{
				return cand;
			}
		}
	}
	if (const auto base = hit_test_legal_target(pos, layout, opp_slots, plr_slots, legal, player))
	{
		return base;
	}
	const int opp = 1 - player;
	if (contains(duel_opp_sup_rect(layout, match_has_modifier_badge(match)), pos))
	{
		if (const auto sup = single_legal_support(match, catalog, legal, opp))
		{
			return sup;
		}
	}
	if (contains(layout.player_sup_btn_rect, pos))
	{
		if (const auto sup = single_legal_support(match, catalog, legal, player))
		{
			return sup;
		}
	}
	if (contains(layout.player_land_bar, pos) || contains(layout.opp_bar, pos))
	{
		const int land_owner = contains(layout.player_land_bar, pos) ? player : opp;
		const std::vector<DuelLandBadge> badges =
			compute_duel_land_badges(match, catalog, land_owner, player, layout);
		for (const DuelLandBadge& badge : badges)
		{
			if (!contains(badge.rect, pos))
			{
				continue;
			}
			const std::vector<int> ids =
				matching_land_ids(match, catalog, legal, land_owner, badge);
			if (ids.size() == 1)
			{
				return rules::Target{rules::TargetKind::permanent, ids.front()};
			}
		}
	}
	return std::nullopt;
}

std::optional<int>
DuelTargetFlow::hit_test_opponent_ally(const labrador::Vector2F& pos, const DuelLayoutRects& layout,
									   std::span<const int> opp_ally_ids) noexcept
{
	const std::size_t n = std::min<std::size_t>(opp_ally_ids.size(), 2u);
	for (std::size_t i = 0; i < n; ++i)
	{
		if (contains(layout.opp_ally_rects[i], pos))
		{
			return opp_ally_ids[i];
		}
	}
	return std::nullopt;
}

bool DuelTargetFlow::set_attacker_ally_target(const rules::MatchState& match,
											  const rules::CardCatalog& catalog, int player,
											  std::vector<rules::AttackerTarget>& targets,
											  int attacker_id, int ally_perm_id)
{
	if (ally_perm_id <= 0)
	{
		targets.erase(std::remove_if(targets.begin(), targets.end(),
									 [attacker_id](const rules::AttackerTarget& entry) noexcept
									 { return entry.attacker_id == attacker_id; }),
					  targets.end());
		return true;
	}
	const rules::Permanent* ally = rules::find_permanent(match, ally_perm_id);
	if (ally == nullptr || ally->controller != (1 - player))
	{
		return false;
	}
	if (rules::effective_card_def(*ally, catalog).type != rules::CardType::ally)
	{
		return false;
	}
	const rules::Permanent* atk = rules::find_permanent(match, attacker_id);
	if (atk == nullptr || atk->controller != player)
	{
		return false;
	}
	for (rules::AttackerTarget& entry : targets)
	{
		if (entry.attacker_id == attacker_id)
		{
			entry.ally_perm_id = ally_perm_id;
			return true;
		}
	}
	targets.push_back(rules::AttackerTarget{attacker_id, ally_perm_id});
	return true;
}

TargetFlowResult DuelTargetFlow::commit_pending_cast(rules::MatchState& match,
													 const rules::CardCatalog& catalog, int player)
{
	const rules::CardDef* def = this->active_card_def(match, catalog, player);
	if (def == nullptr)
	{
		return this->cancel();
	}

	const std::string card_name = def->name;
	const bool from_gy = this->state_.from_graveyard;
	rules::CastOptions opts;
	opts.target = this->state_.primary_target;
	opts.secondary_target = this->state_.secondary_target;
	opts.chosen_x = this->state_.chosen_x;
	opts.chosen_mode = this->state_.chosen_mode;
	opts.additional_cost_perm_id = this->state_.additional_cost_perm_id;
	opts.additional_cost_hand_index = this->state_.additional_cost_hand_index;

	const bool ok =
		from_gy ? rules::cast_flashback(match, catalog, player, this->state_.zone_index, opts)
				: rules::cast_spell(match, catalog, player, this->state_.zone_index, opts);

	if (ok)
	{
		const bool had_gy = this->state_.graveyard_target_mode;
		const bool had_sup = this->state_.support_target_mode;
		const int flash_id =
			(opts.secondary_target.kind == rules::TargetKind::permanent)
				? opts.secondary_target.id
				: ((opts.target.kind == rules::TargetKind::permanent) ? opts.target.id : 0);
		this->state_ = {};
		TargetFlowResult res;
		res.status =
			from_gy ? TargetFlowStatus::committed_flashback : TargetFlowStatus::committed_spell;
		res.toast = (from_gy ? "Flashback " : "Cast ") + card_name;
		res.flash_perm_id = flash_id;
		res.checkpoint_needed = true;
		res.clear_hand_selection = true;
		res.close_stack_popup = true;
		res.close_graveyard_modal = had_gy;
		res.close_support_modal = had_sup;
		return res;
	}

	const int total_ward =
		this->ward_cost_for_target(match, catalog, player, opts.target) +
		(opts.secondary_target != opts.target
			 ? this->ward_cost_for_target(match, catalog, player, opts.secondary_target)
			 : 0);
	if (total_ward > 0)
	{
		const rules::ManaCost total_cost = this->compute_total_cast_cost(
			match, catalog, player, *def, opts.target, opts.secondary_target);
		if (!rules::plan_auto_tap(match, catalog, player, total_cost).has_value())
		{
			TargetFlowResult res =
				this->cancel("Need +" + std::to_string(total_ward) + " mana for Ward");
			res.status = TargetFlowStatus::ward_mana_shortfall;
			res.ward_tax = total_ward;
			return res;
		}
	}

	return this->cancel("Can't pay cost");
}

bool apply_puzzle_turn_limit(rules::MatchState& match, rules::PuzzleGoal goal, int turn_limit,
							 int human_seat) noexcept
{
	if (rules::match_over(match) || match.turn_number <= turn_limit)
	{
		return false;
	}
	const int human_idx = (human_seat == 1) ? 1 : 0;
	const int opp_seat = 1 - human_idx;
	if (goal == rules::PuzzleGoal::survive)
	{
		match.winner =
			(match.players[static_cast<std::size_t>(human_idx)].life > 0) ? human_idx : opp_seat;
	}
	else
	{
		match.winner = opp_seat;
	}
	return true;
}
} // namespace manaclub::game
