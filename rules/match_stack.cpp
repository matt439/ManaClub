#include "rules/internal/match_internal.h"
#include "rules/compact_sort.h"
#include "rules/match.h"
#include <algorithm>
#include <array>
#include <functional>
#include <utility>

namespace manaclub::rules
{
using namespace internal;

namespace internal
{
	// Defined in rules/match_combat_sba.cpp; forward-declared locally to keep
	// edits scoped to match_stack.cpp and match_combat_sba.cpp.
	void run_state_based_actions_collect_triggers(MatchState& state, const CardCatalog& catalog,
												  std::vector<TriggerSource>& out_triggers);

	// Defined in rules/match_effects.cpp; forward-declared locally while
	// match_internal.h is outside this unit's edit allowlist.
	std::array<bool, 2> snapshot_non_self_exile_instead(const MatchState& state,
														const CardCatalog& catalog) noexcept;

	void grant_emblem_with_event(MatchState& state, int controller, const EmblemDef& emblem,
								 int source_permanent_id);

	bool remove_permanent_from_battlefield(MatchState& state, const CardCatalog& catalog,
										   int perm_id, LeaveReason reason,
										   std::vector<TriggerSource>& out_triggers,
										   const char* log_suffix,
										   const std::vector<TriggerSource>* precomputed_watchers,
										   const std::array<bool, 2>* precomputed_exile_instead);

	void move_spell_to_post_stack_zone(MatchState& state, const CardCatalog& catalog,
									   const StackItem& item, bool resolved_adventure)
	{
		if (item.from_flashback)
		{
			PlayerState& ps = state.players[static_cast<std::size_t>(item.controller)];
			ps.exile.push_back(item.card_id);
		}
		else if (resolved_adventure && item.cast_back_face)
		{
			const CardDef* base_def = catalog.find(item.card_id);
			if (base_def != nullptr && base_def->multi_face_kind == MultiFaceKind::adventure)
			{
				PlayerState& ps = state.players[static_cast<std::size_t>(item.controller)];
				ps.exile.push_back(item.card_id);
				ps.adventure_exile.push_back(item.card_id);
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::zone_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.player = item.controller;
					ev.card_id = item.card_id;
					ev.from_zone = MatchZone::stack;
					ev.to_zone = MatchZone::exile;
					ev.zone_reason = ZoneChangeReason::exile;
					emit_event(state, std::move(ev));
				}
				return;
			}
			(void)move_card_to_graveyard(state, catalog, item.controller, item.card_id);
		}
		else
		{
			(void)move_card_to_graveyard(state, catalog, item.controller, item.card_id);
		}
	}

	void move_spell_to_post_stack_zone_move(MatchState& state, const CardCatalog& catalog,
											StackItem& item, bool resolved_adventure)
	{
		if (item.from_flashback)
		{
			PlayerState& ps = state.players[static_cast<std::size_t>(item.controller)];
			ps.exile.push_back(std::move(item.card_id));
		}
		else if (resolved_adventure && item.cast_back_face)
		{
			const CardDef* base_def = catalog.find(item.card_id);
			if (base_def != nullptr && base_def->multi_face_kind == MultiFaceKind::adventure)
			{
				PlayerState& ps = state.players[static_cast<std::size_t>(item.controller)];
				ps.exile.push_back(item.card_id);
				ps.adventure_exile.push_back(std::move(item.card_id));
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::zone_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.player = item.controller;
					ev.card_id = ps.adventure_exile.back();
					ev.from_zone = MatchZone::stack;
					ev.to_zone = MatchZone::exile;
					ev.zone_reason = ZoneChangeReason::exile;
					emit_event(state, std::move(ev));
				}
				return;
			}
			(void)move_card_to_graveyard(state, catalog, item.controller, std::move(item.card_id));
		}
		else
		{
			(void)move_card_to_graveyard(state, catalog, item.controller, std::move(item.card_id));
		}
	}

	std::array<int, mana_color_count>
	preserve_demand_for_payment(const MatchState& state, const CardCatalog& catalog, int player,
								const ManaCost& paying_cost) noexcept
	{
		std::array<int, mana_color_count> demand = compute_future_demand(state, catalog, player);
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			const int pips = paying_cost.colored[c];
			if (pips > 0)
			{
				demand[c] = (demand[c] > pips) ? (demand[c] - pips) : 0;
			}
		}
		return demand;
	}

	void resolve_top_stack_item(MatchState& state, const CardCatalog& catalog)
	{
		if (state.stack.empty())
		{
			return;
		}

		const StackItem item = std::move(state.stack.back());
		state.stack.pop_back();

		if (item.kind == StackItemKind::triggered_ability)
		{
			std::string label;
			if (item.saga_chapter > 0)
			{
				label =
					card_label(catalog, item.card_id) + " Ch." + std::to_string(item.saga_chapter);
			}
			else if (item.is_emblem_source)
			{
				if (!item.source_label.empty())
				{
					label = item.source_label;
				}
				else if (const EmblemDef* emblem =
							 find_emblem(state, item.controller, item.card_id))
				{
					if (!emblem->label.empty())
					{
						label = emblem->label;
					}
					else if (!emblem->id.empty())
					{
						label = emblem->id;
					}
					else
					{
						label = "Emblem";
					}
				}
				else
				{
					label = item.card_id.empty() ? std::string("Emblem") : item.card_id;
				}
				label += " trigger";
			}
			else
			{
				label = (!item.source_label.empty() ? item.source_label
													: card_label(catalog, item.card_id)) +
						" trigger";
			}
			std::vector<SpellEffect> eff_list;
			if (item.trigger_effect.kind != EffectKind::none)
			{
				eff_list.push_back(item.trigger_effect);
			}
			for (const SpellEffect& extra : item.extra_effects)
			{
				eff_list.push_back(extra);
			}

			std::vector<TriggerSource> triggers;
			EffectResolutionContext ctx;
			ctx.controller = item.controller;
			ctx.target = item.target;
			ctx.secondary_target = item.secondary_target;
			ctx.source_permanent_id = item.source_permanent_id;
			ctx.source_label = label;
			ctx.target_card_id = item.target_card_id;
			ctx.is_spell = false;
			ctx.log_resolve = true;
			ctx.source_def = item.is_emblem_source ? nullptr : catalog.find(item.card_id);
			ctx.source_keywords = item.source_keywords;
			ctx.is_emblem_source = item.is_emblem_source;
			ctx.resolving_stack_id = item.stack_id;
			const EffectSequenceResult seq_result =
				resolve_effect_sequence(state, catalog, eff_list, ctx, triggers);
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::stack_resolved;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.stack_id = item.stack_id;
				ev.stack_kind = item.kind;
				ev.player = item.controller;
				ev.card_id = item.card_id;
				ev.fizzled = seq_result.fizzled;
				emit_event(state, std::move(ev));
			}

			// Do NOT move triggered abilities to any graveyard.
			if (has_mid_resolution_choice(state))
			{
				enqueue_triggers(state, catalog, triggers);
				return;
			}
			run_state_based_actions_collect_triggers(state, catalog, triggers);
			enqueue_triggers(state, catalog, triggers);
			reconcile_pending_sacrifice_after_sba(state, catalog);
			if (!has_mid_resolution_choice(state))
			{
				flush_pending_triggers(state, catalog);
			}
			if (!match_over(state) && !has_mid_resolution_choice(state))
			{
				check_state_based_actions(state, catalog);
				reconcile_pending_sacrifice_after_sba(state, catalog);
			}
			return;
		}

		if (item.kind == StackItemKind::activated_ability)
		{
			if (item.is_loyalty_ability && item.ability_index >= 0)
			{
				const CardDef* base_def = catalog.find(item.card_id);
				std::optional<CardDef> face_buf;
				const CardDef* src_def = base_def;
				if (base_def != nullptr && item.source_transformed && base_def->back_face.has_value())
				{
					face_buf.emplace(make_face_card_def(*base_def, *base_def->back_face));
					src_def = &*face_buf;
				}
				if (src_def == nullptr ||
					static_cast<std::size_t>(item.ability_index) >= src_def->loyalty_abilities.size())
				{
					return;
				}
				const LoyaltyAbilityDef& lab =
					src_def->loyalty_abilities[static_cast<std::size_t>(item.ability_index)];
				const std::string label = src_def->name + " (" + lab.label + ")";
				std::vector<TriggerSource> triggers;
				EffectResolutionContext ctx;
				ctx.controller = item.controller;
				ctx.target = item.target;
				ctx.secondary_target = item.secondary_target;
				ctx.source_permanent_id = item.source_permanent_id;
				ctx.source_label = label;
				ctx.target_card_id = item.target_card_id;
				ctx.is_spell = false;
				ctx.source_def = src_def;
				ctx.source_keywords = item.source_keywords;
				ctx.resolving_stack_id = item.stack_id;
				const EffectSequenceResult seq_result =
					resolve_effect_sequence(state, catalog, lab.effects, ctx, triggers);
				if (!seq_result.fizzled && lab.creates_emblem.has_value() &&
					(item.controller == 0 || item.controller == 1))
				{
					if (has_mid_resolution_choice(state))
					{
						state.pending_emblem =
							PendingEmblem{item.controller, item.source_permanent_id,
										  *lab.creates_emblem};
					}
					else
					{
						grant_emblem_with_event(state, item.controller, *lab.creates_emblem,
												item.source_permanent_id);
					}
				}
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::stack_resolved;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.stack_id = item.stack_id;
					ev.stack_kind = item.kind;
					ev.player = item.controller;
					ev.card_id = item.card_id;
					ev.fizzled = seq_result.fizzled;
					emit_event(state, std::move(ev));
				}
				if (has_mid_resolution_choice(state))
				{
					enqueue_triggers(state, catalog, triggers);
					return;
				}
				run_state_based_actions_collect_triggers(state, catalog, triggers);
				enqueue_triggers(state, catalog, triggers);
				reconcile_pending_sacrifice_after_sba(state, catalog);
				if (!has_mid_resolution_choice(state))
				{
					flush_pending_triggers(state, catalog);
				}
				return;
			}
			if (item.ability_index >= 0)
			{
				const CardDef* base_def = catalog.find(item.card_id);
				std::optional<CardDef> face_buf;
				const CardDef* src_def = base_def;
				if (base_def != nullptr && item.source_transformed && base_def->back_face.has_value())
				{
					face_buf.emplace(make_face_card_def(*base_def, *base_def->back_face));
					src_def = &*face_buf;
				}
				if (src_def == nullptr || static_cast<std::size_t>(item.ability_index) >=
											  src_def->activated_abilities.size())
				{
					return;
				}
				const ActivatedAbilityDef& ab =
					src_def->activated_abilities[static_cast<std::size_t>(item.ability_index)];
				const std::string label = src_def->name + " (" + ab.label + ")";
				std::vector<TriggerSource> triggers;
				EffectResolutionContext ctx;
				ctx.controller = item.controller;
				ctx.target = item.target;
				ctx.secondary_target = item.secondary_target;
				ctx.source_permanent_id = item.source_permanent_id;
				ctx.source_label = label;
				ctx.target_card_id = item.target_card_id;
				ctx.is_spell = false;
				ctx.source_def = src_def;
				ctx.source_keywords = item.source_keywords;
				ctx.resolving_stack_id = item.stack_id;
				const EffectSequenceResult seq_result =
					resolve_effect_sequence(state, catalog, ab.effects, ctx, triggers);
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::stack_resolved;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.stack_id = item.stack_id;
					ev.stack_kind = item.kind;
					ev.player = item.controller;
					ev.card_id = item.card_id;
					ev.fizzled = seq_result.fizzled;
					emit_event(state, std::move(ev));
				}
				if (has_mid_resolution_choice(state))
				{
					enqueue_triggers(state, catalog, triggers);
					return;
				}
				run_state_based_actions_collect_triggers(state, catalog, triggers);
				enqueue_triggers(state, catalog, triggers);
				reconcile_pending_sacrifice_after_sba(state, catalog);
				if (!has_mid_resolution_choice(state))
				{
					flush_pending_triggers(state, catalog);
				}
				return;
			}

			const std::string label = card_label(catalog, item.card_id) + " equip";
			Permanent* equip = find_permanent(state, item.source_permanent_id);
			Permanent* target_perm = (item.target.kind == TargetKind::permanent)
										 ? find_permanent(state, item.target.id)
										 : nullptr;
			const CardDef* equip_def = (equip != nullptr) ? catalog.find(equip->card_id) : nullptr;
			const CardDef* target_def =
				(target_perm != nullptr) ? catalog.find(target_perm->card_id) : nullptr;
			const bool ok =
				equip != nullptr && equip->controller == item.controller && equip_def != nullptr &&
				is_equipment_card(*equip_def) && target_perm != nullptr &&
				target_perm->controller == item.controller && target_def != nullptr &&
				target_def->type == CardType::creature &&
				!source_matches_protection(
					effective_stats(state, *target_perm, catalog).protection_colors, equip_def);
			if (ok)
			{
				equip->attached_to = target_perm->instance_id;
				append_log(state, player_label(item.controller) + " equips " + equip_def->name +
									  " to " + target_def->name);
				if (state.record_events)
				{
					MatchEvent aev;
					aev.kind = MatchEventKind::attachment_changed;
					aev.turn_number = state.turn_number;
					aev.phase = state.phase;
					aev.attachment_id = equip->instance_id;
					aev.host_id = target_perm->instance_id;
					aev.attached = true;
					emit_event(state, std::move(aev));
				}
			}
			else
			{
				append_log(state, label + " fizzles");
			}
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::stack_resolved;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.stack_id = item.stack_id;
				ev.stack_kind = item.kind;
				ev.player = item.controller;
				ev.card_id = item.card_id;
				ev.fizzled = !ok;
				emit_event(state, std::move(ev));
			}
			check_state_based_actions(state, catalog);
			flush_pending_triggers(state, catalog);
			return;
		}

		const CardDef* base_def = catalog.find(item.card_id);
		if (base_def == nullptr)
		{
			move_spell_to_post_stack_zone(state, catalog, item);
			return;
		}
		std::optional<CardDef> face_buf;
		const CardDef* def = base_def;
		if (item.cast_back_face && base_def->back_face.has_value())
		{
			face_buf.emplace(make_face_card_def(*base_def, *base_def->back_face));
			def = &*face_buf;
		}
		const int kicked_counters = (item.was_kicked && !item.cast_back_face)
										? std::max(0, base_def->kicked_plus_counters)
										: 0;

		if (def->type == CardType::ally)
		{
			if (!has_slot_for_ally(state, catalog, item.controller))
			{
				append_log(state, def->name + " fizzles (ally slots full)");
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::stack_resolved;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.stack_id = item.stack_id;
					ev.stack_kind = item.kind;
					ev.player = item.controller;
					ev.card_id = item.card_id;
					ev.fizzled = true;
					emit_event(state, std::move(ev));
				}
				move_spell_to_post_stack_zone(state, catalog, item);
				return;
			}
			std::vector<TriggerSource> entered;
			EnterBattlefieldOptions enter_opts;
			enter_opts.bonus_plus_counters = kicked_counters;
			enter_opts.transformed = item.cast_back_face;
			(void)enter_battlefield(state, catalog, item.controller, *def, enter_opts, entered);
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::stack_resolved;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.stack_id = item.stack_id;
				ev.stack_kind = item.kind;
				ev.player = item.controller;
				ev.card_id = item.card_id;
				ev.fizzled = false;
				emit_event(state, std::move(ev));
			}
			run_state_based_actions_collect_triggers(state, catalog, entered);
			enqueue_triggers(state, catalog, entered);
			flush_pending_triggers(state, catalog);
			return;
		}

		if (def->type == CardType::creature)
		{
			if (!has_slot_for_creature(state, catalog, item.controller))
			{
				append_log(state, def->name + " fizzles (board full)");
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::stack_resolved;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.stack_id = item.stack_id;
					ev.stack_kind = item.kind;
					ev.player = item.controller;
					ev.card_id = item.card_id;
					ev.fizzled = true;
					emit_event(state, std::move(ev));
				}
				move_spell_to_post_stack_zone(state, catalog, item);
				return;
			}
			std::vector<TriggerSource> entered;
			EnterBattlefieldOptions enter_opts;
			enter_opts.summoning_sick = true;
			enter_opts.count_summon = true;
			enter_opts.bonus_plus_counters = kicked_counters;
			enter_opts.transformed = item.cast_back_face;
			(void)enter_battlefield(state, catalog, item.controller, *def, enter_opts, entered);
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::stack_resolved;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.stack_id = item.stack_id;
				ev.stack_kind = item.kind;
				ev.player = item.controller;
				ev.card_id = item.card_id;
				ev.fizzled = false;
				emit_event(state, std::move(ev));
			}
			run_state_based_actions_collect_triggers(state, catalog, entered);
			enqueue_triggers(state, catalog, entered);
			flush_pending_triggers(state, catalog);
			return;
		}

		if (def->type == CardType::artifact)
		{
			if (!has_slot_for_support(state, catalog, item.controller))
			{
				append_log(state, def->name + " fizzles (support slots full)");
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::stack_resolved;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.stack_id = item.stack_id;
					ev.stack_kind = item.kind;
					ev.player = item.controller;
					ev.card_id = item.card_id;
					ev.fizzled = true;
					emit_event(state, std::move(ev));
				}
				move_spell_to_post_stack_zone(state, catalog, item);
				return;
			}
			std::vector<TriggerSource> entered;
			EnterBattlefieldOptions enter_opts;
			enter_opts.bonus_plus_counters = kicked_counters;
			enter_opts.transformed = item.cast_back_face;
			(void)enter_battlefield(state, catalog, item.controller, *def, enter_opts, entered);
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::stack_resolved;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.stack_id = item.stack_id;
				ev.stack_kind = item.kind;
				ev.player = item.controller;
				ev.card_id = item.card_id;
				ev.fizzled = false;
				emit_event(state, std::move(ev));
			}
			run_state_based_actions_collect_triggers(state, catalog, entered);
			enqueue_triggers(state, catalog, entered);
			flush_pending_triggers(state, catalog);
			return;
		}

		if (def->type == CardType::enchantment)
		{
			if (def->is_aura)
			{
				const SpellEffect target_eff = aura_target_effect(*def);
				if (!is_valid_effect_target(state, catalog, item.controller, target_eff,
											item.target, def))
				{
					append_log(state, def->name + " fizzles (invalid target)");
					if (state.record_events)
					{
						MatchEvent ev;
						ev.kind = MatchEventKind::stack_resolved;
						ev.turn_number = state.turn_number;
						ev.phase = state.phase;
						ev.stack_id = item.stack_id;
						ev.stack_kind = item.kind;
						ev.player = item.controller;
						ev.card_id = item.card_id;
						ev.fizzled = true;
						emit_event(state, std::move(ev));
					}
					move_spell_to_post_stack_zone(state, catalog, item);
					return;
				}
				std::vector<TriggerSource> entered;
				EnterBattlefieldOptions enter_opts;
				enter_opts.attached_to = item.target.id;
				enter_opts.transformed = item.cast_back_face;
				(void)enter_battlefield(state, catalog, item.controller, *def, enter_opts, entered);
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::stack_resolved;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.stack_id = item.stack_id;
					ev.stack_kind = item.kind;
					ev.player = item.controller;
					ev.card_id = item.card_id;
					ev.fizzled = false;
					emit_event(state, std::move(ev));
				}
				run_state_based_actions_collect_triggers(state, catalog, entered);
				enqueue_triggers(state, catalog, entered);
				flush_pending_triggers(state, catalog);
				return;
			}

			if (!has_slot_for_support(state, catalog, item.controller))
			{
				append_log(state, def->name + " fizzles (support slots full)");
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::stack_resolved;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.stack_id = item.stack_id;
					ev.stack_kind = item.kind;
					ev.player = item.controller;
					ev.card_id = item.card_id;
					ev.fizzled = true;
					emit_event(state, std::move(ev));
				}
				move_spell_to_post_stack_zone(state, catalog, item);
				return;
			}
			const bool entering_is_saga = is_saga(*def);
			const int entered_max_ch = entering_is_saga ? saga_max_chapter(*def) : 0;
			std::vector<TriggerSource> entered;
			EnterBattlefieldOptions enter_opts;
			enter_opts.is_saga_entry = entering_is_saga;
			enter_opts.bonus_plus_counters = kicked_counters;
			enter_opts.transformed = item.cast_back_face;
			const Permanent* entered_perm =
				enter_battlefield(state, catalog, item.controller, *def, enter_opts, entered);
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::stack_resolved;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.stack_id = item.stack_id;
				ev.stack_kind = item.kind;
				ev.player = item.controller;
				ev.card_id = item.card_id;
				ev.fizzled = false;
				emit_event(state, std::move(ev));
			}
			const int entered_id = (entered_perm != nullptr) ? entered_perm->instance_id : 0;
			const Permanent perm_copy = (entered_perm != nullptr) ? *entered_perm : Permanent{};
			const std::size_t pending_before = state.pending_triggers.size();
			run_state_based_actions_collect_triggers(state, catalog, entered);
			enqueue_triggers(state, catalog, entered);
			if (entering_is_saga && entered_id > 0)
			{
				if (const SagaChapterDef* ch1 = find_saga_chapter(*def, 1))
				{
					if (state.triggers_queued_this_turn < max_triggers_per_turn)
					{
						++state.triggers_queued_this_turn;
						append_log(state,
								   player_label(item.controller) + " saga chapter 1: " + def->name);
						if (state.record_events)
						{
							MatchEvent ev;
							ev.kind = MatchEventKind::trigger_queued;
							ev.turn_number = state.turn_number;
							ev.phase = state.phase;
							ev.player = item.controller;
							ev.source_permanent_id = entered_id;
							ev.source_card_id = def->id;
							ev.saga_chapter = 1;
							emit_event(state, std::move(ev));
						}
						state.pending_triggers.push_back(
							make_saga_pending_trigger(perm_copy, *ch1));
						if (1 >= entered_max_ch)
						{
							if (Permanent* live = find_permanent(state, entered_id))
							{
								live->saga_final_chapter_queued = true;
							}
						}
					}
					else if (Permanent* live = find_permanent(state, entered_id))
					{
						live->saga_lore_counters = 0;
						live->saga_final_chapter_queued = false;
					}
				}
			}
			if (entering_is_saga && state.pending_triggers.size() > pending_before)
			{
				const int active = state.active_player;
				compact_stable_sort(
					state.pending_triggers.begin() + static_cast<std::ptrdiff_t>(pending_before),
					state.pending_triggers.end(),
					[active](const PendingTrigger& a, const PendingTrigger& b) noexcept
					{
						const int group_a = (a.controller == active) ? 0 : 1;
						const int group_b = (b.controller == active) ? 0 : 1;
						if (group_a != group_b)
						{
							return group_a < group_b;
						}
						return a.source_permanent_id < b.source_permanent_id;
					});
			}
			flush_pending_triggers(state, catalog);
			if (!match_over(state) && !has_mid_resolution_choice(state))
			{
				check_state_based_actions(state, catalog);
			}
			return;
		}

		// Sorcery / Instant resolution
		const std::vector<SpellEffect> raw_eff_list = mode_effects(*def, item.chosen_mode);
		const bool apply_kicked_effects = item.was_kicked && !item.cast_back_face;
		std::vector<SpellEffect> eff_list;
		eff_list.reserve(raw_eff_list.size() +
						 (apply_kicked_effects ? base_def->kicked_effects.size() : 0));
		for (const SpellEffect& raw_eff : raw_eff_list)
		{
			eff_list.push_back(apply_x_to_effect(raw_eff, item.chosen_x));
		}
		if (apply_kicked_effects)
		{
			for (const SpellEffect& ke : base_def->kicked_effects)
			{
				eff_list.push_back(apply_x_to_effect(ke, item.chosen_x));
			}
		}
		std::vector<TriggerSource> triggers;
		EffectResolutionContext ctx;
		ctx.controller = item.controller;
		ctx.target = item.target;
		ctx.secondary_target = item.secondary_target;
		ctx.source_permanent_id = 0;
		ctx.source_label = def->name;
		ctx.target_card_id = item.target_card_id;
		ctx.is_spell = true;
		ctx.source_def = def;
		ctx.resolving_stack_id = item.stack_id;
		const EffectSequenceResult seq_result =
			resolve_effect_sequence(state, catalog, eff_list, ctx, triggers);
		if (state.record_events)
		{
			MatchEvent ev;
			ev.kind = MatchEventKind::stack_resolved;
			ev.turn_number = state.turn_number;
			ev.phase = state.phase;
			ev.stack_id = item.stack_id;
			ev.stack_kind = item.kind;
			ev.player = item.controller;
			ev.card_id = item.card_id;
			ev.fizzled = seq_result.fizzled;
			emit_event(state, std::move(ev));
		}

		if (seq_result.fizzled)
		{
			move_spell_to_post_stack_zone(state, catalog, item, false);
		}
		else if (has_mid_resolution_choice(state))
		{
			auto attach_deferred_spell = [&item](auto& choice)
			{
				choice.defer_spell_move = true;
				choice.deferred_spell_card_id = item.card_id;
				choice.deferred_spell_controller = item.controller;
				choice.deferred_spell_from_flashback = item.from_flashback;
				choice.deferred_spell_cast_back_face = item.cast_back_face;
			};
			if (PendingScry* scry = state.pending_scry())
			{
				attach_deferred_spell(*scry);
			}
			else if (PendingDiscard* discard = state.pending_discard())
			{
				attach_deferred_spell(*discard);
			}
			else if (PendingSacrifice* sacrifice = state.pending_sacrifice())
			{
				attach_deferred_spell(*sacrifice);
			}
			else if (PendingLandFetch* fetch = state.pending_land_fetch())
			{
				attach_deferred_spell(*fetch);
			}
			else
			{
				move_spell_to_post_stack_zone(state, catalog, item, true);
			}
			enqueue_triggers(state, catalog, triggers);
		}
		else
		{
			move_spell_to_post_stack_zone(state, catalog, item, true);
			run_state_based_actions_collect_triggers(state, catalog, triggers);
			enqueue_triggers(state, catalog, triggers);
			reconcile_pending_sacrifice_after_sba(state, catalog);
			if (!has_mid_resolution_choice(state))
			{
				flush_pending_triggers(state, catalog);
			}
		}
	}

	void advance_active_player_sagas(MatchState& state, const CardCatalog& catalog)
	{
		if (match_over(state))
		{
			return;
		}
		std::vector<PendingTrigger> saga_triggers;
		for (Permanent& perm : state.battlefield)
		{
			if (perm.controller != state.active_player)
			{
				continue;
			}
			const CardDef* def = catalog.find(perm.card_id);
			if (def == nullptr || !is_saga(*def))
			{
				continue;
			}
			const int max_ch = saga_max_chapter(*def);
			if (perm.saga_lore_counters >= max_ch)
			{
				continue;
			}
			if (state.triggers_queued_this_turn + static_cast<int>(saga_triggers.size()) >=
				max_triggers_per_turn)
			{
				append_log(state, "Trigger cap reached for turn");
				break;
			}
			++perm.saga_lore_counters;
			if (const SagaChapterDef* ch = find_saga_chapter(*def, perm.saga_lore_counters))
			{
				saga_triggers.push_back(make_saga_pending_trigger(perm, *ch));
				if (perm.saga_lore_counters >= max_ch)
				{
					perm.saga_final_chapter_queued = true;
				}
			}
		}
		if (saga_triggers.empty())
		{
			return;
		}
		compact_stable_sort(saga_triggers.begin(), saga_triggers.end(),
							[](const PendingTrigger& a, const PendingTrigger& b) noexcept
							{ return a.source_permanent_id < b.source_permanent_id; });
		for (PendingTrigger& pending : saga_triggers)
		{
			++state.triggers_queued_this_turn;
			append_log(state, player_label(pending.controller) + " saga chapter " +
								  std::to_string(pending.saga_chapter) + ": " +
								  card_label(catalog, pending.source_card_id));
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::trigger_queued;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.player = pending.controller;
				ev.source_permanent_id = pending.source_permanent_id;
				ev.source_card_id = pending.source_card_id;
				ev.saga_chapter = pending.saga_chapter;
				emit_event(state, std::move(ev));
			}
			state.pending_triggers.push_back(std::move(pending));
		}
		flush_pending_triggers(state, catalog, true);
		check_state_based_actions(state, catalog);
	}

	void finish_cleanup_and_start_next_turn(MatchState& state, const CardCatalog& catalog)
	{
		for (Permanent& perm : state.battlefield)
		{
			perm.damage = 0;
			perm.temp_power = 0;
			perm.temp_toughness = 0;
			perm.temp_keywords = {};
			perm.dealt_deathtouch_damage = false;
		}
		clear_combat(state);
		state.combat.prevent_combat_damage = false;
		clear_mana_pools(state);
		for (PlayerControlState& pc : state.player_controls)
		{
			if (pc.auto_pass_mode == AutoPassMode::pass_to_end)
			{
				pc.auto_pass_mode = AutoPassMode::smart_auto;
			}
		}

		// Check SBAs in case losing a toughness buff kills a creature? Usually damage clears
		// simultaneously with EOT buffs, so damage is already 0, but keep consistent for
		// negative temp buffs if any existed.
		check_state_based_actions(state, catalog);
		if (match_over(state))
		{
			return;
		}
		// If cleanup SBAs queued triggers or a pending choice, pause turn transition
		// in Turn N's Phase::end (a valid priority window while match_setup.cpp blocks
		// priority in Phase::cleanup) so cleanup triggers resolve before Turn N+1 starts.
		if (!state.stack.empty() || !state.pending_triggers.empty() || state.has_pending_choice())
		{
			state.phase = Phase::end;
			state.priority_player = state.active_player;
			state.consecutive_passes = 0;
			return;
		}

		state.active_player = 1 - state.active_player;
		++state.turn_number;
		state.triggers_queued_this_turn = 0;
		if (state.config.survive_turn_limit > 0 &&
			state.turn_number > state.config.survive_turn_limit)
		{
			state.phase = Phase::untap;
			state.priority_player = state.active_player;
			state.consecutive_passes = 0;
			return;
		}
		append_log(state, "Turn " + std::to_string(state.turn_number) + ": " +
							  player_label(state.active_player));
		state.phase = Phase::untap;
		emit_turn_started_event(state);
		emit_phase_event(state, state.phase);
		untap_step(state, state.active_player);

		std::vector<TriggerSource> upkeep_triggers;
		collect_event_triggers_for_player(state, catalog, state.active_player,
										  TriggerEvent::at_upkeep, upkeep_triggers);
		const bool upkeep_stop = any_phase_stop_armed(state, Phase::upkeep);
		if (!upkeep_triggers.empty() || upkeep_stop)
		{
			state.phase = Phase::upkeep;
			state.priority_player = state.active_player;
			state.consecutive_passes = 0;
			if (!upkeep_triggers.empty())
			{
				enqueue_triggers(state, catalog, upkeep_triggers);
				flush_pending_triggers(state, catalog);
			}
			return;
		}

		state.phase = Phase::draw;
		perform_draw_step(state, state.active_player);
		if (match_over(state))
		{
			return;
		}

		state.phase = Phase::main_1;
		state.priority_player = state.active_player;
		state.consecutive_passes = 0;
		advance_active_player_sagas(state, catalog);
	}
} // namespace internal

namespace
{
	bool can_pay_additional_cost(const MatchState& state, const CardCatalog& catalog, int player,
								 const CardDef& def, bool is_flashback) noexcept
	{
		if (def.additional_cost.kind == AdditionalCostKind::none)
		{
			return true;
		}
		const int req = std::max(1, def.additional_cost.count);
		if (def.additional_cost.kind == AdditionalCostKind::sacrifice_creature)
		{
			return count_friendly_creatures(state, catalog, player) >= req;
		}
		if (def.additional_cost.kind == AdditionalCostKind::discard_card)
		{
			const std::size_t hand_sz = state.players[static_cast<std::size_t>(player)].hand.size();
			return is_flashback ? (hand_sz >= static_cast<std::size_t>(req))
								: (hand_sz > static_cast<std::size_t>(req));
		}
		return false;
	}

	bool is_creature_token_card_local(const CardCatalog& catalog,
									  std::string_view token_card_id) noexcept
	{
		const CardDef* tdef = catalog.find(token_card_id);
		if (tdef == nullptr)
		{
			return true;
		}
		return tdef->type != CardType::land && !is_support_card(*tdef);
	}

	std::vector<int> collect_additional_cost_sac_ids(const MatchState& state,
													 const CardCatalog& catalog, int player,
													 const AdditionalCostDef& add_cost,
													 int chosen_perm_id)
	{
		const int req = std::max(1, add_cost.count);
		std::vector<int> sac_ids;
		sac_ids.push_back(chosen_perm_id);
		for (const Permanent& perm : state.battlefield)
		{
			if (static_cast<int>(sac_ids.size()) >= req)
			{
				break;
			}
			if (perm.controller != player || perm.instance_id == chosen_perm_id)
			{
				continue;
			}
			const CardDef* pdef = catalog.find(perm.card_id);
			if (pdef != nullptr && pdef->type == CardType::creature)
			{
				sac_ids.push_back(perm.instance_id);
			}
		}
		return sac_ids;
	}

	bool sac_ids_free_creature_slot(const MatchState& state, const CardCatalog& catalog, int player,
									const std::vector<int>& sac_ids) noexcept
	{
		int remaining_slots = 0;
		const std::size_t bf_sz = state.battlefield.size();
		for (std::size_t i = 0; i < bf_sz; ++i)
		{
			const Permanent& perm = state.battlefield[i];
			if (perm.controller != player || contains_id(sac_ids, perm.instance_id))
			{
				continue;
			}
			const CardDef* pdef = catalog.find(perm.card_id);
			if (pdef == nullptr || pdef->type != CardType::creature)
			{
				continue;
			}
			if (!perm.is_token)
			{
				++remaining_slots;
				continue;
			}
			bool seen = false;
			for (std::size_t j = 0; j < i; ++j)
			{
				const Permanent& prev = state.battlefield[j];
				if (prev.controller == player && !contains_id(sac_ids, prev.instance_id) &&
					prev.is_token && prev.card_id == perm.card_id)
				{
					seen = true;
					break;
				}
			}
			if (!seen)
			{
				++remaining_slots;
			}
		}
		return remaining_slots < state.config.max_creature_slots;
	}

	bool validate_additional_cost_options(const MatchState& state, const CardCatalog& catalog,
										  int player, const CardDef& def, std::size_t zone_index,
										  bool is_flashback, const CastOptions& options,
										  bool require_free_creature_slot)
	{
		if (def.additional_cost.kind == AdditionalCostKind::none)
		{
			return true;
		}
		const int req = std::max(1, def.additional_cost.count);
		if (def.additional_cost.kind == AdditionalCostKind::sacrifice_creature)
		{
			if (options.additional_cost_perm_id <= 0)
			{
				return false;
			}
			if (count_friendly_creatures(state, catalog, player) < req)
			{
				return false;
			}
			const Permanent* perm = find_permanent(state, options.additional_cost_perm_id);
			if (perm == nullptr || perm->controller != player)
			{
				return false;
			}
			const CardDef* pdef = catalog.find(perm->card_id);
			if (pdef == nullptr || pdef->type != CardType::creature)
			{
				return false;
			}
			if (require_free_creature_slot)
			{
				const std::vector<int> sac_ids = collect_additional_cost_sac_ids(
					state, catalog, player, def.additional_cost, options.additional_cost_perm_id);
				if (!sac_ids_free_creature_slot(state, catalog, player, sac_ids))
				{
					return false;
				}
			}
			return true;
		}
		if (def.additional_cost.kind == AdditionalCostKind::discard_card)
		{
			if (!options.additional_cost_hand_index.has_value())
			{
				return false;
			}
			const std::size_t disc_idx = *options.additional_cost_hand_index;
			const std::size_t hand_sz = state.players[static_cast<std::size_t>(player)].hand.size();
			if (disc_idx >= hand_sz)
			{
				return false;
			}
			if (!is_flashback && disc_idx == zone_index)
			{
				return false;
			}
			return is_flashback ? (hand_sz >= static_cast<std::size_t>(req))
								: (hand_sz > static_cast<std::size_t>(req));
		}
		return false;
	}

	bool is_self_graveyard_target(const PlayerState& ps, std::size_t zone_index,
								  const Target& target) noexcept
	{
		if (target.kind != TargetKind::graveyard_card)
		{
			return false;
		}
		const std::optional<std::size_t> gy_idx = find_graveyard_index_by_target(ps, target.id);
		return gy_idx.has_value() && *gy_idx == zone_index;
	}

	std::optional<std::vector<PlannedLandTap>>
	plan_auto_tap_excluding_perm(const MatchState& state, const CardCatalog& catalog, int player,
								 const ManaCost& cost, int exclude_perm_id)
	{
		if (exclude_perm_id <= 0)
		{
			return plan_auto_tap_detailed(state, catalog, player, cost);
		}
		const PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.mana_pool.can_pay(cost))
		{
			return std::vector<PlannedLandTap>{};
		}
		const Permanent* excl = find_permanent(state, exclude_perm_id);
		if (excl == nullptr || excl->controller != player || excl->tapped)
		{
			return plan_auto_tap_detailed(state, catalog, player, cost);
		}
		const CardDef* excl_def = catalog.find(excl->card_id);
		if (excl_def == nullptr || excl_def->type != CardType::land ||
			card_mana_colors(*excl_def).empty())
		{
			return plan_auto_tap_detailed(state, catalog, player, cost);
		}
		MatchState temp_state;
		copy_for_sim(state, temp_state);
		if (Permanent* temp_perm = find_permanent(temp_state, exclude_perm_id))
		{
			temp_perm->tapped = true;
		}
		return plan_auto_tap_detailed(temp_state, catalog, player, cost);
	}

	enum class CastSourceZone : std::uint8_t
	{
		hand,
		graveyard_flashback,
		graveyard_escape,
		adventure_exile,
	};

	std::vector<int> collect_potential_convoke_ids(const MatchState& state,
												   const CardCatalog& catalog, int player,
												   const AdditionalCostDef& add_cost)
	{
		std::vector<int> ids;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player || perm.tapped)
			{
				continue;
			}
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef != nullptr && pdef->type == CardType::creature)
			{
				ids.push_back(perm.instance_id);
			}
		}
		if (add_cost.kind == AdditionalCostKind::sacrifice_creature)
		{
			const std::size_t reserve = static_cast<std::size_t>(std::max(1, add_cost.count));
			if (ids.size() <= reserve)
			{
				ids.clear();
			}
			else
			{
				ids.resize(ids.size() - reserve);
			}
		}
		return ids;
	}

	int max_delve_reduction_for_zone(const MatchState& state, int player,
									 std::optional<std::size_t> excluded_gy_index,
									 const Target& target) noexcept
	{
		const PlayerState& ps = state.players[static_cast<std::size_t>(player)];
		int count = 0;
		for (std::size_t i = 0; i < ps.graveyard.size(); ++i)
		{
			if (excluded_gy_index.has_value() && i == *excluded_gy_index)
			{
				continue;
			}
			if (target.kind == TargetKind::graveyard_card &&
				find_graveyard_index_by_target(ps, target.id) == i)
			{
				continue;
			}
			++count;
		}
		return count;
	}

	bool can_plan_cast_cost(const MatchState& state, const CardCatalog& catalog, int player,
							const CardDef& base_def, const ManaCost& total_cost,
							std::optional<std::size_t> excluded_gy_index, const Target& target)
	{
		ManaCost adjusted = total_cost;
		if (base_def.has_delve)
		{
			const int max_delve =
				max_delve_reduction_for_zone(state, player, excluded_gy_index, target);
			adjusted.generic = std::max(0, adjusted.generic - max_delve);
		}
		if (base_def.has_convoke)
		{
			const std::vector<int> convoke_ids =
				collect_potential_convoke_ids(state, catalog, player, base_def.additional_cost);
			if (plan_auto_tap_with_convoke(state, catalog, player, adjusted, convoke_ids)
					.has_value())
			{
				return true;
			}
		}
		return plan_auto_tap_detailed(state, catalog, player, adjusted).has_value();
	}

	bool indices_all_distinct_and_valid(std::span<const std::size_t> indices,
										std::size_t zone_size,
										std::optional<std::size_t> forbidden = std::nullopt) noexcept
	{
		for (std::size_t i = 0; i < indices.size(); ++i)
		{
			if (indices[i] >= zone_size)
			{
				return false;
			}
			if (forbidden.has_value() && indices[i] == *forbidden)
			{
				return false;
			}
			for (std::size_t j = 0; j < i; ++j)
			{
				if (indices[i] == indices[j])
				{
					return false;
				}
			}
		}
		return true;
	}

	CastBlockReason
	diagnose_effect_list_with_base(const MatchState& state, const CardCatalog& catalog, int player,
								   const ManaCost& base_cost,
								   const std::vector<SpellEffect>& eff_list, const CardDef* card,
								   std::optional<std::size_t> excluded_gy_index = std::nullopt)
	{
		const AdditionalCostDef* add_cost = (card != nullptr) ? &card->additional_cost : nullptr;
		for (const SpellEffect& eff : eff_list)
		{
			if (eff.kind == EffectKind::create_tokens &&
				!has_slot_for_token_with_sac(state, catalog, player, eff.token_card_id, add_cost))
			{
				return CastBlockReason::no_token_slot;
			}
		}

		if (effects_contain_fight(eff_list))
		{
			bool found_pair = false;
			std::vector<Target> primaries;
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != player ||
					!is_targetable_permanent_by(state, catalog, player, perm, card))
				{
					continue;
				}
				std::optional<CardDef> pdef_buf;
				const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
				if (pdef != nullptr && pdef->type == CardType::creature)
				{
					primaries.push_back(Target{TargetKind::permanent, perm.instance_id});
				}
			}
			for (const Target& t1 : primaries)
			{
				for (const Permanent& perm : state.battlefield)
				{
					if (perm.controller == player || perm.instance_id == t1.id)
					{
						continue;
					}
					if (!is_targetable_permanent_by(state, catalog, player, perm, card))
					{
						continue;
					}
					std::optional<CardDef> pdef_buf;
					const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
					if (pdef == nullptr || pdef->type != CardType::creature)
					{
						continue;
					}
					found_pair = true;
					const Target t2{TargetKind::permanent, perm.instance_id};
					const ManaCost total = effective_cast_cost_with_base(
						state, catalog, player, base_cost, t1, t2, 0, card);
					if (card != nullptr
							? can_plan_cast_cost(state, catalog, player, *card, total,
												 excluded_gy_index, t1)
							: plan_auto_tap_detailed(state, catalog, player, total).has_value())
					{
						return CastBlockReason::none;
					}
				}
			}
			return found_pair ? CastBlockReason::insufficient_mana
							  : CastBlockReason::no_legal_target;
		}

		const SpellEffect* primary = primary_targeted_effect_in_list(eff_list);
		if (primary != nullptr && effect_requires_target(*primary))
		{
			if (!has_legal_effect_target(state, catalog, player, *primary, card))
			{
				return CastBlockReason::no_legal_target;
			}
			std::vector<Target> targets =
				legal_targets_for_effect(state, catalog, player, *primary, card);
			if (excluded_gy_index.has_value())
			{
				const PlayerState& ps = state.players[static_cast<std::size_t>(player)];
				targets.erase(
					std::remove_if(targets.begin(), targets.end(),
								   [&ps, gy_idx = *excluded_gy_index](const Target& t) noexcept
								   { return is_self_graveyard_target(ps, gy_idx, t); }),
					targets.end());
			}
			if (targets.empty())
			{
				return CastBlockReason::no_legal_target;
			}
			for (const Target& t : targets)
			{
				const ManaCost total = effective_cast_cost_with_base(state, catalog, player,
																	 base_cost, t, {}, 0, card);
				if (card != nullptr
						? can_plan_cast_cost(state, catalog, player, *card, total,
											 excluded_gy_index, t)
						: plan_auto_tap_detailed(state, catalog, player, total).has_value())
				{
					return CastBlockReason::none;
				}
			}
			return CastBlockReason::insufficient_mana;
		}
		const ManaCost total =
			effective_cast_cost_with_base(state, catalog, player, base_cost, {}, {}, 0, card);
		const bool ok =
			card != nullptr
				? can_plan_cast_cost(state, catalog, player, *card, total, excluded_gy_index, {})
				: plan_auto_tap_detailed(state, catalog, player, total).has_value();
		return ok ? CastBlockReason::none : CastBlockReason::insufficient_mana;
	}

	CastBlockReason diagnose_cast_card_from_source(const MatchState& state,
												   const CardCatalog& catalog, int player,
												   std::size_t zone_index,
												   CastSourceZone source_zone,
												   bool cast_back_face) noexcept
	{
		try
		{
			if (player < 0 || player > 1)
			{
				return CastBlockReason::invalid_player;
			}
			if (match_over(state))
			{
				return CastBlockReason::match_over;
			}
			if (!is_in_priority_window(state))
			{
				if (needs_trigger_target(state) || needs_scry_choice(state) ||
					needs_forced_discard(state) || needs_forced_sacrifice(state, catalog) ||
					needs_land_fetch(state))
				{
					return CastBlockReason::pending_choice;
				}
				return CastBlockReason::wrong_timing;
			}
			if (state.priority_player != player)
			{
				return CastBlockReason::not_your_priority;
			}
			const PlayerState& current = state.players[static_cast<std::size_t>(player)];
			const auto& zone = (source_zone == CastSourceZone::graveyard_flashback ||
								source_zone == CastSourceZone::graveyard_escape)
								   ? current.graveyard
								   : (source_zone == CastSourceZone::adventure_exile
										  ? current.adventure_exile
										  : current.hand);
			if (zone_index >= zone.size())
			{
				return CastBlockReason::invalid_zone_index;
			}
			const CardDef* base_def = catalog.find(zone[zone_index]);
			if (base_def == nullptr)
			{
				return CastBlockReason::unknown_card;
			}
			std::optional<CardDef> face_buf;
			const CardDef* def = base_def;
			if (cast_back_face)
			{
				if (source_zone == CastSourceZone::adventure_exile ||
					!base_def->back_face.has_value() ||
					(base_def->multi_face_kind != MultiFaceKind::adventure &&
					 base_def->multi_face_kind != MultiFaceKind::modal_dfc))
				{
					return CastBlockReason::unknown_card;
				}
				face_buf.emplace(make_face_card_def(*base_def, *base_def->back_face));
				def = &*face_buf;
			}
			if (def->type == CardType::land)
			{
				return CastBlockReason::is_land;
			}
			if (source_zone == CastSourceZone::graveyard_flashback &&
				!base_def->flashback_cost.has_value())
			{
				return CastBlockReason::no_flashback;
			}
			if (source_zone == CastSourceZone::graveyard_escape)
			{
				if (!base_def->escape_cost.has_value())
				{
					return CastBlockReason::no_flashback;
				}
				const std::size_t need =
					1u + static_cast<std::size_t>(std::max(0, base_def->escape_exile_count));
				if (current.graveyard.size() < need)
				{
					return CastBlockReason::insufficient_additional_cost;
				}
			}
			const ManaCost& base_cost =
				(source_zone == CastSourceZone::graveyard_flashback)
					? *base_def->flashback_cost
					: ((source_zone == CastSourceZone::graveyard_escape) ? *base_def->escape_cost
																		 : def->cost);

			const bool is_instant_speed =
				def->type == CardType::instant || def->keywords.has(Keyword::flash);
			if (!is_instant_speed)
			{
				if (state.active_player != player || !state.stack.empty() ||
					(state.phase != Phase::main_1 && state.phase != Phase::main_2))
				{
					return CastBlockReason::wrong_timing;
				}
			}

			const bool from_gy = (source_zone == CastSourceZone::graveyard_flashback ||
								  source_zone == CastSourceZone::graveyard_escape);
			if (!can_pay_additional_cost(state, catalog, player, *def,
										 from_gy || source_zone == CastSourceZone::adventure_exile))
			{
				return CastBlockReason::insufficient_additional_cost;
			}

			if (def->type == CardType::creature && !has_slot_for_creature(state, catalog, player) &&
				!sacrifice_frees_creature_slot(state, catalog, player, def->additional_cost))
			{
				return CastBlockReason::no_creature_slot;
			}
			if (def->type == CardType::ally && !has_slot_for_ally(state, catalog, player))
			{
				return CastBlockReason::no_support_slot;
			}
			if ((def->type == CardType::artifact ||
				 (def->type == CardType::enchantment && !def->is_aura)) &&
				!has_slot_for_support(state, catalog, player))
			{
				return CastBlockReason::no_support_slot;
			}

			if (is_aura_card(*def))
			{
				const SpellEffect aura_eff = aura_target_effect(*def);
				if (!has_legal_effect_target(state, catalog, player, aura_eff, def))
				{
					return CastBlockReason::no_legal_target;
				}
				const std::vector<Target> targets =
					legal_targets_for_effect(state, catalog, player, aura_eff, def);
				const std::optional<std::size_t> excluded_gy =
					from_gy ? std::optional<std::size_t>(zone_index) : std::nullopt;
				for (const Target& t : targets)
				{
					const ManaCost total = effective_cast_cost_with_base(state, catalog, player,
																		 base_cost, t, {}, 0, def);
					if (can_plan_cast_cost(state, catalog, player, *base_def, total, excluded_gy,
										   t))
					{
						return CastBlockReason::none;
					}
				}
				return CastBlockReason::insufficient_mana;
			}

			if (def->type == CardType::sorcery || def->type == CardType::instant)
			{
				const std::optional<std::size_t> excluded_gy_index =
					from_gy ? std::optional<std::size_t>(zone_index) : std::nullopt;
				if (!def->modal_options.empty())
				{
					bool any_token_ok = false;
					bool any_target_ok = false;
					for (std::size_t m = 0; m < def->modal_options.size(); ++m)
					{
						const std::vector<SpellEffect> eff_list =
							mode_effects(*def, static_cast<int>(m));
						const CastBlockReason r = diagnose_effect_list_with_base(
							state, catalog, player, base_cost, eff_list, def, excluded_gy_index);
						if (r == CastBlockReason::none)
						{
							return CastBlockReason::none;
						}
						if (r != CastBlockReason::no_token_slot)
						{
							any_token_ok = true;
						}
						if (r == CastBlockReason::insufficient_mana)
						{
							any_target_ok = true;
						}
					}
					if (!any_token_ok)
					{
						return CastBlockReason::no_token_slot;
					}
					return any_target_ok ? CastBlockReason::insufficient_mana
										 : CastBlockReason::no_legal_target;
				}
				return diagnose_effect_list_with_base(state, catalog, player, base_cost,
													  def->effects, def, excluded_gy_index);
			}

			const std::optional<std::size_t> excluded_gy =
				from_gy ? std::optional<std::size_t>(zone_index) : std::nullopt;
			const ManaCost total =
				effective_cast_cost_with_base(state, catalog, player, base_cost, {}, {}, 0, def);
			return can_plan_cast_cost(state, catalog, player, *base_def, total, excluded_gy, {})
					   ? CastBlockReason::none
					   : CastBlockReason::insufficient_mana;
		}
		catch (...)
		{
			return CastBlockReason::insufficient_mana;
		}
	}

	CastBlockReason diagnose_cast_card_from_zone(const MatchState& state,
												 const CardCatalog& catalog, int player,
												 std::size_t zone_index, bool is_flashback) noexcept
	{
		return diagnose_cast_card_from_source(state, catalog, player, zone_index,
											  is_flashback ? CastSourceZone::graveyard_flashback
														   : CastSourceZone::hand,
											  false);
	}

	bool can_cast_card_from_zone(const MatchState& state, const CardCatalog& catalog, int player,
								 std::size_t zone_index, bool is_flashback) noexcept
	{
		return diagnose_cast_card_from_zone(state, catalog, player, zone_index, is_flashback) ==
			   CastBlockReason::none;
	}

	bool cast_spell_from_source(MatchState& state, const CardCatalog& catalog, int player,
								std::size_t zone_index, CastSourceZone source_zone,
								const CastOptions& options)
	{
		validate_player_index(player);
		const bool is_flashback = (source_zone == CastSourceZone::graveyard_flashback);
		const bool is_escape = (source_zone == CastSourceZone::graveyard_escape);
		const bool from_gy = is_flashback || is_escape;
		const bool from_adventure_exile = (source_zone == CastSourceZone::adventure_exile);

		if (diagnose_cast_card_from_source(state, catalog, player, zone_index, source_zone,
										   options.cast_back_face) != CastBlockReason::none)
		{
			return false;
		}

		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const auto& zone =
			from_gy ? current.graveyard : (from_adventure_exile ? current.adventure_exile
																: current.hand);
		const CardDef* base_def = catalog.find(zone[zone_index]);
		if (base_def == nullptr)
		{
			return false;
		}
		std::optional<CardDef> face_buf;
		const CardDef* def = base_def;
		if (options.cast_back_face)
		{
			face_buf.emplace(make_face_card_def(*base_def, *base_def->back_face));
			def = &*face_buf;
		}

		// Validate X cost choice.
		if (options.chosen_x < 0 || (options.chosen_x > 0 && !def->has_x_cost))
		{
			return false;
		}

		// Validate Kicker choice (never inherited on back-face casts).
		if (options.kicked && (options.cast_back_face || !base_def->kicker_cost.has_value()))
		{
			return false;
		}

		// Validate Escape exile indices.
		if (is_escape)
		{
			const std::size_t req_exile =
				static_cast<std::size_t>(std::max(0, base_def->escape_exile_count));
			if (options.escape_exile_indices.size() != req_exile)
			{
				return false;
			}
			if (!indices_all_distinct_and_valid(options.escape_exile_indices,
												current.graveyard.size(), zone_index))
			{
				return false;
			}
		}
		else if (!options.escape_exile_indices.empty())
		{
			return false;
		}

		// Validate Delve exile indices (never inherited on back-face casts).
		if (!options.delve_exile_indices.empty())
		{
			if (options.cast_back_face || !base_def->has_delve)
			{
				return false;
			}
			const std::optional<std::size_t> forbidden =
				from_gy ? std::optional<std::size_t>(zone_index) : std::nullopt;
			if (!indices_all_distinct_and_valid(options.delve_exile_indices,
												current.graveyard.size(), forbidden))
			{
				return false;
			}
			for (const std::size_t di : options.delve_exile_indices)
			{
				for (const std::size_t ei : options.escape_exile_indices)
				{
					if (di == ei)
					{
						return false;
					}
				}
			}
		}

		// Validate Convoke flag (never inherited on back-face casts).
		if (!options.convoke_perm_ids.empty() && (options.cast_back_face || !base_def->has_convoke))
		{
			return false;
		}
		if (def->additional_cost.kind == AdditionalCostKind::sacrifice_creature &&
			options.additional_cost_perm_id > 0 &&
			contains_id(options.convoke_perm_ids, options.additional_cost_perm_id))
		{
			return false;
		}

		// Validate modal choice & targets.
		if (!def->modal_options.empty())
		{
			if (options.chosen_mode < 0 ||
				static_cast<std::size_t>(options.chosen_mode) >= def->modal_options.size())
			{
				return false;
			}
			const std::vector<SpellEffect> eff_list = mode_effects(*def, options.chosen_mode);
			for (const SpellEffect& eff : eff_list)
			{
				if (eff.kind == EffectKind::create_tokens &&
					!has_slot_for_token_with_sac(state, catalog, player, eff.token_card_id,
												 &def->additional_cost))
				{
					return false;
				}
			}
			if (effects_contain_fight(eff_list))
			{
				if (options.target.kind != TargetKind::permanent ||
					options.secondary_target.kind != TargetKind::permanent ||
					options.target.id == options.secondary_target.id)
				{
					return false;
				}
				const Permanent* p1 = find_permanent(state, options.target.id);
				const Permanent* p2 = find_permanent(state, options.secondary_target.id);
				std::optional<CardDef> d1_buf;
				std::optional<CardDef> d2_buf;
				const CardDef* d1 =
					(p1 != nullptr) ? resolve_permanent_def(*p1, catalog, d1_buf) : nullptr;
				const CardDef* d2 =
					(p2 != nullptr) ? resolve_permanent_def(*p2, catalog, d2_buf) : nullptr;
				if (p1 == nullptr || p2 == nullptr || p1->controller != player ||
					p2->controller == player ||
					!is_targetable_permanent_by(state, catalog, player, *p1, def) ||
					!is_targetable_permanent_by(state, catalog, player, *p2, def) ||
					d1 == nullptr || d1->type != CardType::creature || d2 == nullptr ||
					d2->type != CardType::creature)
				{
					return false;
				}
			}
			else
			{
				const SpellEffect* primary = primary_targeted_effect_in_list(eff_list);
				if (primary != nullptr && effect_requires_target(*primary))
				{
					if (!is_valid_effect_target(state, catalog, player, *primary, options.target,
												def) ||
						(from_gy &&
						 is_self_graveyard_target(current, zone_index, options.target)) ||
						options.secondary_target.kind != TargetKind::none)
					{
						return false;
					}
				}
				else if (options.target.kind != TargetKind::none ||
						 options.secondary_target.kind != TargetKind::none)
				{
					return false;
				}
			}
		}
		else
		{
			if (options.chosen_mode != -1)
			{
				return false;
			}
			const SpellEffect* kicked_target_eff =
				(options.kicked && !options.cast_back_face && !base_def->kicked_effects.empty())
					? primary_targeted_effect_in_list(base_def->kicked_effects)
					: nullptr;
			const bool kicked_needs_target =
				kicked_target_eff != nullptr && effect_requires_target(*kicked_target_eff);
			const SpellEffect* base_target_eff = primary_targeted_effect(def->effects);
			const bool base_needs_target =
				base_target_eff != nullptr && effect_requires_target(*base_target_eff);
			if (spell_requires_secondary_target(*def))
			{
				if (!is_valid_secondary_target(state, catalog, player, *def, options.target,
											   options.secondary_target))
				{
					return false;
				}
			}
			else if (!base_needs_target && kicked_needs_target)
			{
				if (!is_valid_effect_target(state, catalog, player, *kicked_target_eff,
											options.target, def) ||
					(from_gy && is_self_graveyard_target(current, zone_index, options.target)) ||
					options.secondary_target.kind != TargetKind::none)
				{
					return false;
				}
			}
			else
			{
				if (!is_valid_target(state, catalog, player, *def, options.target) ||
					(from_gy && is_self_graveyard_target(current, zone_index, options.target)) ||
					options.secondary_target.kind != TargetKind::none)
				{
					return false;
				}
			}
			if (kicked_needs_target && base_needs_target &&
				!is_valid_effect_target(state, catalog, player, *kicked_target_eff, options.target,
										def))
			{
				return false;
			}
		}

		// Ensure delve/escape exile does not eat the targeted graveyard card.
		if (options.target.kind == TargetKind::graveyard_card)
		{
			const std::optional<std::size_t> t_idx =
				find_graveyard_index_by_target(current, options.target.id);
			if (t_idx.has_value())
			{
				for (const std::size_t di : options.delve_exile_indices)
				{
					if (di == *t_idx)
					{
						return false;
					}
				}
				for (const std::size_t ei : options.escape_exile_indices)
				{
					if (ei == *t_idx)
					{
						return false;
					}
				}
			}
		}

		// Validate additional cost BEFORE mutating anything.
		bool require_free_creature_slot = false;
		if (def->additional_cost.kind == AdditionalCostKind::sacrifice_creature)
		{
			if (def->type == CardType::creature && !has_slot_for_creature(state, catalog, player))
			{
				require_free_creature_slot = true;
			}
			else if (def->type == CardType::sorcery || def->type == CardType::instant)
			{
				const std::vector<SpellEffect> chosen_eff_list =
					!def->modal_options.empty() ? mode_effects(*def, options.chosen_mode)
												: def->effects;
				for (const SpellEffect& eff : chosen_eff_list)
				{
					if (eff.kind == EffectKind::create_tokens &&
						is_creature_token_card_local(catalog, eff.token_card_id) &&
						!has_slot_for_token(state, catalog, player, eff.token_card_id))
					{
						require_free_creature_slot = true;
						break;
					}
				}
			}
		}
		if (!validate_additional_cost_options(state, catalog, player, *def, zone_index,
											  from_gy || from_adventure_exile, options,
											  require_free_creature_slot))
		{
			return false;
		}

		// Compute total mana cost (base + kicker + modifiers + ward - delve) and plan convoke+lands.
		ManaCost base_cost = is_flashback ? *base_def->flashback_cost
										  : (is_escape ? *base_def->escape_cost : def->cost);
		if (options.kicked && !options.cast_back_face && base_def->kicker_cost.has_value())
		{
			base_cost.generic += base_def->kicker_cost->generic;
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				base_cost.colored[c] += base_def->kicker_cost->colored[c];
			}
		}
		ManaCost total_cost =
			effective_cast_cost_with_base(state, catalog, player, base_cost, options.target,
										  options.secondary_target, options.chosen_x, def);
		if (!options.delve_exile_indices.empty())
		{
			if (options.delve_exile_indices.size() > static_cast<std::size_t>(total_cost.generic))
			{
				return false;
			}
			total_cost.generic -= static_cast<int>(options.delve_exile_indices.size());
		}
		const auto convoke_plan = plan_auto_tap_with_convoke(state, catalog, player, total_cost,
															 options.convoke_perm_ids);
		if (!convoke_plan.has_value())
		{
			return false;
		}

		// Resolve graveyard target to a stable unique object ID and capture
		// target_card_id BEFORE moving/erasing from graveyard.
		Target resolved_target = options.target;
		std::string target_card_id;
		if (resolved_target.kind == TargetKind::graveyard_card)
		{
			const std::optional<std::size_t> gy_idx =
				find_graveyard_index_by_target(current, resolved_target.id);
			if (!gy_idx.has_value() || (from_gy && *gy_idx == zone_index))
			{
				return false;
			}
			ensure_graveyard_ids(state, player);
			target_card_id = current.graveyard[*gy_idx];
			resolved_target.id = current.graveyard_ids[*gy_idx];
		}

		const int pre_turn = state.turn_number;
		const Phase pre_phase = state.phase;
		// Capture spell card id before mutating hand/graveyard/adventure_exile.
		std::string spell_card_id = zone[zone_index];
		const std::string spell_name = def->name;
		const CardType spell_type = def->type;
		const AdditionalCostDef add_cost = def->additional_cost;
		const std::array<int, mana_color_count> preserve_demand =
			preserve_demand_for_payment(state, catalog, player, total_cost);

		// Compute exact mana remaining to pay from pool + tapped lands after convoke's
		// bipartite matching coverage, and verify affordability BEFORE mutating state.
		ManaCost remaining_to_pay = total_cost;
		for (std::size_t c = 0; c < mana_color_count; ++c)
		{
			remaining_to_pay.colored[c] =
				std::max(0, remaining_to_pay.colored[c] - convoke_plan->convoke_colored_paid[c]);
		}
		remaining_to_pay.generic =
			std::max(0, remaining_to_pay.generic - convoke_plan->convoke_generic_paid);
		{
			ManaPool sim_pool = current.mana_pool;
			for (const PlannedLandTap& tap : convoke_plan->lands)
			{
				const Permanent* land = find_permanent(state, tap.instance_id);
				if (land != nullptr && !land->tapped)
				{
					std::optional<CardDef> land_def_buf;
					const CardDef* land_def = resolve_permanent_def(*land, catalog, land_def_buf);
					if (land_def != nullptr && card_produces_color(*land_def, tap.color))
					{
						sim_pool.add(tap.color, 1);
					}
				}
			}
			if (!sim_pool.can_pay(remaining_to_pay))
			{
				return false;
			}
		}

		// Commit convoke creature taps and land taps, then pay remaining cost from mana pool.
		for (const int cpid : convoke_plan->convoked_perm_ids)
		{
			if (Permanent* cperm = find_permanent(state, cpid))
			{
				cperm->tapped = true;
			}
		}
		for (const PlannedLandTap& tap : convoke_plan->lands)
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
		if (!current.mana_pool.pay(remaining_to_pay, preserve_demand))
		{
			return false;
		}
		clear_all_undo_state(state);

		// Exile graveyard cards for escape and delve (and erase self if from GY) in one
		// descending index pass so indices never shift.
		{
			struct GyErase
			{
				std::size_t index = 0;
				bool exile_it = false;
			};
			std::vector<GyErase> gy_ops;
			if (from_gy)
			{
				gy_ops.push_back(GyErase{zone_index, false});
			}
			for (const std::size_t ei : options.escape_exile_indices)
			{
				gy_ops.push_back(GyErase{ei, true});
			}
			for (const std::size_t di : options.delve_exile_indices)
			{
				gy_ops.push_back(GyErase{di, true});
			}
			compact_sort(gy_ops.begin(), gy_ops.end(),
						 [](const GyErase& a, const GyErase& b) noexcept
						 { return a.index > b.index; });
			for (const GyErase& op : gy_ops)
			{
				std::string removed = erase_graveyard_card(state, player, op.index);
				if (op.exile_it)
				{
					current.exile.push_back(removed);
					if (state.record_events)
					{
						MatchEvent zev;
						zev.kind = MatchEventKind::zone_changed;
						zev.turn_number = state.turn_number;
						zev.phase = state.phase;
						zev.player = player;
						zev.card_id = std::move(removed);
						zev.from_zone = MatchZone::graveyard;
						zev.to_zone = MatchZone::exile;
						zev.zone_reason = ZoneChangeReason::exile;
						emit_event(state, std::move(zev));
					}
				}
			}
		}

		if (from_adventure_exile)
		{
			const std::string adv_cid = current.adventure_exile[zone_index];
			current.adventure_exile.erase(current.adventure_exile.begin() +
										  static_cast<std::ptrdiff_t>(zone_index));
			auto eit = std::find(current.exile.begin(), current.exile.end(), adv_cid);
			if (eit != current.exile.end())
			{
				current.exile.erase(eit);
			}
		}
		if (add_cost.kind == AdditionalCostKind::discard_card)
		{
			const bool outside_hand = from_gy || from_adventure_exile;
			const int req = std::max(1, add_cost.count);
			std::vector<std::size_t> discard_indices;
			discard_indices.push_back(*options.additional_cost_hand_index);
			for (std::size_t i = 0;
				 i < current.hand.size() && static_cast<int>(discard_indices.size()) < req; ++i)
			{
				if ((!outside_hand && i == zone_index) || i == *options.additional_cost_hand_index)
				{
					continue;
				}
				discard_indices.push_back(i);
			}
			std::vector<std::size_t> to_erase = discard_indices;
			if (!outside_hand)
			{
				to_erase.push_back(zone_index);
			}
			compact_sort(to_erase.begin(), to_erase.end(), std::greater<std::size_t>());
			for (const std::size_t idx : to_erase)
			{
				const bool is_discard = std::find(discard_indices.begin(), discard_indices.end(),
												  idx) != discard_indices.end();
				if (is_discard)
				{
					append_log(state, player_label(player) + " discards " +
										  card_label(catalog, current.hand[idx]) + " (cost)");
					(void)move_card_to_graveyard(state, catalog, player,
												 std::move(current.hand[idx]));
				}
				current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(idx));
			}
		}
		else if (!from_gy && !from_adventure_exile)
		{
			current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(zone_index));
		}

		// Pay additional creature sacrifice cost if required.
		std::vector<TriggerSource> cost_death_triggers;
		if (add_cost.kind == AdditionalCostKind::sacrifice_creature)
		{
			const std::vector<int> sac_ids = collect_additional_cost_sac_ids(
				state, catalog, player, add_cost, options.additional_cost_perm_id);
			std::vector<TriggerSource> watchers;
			collect_any_creature_dies_triggers(state, catalog, watchers);
			const std::array<bool, 2> exile_snapshot =
				snapshot_non_self_exile_instead(state, catalog);
			for (const int sac_id : sac_ids)
			{
				if (const Permanent* perm = find_permanent(state, sac_id))
				{
					const std::string cname = card_label(catalog, perm->card_id);
					if (remove_permanent_from_battlefield(
							state, catalog, sac_id, LeaveReason::sacrifice, cost_death_triggers,
							nullptr, &watchers, &exile_snapshot))
					{
						append_log(state,
								   player_label(player) + " sacrifices " + cname + " (cost)");
					}
				}
			}
		}

		StackItem item;
		item.stack_id = state.next_stack_id++;
		item.card_id = std::move(spell_card_id);
		item.controller = player;
		item.target = resolved_target;
		item.secondary_target = options.secondary_target;
		item.target_card_id = std::move(target_card_id);
		item.chosen_x = options.chosen_x;
		item.chosen_mode = options.chosen_mode;
		item.from_flashback = is_flashback;
		item.from_escape = is_escape;
		item.was_kicked = options.kicked;
		item.cast_back_face = options.cast_back_face;
		const std::string cast_card_id_copy = item.card_id;
		const int pushed_stack_id = item.stack_id;

		state.stack.push_back(std::move(item));
		++state.stats.total_spells_cast[static_cast<std::size_t>(player)];
		if (is_flashback)
		{
			++state.stats.total_flashbacks[static_cast<std::size_t>(player)];
		}
		state.consecutive_passes = 0;
		state.priority_player = player;
		const char* verb = is_flashback ? " flashbacks "
										: (is_escape ? " escapes "
													 : (from_adventure_exile
															? " casts (adventure) "
															: " casts "));
		append_log(state, player_label(player) + verb + spell_name);
		if (state.record_events)
		{
			MatchEvent zev;
			zev.kind = MatchEventKind::zone_changed;
			zev.turn_number = state.turn_number;
			zev.phase = state.phase;
			zev.player = player;
			zev.card_id = cast_card_id_copy;
			zev.from_zone = from_gy ? MatchZone::graveyard
									: (from_adventure_exile ? MatchZone::exile : MatchZone::hand);
			zev.to_zone = MatchZone::stack;
			zev.zone_reason = is_flashback ? ZoneChangeReason::flashback : ZoneChangeReason::cast;
			emit_event(state, std::move(zev));

			MatchEvent sev;
			sev.kind = MatchEventKind::stack_pushed;
			sev.turn_number = state.turn_number;
			sev.phase = state.phase;
			sev.stack_id = pushed_stack_id;
			sev.stack_kind = StackItemKind::spell;
			sev.player = player;
			sev.card_id = cast_card_id_copy;
			sev.from_flashback = is_flashback;
			emit_event(state, std::move(sev));
		}

		std::vector<TriggerSource> cast_triggers;
		for (const TriggerDef& trig : def->triggers)
		{
			if (trig.event == TriggerEvent::when_cast_self)
			{
				cast_triggers.push_back(
					TriggerSource{player, cast_card_id_copy, 0, TriggerEvent::when_cast_self});
				break;
			}
		}
		if (spell_type == CardType::creature)
		{
			collect_event_triggers_for_player(state, catalog, player,
											  TriggerEvent::when_cast_creature, cast_triggers);
		}
		else if (spell_type != CardType::land)
		{
			collect_event_triggers_for_player(state, catalog, player,
											  TriggerEvent::when_cast_noncreature, cast_triggers);
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			for (const SnapshotEntry& entry : snap.entries())
			{
				const Permanent& perm = *entry.perm;
				if (perm.controller != player)
				{
					continue;
				}
				if (entry.keywords.has(Keyword::prowess))
				{
					TriggerSource prowess_src;
					prowess_src.controller = player;
					prowess_src.card_id = perm.card_id;
					prowess_src.instance_id = perm.instance_id;
					prowess_src.event = TriggerEvent::when_cast_noncreature;
					prowess_src.synthetic_effect =
						SpellEffect{EffectKind::buff_until_eot, 0, 1, 1, EffectTarget::self};
					cast_triggers.push_back(std::move(prowess_src));
				}
			}
		}
		std::vector<TriggerSource> combined_triggers;
		combined_triggers.reserve(cost_death_triggers.size() + cast_triggers.size());
		for (TriggerSource& src : cost_death_triggers)
		{
			combined_triggers.push_back(std::move(src));
		}
		for (TriggerSource& src : cast_triggers)
		{
			combined_triggers.push_back(std::move(src));
		}
		if (add_cost.kind == AdditionalCostKind::sacrifice_creature || !combined_triggers.empty())
		{
			run_state_based_actions_collect_triggers(state, catalog, combined_triggers);
		}
		if (!match_over(state) && !combined_triggers.empty())
		{
			enqueue_triggers(state, catalog, combined_triggers);
		}
		if (!match_over(state) && !state.pending_triggers.empty())
		{
			flush_pending_triggers(state, catalog);
		}
		MatchCommand cmd;
		cmd.turn_number = pre_turn;
		cmd.phase = pre_phase;
		cmd.kind = is_flashback ? CommandKind::cast_flashback
								: (is_escape ? CommandKind::cast_escape
											 : (from_adventure_exile
													? CommandKind::cast_adventure_exile
													: CommandKind::cast_spell));
		cmd.player = player;
		cmd.zone_index = zone_index;
		cmd.cast_options = options;
		record_command(state, std::move(cmd));
		return true;
	}

	bool cast_spell_from_zone(MatchState& state, const CardCatalog& catalog, int player,
							  std::size_t zone_index, bool is_flashback, const CastOptions& options)
	{
		return cast_spell_from_source(state, catalog, player, zone_index,
									  is_flashback ? CastSourceZone::graveyard_flashback
												   : CastSourceZone::hand,
									  options);
	}
} // namespace

CastBlockReason diagnose_cast_block(const MatchState& state, const CardCatalog& catalog, int player,
									std::size_t zone_index, bool is_flashback) noexcept
{
	return diagnose_cast_card_from_zone(state, catalog, player, zone_index, is_flashback);
}

bool can_cast_card(const MatchState& state, const CardCatalog& catalog, int player,
				   std::size_t hand_index) noexcept
{
	return can_cast_card_from_zone(state, catalog, player, hand_index, false);
}

bool cast_spell(MatchState& state, const CardCatalog& catalog, int player, std::size_t hand_index,
				const CastOptions& options)
{
	return cast_spell_from_zone(state, catalog, player, hand_index, false, options);
}

bool cast_spell(MatchState& state, const CardCatalog& catalog, int player, std::size_t hand_index,
				Target target, Target secondary_target)
{
	CastOptions options;
	options.target = target;
	options.secondary_target = secondary_target;
	return cast_spell_from_zone(state, catalog, player, hand_index, false, options);
}

bool can_cycle_card(const MatchState& state, const CardCatalog& catalog, int player,
					std::size_t hand_index) noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	if (!is_in_priority_window(state) || state.priority_player != player)
	{
		return false;
	}
	const PlayerState& current = state.players[static_cast<std::size_t>(player)];
	if (hand_index >= current.hand.size())
	{
		return false;
	}
	const CardDef* def = catalog.find(current.hand[hand_index]);
	if (def == nullptr || !def->cycling_cost.has_value())
	{
		return false;
	}
	const ManaCost total_cost = effective_cycling_cost(state, catalog, player, *def);
	return plan_auto_tap_detailed(state, catalog, player, total_cost).has_value();
}

bool cycle_card(MatchState& state, const CardCatalog& catalog, int player, std::size_t hand_index)
{
	validate_player_index(player);
	if (!can_cycle_card(state, catalog, player, hand_index))
	{
		return false;
	}
	PlayerState& current = state.players[static_cast<std::size_t>(player)];
	const CardDef* def = catalog.find(current.hand[hand_index]);
	if (def == nullptr || !def->cycling_cost.has_value())
	{
		return false;
	}
	const ManaCost total_cost = effective_cycling_cost(state, catalog, player, *def);
	const auto tap_plan = plan_auto_tap_detailed(state, catalog, player, total_cost);
	if (!tap_plan.has_value())
	{
		return false;
	}
	ManaPool sim_pool = current.mana_pool;
	for (const PlannedLandTap& tap : *tap_plan)
	{
		const Permanent* land = find_permanent(state, tap.instance_id);
		if (land != nullptr && !land->tapped)
		{
			const CardDef* land_def = catalog.find(land->card_id);
			if (land_def != nullptr && card_produces_color(*land_def, tap.color))
			{
				sim_pool.add(tap.color, 1);
			}
		}
	}
	if (!sim_pool.can_pay(total_cost))
	{
		return false;
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	const std::array<int, mana_color_count> preserve_demand =
		preserve_demand_for_payment(state, catalog, player, total_cost);
	for (const PlannedLandTap& tap : *tap_plan)
	{
		Permanent* land = find_permanent(state, tap.instance_id);
		if (land != nullptr && !land->tapped)
		{
			const CardDef* land_def = catalog.find(land->card_id);
			if (land_def != nullptr && card_produces_color(*land_def, tap.color))
			{
				land->tapped = true;
				current.mana_pool.add(tap.color, 1);
			}
		}
	}
	(void)current.mana_pool.pay(total_cost, preserve_demand);
	clear_all_undo_state(state);

	const std::string name = def->name;
	std::string cycled = std::move(current.hand[hand_index]);
	current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
	const bool exiled = move_card_to_graveyard(state, catalog, player, cycled);
	if (state.record_events)
	{
		MatchEvent ev;
		ev.kind = MatchEventKind::zone_changed;
		ev.turn_number = state.turn_number;
		ev.phase = state.phase;
		ev.player = player;
		ev.card_id = std::move(cycled);
		ev.from_zone = MatchZone::hand;
		ev.to_zone = exiled ? MatchZone::exile : MatchZone::graveyard;
		ev.zone_reason = ZoneChangeReason::cycle;
		emit_event(state, std::move(ev));
	}
	draw_card(state, player);
	++state.stats.total_cyclings[static_cast<std::size_t>(player)];
	state.consecutive_passes = 0;
	state.priority_player = player;
	append_log(state, player_label(player) + " cycles " + name);
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::cycle_card;
	cmd.player = player;
	cmd.zone_index = hand_index;
	record_command(state, std::move(cmd));
	return true;
}

bool can_cast_flashback(const MatchState& state, const CardCatalog& catalog, int player,
						std::size_t graveyard_index) noexcept
{
	return can_cast_card_from_zone(state, catalog, player, graveyard_index, true);
}

bool cast_flashback(MatchState& state, const CardCatalog& catalog, int player,
					std::size_t graveyard_index, const CastOptions& options)
{
	return cast_spell_from_zone(state, catalog, player, graveyard_index, true, options);
}

bool can_cast_escape(const MatchState& state, const CardCatalog& catalog, int player,
					 std::size_t graveyard_index) noexcept
{
	return diagnose_cast_card_from_source(state, catalog, player, graveyard_index,
										  CastSourceZone::graveyard_escape,
										  false) == CastBlockReason::none;
}

bool cast_escape(MatchState& state, const CardCatalog& catalog, int player,
				 std::size_t graveyard_index, const CastOptions& options)
{
	return cast_spell_from_source(state, catalog, player, graveyard_index,
								  CastSourceZone::graveyard_escape, options);
}

bool can_cast_adventure_exile(const MatchState& state, const CardCatalog& catalog, int player,
							  std::size_t exile_index) noexcept
{
	return diagnose_cast_card_from_source(state, catalog, player, exile_index,
										  CastSourceZone::adventure_exile,
										  false) == CastBlockReason::none;
}

bool cast_adventure_exile(MatchState& state, const CardCatalog& catalog, int player,
						  std::size_t exile_index, const CastOptions& options)
{
	return cast_spell_from_source(state, catalog, player, exile_index,
								  CastSourceZone::adventure_exile, options);
}

bool can_activate_equip(const MatchState& state, const CardCatalog& catalog, int player,
						int equipment_perm_id, int target_perm_id) noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	if (!is_in_priority_window(state) || state.active_player != player ||
		state.priority_player != player || !state.stack.empty())
	{
		return false;
	}
	if (state.phase != Phase::main_1 && state.phase != Phase::main_2)
	{
		return false;
	}
	const Permanent* equip = find_permanent(state, equipment_perm_id);
	if (equip == nullptr || equip->controller != player)
	{
		return false;
	}
	const CardDef* equip_def = catalog.find(equip->card_id);
	if (equip_def == nullptr || !is_equipment_card(*equip_def))
	{
		return false;
	}
	const Permanent* target = find_permanent(state, target_perm_id);
	if (target == nullptr || target->controller != player)
	{
		return false;
	}
	const CardDef* target_def = catalog.find(target->card_id);
	if (target_def == nullptr || target_def->type != CardType::creature)
	{
		return false;
	}
	if (source_matches_protection(effective_stats(state, *target, catalog).protection_colors,
								  equip_def))
	{
		return false;
	}
	const ManaCost total_cost = effective_equip_cost(state, catalog, player, *equip_def,
													 Target{TargetKind::permanent, target_perm_id});
	return plan_auto_tap_detailed(state, catalog, player, total_cost).has_value();
}

bool activate_equip(MatchState& state, const CardCatalog& catalog, int player,
					int equipment_perm_id, int target_perm_id)
{
	validate_player_index(player);
	if (!can_activate_equip(state, catalog, player, equipment_perm_id, target_perm_id))
	{
		return false;
	}
	const Permanent* equip = find_permanent(state, equipment_perm_id);
	const CardDef* equip_def = (equip != nullptr) ? catalog.find(equip->card_id) : nullptr;
	if (equip == nullptr || equip_def == nullptr)
	{
		return false;
	}

	const ManaCost total_cost = effective_equip_cost(state, catalog, player, *equip_def,
													 Target{TargetKind::permanent, target_perm_id});
	const auto tap_plan = plan_auto_tap_detailed(state, catalog, player, total_cost);
	if (!tap_plan.has_value())
	{
		return false;
	}
	PlayerState& current = state.players[static_cast<std::size_t>(player)];
	ManaPool sim_pool = current.mana_pool;
	for (const PlannedLandTap& tap : *tap_plan)
	{
		const Permanent* land = find_permanent(state, tap.instance_id);
		if (land != nullptr && !land->tapped)
		{
			const CardDef* land_def = catalog.find(land->card_id);
			if (land_def != nullptr && card_produces_color(*land_def, tap.color))
			{
				sim_pool.add(tap.color, 1);
			}
		}
	}
	if (!sim_pool.can_pay(total_cost))
	{
		return false;
	}
	const std::array<int, mana_color_count> preserve_demand =
		preserve_demand_for_payment(state, catalog, player, total_cost);
	for (const PlannedLandTap& tap : *tap_plan)
	{
		Permanent* land = find_permanent(state, tap.instance_id);
		if (land != nullptr && !land->tapped)
		{
			const CardDef* land_def = catalog.find(land->card_id);
			if (land_def != nullptr && card_produces_color(*land_def, tap.color))
			{
				land->tapped = true;
				current.mana_pool.add(tap.color, 1);
			}
		}
	}
	if (!current.mana_pool.pay(total_cost, preserve_demand))
	{
		return false;
	}
	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	clear_all_undo_state(state);

	StackItem item;
	item.stack_id = state.next_stack_id++;
	item.card_id = equip->card_id;
	item.controller = player;
	item.target = Target{TargetKind::permanent, target_perm_id};
	item.kind = StackItemKind::activated_ability;
	item.source_permanent_id = equipment_perm_id;
	state.stack.push_back(std::move(item));
	state.consecutive_passes = 0;
	state.priority_player = player;
	append_log(state, player_label(player) + " activates Equip on " + equip_def->name);
	if (state.record_events)
	{
		MatchEvent sev;
		sev.kind = MatchEventKind::stack_pushed;
		sev.turn_number = state.turn_number;
		sev.phase = state.phase;
		sev.stack_id = state.stack.back().stack_id;
		sev.stack_kind = StackItemKind::activated_ability;
		sev.player = player;
		sev.card_id = state.stack.back().card_id;
		sev.source_permanent_id = equipment_perm_id;
		emit_event(state, std::move(sev));
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::activate_equip;
	cmd.player = player;
	cmd.permanent_id = equipment_perm_id;
	cmd.secondary_permanent_id = target_perm_id;
	record_command(state, std::move(cmd));
	return true;
}

bool can_activate_ability(const MatchState& state, const CardCatalog& catalog, int player,
						  int perm_id, std::size_t ability_index) noexcept
{
	if (player < 0 || player > 1 || ability_index >= 32)
	{
		return false;
	}
	if (!is_in_priority_window(state) || state.priority_player != player)
	{
		return false;
	}
	const Permanent* perm = find_permanent(state, perm_id);
	if (perm == nullptr || perm->controller != player)
	{
		return false;
	}
	std::optional<CardDef> def_buf;
	const CardDef* def = resolve_permanent_def(*perm, catalog, def_buf);
	if (def == nullptr || ability_index >= def->activated_abilities.size())
	{
		return false;
	}
	const ActivatedAbilityDef& ab = def->activated_abilities[ability_index];
	if (ab.sorcery_speed)
	{
		if (state.active_player != player || !state.stack.empty() ||
			(state.phase != Phase::main_1 && state.phase != Phase::main_2))
		{
			return false;
		}
	}
	if (ab.once_per_turn &&
		(perm->activated_mask_this_turn & (std::uint32_t{1} << ability_index)) != 0)
	{
		return false;
	}
	if (ab.charge_cost > 0 && perm->charge_counters < ab.charge_cost)
	{
		return false;
	}
	if (ab.tap)
	{
		if (perm->tapped)
		{
			return false;
		}
		if (def->type == CardType::creature && perm->summoning_sick &&
			!effective_keywords(state, *perm, catalog).has(Keyword::haste))
		{
			return false;
		}
	}
	try
	{
		const int exclude_perm_id = ab.tap ? perm_id : 0;
		const SpellEffect* primary = primary_targeted_effect(ab.effects);
		if (primary != nullptr && effect_requires_target(*primary))
		{
			if (!has_legal_effect_target(state, catalog, player, *primary, def))
			{
				return false;
			}
			const std::vector<Target> targets =
				legal_targets_for_ability(state, catalog, player, perm_id, ability_index);
			for (const Target& t : targets)
			{
				const ManaCost total = effective_ability_cost(state, catalog, player, ab, t, def);
				if (plan_auto_tap_excluding_perm(state, catalog, player, total, exclude_perm_id)
						.has_value())
				{
					return true;
				}
			}
			return false;
		}
		const ManaCost total = effective_ability_cost(state, catalog, player, ab, {}, def);
		if (!plan_auto_tap_excluding_perm(state, catalog, player, total, exclude_perm_id)
				 .has_value())
		{
			return false;
		}
		return true;
	}
	catch (...)
	{
		return false;
	}
}

std::vector<Target> legal_targets_for_ability(const MatchState& state, const CardCatalog& catalog,
											  int player, int perm_id, std::size_t ability_index)
{
	if (player < 0 || player > 1)
	{
		return {};
	}
	const Permanent* perm = find_permanent(state, perm_id);
	if (perm == nullptr || perm->controller != player)
	{
		return {};
	}
	std::optional<CardDef> def_buf;
	const CardDef* def = resolve_permanent_def(*perm, catalog, def_buf);
	if (def == nullptr || ability_index >= def->activated_abilities.size())
	{
		return {};
	}
	const ActivatedAbilityDef& ab = def->activated_abilities[ability_index];
	const SpellEffect* primary = primary_targeted_effect(ab.effects);
	if (primary == nullptr)
	{
		return {};
	}
	std::vector<Target> targets = legal_targets_for_effect(state, catalog, player, *primary, def);
	if (primary->kind == EffectKind::fight)
	{
		targets.erase(
			std::remove_if(targets.begin(), targets.end(), [perm_id](const Target& t) noexcept
						   { return t.kind == TargetKind::permanent && t.id == perm_id; }),
			targets.end());
	}
	return targets;
}

bool activate_ability(MatchState& state, const CardCatalog& catalog, int player, int perm_id,
					  std::size_t ability_index, Target target)
{
	validate_player_index(player);
	if (!can_activate_ability(state, catalog, player, perm_id, ability_index))
	{
		return false;
	}
	Permanent* perm = find_permanent(state, perm_id);
	std::optional<CardDef> def_buf;
	const CardDef* def = (perm != nullptr) ? resolve_permanent_def(*perm, catalog, def_buf) : nullptr;
	if (perm == nullptr || def == nullptr)
	{
		return false;
	}
	const ActivatedAbilityDef& ab = def->activated_abilities[ability_index];
	const SpellEffect* primary = primary_targeted_effect(ab.effects);
	if (primary != nullptr && effect_requires_target(*primary))
	{
		if (!is_valid_effect_target(state, catalog, player, *primary, target, def))
		{
			return false;
		}
		if (primary->kind == EffectKind::fight && target.kind == TargetKind::permanent &&
			target.id == perm_id)
		{
			return false;
		}
	}
	else if (target.kind != TargetKind::none)
	{
		return false;
	}

	const ManaCost total_cost = effective_ability_cost(state, catalog, player, ab, target, def);
	const int exclude_perm_id = ab.tap ? perm_id : 0;
	const auto tap_plan =
		plan_auto_tap_excluding_perm(state, catalog, player, total_cost, exclude_perm_id);
	if (!tap_plan.has_value())
	{
		return false;
	}
	PlayerState& current = state.players[static_cast<std::size_t>(player)];
	ManaPool sim_pool = current.mana_pool;
	for (const PlannedLandTap& tap : *tap_plan)
	{
		if (ab.tap && tap.instance_id == perm_id)
		{
			return false;
		}
		const Permanent* land = find_permanent(state, tap.instance_id);
		if (land != nullptr && !land->tapped)
		{
			const CardDef* land_def = catalog.find(land->card_id);
			if (land_def != nullptr && card_produces_color(*land_def, tap.color))
			{
				sim_pool.add(tap.color, 1);
			}
		}
	}
	if (!sim_pool.can_pay(total_cost))
	{
		return false;
	}
	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	const Target original_target = target;
	const bool undoable_mana_ability = is_pure_mana_ability(ab) && !ab.sacrifice_self;
	const ManaPool prev_mana_pool = current.mana_pool;
	const bool prev_tapped = perm->tapped;
	const std::uint32_t prev_activated_mask = perm->activated_mask_this_turn;
	const int prev_passes = state.consecutive_passes;
	const std::uint64_t prev_rng = state.rng_state;
	std::vector<int> auto_tapped_perm_ids;

	const std::array<int, mana_color_count> preserve_demand =
		preserve_demand_for_payment(state, catalog, player, total_cost);
	for (const PlannedLandTap& tap : *tap_plan)
	{
		Permanent* land = find_permanent(state, tap.instance_id);
		if (land != nullptr && !land->tapped)
		{
			const CardDef* land_def = catalog.find(land->card_id);
			if (land_def != nullptr && card_produces_color(*land_def, tap.color))
			{
				land->tapped = true;
				current.mana_pool.add(tap.color, 1);
				auto_tapped_perm_ids.push_back(tap.instance_id);
			}
		}
	}
	if (!current.mana_pool.pay(total_cost, preserve_demand))
	{
		return false;
	}
	if (!undoable_mana_ability)
	{
		clear_all_undo_state(state);
	}

	perm = find_permanent(state, perm_id);
	if (perm == nullptr || (ab.tap && perm->tapped))
	{
		return false;
	}

	const std::string src_card_id = perm->card_id;
	const std::string src_name = def->name;
	const KeywordFlags src_keywords = effective_keywords(state, *perm, catalog);
	const bool src_transformed = perm->transformed;
	if (ab.tap)
	{
		perm->tapped = true;
	}
	if (ab.once_per_turn)
	{
		perm->activated_mask_this_turn |= (std::uint32_t{1} << ability_index);
	}
	if (ab.charge_cost > 0)
	{
		perm->charge_counters -= ab.charge_cost;
	}

	std::string target_card_id;
	if (target.kind == TargetKind::graveyard_card)
	{
		const std::optional<std::size_t> gy_idx =
			find_graveyard_index_by_target(current, target.id);
		if (gy_idx.has_value())
		{
			ensure_graveyard_ids(state, player);
			target_card_id = current.graveyard[*gy_idx];
			target.id = current.graveyard_ids[*gy_idx];
		}
	}

	std::vector<TriggerSource> death_triggers;
	if (ab.sacrifice_self)
	{
		(void)remove_permanent_from_battlefield(state, catalog, perm_id, LeaveReason::sacrifice,
												death_triggers);
	}

	if (is_pure_mana_ability(ab))
	{
		std::vector<ManaColor> colors_added;
		int colorless_added = 0;
		for (const SpellEffect& eff : ab.effects)
		{
			if (eff.kind == EffectKind::add_mana && eff.amount > 0)
			{
				if (eff.mana_color.has_value())
				{
					current.mana_pool.add(*eff.mana_color, eff.amount);
					for (int k = 0; k < eff.amount; ++k)
					{
						colors_added.push_back(*eff.mana_color);
					}
				}
				else
				{
					current.mana_pool.add_colorless(eff.amount);
					colorless_added += eff.amount;
				}
			}
		}
		append_log(state, player_label(player) + " taps " + src_name + " for mana");
		if (!death_triggers.empty() || ab.sacrifice_self)
		{
			run_state_based_actions_collect_triggers(state, catalog, death_triggers);
			if (!match_over(state) && !death_triggers.empty())
			{
				enqueue_triggers(state, catalog, death_triggers);
			}
			if (!match_over(state) && !state.pending_triggers.empty())
			{
				flush_pending_triggers(state, catalog);
			}
		}
		else if (undoable_mana_ability && state.rng_state == prev_rng)
		{
			PlayerControlState& ctrl = state.player_controls[static_cast<std::size_t>(player)];
			ctrl.manual_mana_taps.push_back(ManualManaTap{perm_id, colors_added, colorless_added,
														  false, static_cast<int>(ability_index)});

			UndoAction undo;
			undo.kind = UndoActionKind::mana_ability;
			undo.permanent_id = perm_id;
			undo.card_id = src_card_id;
			undo.prev_tapped = prev_tapped;
			undo.ability_index = static_cast<int>(ability_index);
			undo.prev_activated_mask = prev_activated_mask;
			undo.auto_tapped_perm_ids = std::move(auto_tapped_perm_ids);
			undo.colors_added = std::move(colors_added);
			undo.colorless_added = colorless_added;
			undo.prev_mana_pool = prev_mana_pool;
			undo.prev_consecutive_passes = prev_passes;
			undo.rng_state_snapshot = state.rng_state;
			undo.turn_number = pre_turn;
			undo.phase = pre_phase;
			undo.priority_player = state.priority_player;
			push_undo_action(ctrl, std::move(undo));
		}
		MatchCommand cmd;
		cmd.turn_number = pre_turn;
		cmd.phase = pre_phase;
		cmd.kind = CommandKind::activate_ability;
		cmd.player = player;
		cmd.permanent_id = perm_id;
		cmd.ability_index = ability_index;
		cmd.target = original_target;
		record_command(state, std::move(cmd));
		return true;
	}

	StackItem item;
	item.stack_id = state.next_stack_id++;
	item.card_id = src_card_id;
	item.controller = player;
	item.target = target;
	item.kind = StackItemKind::activated_ability;
	item.source_permanent_id = perm_id;
	item.ability_index = static_cast<int>(ability_index);
	item.target_card_id = std::move(target_card_id);
	item.source_keywords = src_keywords;
	item.source_transformed = src_transformed;
	state.stack.push_back(std::move(item));
	state.consecutive_passes = 0;
	state.priority_player = player;
	append_log(state, player_label(player) + " activates " + src_name + " (" + ab.label + ")");
	if (state.record_events)
	{
		MatchEvent sev;
		sev.kind = MatchEventKind::stack_pushed;
		sev.turn_number = state.turn_number;
		sev.phase = state.phase;
		sev.stack_id = state.stack.back().stack_id;
		sev.stack_kind = StackItemKind::activated_ability;
		sev.player = player;
		sev.card_id = state.stack.back().card_id;
		sev.source_permanent_id = perm_id;
		emit_event(state, std::move(sev));
	}
	if (!death_triggers.empty() || ab.sacrifice_self)
	{
		run_state_based_actions_collect_triggers(state, catalog, death_triggers);
		if (!match_over(state) && !death_triggers.empty())
		{
			enqueue_triggers(state, catalog, death_triggers);
		}
		if (!match_over(state) && !state.pending_triggers.empty())
		{
			flush_pending_triggers(state, catalog);
		}
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::activate_ability;
	cmd.player = player;
	cmd.permanent_id = perm_id;
	cmd.ability_index = ability_index;
	cmd.target = original_target;
	record_command(state, std::move(cmd));
	return true;
}

bool can_activate_loyalty_ability(const MatchState& state, const CardCatalog& catalog, int player,
								  int perm_id, std::size_t ability_index) noexcept
{
	if (player < 0 || player > 1)
	{
		return false;
	}
	if (!is_in_priority_window(state) || state.active_player != player ||
		state.priority_player != player || !state.stack.empty())
	{
		return false;
	}
	if (state.phase != Phase::main_1 && state.phase != Phase::main_2)
	{
		return false;
	}
	const Permanent* perm = find_permanent(state, perm_id);
	if (perm == nullptr || perm->controller != player || perm->loyalty_activated_this_turn)
	{
		return false;
	}
	try
	{
		std::optional<CardDef> def_buf;
		const CardDef* def = resolve_permanent_def(*perm, catalog, def_buf);
		if (def == nullptr || def->type != CardType::ally ||
			ability_index >= def->loyalty_abilities.size())
		{
			return false;
		}
		const LoyaltyAbilityDef& lab = def->loyalty_abilities[ability_index];
		if (perm->loyalty_counters + lab.loyalty_delta < 0)
		{
			return false;
		}
		const SpellEffect* primary = primary_targeted_effect(lab.effects);
		if (primary != nullptr && effect_requires_target(*primary))
		{
			return has_legal_effect_target(state, catalog, player, *primary, def);
		}
		return true;
	}
	catch (...)
	{
		return false;
	}
}

std::vector<Target> legal_targets_for_loyalty_ability(const MatchState& state,
													  const CardCatalog& catalog, int player,
													  int perm_id, std::size_t ability_index)
{
	if (player < 0 || player > 1)
	{
		return {};
	}
	const Permanent* perm = find_permanent(state, perm_id);
	if (perm == nullptr || perm->controller != player)
	{
		return {};
	}
	std::optional<CardDef> def_buf;
	const CardDef* def = resolve_permanent_def(*perm, catalog, def_buf);
	if (def == nullptr || def->type != CardType::ally ||
		ability_index >= def->loyalty_abilities.size())
	{
		return {};
	}
	const LoyaltyAbilityDef& lab = def->loyalty_abilities[ability_index];
	const SpellEffect* primary = primary_targeted_effect(lab.effects);
	if (primary == nullptr)
	{
		return {};
	}
	return legal_targets_for_effect(state, catalog, player, *primary, def);
}

bool activate_loyalty_ability(MatchState& state, const CardCatalog& catalog, int player,
							  int perm_id, std::size_t ability_index, Target target)
{
	validate_player_index(player);
	if (!can_activate_loyalty_ability(state, catalog, player, perm_id, ability_index))
	{
		return false;
	}
	Permanent* perm = find_permanent(state, perm_id);
	std::optional<CardDef> def_buf;
	const CardDef* def =
		(perm != nullptr) ? resolve_permanent_def(*perm, catalog, def_buf) : nullptr;
	if (perm == nullptr || def == nullptr)
	{
		return false;
	}
	const LoyaltyAbilityDef& lab = def->loyalty_abilities[ability_index];
	const SpellEffect* primary = primary_targeted_effect(lab.effects);
	if (primary != nullptr && effect_requires_target(*primary))
	{
		if (!is_valid_effect_target(state, catalog, player, *primary, target, def))
		{
			return false;
		}
	}
	else if (target.kind != TargetKind::none)
	{
		return false;
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	const Target original_target = target;
	clear_all_undo_state(state);

	const std::string src_card_id = perm->card_id;
	const std::string src_name = def->name;
	const bool src_transformed = perm->transformed;
	const KeywordFlags src_keywords = effective_keywords(state, *perm, catalog);

	std::string target_card_id;
	if (target.kind == TargetKind::graveyard_card)
	{
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		const std::optional<std::size_t> gy_idx =
			find_graveyard_index_by_target(current, target.id);
		if (gy_idx.has_value())
		{
			ensure_graveyard_ids(state, player);
			target_card_id = current.graveyard[*gy_idx];
			target.id = current.graveyard_ids[*gy_idx];
		}
	}

	// Pay loyalty cost immediately.
	perm->loyalty_counters += lab.loyalty_delta;
	perm->loyalty_activated_this_turn = true;
	if (state.record_events && lab.loyalty_delta != 0)
	{
		MatchEvent cev;
		cev.kind = MatchEventKind::counter_changed;
		cev.turn_number = state.turn_number;
		cev.phase = state.phase;
		cev.perm_id = perm_id;
		cev.delta = lab.loyalty_delta;
		emit_event(state, std::move(cev));
	}

	StackItem item;
	item.stack_id = state.next_stack_id++;
	item.card_id = src_card_id;
	item.controller = player;
	item.target = target;
	item.kind = StackItemKind::activated_ability;
	item.source_permanent_id = perm_id;
	item.ability_index = static_cast<int>(ability_index);
	item.target_card_id = std::move(target_card_id);
	item.source_keywords = src_keywords;
	item.is_loyalty_ability = true;
	item.source_transformed = src_transformed;
	state.stack.push_back(std::move(item));
	state.consecutive_passes = 0;
	state.priority_player = player;
	append_log(state, player_label(player) + " activates " + src_name + " (" + lab.label + ")");
	if (state.record_events)
	{
		MatchEvent sev;
		sev.kind = MatchEventKind::stack_pushed;
		sev.turn_number = state.turn_number;
		sev.phase = state.phase;
		sev.stack_id = state.stack.back().stack_id;
		sev.stack_kind = StackItemKind::activated_ability;
		sev.player = player;
		sev.card_id = state.stack.back().card_id;
		sev.source_permanent_id = perm_id;
		emit_event(state, std::move(sev));
	}

	// Run SBAs so an ally whose loyalty dropped to 0 goes to GY while its ability stays on stack.
	check_state_based_actions(state, catalog);

	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::activate_loyalty_ability;
	cmd.player = player;
	cmd.permanent_id = perm_id;
	cmd.ability_index = ability_index;
	cmd.target = original_target;
	record_command(state, std::move(cmd));
	return true;
}

bool discard_card(MatchState& state, const CardCatalog& catalog, int player, std::size_t hand_index)
{
	validate_player_index(player);
	if (!needs_cleanup_discard(state) || player != state.active_player)
	{
		return false;
	}
	PlayerState& current = state.players[static_cast<std::size_t>(player)];
	if (hand_index >= current.hand.size())
	{
		return false;
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	clear_all_undo_state(state);
	std::string discarded = std::move(current.hand[hand_index]);
	current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
	const bool exiled = move_card_to_graveyard(state, catalog, player, discarded);
	if (state.record_events)
	{
		MatchEvent ev;
		ev.kind = MatchEventKind::zone_changed;
		ev.turn_number = state.turn_number;
		ev.phase = state.phase;
		ev.player = player;
		ev.card_id = std::move(discarded);
		ev.from_zone = MatchZone::hand;
		ev.to_zone = exiled ? MatchZone::exile : MatchZone::graveyard;
		ev.zone_reason = ZoneChangeReason::discard;
		emit_event(state, std::move(ev));
	}

	if (current.hand.size() <= max_hand_size)
	{
		finish_cleanup_and_start_next_turn(state, catalog);
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::discard_card;
	cmd.player = player;
	cmd.zone_index = hand_index;
	record_command(state, std::move(cmd));
	return true;
}

bool pass_priority(MatchState& state, const CardCatalog& catalog, int player)
{
	validate_player_index(player);
	if (!is_in_priority_window(state) || state.priority_player != player)
	{
		return false;
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	clear_all_undo_state(state);

	PlayerControlState& passing_ctrl = state.player_controls[static_cast<std::size_t>(player)];
	if (passing_ctrl.auto_pass_mode == AutoPassMode::hold_priority_once)
	{
		passing_ctrl.auto_pass_mode = AutoPassMode::smart_auto;
	}

	auto record_pass = [&state, pre_turn, pre_phase, player]()
	{
		MatchCommand cmd;
		cmd.turn_number = pre_turn;
		cmd.phase = pre_phase;
		cmd.kind = CommandKind::pass_priority;
		cmd.player = player;
		record_command(state, std::move(cmd));
	};

	++state.consecutive_passes;
	if (state.consecutive_passes < 2)
	{
		state.priority_player = 1 - player;
		record_pass();
		return true;
	}

	state.consecutive_passes = 0;
	if (!state.stack.empty())
	{
		resolve_top_stack_item(state, catalog);
		if (!match_over(state))
		{
			state.priority_player = state.active_player;
		}
		record_pass();
		return true;
	}

	// Stack is empty and both players passed: advance the phase.
	const Phase prev_phase = state.phase;
	clear_mana_pools(state);
	switch (state.phase)
	{
	case Phase::upkeep:
		if (state.config.survive_turn_limit > 0 &&
			state.turn_number > state.config.survive_turn_limit)
		{
			break;
		}
		state.phase = Phase::draw;
		perform_draw_step(state, state.active_player);
		if (match_over(state))
		{
			record_pass();
			return true;
		}
		state.phase = Phase::main_1;
		state.priority_player = state.active_player;
		advance_active_player_sagas(state, catalog);
		break;
	case Phase::main_1:
		clear_combat(state);
		if (active_player_has_attacker(state, catalog))
		{
			state.phase = Phase::combat_attackers;
		}
		else if (any_phase_stop_armed(state, Phase::combat_attackers))
		{
			state.phase = Phase::combat_attackers;
			state.combat.attackers_declared = true;
		}
		else
		{
			state.phase = Phase::main_2;
		}
		state.priority_player = state.active_player;
		break;
	case Phase::combat_attackers:
		if (state.combat.attackers.empty())
		{
			clear_combat(state);
			state.phase = Phase::main_2;
			state.priority_player = state.active_player;
			break;
		}
		if (defender_has_legal_blocker(state, catalog))
		{
			state.phase = Phase::combat_blockers;
			state.combat.blockers_declared = false;
			state.priority_player = 1 - state.active_player;
		}
		else if (any_phase_stop_armed(state, Phase::combat_blockers))
		{
			state.phase = Phase::combat_blockers;
			state.combat.blockers_declared = true;
			state.priority_player = state.active_player;
		}
		else
		{
			state.combat.blockers_declared = true;
			if (any_combat_creature_has_first_strike(state, catalog))
			{
				state.phase = Phase::combat_first_strike_damage;
				resolve_combat_damage_step(state, catalog, true);
			}
			else
			{
				state.phase = Phase::combat_damage;
				resolve_combat_damage_step(state, catalog, false);
			}
			state.priority_player = state.active_player;
		}
		break;
	case Phase::combat_blockers:
		if (any_combat_creature_has_first_strike(state, catalog))
		{
			state.phase = Phase::combat_first_strike_damage;
			resolve_combat_damage_step(state, catalog, true);
		}
		else
		{
			state.phase = Phase::combat_damage;
			resolve_combat_damage_step(state, catalog, false);
		}
		state.priority_player = state.active_player;
		break;
	case Phase::combat_first_strike_damage:
		state.phase = Phase::combat_damage;
		resolve_combat_damage_step(state, catalog, false);
		state.priority_player = state.active_player;
		break;
	case Phase::combat_damage:
		clear_combat(state);
		state.phase = Phase::main_2;
		state.priority_player = state.active_player;
		break;
	case Phase::main_2:
	{
		state.phase = Phase::end;
		state.priority_player = state.active_player;
		for (PlayerControlState& pc : state.player_controls)
		{
			if (pc.auto_pass_mode == AutoPassMode::pass_to_end)
			{
				pc.auto_pass_mode = AutoPassMode::smart_auto;
			}
		}
		std::vector<TriggerSource> end_triggers;
		collect_event_triggers_for_player(state, catalog, state.active_player,
										  TriggerEvent::at_end_step, end_triggers);
		std::vector<int> sac_ids;
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.sacrifice_at_end_step)
			{
				sac_ids.push_back(perm.instance_id);
			}
		}
		if (!sac_ids.empty())
		{
			std::vector<TriggerSource> watchers;
			collect_any_creature_dies_triggers(state, catalog, watchers);
			const std::array<bool, 2> exile_snapshot =
				snapshot_non_self_exile_instead(state, catalog);
			for (const int sid : sac_ids)
			{
				(void)remove_permanent_from_battlefield(state, catalog, sid, LeaveReason::sacrifice,
														end_triggers, "sacrificed (end step)",
														&watchers, &exile_snapshot);
			}
		}
		if (!sac_ids.empty() && !match_over(state))
		{
			run_state_based_actions_collect_triggers(state, catalog, end_triggers);
		}
		if (!end_triggers.empty() && !match_over(state))
		{
			enqueue_triggers(state, catalog, end_triggers);
		}
		if (!state.pending_triggers.empty() && !match_over(state))
		{
			flush_pending_triggers(state, catalog);
		}
		break;
	}
	case Phase::end:
		state.phase = Phase::cleanup;
		if (!needs_cleanup_discard(state))
		{
			finish_cleanup_and_start_next_turn(state, catalog);
		}
		else
		{
			state.priority_player = state.active_player;
		}
		break;
	case Phase::mulligan:
	case Phase::untap:
	case Phase::draw:
	case Phase::cleanup:
		return false;
	}
	if (state.phase != prev_phase)
	{
		emit_phase_event(state, state.phase);
	}
	record_pass();
	return true;
}
} // namespace manaclub::rules
