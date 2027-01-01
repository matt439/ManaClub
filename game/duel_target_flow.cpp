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

		bool contains_target(const std::vector<rules::Target>& targets, const rules::Target& target) noexcept
		{
			return std::find(targets.begin(), targets.end(), target) != targets.end();
		}

		bool is_valid_modal_index(const rules::CardDef& def, int chosen_mode) noexcept
		{
			return !def.modal_options.empty() &&
				chosen_mode >= 0 &&
				static_cast<std::size_t>(chosen_mode) < def.modal_options.size();
		}

		bool spell_or_mode_needs_secondary_target(
			const rules::CardDef& def,
			int chosen_mode) noexcept
		{
			if (is_valid_modal_index(def, chosen_mode))
			{
				return rules::mode_requires_secondary_target(def, chosen_mode);
			}
			return rules::spell_requires_secondary_target(def);
		}

		std::vector<rules::Target> legal_secondary_targets_for_active(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int player,
			const rules::CardDef& def,
			int chosen_mode,
			const rules::Target& primary)
		{
			if (is_valid_modal_index(def, chosen_mode))
			{
				return rules::legal_secondary_targets_for_mode(
					match, catalog, player, def, chosen_mode, primary);
			}
			return rules::legal_secondary_targets_for_card(
				match, catalog, player, def, primary);
		}

		const rules::SpellEffect* pending_trigger_effect(
			const rules::PendingTrigger& trigger) noexcept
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

		bool is_support_permanent(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int perm_id,
			int expected_controller = -1) noexcept
		{
			const rules::Permanent* perm = rules::find_permanent(match, perm_id);
			if (perm == nullptr ||
				(expected_controller >= 0 && perm->controller != expected_controller))
			{
				return false;
			}
			const rules::CardDef* pdef = catalog.find(perm->card_id);
			return pdef != nullptr &&
				(pdef->type == rules::CardType::artifact ||
					pdef->type == rules::CardType::enchantment);
		}

		bool match_has_modifier_badge(const rules::MatchState& match) noexcept
		{
			return !match.config.effective_modifiers().empty() ||
				!match.config.overrides.sides[0].emblems.empty() ||
				!match.config.overrides.sides[1].emblems.empty();
		}

		std::optional<rules::Target> single_target_of_kind(
			const std::vector<rules::Target>& legal,
			rules::TargetKind kind) noexcept
		{
			std::optional<rules::Target> found;
			for (const rules::Target& t : legal)
			{
				if (t.kind != kind) continue;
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
			case TargetingMode::trigger_target: return StackPickerMode::trigger_target;
			case TargetingMode::forced_sacrifice: return StackPickerMode::sacrifice_target;
			case TargetingMode::equip_ability: return StackPickerMode::equip_target;
			case TargetingMode::activated_ability: return StackPickerMode::ability_target;
			case TargetingMode::spell_from_hand:
			case TargetingMode::flashback_from_graveyard:
				return StackPickerMode::spell_target;
			case TargetingMode::none:
				return StackPickerMode::none;
			}
			return StackPickerMode::none;
		}
	}

	TargetingMode DuelTargetFlow::active_mode(
		const rules::MatchState& match,
		int player) const noexcept
	{
		if (rules::needs_trigger_target(match) &&
			match.pending_triggers.front().controller == player)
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

	bool DuelTargetFlow::is_targeting(
		const rules::MatchState& match,
		int player,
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

	bool DuelTargetFlow::is_busy(
		const rules::MatchState& match,
		int player) const noexcept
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

	const rules::CardDef* DuelTargetFlow::active_card_def(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player) const noexcept
	{
		if (!this->state_.active ||
			(this->state_.mode != TargetingMode::spell_from_hand &&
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

	std::vector<rules::SpellEffect> DuelTargetFlow::active_spell_effects(
		const rules::CardDef& def) const
	{
		if (!def.modal_options.empty() &&
			this->state_.chosen_mode >= 0 &&
			static_cast<std::size_t>(this->state_.chosen_mode) < def.modal_options.size())
		{
			const rules::ModalOption& opt =
				def.modal_options[static_cast<std::size_t>(this->state_.chosen_mode)];
			return rules::resolved_effects(opt.effect, opt.effects);
		}
		return rules::resolved_effects(def.effect, def.effects);
	}

	std::vector<rules::Target> DuelTargetFlow::legal_targets(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		std::optional<std::size_t> drag_hand_index) const
	{
		const TargetingMode mode = this->active_mode(match, player);
		if (mode == TargetingMode::trigger_target)
		{
			return rules::legal_targets_for_pending_trigger(
				match, catalog, match.pending_triggers.front());
		}
		if (mode == TargetingMode::forced_sacrifice)
		{
			std::vector<rules::Target> targets;
			for (const rules::Permanent& perm : match.battlefield)
			{
				if (perm.controller != player) continue;
				const rules::CardDef* pdef = catalog.find(perm.card_id);
				if (pdef != nullptr && pdef->type == rules::CardType::creature)
				{
					targets.push_back(rules::Target{ rules::TargetKind::permanent, perm.instance_id });
				}
			}
			return targets;
		}
		if (this->state_.active && this->state_.mode == TargetingMode::activated_ability)
		{
			return rules::legal_targets_for_ability(
				match, catalog, player, this->state_.source_perm_id, this->state_.ability_index);
		}
		if (this->state_.active && this->state_.mode == TargetingMode::equip_ability)
		{
			std::vector<rules::Target> targets;
			for (const rules::Permanent& perm : match.battlefield)
			{
				if (rules::can_activate_equip(
					match, catalog, player, this->state_.source_perm_id, perm.instance_id))
				{
					targets.push_back(rules::Target{ rules::TargetKind::permanent, perm.instance_id });
				}
			}
			return targets;
		}
		if (this->state_.active && this->state_.awaiting_sac_perm)
		{
			std::vector<rules::Target> targets;
			for (const rules::Permanent& perm : match.battlefield)
			{
				if (perm.controller != player) continue;
				const rules::CardDef* pdef = catalog.find(perm.card_id);
				if (pdef != nullptr && pdef->type == rules::CardType::creature)
				{
					targets.push_back(rules::Target{ rules::TargetKind::permanent, perm.instance_id });
				}
			}
			return targets;
		}
		if (this->state_.active && this->state_.awaiting_target)
		{
			const rules::CardDef* def = this->active_card_def(match, catalog, player);
			if (def != nullptr)
			{
				if (is_valid_modal_index(*def, this->state_.chosen_mode))
				{
					if (this->state_.primary_target.kind != rules::TargetKind::none &&
						rules::mode_requires_secondary_target(*def, this->state_.chosen_mode))
					{
						return rules::legal_secondary_targets_for_mode(
							match, catalog, player, *def, this->state_.chosen_mode, this->state_.primary_target);
					}
					return rules::legal_targets_for_mode(
						match, catalog, player, *def, this->state_.chosen_mode);
				}
				if (this->state_.primary_target.kind != rules::TargetKind::none &&
					rules::spell_requires_secondary_target(*def))
				{
					return rules::legal_secondary_targets_for_card(
						match, catalog, player, *def, this->state_.primary_target);
				}
				return rules::legal_targets_for_card(match, catalog, player, *def);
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

	TargetPromptInfo DuelTargetFlow::active_prompt_text(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player) const
	{
		const TargetingMode mode = this->active_mode(match, player);
		if (mode == TargetingMode::trigger_target)
		{
			const auto& front = match.pending_triggers.front();
			const rules::CardDef* sdef = catalog.find(front.source_card_id);
			const std::string src_name = sdef != nullptr ? sdef->name : front.source_card_id;
			if (const rules::SpellEffect* eff = pending_trigger_effect(front))
			{
				if (eff->kind == rules::EffectKind::counter_spell)
				{
					return TargetPromptInfo{ "TRIGGER: " + src_name + " - tap stack spell", false, true };
				}
				if (eff->kind == rules::EffectKind::reanimate_creature ||
					eff->kind == rules::EffectKind::return_from_graveyard)
				{
					return TargetPromptInfo{ "TRIGGER: " + src_name + " - tap graveyard card", false, true };
				}
				if (eff->kind == rules::EffectKind::destroy_support)
				{
					return TargetPromptInfo{ "TRIGGER: " + src_name + " - tap support", false, true };
				}
			}
			return TargetPromptInfo{ "TRIGGER: " + src_name + " - tap target", false, true };
		}
		if (mode == TargetingMode::forced_sacrifice)
		{
			const rules::PendingSacrifice* sac = match.pending_sacrifice();
			const int rem = sac != nullptr ? sac->remaining : 0;
			return TargetPromptInfo{
				"SACRIFICE " + std::to_string(rem) +
					" - tap your creature",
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
			return TargetPromptInfo{ "Sacrifice a creature (CANCEL refunds)", false, true };
		}
		if (this->state_.awaiting_discard_hand)
		{
			return TargetPromptInfo{ "Tap card in hand to discard", false, true };
		}
		if (this->state_.mode == TargetingMode::equip_ability)
		{
			return TargetPromptInfo{ "Tap a creature to equip", false, true };
		}
		if (this->state_.awaiting_target)
		{
			if (this->state_.counter_target_mode)
			{
				return TargetPromptInfo{ "Tap a spell to counter", false, true };
			}
			if (this->state_.graveyard_target_mode)
			{
				return TargetPromptInfo{ "Tap card in graveyard", false, true };
			}
			if (this->state_.support_target_mode)
			{
				return TargetPromptInfo{ "Tap support to destroy", false, true };
			}
			if (this->state_.mode == TargetingMode::activated_ability)
			{
				return TargetPromptInfo{ "Tap target for ability", false, true };
			}
			const rules::CardDef* def = this->active_card_def(match, catalog, player);
			if (def != nullptr)
			{
				if (!this->state_.from_graveyard &&
					def->type == rules::CardType::enchantment && def->is_aura)
				{
					return TargetPromptInfo{ "Tap creature to enchant", false, true };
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
						const bool can_hit_player =
							e.kind == rules::EffectKind::deal_damage &&
							e.target != rules::EffectTarget::creature &&
							e.target != rules::EffectTarget::friendly_creature;
						return TargetPromptInfo{
							can_hit_player ? "Tap creature or player" : "Tap target creature",
							false,
							true,
						};
					}
				}
			}
			return TargetPromptInfo{ "Tap a highlighted target", false, true };
		}
		return {};
	}

	int DuelTargetFlow::ward_cost_for_target(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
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

	rules::ManaCost DuelTargetFlow::compute_total_cast_cost(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		const rules::CardDef& def,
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
			const std::int64_t generic_sum =
				static_cast<std::int64_t>(effective_def.cost.generic) +
				static_cast<std::int64_t>(extra_x);
			effective_def.cost.generic = static_cast<int>(
				std::min<std::int64_t>(generic_sum, std::numeric_limits<int>::max()));
		}
		return rules::effective_cast_cost(
			match, catalog, player, effective_def, primary, secondary);
	}

	std::vector<int> DuelTargetFlow::auto_tap_preview(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		std::optional<std::size_t> selected_hand_index) const
	{
		if (this->state_.active &&
			(this->state_.mode == TargetingMode::spell_from_hand ||
				this->state_.mode == TargetingMode::flashback_from_graveyard))
		{
			const rules::CardDef* def = this->active_card_def(match, catalog, player);
			if (def == nullptr)
			{
				return {};
			}
			rules::ManaCost preview_cost = this->compute_total_cast_cost(
				match, catalog, player, *def,
				this->state_.primary_target, this->state_.secondary_target);
			if (this->state_.awaiting_target && !this->state_.awaiting_x)
			{
				if (this->state_.primary_target.kind != rules::TargetKind::none &&
					spell_or_mode_needs_secondary_target(*def, this->state_.chosen_mode))
				{
					const auto sec_targets = legal_secondary_targets_for_active(
						match, catalog, player, *def,
						this->state_.chosen_mode, this->state_.primary_target);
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
						const rules::ManaCost c = this->compute_total_cast_cost(
							match, catalog, player, *def, t, {});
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

		rules::ManaCost preview_cost = rules::effective_cast_cost(
			match, catalog, player, *def, {}, {});
		if (!rules::spell_requires_secondary_target(*def))
		{
			const auto legal = rules::legal_targets_for_card(match, catalog, player, *def);
			bool found_best = false;
			int best_total = 0;
			for (const rules::Target& t : legal)
			{
				const rules::ManaCost c = rules::effective_cast_cost(
					match, catalog, player, *def, t);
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
		const rules::MatchState& match,
		const std::vector<int>& ids,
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
		auto is_blocking = [&](int perm_id) noexcept
		{
			for (const auto& b : match.combat.blocks)
			{
				if (b.blocker_id == perm_id) return true;
			}
			for (const auto& b : pending_blocks)
			{
				if (b.blocker_id == perm_id) return true;
			}
			return false;
		};
		const bool first_atk = contains_id(match.combat.attackers, first->instance_id);
		const bool first_blk = is_blocking(first->instance_id);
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
				if (att.attached_to != a_id) continue;
				int ca = 0;
				int cb = 0;
				for (const rules::Permanent& other : match.battlefield)
				{
					if (other.card_id == att.card_id)
					{
						if (other.attached_to == a_id) ++ca;
						else if (other.attached_to == b_id) ++cb;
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
			if (p->tapped != first->tapped ||
				p->summoning_sick != first->summoning_sick ||
				p->damage != first->damage ||
				p->plus_one_counters != first->plus_one_counters ||
				p->minus_one_counters != first->minus_one_counters ||
				p->shield_counters != first->shield_counters ||
				p->keyword_counters != first->keyword_counters ||
				p->stun_counters != first->stun_counters ||
				p->charge_counters != first->charge_counters ||
				p->temp_power != first->temp_power ||
				p->temp_toughness != first->temp_toughness ||
				p->temp_keywords != first->temp_keywords ||
				p->sacrifice_at_end_step != first->sacrifice_at_end_step ||
				p->activated_mask_this_turn != first->activated_mask_this_turn ||
				p->attached_to != first->attached_to ||
				p->dealt_deathtouch_damage != first->dealt_deathtouch_damage ||
				!attachments_match(p->instance_id, first->instance_id) ||
				contains_id(match.combat.attackers, p->instance_id) != first_atk ||
				is_blocking(p->instance_id) != first_blk)
			{
				return true;
			}
		}
		return false;
	}

	TargetFlowResult DuelTargetFlow::begin_cast_from_hand(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		std::size_t hand_index)
	{
		this->state_ = {};
		this->state_.active = true;
		this->state_.mode = TargetingMode::spell_from_hand;
		this->state_.from_graveyard = false;
		this->state_.zone_index = hand_index;
		return this->advance_pending_cast(match, catalog, player);
	}

	TargetFlowResult DuelTargetFlow::begin_flashback_from_graveyard(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		std::size_t gy_index)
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

	TargetFlowResult DuelTargetFlow::begin_equip(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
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

	TargetFlowResult DuelTargetFlow::begin_ability(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		int perm_id,
		std::size_t ability_index)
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
		const std::vector<rules::SpellEffect> effs = rules::resolved_effects(ab.effect, ab.effects);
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

		if (targets.size() == 1)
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
				res.status == TargetFlowStatus::failed ||
				res.status == TargetFlowStatus::noop)
			{
				this->state_ = {};
			}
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
		if (primary_eff->kind == rules::EffectKind::destroy_support)
		{
			this->state_.support_target_mode = true;
			res.status = TargetFlowStatus::open_support_picker;
			res.toast = "Tap a support to destroy";
			return res;
		}
		res.status = TargetFlowStatus::advanced;
		res.toast = "Tap target for ability";
		return res;
	}

	TargetFlowResult DuelTargetFlow::advance_pending_cast(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player)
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
				if (perm.controller != player) continue;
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
		if (!this->state_.from_graveyard &&
			def->type == rules::CardType::enchantment && def->is_aura &&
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

		if (primary_eff != nullptr &&
			this->state_.primary_target.kind == rules::TargetKind::none)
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
				const auto legal = (!def->modal_options.empty() && this->state_.chosen_mode >= 0)
					? rules::legal_targets_for_mode(match, catalog, player, *def, this->state_.chosen_mode)
					: rules::legal_targets_for_card(match, catalog, player, *def);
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
					? rules::legal_targets_for_mode(match, catalog, player, *def, this->state_.chosen_mode)
					: rules::legal_targets_for_card(match, catalog, player, *def);
				if (legal.empty())
				{
					return this->cancel("No target support");
				}
				this->state_.awaiting_target = true;
				this->state_.support_target_mode = true;
				TargetFlowResult res;
				res.status = TargetFlowStatus::open_support_picker;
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
				this->state_.awaiting_target = true;
				const bool can_hit_player =
					primary_eff->kind == rules::EffectKind::deal_damage &&
					primary_eff->target != rules::EffectTarget::creature &&
					primary_eff->target != rules::EffectTarget::friendly_creature;
				TargetFlowResult res;
				res.status = TargetFlowStatus::advanced;
				res.toast = can_hit_player ? "Tap creature or player" : "Tap target creature";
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
				match, catalog, player,
				this->state_.zone_index, this->state_.primary_target,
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

	TargetFlowResult DuelTargetFlow::select_modal_mode(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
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
		const auto effs = rules::resolved_effects(opt.effect, opt.effects);
		bool needs_tgt = false;
		for (const auto& e : effs)
		{
			if (rules::effect_requires_target(e)) needs_tgt = true;
		}
		if (needs_tgt)
		{
			const std::vector<rules::Target> legal =
				rules::legal_targets_for_mode(match, catalog, player, *def, mode_index);
			bool has_legal_mode_target = !legal.empty();
			if (has_legal_mode_target && rules::mode_requires_secondary_target(*def, mode_index))
			{
				has_legal_mode_target = std::any_of(
					legal.begin(),
					legal.end(),
					[&](const rules::Target& primary)
					{
						return !rules::legal_secondary_targets_for_mode(
							match, catalog, player, *def, mode_index, primary).empty();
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

	TargetFlowResult DuelTargetFlow::confirm_x(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player)
	{
		if (!this->state_.active || !this->state_.awaiting_x)
		{
			return TargetFlowResult{};
		}
		this->state_.x_confirmed = true;
		this->state_.awaiting_x = false;
		return this->advance_pending_cast(match, catalog, player);
	}

	TargetFlowResult DuelTargetFlow::select_additional_cost_sac(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		int perm_id)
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

	TargetFlowResult DuelTargetFlow::select_additional_cost_discard(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		std::size_t hand_index)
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

	TargetFlowResult DuelTargetFlow::resolve_target_tap(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		const labrador::Vector2F& pos,
		const DuelLayoutRects& layout,
		const std::vector<BoardSlotHit>& opp_slots,
		const std::vector<BoardSlotHit>& plr_slots,
		const std::vector<rules::BlockAssignment>& pending_blocks)
	{
		const TargetingMode mode = this->active_mode(match, player);
		if (mode == TargetingMode::none)
		{
			return TargetFlowResult{};
		}

		const std::vector<rules::Target> legal = this->legal_targets(match, catalog, player);
		const int opp_player = 1 - player;
		rules::Target chosen{};

		const bool allow_player_targets =
			mode != TargetingMode::equip_ability &&
			mode != TargetingMode::forced_sacrifice;

		if (allow_player_targets && contains(layout.opp_life_rect, pos))
		{
			chosen = rules::Target{ rules::TargetKind::player, opp_player };
		}
		else if (allow_player_targets && contains(layout.player_life_rect, pos))
		{
			chosen = rules::Target{ rules::TargetKind::player, player };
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
					const rules::Target cand{ rules::TargetKind::permanent, id };
					if (contains_target(legal, cand))
					{
						legal_ids.push_back(id);
					}
				}
				if (legal_ids.empty())
				{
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
						const bool picking_second = def != nullptr &&
							spell_or_mode_needs_secondary_target(*def, this->state_.chosen_mode) &&
							this->state_.primary_target.kind != rules::TargetKind::none;
						res.toast = picking_second ? "Pick an enemy creature" : "Invalid target";
					}
					return res;
				}
				if (hit_slot->is_token_stack &&
					legal_ids.size() > 1 &&
					tokens_have_mixed_state(match, legal_ids, pending_blocks))
				{
					TargetFlowResult res;
					res.status = TargetFlowStatus::needs_stack_picker;
					res.stack_picker_mode = picker_mode_for(mode);
					res.stack_picker_card_id = hit_slot->card_id;
					res.stack_picker_ids = std::move(legal_ids);
					return res;
				}
				chosen = rules::Target{ rules::TargetKind::permanent, legal_ids.front() };
			}
			else if (mode == TargetingMode::trigger_target)
			{
				if (contains(layout.stack_badge_rect, pos))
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
						return this->resolve_target_choice(match, catalog, player, stack_targets.front());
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
				else if (contains(layout.player_gy_btn_rect, pos))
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
				else if (contains(duel_opp_sup_rect(layout, match_has_modifier_badge(match)), pos))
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
						return this->resolve_target_choice(match, catalog, player, opp_sup_targets.front());
					}
					if (opp_sup_targets.size() > 1)
					{
						TargetFlowResult res;
						res.status = TargetFlowStatus::open_support_picker;
						res.toast = "Tap a support to destroy";
						res.toast_duration = 3.0f;
						return res;
					}
				}
				else if (contains(layout.player_sup_btn_rect, pos))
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
						return this->resolve_target_choice(match, catalog, player, plr_sup_targets.front());
					}
					if (plr_sup_targets.size() > 1)
					{
						TargetFlowResult res;
						res.status = TargetFlowStatus::open_support_picker;
						res.toast = "Tap a support to destroy";
						res.toast_duration = 3.0f;
						return res;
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

	TargetFlowResult DuelTargetFlow::resolve_target_choice(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
		const rules::Target& target)
	{
		const TargetingMode mode = this->active_mode(match, player);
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

		const bool needs_second =
			spell_or_mode_needs_secondary_target(*def, this->state_.chosen_mode);
		const bool picking_second = needs_second &&
			this->state_.primary_target.kind != rules::TargetKind::none;

		const std::vector<rules::Target> legal = this->legal_targets(match, catalog, player);
		if (!contains_target(legal, target))
		{
			TargetFlowResult res;
			res.status = TargetFlowStatus::invalid_target;
			res.toast = (needs_second && !picking_second)
				? "Pick your creature first"
				: "Invalid target";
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

		const int ward_tax = this->ward_cost_for_target(
			match, catalog, player, picking_second ? secondary : primary);
		const int total_ward_tax =
			this->ward_cost_for_target(match, catalog, player, primary) +
			(secondary != primary
				? this->ward_cost_for_target(match, catalog, player, secondary)
				: 0);
		if (total_ward_tax > 0)
		{
			const rules::ManaCost total_cost = this->compute_total_cast_cost(
				match, catalog, player, *def, primary, secondary);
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

	bool DuelTargetFlow::hand_card_needs_drag_target(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player,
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
		const bool uses_v3_pipeline =
			!def->modal_options.empty() ||
			def->has_x_cost ||
			def->additional_cost.kind != rules::AdditionalCostKind::none;
		if (uses_v3_pipeline)
		{
			return false;
		}
		if (def->type == rules::CardType::enchantment && def->is_aura)
		{
			return true;
		}
		const rules::SpellEffect* primary_eff = def->effects.empty() ? &def->effect : &def->effects.front();
		for (const rules::SpellEffect& e : def->effects)
		{
			if (rules::effect_requires_target(e))
			{
				primary_eff = &e;
				break;
			}
		}
		if (primary_eff->kind == rules::EffectKind::counter_spell ||
			primary_eff->kind == rules::EffectKind::reanimate_creature ||
			primary_eff->kind == rules::EffectKind::return_from_graveyard ||
			primary_eff->kind == rules::EffectKind::destroy_support)
		{
			return false;
		}
		return rules::spell_requires_secondary_target(*def) ||
			rules::effect_requires_target(*primary_eff);
	}

	std::optional<rules::Target> DuelTargetFlow::hit_test_legal_target(
		const labrador::Vector2F& pos,
		const DuelLayoutRects& layout,
		const std::vector<BoardSlotHit>& opp_slots,
		const std::vector<BoardSlotHit>& plr_slots,
		const std::vector<rules::Target>& legal,
		int player)
	{
		const int opp = 1 - player;
		if (contains(layout.opp_life_rect, pos))
		{
			const rules::Target cand{ rules::TargetKind::player, opp };
			if (contains_target(legal, cand)) return cand;
		}
		if (contains(layout.player_life_rect, pos))
		{
			const rules::Target cand{ rules::TargetKind::player, player };
			if (contains_target(legal, cand)) return cand;
		}
		for (const BoardSlotHit& slot : opp_slots)
		{
			if (!contains(slot.rect, pos)) continue;
			for (const int id : slot.instance_ids)
			{
				const rules::Target cand{ rules::TargetKind::permanent, id };
				if (contains_target(legal, cand)) return cand;
			}
		}
		for (const BoardSlotHit& slot : plr_slots)
		{
			if (!contains(slot.rect, pos)) continue;
			for (const int id : slot.instance_ids)
			{
				const rules::Target cand{ rules::TargetKind::permanent, id };
				if (contains_target(legal, cand)) return cand;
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

	TargetFlowResult DuelTargetFlow::commit_pending_cast(
		rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int player)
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

		const bool ok = from_gy
			? rules::cast_flashback(match, catalog, player, this->state_.zone_index, opts)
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
			res.status = from_gy
				? TargetFlowStatus::committed_flashback
				: TargetFlowStatus::committed_spell;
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
				TargetFlowResult res = this->cancel("Need +" + std::to_string(total_ward) + " mana for Ward");
				res.status = TargetFlowStatus::ward_mana_shortfall;
				res.ward_tax = total_ward;
				return res;
			}
		}

		return this->cancel("Can't pay cost");
	}

	bool apply_puzzle_turn_limit(
		rules::MatchState& match,
		rules::PuzzleGoal goal,
		int turn_limit,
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
				(match.players[static_cast<std::size_t>(human_idx)].life > 0)
					? human_idx
					: opp_seat;
		}
		else
		{
			match.winner = opp_seat;
		}
		return true;
	}
}
