#include "rules/internal/match_internal.h"
#include "rules/compact_sort.h"
#include "rules/match.h"
#include <algorithm>
#include <array>
#include <utility>

namespace manaclub::rules
{
using namespace internal;

namespace internal
{
	void grant_emblem_with_event(MatchState& state, int controller, const EmblemDef& emblem,
								 int source_permanent_id);
} // namespace internal

namespace
{
	bool perm_has_self_exile_instead(const CardDef* pdef) noexcept
	{
		if (pdef == nullptr)
		{
			return false;
		}
		for (const ReplacementDef& rep : pdef->replacements)
		{
			if (rep.kind == ReplacementKind::exile_instead_of_graveyard && rep.self_only)
			{
				return true;
			}
		}
		return false;
	}

	int apply_token_replacements_impl(const MatchState& state, const CardCatalog& catalog,
									  int controller, int base_amount,
									  int source_permanent_id) noexcept
	{
		int amount = base_amount;
		if (amount <= 0)
		{
			return 0;
		}
		for (const Permanent& perm : state.battlefield)
		{
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef == nullptr)
			{
				continue;
			}
			for (const ReplacementDef& rep : pdef->replacements)
			{
				if (rep.kind != ReplacementKind::double_tokens)
				{
					continue;
				}
				if (rep.self_only &&
					(source_permanent_id <= 0 || perm.instance_id != source_permanent_id))
				{
					continue;
				}
				if (rep.controller_only && perm.controller != controller)
				{
					continue;
				}
				const int mult = (rep.amount >= 2) ? rep.amount : 2;
				const long long scaled =
					static_cast<long long>(amount) * static_cast<long long>(mult);
				amount = static_cast<int>(std::min<long long>(scaled, max_tokens_per_effect));
			}
		}
		return amount;
	}

	int compute_non_self_enters_with_plus_counters(const MatchState& state,
												   const CardCatalog& catalog, int controller,
												   const CardDef& def) noexcept
	{
		if (def.type != CardType::creature)
		{
			return 0;
		}
		int bonus = 0;
		for (const Permanent& other : state.battlefield)
		{
			std::optional<CardDef> odef_buf;
			const CardDef* odef = resolve_permanent_def(other, catalog, odef_buf);
			if (odef == nullptr)
			{
				continue;
			}
			for (const ReplacementDef& rep : odef->replacements)
			{
				if (rep.kind != ReplacementKind::enters_with_plus_counters || rep.self_only ||
					rep.amount <= 0)
				{
					continue;
				}
				if (!rep.controller_only || other.controller == controller)
				{
					bonus += rep.amount;
				}
			}
		}
		return bonus;
	}

	void consume_prevent_next_damage_from(Permanent& holder, int target_controller,
										  bool allow_self_only, int& remaining)
	{
		for (std::size_t i = 0; i < holder.replacements.size() && remaining > 0;)
		{
			ReplacementDef& rep = holder.replacements[i];
			if (rep.kind != ReplacementKind::prevent_next_damage || rep.amount <= 0)
			{
				++i;
				continue;
			}
			const bool scope_ok =
				allow_self_only ? true
								: (!rep.self_only && (!rep.controller_only ||
													  holder.controller == target_controller));
			if (!scope_ok)
			{
				++i;
				continue;
			}
			const int absorbed = std::min(remaining, rep.amount);
			remaining -= absorbed;
			rep.amount -= absorbed;
			if (rep.amount <= 0)
			{
				holder.replacements.erase(holder.replacements.begin() +
										  static_cast<std::ptrdiff_t>(i));
			}
			else
			{
				++i;
			}
		}
	}

	Permanent* enter_battlefield_impl(MatchState& state, const CardCatalog& catalog, int controller,
									  const CardDef& def, const EnterBattlefieldOptions& opts,
									  std::vector<TriggerSource>& out_triggers,
									  const bool* precomputed_enters_tapped,
									  const int* precomputed_other_plus_counters)
	{
		Permanent perm;
		perm.instance_id = state.next_instance_id++;
		perm.card_id = def.id;
		perm.controller = controller;
		perm.tapped =
			(precomputed_enters_tapped != nullptr)
				? *precomputed_enters_tapped
				: (opts.tapped || permanent_enters_tapped(state, catalog, controller, def));
		perm.summoning_sick = opts.summoning_sick;
		perm.is_token = opts.is_token;
		perm.attached_to = opts.attached_to;
		perm.sacrifice_at_end_step = opts.sacrifice_at_end_step;
		perm.transformed = opts.transformed;
		if (def.type == CardType::ally)
		{
			perm.loyalty_counters = std::max(0, def.starting_loyalty);
		}
		if (opts.grant_haste)
		{
			perm.temp_keywords.add(Keyword::haste);
		}
		if (opts.is_saga_entry)
		{
			perm.saga_lore_counters = 1;
			perm.saga_final_chapter_queued = false;
		}
		populate_replacement_state(perm, &def);

		// Evaluate enters_with_plus_counters BEFORE pushing/running SBAs so 0/0s survive.
		for (const ReplacementDef& rep : def.replacements)
		{
			if (rep.kind == ReplacementKind::enters_with_plus_counters && rep.self_only &&
				rep.amount > 0)
			{
				perm.plus_one_counters += rep.amount;
			}
		}
		perm.plus_one_counters +=
			(precomputed_other_plus_counters != nullptr)
				? *precomputed_other_plus_counters
				: compute_non_self_enters_with_plus_counters(state, catalog, controller, def);
		if (opts.bonus_plus_counters > 0)
		{
			perm.plus_one_counters += opts.bonus_plus_counters;
		}

		const int entered_id = perm.instance_id;
		const std::string entered_card_id = perm.card_id;
		const int entered_attached_to = perm.attached_to;
		state.battlefield.push_back(std::move(perm));
		if (state.record_events)
		{
			if (opts.is_token)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::zone_changed;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.player = controller;
				ev.card_id = entered_card_id;
				ev.perm_id = entered_id;
				ev.from_zone = MatchZone::none;
				ev.to_zone = MatchZone::battlefield;
				ev.zone_reason = ZoneChangeReason::token_spawn;
				emit_event(state, std::move(ev));
			}
			if (entered_attached_to > 0)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::attachment_changed;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.attachment_id = entered_id;
				ev.host_id = entered_attached_to;
				ev.attached = true;
				emit_event(state, std::move(ev));
			}
		}
		if (opts.count_summon)
		{
			++state.stats.total_creatures_summoned[static_cast<std::size_t>(controller)];
		}
		if (opts.emit_triggers)
		{
			if (def.type == CardType::land)
			{
				collect_land_enters_triggers(state, catalog, controller, entered_card_id,
											 entered_id, out_triggers);
			}
			else
			{
				out_triggers.push_back(TriggerSource{controller, entered_card_id, entered_id,
													 TriggerEvent::when_enters});
				if (def.type == CardType::creature)
				{
					collect_other_creature_enters_triggers(state, catalog, controller, entered_id,
														   out_triggers);
				}
			}
		}
		return &state.battlefield.back();
	}

	bool remove_permanent_from_battlefield_impl(
		MatchState& state, const CardCatalog& catalog, int perm_id, LeaveReason reason,
		std::vector<TriggerSource>& out_triggers, const char* log_suffix,
		const std::vector<TriggerSource>* precomputed_watchers,
		const std::array<bool, 2>* precomputed_exile_instead, bool skip_destroy_guards = false)
	{
		auto it = std::find_if(state.battlefield.begin(), state.battlefield.end(),
							   [perm_id](const Permanent& p) noexcept
							   { return p.instance_id == perm_id; });
		if (it == state.battlefield.end())
		{
			return false;
		}
		std::optional<CardDef> pdef_buf;
		const CardDef* pdef = resolve_permanent_def(*it, catalog, pdef_buf);
		const std::string name = (pdef != nullptr) ? pdef->name : it->card_id;
		const bool is_creature = (pdef != nullptr && pdef->type == CardType::creature);
		const KeywordFlags departing_keywords = effective_keywords(state, *it, catalog);
		if (reason == LeaveReason::destroy && !skip_destroy_guards)
		{
			if (departing_keywords.has(Keyword::indestructible))
			{
				append_log(state, name + " is indestructible");
				return false;
			}
			if (it->shield_counters > 0)
			{
				--it->shield_counters;
				append_log(state, name + " shield absorbs destruction");
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::replacement_applied;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.perm_id = it->instance_id;
					ev.player = it->controller;
					emit_event(state, std::move(ev));
				}
				return false;
			}
		}

		const int controller = it->controller;
		const int instance_id = it->instance_id;
		const bool is_token = it->is_token;
		const bool departing_transformed = it->transformed;
		const bool goes_to_gy = reason == LeaveReason::destroy ||
								reason == LeaveReason::sacrifice ||
								reason == LeaveReason::sba_toughness ||
								reason == LeaveReason::sba_saga || reason == LeaveReason::sba_aura ||
								reason == LeaveReason::sba_loyalty;
		const bool is_death_reason = reason == LeaveReason::destroy ||
									 reason == LeaveReason::sacrifice ||
									 reason == LeaveReason::sba_toughness;
		const bool exiled_instead =
			goes_to_gy &&
			((precomputed_exile_instead != nullptr)
				 ? ((*precomputed_exile_instead)[static_cast<std::size_t>(controller)] ||
					perm_has_self_exile_instead(pdef))
				 : should_exile_instead_of_graveyard(state, catalog, controller, instance_id));

		std::vector<TriggerSource> local_watchers;
		if (is_creature && is_death_reason && !exiled_instead && precomputed_watchers == nullptr)
		{
			collect_any_creature_dies_triggers(state, catalog, local_watchers);
		}

		if (log_suffix != nullptr && *log_suffix != '\0')
		{
			append_log(state, name + " " + log_suffix);
		}

		std::string card_id = std::move(it->card_id);
		MatchZone dest_zone = MatchZone::none;
		if (!is_token)
		{
			if (reason == LeaveReason::bounce)
			{
				state.players[static_cast<std::size_t>(controller)].hand.push_back(card_id);
				dest_zone = MatchZone::hand;
			}
			else if (reason == LeaveReason::exile)
			{
				state.players[static_cast<std::size_t>(controller)].exile.push_back(card_id);
				dest_zone = MatchZone::exile;
			}
			else if (goes_to_gy)
			{
				if (exiled_instead)
				{
					append_log(state,
							   card_label(catalog, card_id) + " exiled instead of graveyard");
					if (state.record_events)
					{
						MatchEvent rep_ev;
						rep_ev.kind = MatchEventKind::replacement_applied;
						rep_ev.turn_number = state.turn_number;
						rep_ev.phase = state.phase;
						rep_ev.replacement_kind = ReplacementKind::exile_instead_of_graveyard;
						rep_ev.perm_id = instance_id;
						rep_ev.player = controller;
						emit_event(state, std::move(rep_ev));
					}
					state.players[static_cast<std::size_t>(controller)].exile.push_back(card_id);
					dest_zone = MatchZone::exile;
				}
				else
				{
					push_graveyard_card(state, controller, card_id);
					dest_zone = MatchZone::graveyard;
				}
			}
		}
		if (state.record_events)
		{
			MatchEvent zev;
			zev.kind = MatchEventKind::zone_changed;
			zev.turn_number = state.turn_number;
			zev.phase = state.phase;
			zev.player = controller;
			zev.card_id = card_id;
			zev.perm_id = instance_id;
			zev.from_zone = MatchZone::battlefield;
			zev.to_zone = dest_zone;
			switch (reason)
			{
			case LeaveReason::bounce:
				zev.zone_reason = ZoneChangeReason::bounce;
				break;
			case LeaveReason::destroy:
				zev.zone_reason = ZoneChangeReason::destroy;
				break;
			case LeaveReason::sacrifice:
				zev.zone_reason = ZoneChangeReason::sacrifice;
				break;
			case LeaveReason::exile:
				zev.zone_reason = ZoneChangeReason::exile;
				break;
			case LeaveReason::sba_toughness:
			case LeaveReason::sba_saga:
			case LeaveReason::sba_aura:
			case LeaveReason::sba_loyalty:
				zev.zone_reason = ZoneChangeReason::sba;
				break;
			}
			emit_event(state, std::move(zev));
		}
		state.battlefield.erase(it);

		// Snapshot last-known keywords onto any in-flight triggers, stack items,
		// or choice continuations referencing the departing permanent.
		for (TriggerSource& pending_src : out_triggers)
		{
			if (pending_src.instance_id == instance_id)
			{
				pending_src.source_keywords = departing_keywords;
			}
		}
		for (PendingTrigger& pending : state.pending_triggers)
		{
			if (pending.source_permanent_id == instance_id)
			{
				pending.source_keywords = departing_keywords;
			}
		}
		for (StackItem& item : state.stack)
		{
			if (item.source_permanent_id == instance_id)
			{
				item.source_keywords = departing_keywords;
			}
		}
		if (PendingScry* scry = state.pending_scry();
			scry != nullptr && scry->after_source_permanent_id == instance_id)
		{
			scry->source_keywords = departing_keywords;
		}
		else if (PendingDiscard* discard = state.pending_discard();
				 discard != nullptr && discard->after_source_permanent_id == instance_id)
		{
			discard->source_keywords = departing_keywords;
		}
		else if (PendingSacrifice* sac = state.pending_sacrifice();
				 sac != nullptr && sac->after_source_permanent_id == instance_id)
		{
			sac->source_keywords = departing_keywords;
		}
		else if (PendingLandFetch* fetch = state.pending_land_fetch();
				 fetch != nullptr && fetch->after_source_permanent_id == instance_id)
		{
			fetch->source_keywords = departing_keywords;
		}

		// Emit departing triggers directly from back-face def when transformed,
		// because the permanent is already erased from battlefield by enqueue_triggers().
		const bool emit_back_face_triggers = (departing_transformed && pdef != nullptr);
		if (emit_back_face_triggers)
		{
			for (const TriggerDef& trig : pdef->triggers)
			{
				if (trig.event != TriggerEvent::when_leaves_battlefield || trig.effects.empty())
				{
					continue;
				}
				TriggerSource leaves_src;
				leaves_src.controller = controller;
				leaves_src.card_id = card_id;
				leaves_src.instance_id = instance_id;
				leaves_src.event = TriggerEvent::when_leaves_battlefield;
				leaves_src.synthetic_effect = trig.effects.front();
				if (trig.effects.size() > 1)
				{
					leaves_src.synthetic_extra_effects.assign(trig.effects.begin() + 1,
															  trig.effects.end());
				}
				leaves_src.synthetic_label = name;
				leaves_src.source_label = name;
				leaves_src.source_keywords = departing_keywords;
				out_triggers.push_back(std::move(leaves_src));
			}
		}
		else
		{
			// Always emit when_leaves_battlefield for the departing permanent.
			TriggerSource leaves_src;
			leaves_src.controller = controller;
			leaves_src.card_id = card_id;
			leaves_src.instance_id = instance_id;
			leaves_src.event = TriggerEvent::when_leaves_battlefield;
			leaves_src.source_keywords = departing_keywords;
			out_triggers.push_back(std::move(leaves_src));
		}

		// Emit when_dies and when_any_creature_dies only if not redirected to exile.
		if (is_creature && is_death_reason && !exiled_instead)
		{
			if (emit_back_face_triggers)
			{
				for (const TriggerDef& trig : pdef->triggers)
				{
					if (trig.event != TriggerEvent::when_dies || trig.effects.empty())
					{
						continue;
					}
					TriggerSource dies_src;
					dies_src.controller = controller;
					dies_src.card_id = card_id;
					dies_src.instance_id = instance_id;
					dies_src.event = TriggerEvent::when_dies;
					dies_src.synthetic_effect = trig.effects.front();
					if (trig.effects.size() > 1)
					{
						dies_src.synthetic_extra_effects.assign(trig.effects.begin() + 1,
																trig.effects.end());
					}
					dies_src.synthetic_label = name;
					dies_src.source_label = name;
					dies_src.source_keywords = departing_keywords;
					out_triggers.push_back(std::move(dies_src));
				}
			}
			else
			{
				TriggerSource dies_src;
				dies_src.controller = controller;
				dies_src.card_id = std::move(card_id);
				dies_src.instance_id = instance_id;
				dies_src.event = TriggerEvent::when_dies;
				dies_src.source_keywords = departing_keywords;
				out_triggers.push_back(std::move(dies_src));
			}
			const auto& watchers =
				(precomputed_watchers != nullptr) ? *precomputed_watchers : local_watchers;
			for (const TriggerSource& w : watchers)
			{
				out_triggers.push_back(w);
			}
		}
		return true;
	}

	struct DeferredSpellMove
	{
		bool active = false;
		std::string card_id{};
		int controller = 0;
		bool from_flashback = false;
		bool cast_back_face = false;
	};

	template <typename Choice>
	DeferredSpellMove extract_deferred_spell_move(Choice& choice) noexcept
	{
		DeferredSpellMove deferred;
		if (choice.defer_spell_move)
		{
			deferred.active = true;
			deferred.card_id = std::move(choice.deferred_spell_card_id);
			deferred.controller = choice.deferred_spell_controller;
			deferred.from_flashback = choice.deferred_spell_from_flashback;
			deferred.cast_back_face = choice.deferred_spell_cast_back_face;
			choice.defer_spell_move = false;
		}
		return deferred;
	}

	template <typename Choice>
	void copy_deferred_spell_move_to_choice(Choice& choice, DeferredSpellMove& deferred) noexcept
	{
		choice.defer_spell_move = true;
		choice.deferred_spell_card_id = std::move(deferred.card_id);
		choice.deferred_spell_controller = deferred.controller;
		choice.deferred_spell_from_flashback = deferred.from_flashback;
		choice.deferred_spell_cast_back_face = deferred.cast_back_face;
		deferred.active = false;
	}

	void apply_deferred_to_active_choice(MatchState& state, DeferredSpellMove& deferred) noexcept
	{
		if (!deferred.active)
		{
			return;
		}
		if (PendingScry* scry = state.pending_scry())
		{
			copy_deferred_spell_move_to_choice(*scry, deferred);
		}
		else if (PendingLandFetch* fetch = state.pending_land_fetch())
		{
			copy_deferred_spell_move_to_choice(*fetch, deferred);
		}
		else if (PendingDiscard* discard = state.pending_discard())
		{
			copy_deferred_spell_move_to_choice(*discard, deferred);
		}
		else if (PendingSacrifice* sac = state.pending_sacrifice())
		{
			copy_deferred_spell_move_to_choice(*sac, deferred);
		}
	}

	void execute_deferred_spell_move(MatchState& state, const CardCatalog& catalog,
									 DeferredSpellMove& deferred)
	{
		if (!deferred.active)
		{
			return;
		}
		deferred.active = false;
		if (deferred.card_id.empty() || (deferred.controller != 0 && deferred.controller != 1))
		{
			deferred.card_id.clear();
			return;
		}
		StackItem item;
		item.card_id = std::move(deferred.card_id);
		item.controller = deferred.controller;
		item.from_flashback = deferred.from_flashback;
		item.cast_back_face = deferred.cast_back_face;
		move_spell_to_post_stack_zone_move(state, catalog, item, true);
	}

	void finalize_after_effect_sequence_with_deferred(MatchState& state, const CardCatalog& catalog,
													  std::vector<TriggerSource>& triggers,
													  DeferredSpellMove* deferred_spell_move)
	{
		if (has_mid_resolution_choice(state))
		{
			if (deferred_spell_move != nullptr && deferred_spell_move->active)
			{
				apply_deferred_to_active_choice(state, *deferred_spell_move);
			}
			enqueue_triggers(state, catalog, triggers);
			return;
		}
		if (deferred_spell_move != nullptr && deferred_spell_move->active)
		{
			execute_deferred_spell_move(state, catalog, *deferred_spell_move);
		}
		if (state.pending_emblem.has_value())
		{
			PendingEmblem pending = std::move(*state.pending_emblem);
			state.pending_emblem.reset();
			internal::grant_emblem_with_event(state, pending.controller, pending.emblem,
											  pending.source_permanent_id);
		}
		run_state_based_actions_collect_triggers(state, catalog, triggers);
		enqueue_triggers(state, catalog, triggers);
		reconcile_pending_sacrifice_after_sba(state, catalog);
		if (!match_over(state) && !has_mid_resolution_choice(state) &&
			!state.pending_triggers.empty())
		{
			flush_pending_triggers(state, catalog);
		}
	}

	template <typename Choice>
	void attach_choice_continuation(Choice& choice, const std::vector<SpellEffect>& eff_list,
									std::size_t next_index, const EffectResolutionContext& ctx)
	{
		if (next_index < eff_list.size())
		{
			choice.after_effects.assign(eff_list.begin() + static_cast<std::ptrdiff_t>(next_index),
										eff_list.end());
		}
		else
		{
			choice.after_effects.clear();
		}
		choice.after_target = ctx.target;
		choice.after_secondary_target = ctx.secondary_target;
		choice.after_source_permanent_id = ctx.source_permanent_id;
		choice.after_source_label = ctx.source_label;
		choice.after_target_card_id = ctx.target_card_id;
		choice.source_card_id = (!ctx.is_emblem_source && ctx.source_def != nullptr)
									? ctx.source_def->id
									: std::string{};
		choice.is_spell = ctx.is_spell;
		choice.source_keywords = ctx.source_keywords;
	}

	template <typename Choice>
	EffectResolutionContext make_resumed_context(const MatchState& state,
												 const CardCatalog& catalog, int controller,
												 const Choice& completed,
												 std::optional<CardDef>& src_def_buf)
	{
		EffectResolutionContext ctx;
		ctx.controller = controller;
		ctx.target = completed.after_target;
		ctx.secondary_target = completed.after_secondary_target;
		ctx.source_permanent_id = completed.after_source_permanent_id;
		ctx.source_label = completed.after_source_label;
		ctx.target_card_id = completed.after_target_card_id;
		ctx.is_spell = completed.is_spell;
		ctx.skip_initial_target_check = true;
		ctx.source_keywords = completed.source_keywords;
		ctx.is_emblem_source = completed.source_card_id.empty() &&
							   completed.after_source_permanent_id == 0 && !completed.is_spell;
		if (ctx.source_permanent_id > 0)
		{
			if (const Permanent* src_perm = find_permanent(state, ctx.source_permanent_id))
			{
				ctx.source_def = resolve_permanent_def(*src_perm, catalog, src_def_buf);
			}
		}
		if (ctx.source_def == nullptr && !completed.source_card_id.empty())
		{
			ctx.source_def = catalog.find(completed.source_card_id);
		}
		return ctx;
	}

	KeywordFlags resolve_source_keywords(const MatchState& state, const CardCatalog& catalog,
										 int source_permanent_id, const CardDef* source_def,
										 KeywordFlags source_keywords) noexcept
	{
		if (source_permanent_id > 0)
		{
			if (const Permanent* src_perm = find_permanent(state, source_permanent_id))
			{
				return effective_keywords(state, *src_perm, catalog);
			}
		}
		if (!source_keywords.empty())
		{
			return source_keywords;
		}
		return (source_def != nullptr) ? source_def->keywords : KeywordFlags{};
	}

	std::string pending_trigger_label(const MatchState& state, const CardCatalog& catalog,
									  const PendingTrigger& trigger)
	{
		if (!trigger.source_label.empty())
		{
			return trigger.source_label;
		}
		if (trigger.is_emblem_source)
		{
			return trigger_source_label(state, catalog, trigger.controller, trigger.source_card_id);
		}
		if (trigger.source_permanent_id > 0)
		{
			return card_label(catalog, trigger.source_card_id);
		}
		return trigger_source_label(state, catalog, trigger.controller, trigger.source_card_id);
	}

	void sort_pending_triggers_apnap(MatchState& state)
	{
		if (state.pending_trigger_target() != nullptr || state.pending_triggers.size() <= 1)
		{
			return;
		}
		// Re-sort all accumulated triggers in APNAP order so pre-choice,
		// intra-choice, and post-choice triggers enter the stack together
		// per CR 603.3b without disturbing an active PendingTriggerTarget.
		// For the same source permanent, order Saga chapter triggers after
		// non-Saga triggers so Chapter I sits on top of the LIFO stack,
		// matching resolve_top_stack_item() in rules/match_stack.cpp.
		const int active = state.active_player;
		compact_stable_sort(state.pending_triggers.begin(), state.pending_triggers.end(),
							[active](const PendingTrigger& a, const PendingTrigger& b) noexcept
							{
								const int group_a = (a.controller == active) ? 0 : 1;
								const int group_b = (b.controller == active) ? 0 : 1;
								if (group_a != group_b)
								{
									return group_a < group_b;
								}
								if (a.source_permanent_id != b.source_permanent_id)
								{
									return a.source_permanent_id < b.source_permanent_id;
								}
								const int saga_a = (a.saga_chapter > 0) ? 1 : 0;
								const int saga_b = (b.saga_chapter > 0) ? 1 : 0;
								return saga_a < saga_b;
							});
	}

	void queue_entering_saga_chapter_1(MatchState& state, const CardDef& def, int controller,
									   const Permanent& perm_copy, int entered_max_ch)
	{
		if (match_over(state))
		{
			return;
		}
		const SagaChapterDef* ch1 = find_saga_chapter(def, 1);
		if (ch1 == nullptr)
		{
			return;
		}
		if (state.triggers_queued_this_turn < max_triggers_per_turn)
		{
			clear_all_undo_state(state);
			++state.triggers_queued_this_turn;
			append_log(state, player_label(controller) + " saga chapter 1: " + def.name);
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::trigger_queued;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.player = controller;
				ev.source_permanent_id = perm_copy.instance_id;
				ev.source_card_id = def.id;
				ev.saga_chapter = 1;
				emit_event(state, std::move(ev));
			}
			state.pending_triggers.push_back(make_saga_pending_trigger(perm_copy, *ch1));
			if (1 >= entered_max_ch)
			{
				if (Permanent* live = find_permanent(state, perm_copy.instance_id))
				{
					live->saga_final_chapter_queued = true;
				}
			}
			sort_pending_triggers_apnap(state);
		}
		else if (Permanent* live = find_permanent(state, perm_copy.instance_id))
		{
			append_log(state, "Trigger cap reached for turn");
			live->saga_lore_counters = 0;
			live->saga_final_chapter_queued = false;
		}
	}
} // namespace

namespace internal
{
	void collect_emblem_triggers_for_player(const MatchState& state, int player, TriggerEvent event,
											std::vector<TriggerSource>& out_triggers)
	{
		if (player < 0 || player > 1)
		{
			return;
		}
		const auto& emblems =
			state.config.overrides.sides[static_cast<std::size_t>(player)].emblems;
		for (const EmblemDef& emblem : emblems)
		{
			const std::string emblem_id = emblem.id.empty() ? std::string("emblem") : emblem.id;
			const std::string emblem_label = emblem.label.empty() ? emblem_id : emblem.label;
			for (const TriggerDef& trig : emblem.triggers)
			{
				if (trig.event != event)
				{
					continue;
				}
				if (trig.effects.empty())
				{
					continue;
				}
				TriggerSource src;
				src.controller = player;
				src.card_id = emblem_id;
				src.instance_id = 0;
				src.event = event;
				src.synthetic_effect = trig.effects.front();
				if (trig.effects.size() > 1)
				{
					src.synthetic_extra_effects.assign(trig.effects.begin() + 1,
													   trig.effects.end());
				}
				src.synthetic_label = emblem_label;
				src.is_emblem_source = true;
				src.source_label = emblem_label;
				out_triggers.push_back(std::move(src));
			}
		}
	}

	void collect_emblem_triggers_any_creature_dies(const MatchState& state,
												   std::vector<TriggerSource>& out_triggers)
	{
		collect_emblem_triggers_for_player(state, 0, TriggerEvent::when_any_creature_dies,
										   out_triggers);
		collect_emblem_triggers_for_player(state, 1, TriggerEvent::when_any_creature_dies,
										   out_triggers);
	}

	bool should_exile_instead_of_graveyard(const MatchState& state, const CardCatalog& catalog,
										   int owner, int departing_perm_id) noexcept
	{
		for (const Permanent& perm : state.battlefield)
		{
			const bool is_self = (departing_perm_id > 0 && perm.instance_id == departing_perm_id);
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef == nullptr)
			{
				continue;
			}
			for (const ReplacementDef& rep : pdef->replacements)
			{
				if (rep.kind != ReplacementKind::exile_instead_of_graveyard)
				{
					continue;
				}
				if (rep.self_only)
				{
					if (is_self)
					{
						return true;
					}
					continue;
				}
				if (!rep.controller_only || perm.controller == owner)
				{
					return true;
				}
			}
		}
		return false;
	}

	bool move_card_to_graveyard(MatchState& state, const CardCatalog& catalog, int owner,
								std::string card_id, int departing_perm_id)
	{
		if (should_exile_instead_of_graveyard(state, catalog, owner, departing_perm_id))
		{
			append_log(state, card_label(catalog, card_id) + " exiled instead of graveyard");
			if (state.record_events)
			{
				MatchEvent rep_ev;
				rep_ev.kind = MatchEventKind::replacement_applied;
				rep_ev.turn_number = state.turn_number;
				rep_ev.phase = state.phase;
				rep_ev.replacement_kind = ReplacementKind::exile_instead_of_graveyard;
				rep_ev.perm_id = departing_perm_id;
				rep_ev.player = owner;
				emit_event(state, std::move(rep_ev));
			}
			state.players[static_cast<std::size_t>(owner)].exile.push_back(std::move(card_id));
			return true;
		}
		push_graveyard_card(state, owner, std::move(card_id));
		return false;
	}

	int apply_token_replacements(const MatchState& state, const CardCatalog& catalog,
								 int controller, int base_amount) noexcept
	{
		return apply_token_replacements_impl(state, catalog, controller, base_amount, 0);
	}

	Permanent* enter_battlefield(MatchState& state, const CardCatalog& catalog, int controller,
								 const CardDef& def, const EnterBattlefieldOptions& opts,
								 std::vector<TriggerSource>& out_triggers)
	{
		return enter_battlefield_impl(state, catalog, controller, def, opts, out_triggers, nullptr,
									  nullptr);
	}

	int apply_non_shield_damage_prevention(MatchState& state, const CardCatalog& catalog,
										   int target_perm_id, int amount,
										   const CardDef* source_def, bool is_combat_damage)
	{
		if (amount <= 0)
		{
			return 0;
		}
		if (is_combat_damage && state.combat.prevent_combat_damage)
		{
			return 0;
		}
		Permanent* perm = find_permanent(state, target_perm_id);
		if (perm == nullptr)
		{
			return 0;
		}
		const EffectiveStats stats = effective_stats(state, *perm, catalog);
		if (source_matches_protection(stats.protection_colors, source_def))
		{
			append_log(state, card_label(catalog, perm->card_id) + " protected from damage");
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::damage_dealt;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.target_kind = TargetKind::permanent;
				ev.target_id = target_perm_id;
				ev.amount = 0;
				ev.source_card_id = (source_def != nullptr) ? source_def->id : std::string{};
				ev.is_combat = is_combat_damage;
				ev.prevented_by_protection = true;
				emit_event(state, std::move(ev));
			}
			return 0;
		}

		int remaining = amount;
		const int target_controller = perm->controller;
		consume_prevent_next_damage_from(*perm, target_controller, true, remaining);
		if (remaining > 0)
		{
			for (Permanent& other : state.battlefield)
			{
				if (other.instance_id == target_perm_id)
				{
					continue;
				}
				consume_prevent_next_damage_from(other, target_controller, false, remaining);
				if (remaining <= 0)
				{
					break;
				}
			}
		}
		return remaining;
	}

	DamageResult apply_damage_to_player(MatchState& state, int target_player, int dealer_player,
										int amount, bool is_combat_damage)
	{
		if (amount <= 0 || target_player < 0 || target_player > 1)
		{
			return {};
		}
		if (is_combat_damage && state.combat.prevent_combat_damage)
		{
			return DamageResult{0, true, false};
		}
		int remaining = amount;
		for (Permanent& holder : state.battlefield)
		{
			consume_prevent_next_damage_from(holder, target_player, false, remaining);
			if (remaining <= 0)
			{
				return DamageResult{0, true, false};
			}
		}
		const int new_life =
			(state.players[static_cast<std::size_t>(target_player)].life -= remaining);
		if (dealer_player == 0 || dealer_player == 1)
		{
			state.stats.total_damage_dealt[static_cast<std::size_t>(dealer_player)] += remaining;
		}
		if (state.record_events)
		{
			MatchEvent dev;
			dev.kind = MatchEventKind::damage_dealt;
			dev.turn_number = state.turn_number;
			dev.phase = state.phase;
			dev.target_kind = TargetKind::player;
			dev.target_id = target_player;
			dev.amount = remaining;
			dev.is_combat = is_combat_damage;
			dev.is_lethal = (new_life <= 0);
			emit_event(state, std::move(dev));

			MatchEvent lev;
			lev.kind = MatchEventKind::life_changed;
			lev.turn_number = state.turn_number;
			lev.phase = state.phase;
			lev.player = target_player;
			lev.delta = -remaining;
			lev.new_life = new_life;
			lev.life_cause =
				is_combat_damage ? LifeChangeCause::combat : LifeChangeCause::spell_ability;
			emit_event(state, std::move(lev));
		}
		return DamageResult{remaining, false, false};
	}

	DamageResult apply_damage_to_permanent(MatchState& state, const CardCatalog& catalog,
										   int target_perm_id, int dealer_player, int amount,
										   const CardDef* source_def, bool is_deathtouch,
										   bool is_combat_damage)
	{
		if (amount <= 0)
		{
			return {};
		}
		const int after_prev = apply_non_shield_damage_prevention(
			state, catalog, target_perm_id, amount, source_def, is_combat_damage);
		if (after_prev <= 0)
		{
			return DamageResult{0, true, false};
		}
		Permanent* perm = find_permanent(state, target_perm_id);
		if (perm == nullptr)
		{
			return {};
		}
		std::optional<CardDef> target_def_buf;
		const CardDef* target_def = resolve_permanent_def(*perm, catalog, target_def_buf);
		if (target_def != nullptr && target_def->type == CardType::ally)
		{
			const int actual_loss = std::min(perm->loyalty_counters, after_prev);
			perm->loyalty_counters -= actual_loss;
			if (dealer_player == 0 || dealer_player == 1)
			{
				state.stats.total_damage_dealt[static_cast<std::size_t>(dealer_player)] +=
					after_prev;
			}
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::damage_dealt;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.target_kind = TargetKind::permanent;
				ev.target_id = target_perm_id;
				ev.amount = after_prev;
				ev.source_card_id = (source_def != nullptr) ? source_def->id : std::string{};
				ev.is_combat = is_combat_damage;
				ev.is_lethal = (perm->loyalty_counters <= 0);
				emit_event(state, std::move(ev));

				if (actual_loss > 0)
				{
					MatchEvent cev;
					cev.kind = MatchEventKind::counter_changed;
					cev.turn_number = state.turn_number;
					cev.phase = state.phase;
					cev.perm_id = target_perm_id;
					cev.delta = -actual_loss;
					emit_event(state, std::move(cev));
				}
			}
			return DamageResult{after_prev, false, false};
		}
		if (target_def != nullptr && target_def->type == CardType::creature &&
			perm->shield_counters > 0)
		{
			const EffectiveStats stats = effective_stats(state, *perm, catalog);
			if (!stats.keywords.has(Keyword::indestructible) &&
				(is_deathtouch || perm->damage + after_prev >= stats.toughness))
			{
				--perm->shield_counters;
				append_log(state, target_def->name + " shield absorbs damage");
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::damage_dealt;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.target_kind = TargetKind::permanent;
					ev.target_id = target_perm_id;
					ev.amount = 0;
					ev.source_card_id = (source_def != nullptr) ? source_def->id : std::string{};
					ev.is_combat = is_combat_damage;
					ev.prevented_by_shield = true;
					emit_event(state, std::move(ev));
				}
				return DamageResult{0, true, true};
			}
		}
		perm->damage += after_prev;
		if (is_deathtouch)
		{
			perm->dealt_deathtouch_damage = true;
		}
		if (dealer_player == 0 || dealer_player == 1)
		{
			state.stats.total_damage_dealt[static_cast<std::size_t>(dealer_player)] += after_prev;
		}
		if (state.record_events)
		{
			const bool lethal =
				is_deathtouch || (target_def != nullptr &&
								  perm->damage >= effective_toughness(state, *perm, catalog));
			MatchEvent ev;
			ev.kind = MatchEventKind::damage_dealt;
			ev.turn_number = state.turn_number;
			ev.phase = state.phase;
			ev.target_kind = TargetKind::permanent;
			ev.target_id = target_perm_id;
			ev.amount = after_prev;
			ev.source_card_id = (source_def != nullptr) ? source_def->id : std::string{};
			ev.is_combat = is_combat_damage;
			ev.is_lethal = lethal;
			emit_event(state, std::move(ev));
		}
		return DamageResult{after_prev, false, false};
	}

	void grant_emblem_with_event(MatchState& state, int controller, const EmblemDef& emblem,
								 int source_permanent_id)
	{
		if (controller != 0 && controller != 1)
		{
			return;
		}
		state.config.overrides.sides[static_cast<std::size_t>(controller)].emblems.push_back(
			emblem);
		const std::string emb_label = emblem.label.empty() ? emblem.id : emblem.label;
		append_log(state, player_label(controller) + " gets emblem: " + emb_label);
		if (state.record_events)
		{
			MatchEvent ev;
			ev.kind = MatchEventKind::zone_changed;
			ev.turn_number = state.turn_number;
			ev.phase = state.phase;
			ev.player = controller;
			ev.source_permanent_id = source_permanent_id;
			ev.card_id = emblem.id;
			ev.from_zone = MatchZone::none;
			ev.to_zone = MatchZone::none;
			ev.zone_reason = ZoneChangeReason::token_spawn;
			emit_event(state, std::move(ev));
		}
	}

	std::array<bool, 2> snapshot_non_self_exile_instead(const MatchState& state,
														const CardCatalog& catalog) noexcept
	{
		std::array<bool, 2> exiled{false, false};
		for (const Permanent& perm : state.battlefield)
		{
			std::optional<CardDef> pdef_buf;
			const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
			if (pdef == nullptr)
			{
				continue;
			}
			for (const ReplacementDef& rep : pdef->replacements)
			{
				if (rep.kind != ReplacementKind::exile_instead_of_graveyard || rep.self_only)
				{
					continue;
				}
				if (!rep.controller_only)
				{
					exiled[0] = true;
					exiled[1] = true;
					return exiled;
				}
				if (perm.controller == 0 || perm.controller == 1)
				{
					exiled[static_cast<std::size_t>(perm.controller)] = true;
				}
			}
		}
		return exiled;
	}

	bool remove_permanent_from_battlefield(MatchState& state, const CardCatalog& catalog,
										   int perm_id, LeaveReason reason,
										   std::vector<TriggerSource>& out_triggers,
										   const char* log_suffix,
										   const std::vector<TriggerSource>* precomputed_watchers)
	{
		return remove_permanent_from_battlefield_impl(state, catalog, perm_id, reason, out_triggers,
													  log_suffix, precomputed_watchers, nullptr);
	}

	bool remove_permanent_from_battlefield(MatchState& state, const CardCatalog& catalog,
										   int perm_id, LeaveReason reason,
										   std::vector<TriggerSource>& out_triggers,
										   const char* log_suffix,
										   const std::vector<TriggerSource>* precomputed_watchers,
										   const std::array<bool, 2>* precomputed_exile_instead)
	{
		return remove_permanent_from_battlefield_impl(state, catalog, perm_id, reason, out_triggers,
													  log_suffix, precomputed_watchers,
													  precomputed_exile_instead);
	}

	void collect_event_triggers_for_player(const MatchState& state, const CardCatalog& catalog,
										   int player, TriggerEvent event,
										   std::vector<TriggerSource>& out_triggers)
	{
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def == nullptr)
			{
				continue;
			}
			for (const TriggerDef& trig : def->triggers)
			{
				if (trig.event == event)
				{
					out_triggers.push_back(
						TriggerSource{perm.controller, perm.card_id, perm.instance_id, event});
					break;
				}
			}
		}
		collect_emblem_triggers_for_player(state, player, event, out_triggers);
	}

	void collect_any_creature_dies_triggers(const MatchState& state, const CardCatalog& catalog,
											std::vector<TriggerSource>& out_triggers)
	{
		for (const Permanent& perm : state.battlefield)
		{
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def == nullptr)
			{
				continue;
			}
			for (const TriggerDef& trig : def->triggers)
			{
				if (trig.event == TriggerEvent::when_any_creature_dies)
				{
					TriggerSource src;
					src.controller = perm.controller;
					src.card_id = perm.card_id;
					src.instance_id = perm.instance_id;
					src.event = TriggerEvent::when_any_creature_dies;
					src.source_keywords = effective_keywords(state, perm, catalog);
					out_triggers.push_back(std::move(src));
					break;
				}
			}
		}
		collect_emblem_triggers_any_creature_dies(state, out_triggers);
	}

	void collect_other_creature_enters_triggers(const MatchState& state, const CardCatalog& catalog,
												int controller, int entered_instance_id,
												std::vector<TriggerSource>& out_triggers)
	{
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != controller || perm.instance_id == entered_instance_id)
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = resolve_permanent_def(perm, catalog, def_buf);
			if (def == nullptr)
			{
				continue;
			}
			for (const TriggerDef& trig : def->triggers)
			{
				if (trig.event == TriggerEvent::when_other_creature_enters)
				{
					out_triggers.push_back(TriggerSource{perm.controller, perm.card_id,
														 perm.instance_id,
														 TriggerEvent::when_other_creature_enters});
					break;
				}
			}
		}
		collect_emblem_triggers_for_player(state, controller,
										   TriggerEvent::when_other_creature_enters, out_triggers);
	}

	void collect_land_enters_triggers(const MatchState& state, const CardCatalog& catalog,
									  int controller, const std::string& land_card_id,
									  int land_instance_id,
									  std::vector<TriggerSource>& out_triggers)
	{
		if (const CardDef* land_def = catalog.find(land_card_id))
		{
			for (const TriggerDef& trig : land_def->triggers)
			{
				if (trig.event == TriggerEvent::when_enters)
				{
					out_triggers.push_back(TriggerSource{controller, land_card_id, land_instance_id,
														 TriggerEvent::when_enters});
					break;
				}
			}
		}
		collect_event_triggers_for_player(state, catalog, controller,
										  TriggerEvent::when_land_enters, out_triggers);
	}

	const SpellEffect* pending_trigger_target_effect(const PendingTrigger& trigger) noexcept
	{
		if (effect_requires_target(trigger.effect))
		{
			return &trigger.effect;
		}
		for (const SpellEffect& extra : trigger.extra_effects)
		{
			if (effect_requires_target(extra))
			{
				return &extra;
			}
		}
		return nullptr;
	}

	void emit_post_blocker_triggers(MatchState& state, const CardCatalog& catalog)
	{
		std::vector<TriggerSource> block_triggers;
		for (const BlockAssignment& block : state.combat.blocks)
		{
			if (const Permanent* blk = find_permanent(state, block.blocker_id))
			{
				block_triggers.push_back(TriggerSource{
					blk->controller, blk->card_id, blk->instance_id, TriggerEvent::when_blocks});
			}
		}
		for (const int attacker_id : state.combat.blocked_attackers)
		{
			if (const Permanent* atk = find_permanent(state, attacker_id))
			{
				block_triggers.push_back(TriggerSource{atk->controller, atk->card_id,
													   atk->instance_id,
													   TriggerEvent::when_becomes_blocked});
			}
		}
		if (!block_triggers.empty())
		{
			enqueue_triggers(state, catalog, block_triggers);
			flush_pending_triggers(state, catalog);
		}
	}

	void grant_life(MatchState& state, const CardCatalog& catalog, int player, int amount,
					std::vector<TriggerSource>& out_triggers)
	{
		if (amount <= 0 || player < 0 || player > 1)
		{
			return;
		}
		if (lifegain_prevented(state, catalog, player))
		{
			append_log(state, player_label(player) + " lifegain prevented");
			return;
		}
		const int new_life = (state.players[static_cast<std::size_t>(player)].life += amount);
		if (state.record_events)
		{
			MatchEvent ev;
			ev.kind = MatchEventKind::life_changed;
			ev.turn_number = state.turn_number;
			ev.phase = state.phase;
			ev.player = player;
			ev.delta = amount;
			ev.new_life = new_life;
			ev.life_cause = LifeChangeCause::spell_ability;
			emit_event(state, std::move(ev));
		}
		collect_event_triggers_for_player(state, catalog, player, TriggerEvent::when_gains_life,
										  out_triggers);
	}

	void enqueue_triggers(MatchState& state, const CardCatalog& catalog,
						  const std::vector<TriggerSource>& sources)
	{
		if (sources.empty() || match_over(state))
		{
			return;
		}

		std::vector<PendingTrigger> collected;
		for (const TriggerSource& src : sources)
		{
			if (src.synthetic_effect.has_value())
			{
				PendingTrigger pending;
				pending.controller = src.controller;
				pending.source_card_id = src.card_id;
				pending.source_permanent_id = src.instance_id;
				pending.event = src.event;
				pending.effect = *src.synthetic_effect;
				pending.extra_effects = src.synthetic_extra_effects;
				pending.source_keywords = src.source_keywords;
				pending.is_emblem_source = src.is_emblem_source;
				pending.source_label =
					!src.source_label.empty() ? src.source_label : src.synthetic_label;
				collected.push_back(std::move(pending));
				continue;
			}
			if (src.is_emblem_source)
			{
				continue;
			}
			std::optional<CardDef> def_buf;
			const CardDef* def = nullptr;
			if (src.instance_id > 0)
			{
				if (const Permanent* sp = find_permanent(state, src.instance_id))
				{
					def = resolve_permanent_def(*sp, catalog, def_buf);
				}
			}
			if (def == nullptr)
			{
				def = catalog.find(src.card_id);
			}
			if (def == nullptr)
			{
				continue;
			}
			for (const TriggerDef& trig : def->triggers)
			{
				if (trig.event == src.event)
				{
					if (trig.effects.empty())
					{
						continue;
					}
					PendingTrigger pending;
					pending.controller = src.controller;
					pending.source_card_id = src.card_id;
					pending.source_permanent_id = src.instance_id;
					pending.event = trig.event;
					pending.effect = trig.effects.front();
					if (trig.effects.size() > 1)
					{
						pending.extra_effects.assign(trig.effects.begin() + 1, trig.effects.end());
					}
					pending.source_keywords = src.source_keywords;
					pending.is_emblem_source = src.is_emblem_source;
					pending.source_label = src.source_label;
					collected.push_back(std::move(pending));
				}
			}
		}

		if (collected.empty())
		{
			return;
		}

		clear_all_undo_state(state);

		// Sort in APNAP order: active player's triggers first, non-active
		// player's triggers second, preserving instance_id and trigger
		// declaration order within each player.
		const int active = state.active_player;
		compact_stable_sort(collected.begin(), collected.end(),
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

		for (PendingTrigger& pending : collected)
		{
			if (state.triggers_queued_this_turn >= max_triggers_per_turn)
			{
				append_log(state, "Trigger cap reached for turn");
				break;
			}
			++state.triggers_queued_this_turn;
			append_log(state, player_label(pending.controller) + " trigger queued: " +
								  pending_trigger_label(state, catalog, pending));
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::trigger_queued;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.player = pending.controller;
				ev.source_permanent_id = pending.source_permanent_id;
				ev.source_card_id = pending.source_card_id;
				ev.trigger_event = pending.event;
				ev.saga_chapter = pending.saga_chapter;
				emit_event(state, std::move(ev));
			}
			state.pending_triggers.push_back(std::move(pending));
		}

		sort_pending_triggers_apnap(state);
	}

	bool has_mid_resolution_choice(const MatchState& state) noexcept
	{
		return state.has_pending_choice() && state.pending_trigger_target() == nullptr;
	}

	void reconcile_pending_sacrifice_after_sba(MatchState& state, const CardCatalog& catalog)
	{
		while (PendingSacrifice* post_sac = state.pending_sacrifice())
		{
			if (!match_over(state) && post_sac->remaining > 0 &&
				needs_forced_sacrifice(state, catalog))
			{
				break;
			}
			PendingSacrifice completed = std::move(*post_sac);
			DeferredSpellMove deferred = extract_deferred_spell_move(completed);
			state.clear_pending_choice();
			std::vector<TriggerSource> after_triggers;
			if (!match_over(state) && !completed.after_effects.empty() &&
				(completed.player == 0 || completed.player == 1))
			{
				// PendingSacrifice is created by opponent_sacrifices, so the
				// effect controller is 1 - completed.player.
				std::optional<CardDef> src_def_buf;
				const EffectResolutionContext ctx = make_resumed_context(
					state, catalog, 1 - completed.player, completed, src_def_buf);
				(void)resolve_effect_sequence(state, catalog, completed.after_effects, ctx,
											  after_triggers);
			}
			if (has_mid_resolution_choice(state))
			{
				if (deferred.active)
				{
					apply_deferred_to_active_choice(state, deferred);
				}
				enqueue_triggers(state, catalog, after_triggers);
			}
			else
			{
				if (deferred.active)
				{
					execute_deferred_spell_move(state, catalog, deferred);
				}
				if (state.pending_emblem.has_value())
				{
					PendingEmblem pending = std::move(*state.pending_emblem);
					state.pending_emblem.reset();
					internal::grant_emblem_with_event(state, pending.controller, pending.emblem,
													  pending.source_permanent_id);
				}
				run_state_based_actions_collect_triggers(state, catalog, after_triggers);
				enqueue_triggers(state, catalog, after_triggers);
			}
		}
	}

	void finalize_after_effect_sequence(MatchState& state, const CardCatalog& catalog,
										std::vector<TriggerSource>& triggers)
	{
		finalize_after_effect_sequence_with_deferred(state, catalog, triggers, nullptr);
	}

	void flush_pending_triggers(MatchState& state, const CardCatalog& catalog, bool pushed_any)
	{
		if (has_mid_resolution_choice(state))
		{
			return;
		}
		while (!match_over(state) && !state.pending_triggers.empty())
		{
			const PendingTrigger& front = state.pending_triggers.front();
			if (pending_trigger_target_effect(front) == nullptr)
			{
				StackItem item;
				item.stack_id = state.next_stack_id++;
				item.card_id = front.source_card_id;
				item.controller = front.controller;
				item.target = {};
				item.kind = StackItemKind::triggered_ability;
				item.trigger_event = front.event;
				item.trigger_effect = front.effect;
				item.source_permanent_id = front.source_permanent_id;
				item.saga_chapter = front.saga_chapter;
				item.extra_effects = front.extra_effects;
				item.source_keywords = front.source_keywords;
				item.is_emblem_source = front.is_emblem_source;
				item.source_label = front.source_label;
				if (item.saga_chapter > 0)
				{
					++state.stats.total_saga_chapters[static_cast<std::size_t>(item.controller)];
				}
				if (state.record_events)
				{
					MatchEvent sev;
					sev.kind = MatchEventKind::stack_pushed;
					sev.turn_number = state.turn_number;
					sev.phase = state.phase;
					sev.stack_id = item.stack_id;
					sev.stack_kind = item.kind;
					sev.player = item.controller;
					sev.card_id = item.card_id;
					sev.source_permanent_id = item.source_permanent_id;
					sev.saga_chapter = item.saga_chapter;
					emit_event(state, std::move(sev));
				}
				state.stack.push_back(std::move(item));
				state.pending_triggers.erase(state.pending_triggers.begin());
				pushed_any = true;
				continue;
			}

			const std::vector<Target> legal =
				legal_targets_for_pending_trigger(state, catalog, front);
			if (legal.empty())
			{
				append_log(state, "Trigger skipped (no legal targets): " +
									  pending_trigger_label(state, catalog, front));
				state.pending_triggers.erase(state.pending_triggers.begin());
				continue;
			}

			// Wait for front.controller to choose a target without clobbering
			// an already-active scry, discard, sacrifice, or land-fetch choice.
			if (!state.has_pending_choice() || state.pending_trigger_target() != nullptr)
			{
				state.set_pending_choice(PendingTriggerTarget{front.controller, 0});
			}
			break;
		}

		if (state.pending_triggers.empty() && state.pending_trigger_target() != nullptr)
		{
			state.clear_pending_choice();
		}
		if (state.pending_triggers.empty() && pushed_any && !match_over(state))
		{
			state.consecutive_passes = 0;
		}
	}

	static void execute_effect_impl(MatchState& state, const CardCatalog& catalog, int controller,
									const SpellEffect& effect, const Target& target,
									int source_permanent_id, const std::string& source_label,
									std::vector<TriggerSource>& out_triggers,
									const std::string& target_card_id,
									const Target& secondary_target, const CardDef* source_def,
									KeywordFlags source_keywords, int resolving_stack_id = 0)
	{
		std::optional<CardDef> src_def_buf;
		if (source_def == nullptr && source_permanent_id > 0)
		{
			if (const Permanent* src_perm = find_permanent(state, source_permanent_id))
			{
				source_def = resolve_permanent_def(*src_perm, catalog, src_def_buf);
			}
		}
		switch (effect.kind)
		{
		case EffectKind::none:
			break;
		case EffectKind::prevent_combat_damage:
			state.combat.prevent_combat_damage = true;
			append_log(state, source_label + " prevents all combat damage this turn");
			break;
		case EffectKind::transform_permanent:
		{
			const int target_perm_id = (effect.target == EffectTarget::self ||
										target.kind != TargetKind::permanent)
										   ? source_permanent_id
										   : target.id;
			if (target_perm_id <= 0)
			{
				break;
			}
			Permanent* perm = find_permanent(state, target_perm_id);
			if (perm == nullptr)
			{
				break;
			}
			const CardDef* base_def = catalog.find(perm->card_id);
			if (base_def == nullptr || base_def->multi_face_kind != MultiFaceKind::transform_dfc ||
				!base_def->back_face.has_value())
			{
				break;
			}
			perm->transformed = !perm->transformed;
			const std::string new_name =
				perm->transformed ? base_def->back_face->name : base_def->name;
			if (perm->transformed && base_def->back_face->type == CardType::ally &&
				perm->loyalty_counters == 0 && base_def->back_face->starting_loyalty > 0)
			{
				perm->loyalty_counters = base_def->back_face->starting_loyalty;
			}
			if (state.record_events)
			{
				MatchEvent ev;
				ev.kind = MatchEventKind::permanent_transformed;
				ev.turn_number = state.turn_number;
				ev.phase = state.phase;
				ev.player = perm->controller;
				ev.perm_id = perm->instance_id;
				ev.card_id = perm->card_id;
				emit_event(state, std::move(ev));
			}
			append_log(state, source_label + " transforms into " + new_name);
			break;
		}
		case EffectKind::deal_damage:
		{
			const KeywordFlags src_kw = resolve_source_keywords(state, catalog, source_permanent_id,
																source_def, source_keywords);
			const bool has_deathtouch = src_kw.has(Keyword::deathtouch);
			const bool has_lifelink = src_kw.has(Keyword::lifelink);
			if (target.kind == TargetKind::player && (target.id == 0 || target.id == 1))
			{
				const DamageResult res =
					apply_damage_to_player(state, target.id, controller, effect.amount, false);
				if (res.dealt > 0 && has_lifelink)
				{
					grant_life(state, catalog, controller, res.dealt, out_triggers);
				}
				if (!res.prevented)
				{
					append_log(state, source_label + " deals " + std::to_string(res.dealt) +
										  " to " + player_label(target.id));
				}
			}
			else if (target.kind == TargetKind::permanent)
			{
				if (const Permanent* perm = find_permanent(state, target.id))
				{
					const std::string tname = card_label(catalog, perm->card_id);
					const DamageResult res =
						apply_damage_to_permanent(state, catalog, target.id, controller,
												  effect.amount, source_def, has_deathtouch, false);
					if (res.dealt > 0 && has_lifelink)
					{
						grant_life(state, catalog, controller, res.dealt, out_triggers);
					}
					if (!res.prevented)
					{
						append_log(state, source_label + " deals " + std::to_string(res.dealt) +
											  " to " + tname);
					}
				}
			}
			break;
		}
		case EffectKind::deal_damage_all:
			if (effect.amount > 0)
			{
				const KeywordFlags src_kw = resolve_source_keywords(
					state, catalog, source_permanent_id, source_def, source_keywords);
				const bool has_deathtouch = src_kw.has(Keyword::deathtouch);
				const bool has_lifelink = src_kw.has(Keyword::lifelink);
				std::vector<int> target_ids;
				for (const Permanent& perm : state.battlefield)
				{
					std::optional<CardDef> pdef_buf;
					const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
					if (pdef != nullptr &&
						(pdef->type == CardType::creature ||
						 (effect.target == EffectTarget::any && pdef->type == CardType::ally)))
					{
						target_ids.push_back(perm.instance_id);
					}
				}
				int total_dealt = 0;
				for (const int cid : target_ids)
				{
					const DamageResult res =
						apply_damage_to_permanent(state, catalog, cid, controller, effect.amount,
												  source_def, has_deathtouch, false);
					total_dealt += res.dealt;
				}
				if (effect.target == EffectTarget::any)
				{
					total_dealt +=
						apply_damage_to_player(state, 0, controller, effect.amount, false).dealt;
					total_dealt +=
						apply_damage_to_player(state, 1, controller, effect.amount, false).dealt;
				}
				if (total_dealt > 0 && has_lifelink)
				{
					grant_life(state, catalog, controller, total_dealt, out_triggers);
				}
				append_log(state,
						   source_label + " deals " + std::to_string(effect.amount) +
							   (effect.target == EffectTarget::any
									? " to all creatures, allies & players"
									: " to all creatures"));
			}
			break;
		case EffectKind::destroy_creature:
			if (target.kind == TargetKind::permanent)
			{
				(void)remove_permanent_from_battlefield(state, catalog, target.id,
														LeaveReason::destroy, out_triggers, "dies");
			}
			break;
		case EffectKind::destroy_all_creatures:
		{
			std::vector<TriggerSource> watchers;
			collect_any_creature_dies_triggers(state, catalog, watchers);
			const std::array<bool, 2> exile_snapshot =
				snapshot_non_self_exile_instead(state, catalog);
			const BattlefieldSnapshot snap = BattlefieldSnapshot::build(state, catalog);
			std::vector<int> victim_ids;
			std::vector<int> shield_save_ids;
			for (const SnapshotEntry& entry : snap.entries())
			{
				if (!entry.is_creature)
				{
					continue;
				}
				if (entry.keywords.has(Keyword::indestructible))
				{
					const std::string name =
						(entry.def != nullptr) ? entry.def->name : entry.perm->card_id;
					append_log(state, name + " is indestructible");
					continue;
				}
				if (entry.perm->shield_counters > 0)
				{
					shield_save_ids.push_back(entry.perm->instance_id);
					continue;
				}
				victim_ids.push_back(entry.perm->instance_id);
			}
			for (const int sid : shield_save_ids)
			{
				if (Permanent* perm = find_permanent(state, sid))
				{
					--perm->shield_counters;
					append_log(state,
							   card_label(catalog, perm->card_id) + " shield absorbs destruction");
				}
			}
			int destroyed = 0;
			for (std::size_t vi = victim_ids.size(); vi > 0; --vi)
			{
				if (remove_permanent_from_battlefield_impl(
						state, catalog, victim_ids[vi - 1], LeaveReason::destroy, out_triggers,
						nullptr, &watchers, &exile_snapshot, true))
				{
					++destroyed;
				}
			}
			append_log(state, source_label + " destroys " + std::to_string(destroyed) +
								  (destroyed == 1 ? " creature" : " creatures"));
			break;
		}
		case EffectKind::bounce_creature:
			if (target.kind == TargetKind::permanent)
			{
				if (const Permanent* perm = find_permanent(state, target.id))
				{
					const std::string name = card_label(catalog, perm->card_id);
					if (remove_permanent_from_battlefield(state, catalog, target.id,
														  LeaveReason::bounce, out_triggers))
					{
						append_log(state, source_label + " bounces " + name);
					}
				}
			}
			break;
		case EffectKind::destroy_support:
			if (target.kind == TargetKind::permanent)
			{
				if (const Permanent* perm = find_permanent(state, target.id))
				{
					std::optional<CardDef> sdef_buf;
					const CardDef* sdef = resolve_permanent_def(*perm, catalog, sdef_buf);
					if (sdef != nullptr && is_support_card(*sdef))
					{
						const std::string sname = sdef->name;
						if (remove_permanent_from_battlefield(state, catalog, target.id,
															  LeaveReason::destroy, out_triggers))
						{
							append_log(state, source_label + " destroys " + sname);
						}
					}
				}
			}
			break;
		case EffectKind::exile_creature:
			if (target.kind == TargetKind::permanent)
			{
				(void)remove_permanent_from_battlefield(
					state, catalog, target.id, LeaveReason::exile, out_triggers, "is exiled");
			}
			break;
		case EffectKind::counter_spell:
			if (target.kind == TargetKind::stack_item)
			{
				auto it = std::find_if(
					state.stack.begin(), state.stack.end(), [&target](const StackItem& item)
					{ return item.stack_id == target.id && item.kind == StackItemKind::spell; });
				if (it != state.stack.end())
				{
					append_log(state,
							   source_label + " counters " + card_label(catalog, it->card_id));
					if (state.record_events)
					{
						MatchEvent ev;
						ev.kind = MatchEventKind::stack_resolved;
						ev.turn_number = state.turn_number;
						ev.phase = state.phase;
						ev.stack_id = it->stack_id;
						ev.stack_kind = it->kind;
						ev.player = it->controller;
						ev.card_id = it->card_id;
						ev.fizzled = false;
						ev.countered_by_stack_id = resolving_stack_id;
						emit_event(state, std::move(ev));
					}
					move_spell_to_post_stack_zone_move(state, catalog, *it);
					state.stack.erase(it);
				}
			}
			break;
		case EffectKind::tap_creature:
			if (target.kind == TargetKind::permanent)
			{
				if (Permanent* perm = find_permanent(state, target.id))
				{
					perm->tapped = true;
				}
			}
			break;
		case EffectKind::buff_until_eot:
		{
			Permanent* perm = nullptr;
			if (effect.target == EffectTarget::self)
			{
				perm = find_permanent(state, source_permanent_id);
			}
			else if (target.kind == TargetKind::permanent)
			{
				perm = find_permanent(state, target.id);
			}
			if (perm != nullptr)
			{
				perm->temp_power += effect.power_delta;
				perm->temp_toughness += effect.toughness_delta;
				perm->temp_keywords.bits |= effect.grants_keywords.bits;
			}
			break;
		}
		case EffectKind::draw_cards:
			for (int i = 0; i < effect.amount; ++i)
			{
				if (!internal::draw_card_no_sba(state, controller))
				{
					break;
				}
			}
			break;
		case EffectKind::gain_life:
			grant_life(state, catalog, controller, effect.amount, out_triggers);
			break;
		case EffectKind::drain_life:
		{
			const int opp = 1 - controller;
			if (effect.amount > 0)
			{
				const int opp_new_life =
					(state.players[static_cast<std::size_t>(opp)].life -= effect.amount);
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::life_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.player = opp;
					ev.delta = -effect.amount;
					ev.new_life = opp_new_life;
					ev.source_permanent_id = source_permanent_id;
					ev.source_card_id = (source_def != nullptr) ? source_def->id : std::string{};
					ev.life_cause = LifeChangeCause::drain;
					emit_event(state, std::move(ev));
				}
				grant_life(state, catalog, controller, effect.amount, out_triggers);
				append_log(state, source_label + " drains " + std::to_string(effect.amount) +
									  " from " + player_label(opp));
			}
			break;
		}
		case EffectKind::fight:
		{
			int id_a = 0;
			int id_b = 0;
			if (secondary_target.kind == TargetKind::permanent)
			{
				if (target.kind == TargetKind::permanent)
				{
					id_a = target.id;
					id_b = secondary_target.id;
				}
			}
			else if (source_permanent_id > 0 && target.kind == TargetKind::permanent)
			{
				id_a = source_permanent_id;
				id_b = target.id;
			}
			if (id_a <= 0 || id_b <= 0 || id_a == id_b)
			{
				append_log(state, source_label + " fight fizzles");
				break;
			}
			Permanent* a = find_permanent(state, id_a);
			Permanent* b = find_permanent(state, id_b);
			std::optional<CardDef> def_a_buf;
			std::optional<CardDef> def_b_buf;
			const CardDef* def_a = (a != nullptr) ? resolve_permanent_def(*a, catalog, def_a_buf) : nullptr;
			const CardDef* def_b = (b != nullptr) ? resolve_permanent_def(*b, catalog, def_b_buf) : nullptr;
			if (a == nullptr || b == nullptr || def_a == nullptr || def_b == nullptr ||
				def_a->type != CardType::creature || def_b->type != CardType::creature)
			{
				append_log(state, source_label + " fight fizzles");
				break;
			}
			const int pow_a = effective_power(state, *a, catalog);
			const int pow_b = effective_power(state, *b, catalog);
			const KeywordFlags kw_a = effective_keywords(state, *a, catalog);
			const KeywordFlags kw_b = effective_keywords(state, *b, catalog);
			const int ctrl_a = a->controller;
			const int ctrl_b = b->controller;
			const std::string name_a = def_a->name;
			const std::string name_b = def_b->name;
			if (pow_a > 0)
			{
				const DamageResult res_ab =
					apply_damage_to_permanent(state, catalog, id_b, ctrl_a, pow_a, def_a,
											  kw_a.has(Keyword::deathtouch), false);
				if (res_ab.dealt > 0 && kw_a.has(Keyword::lifelink))
				{
					grant_life(state, catalog, ctrl_a, res_ab.dealt, out_triggers);
				}
			}
			if (pow_b > 0)
			{
				const DamageResult res_ba =
					apply_damage_to_permanent(state, catalog, id_a, ctrl_b, pow_b, def_b,
											  kw_b.has(Keyword::deathtouch), false);
				if (res_ba.dealt > 0 && kw_b.has(Keyword::lifelink))
				{
					grant_life(state, catalog, ctrl_b, res_ba.dealt, out_triggers);
				}
			}
			append_log(state, name_a + " fights " + name_b);
			break;
		}
		case EffectKind::opponent_sacrifices:
		{
			if (effect.use_x && effect.amount <= 0)
			{
				break;
			}
			const int opp = 1 - controller;
			const int required = std::max(1, effect.amount);
			std::vector<int> opp_creatures;
			for (const Permanent& perm : state.battlefield)
			{
				if (perm.controller != opp)
				{
					continue;
				}
				std::optional<CardDef> pdef_buf;
				const CardDef* pdef = resolve_permanent_def(perm, catalog, pdef_buf);
				if (pdef != nullptr && pdef->type == CardType::creature)
				{
					opp_creatures.push_back(perm.instance_id);
				}
			}
			if (opp_creatures.empty())
			{
				append_log(state, player_label(opp) + " has no creatures to sacrifice");
				break;
			}
			if (static_cast<int>(opp_creatures.size()) <= required)
			{
				std::vector<TriggerSource> watchers;
				collect_any_creature_dies_triggers(state, catalog, watchers);
				const std::array<bool, 2> exile_snapshot =
					snapshot_non_self_exile_instead(state, catalog);
				for (const int id : opp_creatures)
				{
					if (const Permanent* perm = find_permanent(state, id))
					{
						const std::string cname = card_label(catalog, perm->card_id);
						if (remove_permanent_from_battlefield_impl(
								state, catalog, id, LeaveReason::sacrifice, out_triggers, nullptr,
								&watchers, &exile_snapshot))
						{
							append_log(state, player_label(opp) + " sacrifices " + cname);
						}
					}
				}
			}
			else
			{
				clear_all_undo_state(state);
				state.set_pending_choice(PendingSacrifice{opp, required});
				append_log(state,
						   player_label(opp) + " must sacrifice " + std::to_string(required));
			}
			break;
		}
		case EffectKind::fetch_basic_land:
		{
			PlayerState& ps = state.players[static_cast<std::size_t>(controller)];
			std::array<bool, mana_color_count> has_color{};
			for (const std::string& cid : ps.library)
			{
				const CardDef* ldef = catalog.find(cid);
				if (ldef != nullptr && is_basic_land_card(*ldef))
				{
					const std::vector<ManaColor> cols = card_mana_colors(*ldef);
					if (cols.size() == 1)
					{
						has_color[color_index(cols.front())] = true;
					}
				}
			}
			std::vector<ManaColor> distinct;
			for (std::size_t c = 0; c < mana_color_count; ++c)
			{
				if (has_color[c])
				{
					distinct.push_back(static_cast<ManaColor>(c));
				}
			}
			if (distinct.empty())
			{
				shuffle_deck(ps.library, state.rng_state);
				clear_all_undo_state(state);
				append_log(state, player_label(controller) + " finds no basic land; shuffles");
			}
			else if (distinct.size() == 1)
			{
				const ManaColor chosen = distinct.front();
				for (std::size_t i = ps.library.size(); i > 0; --i)
				{
					const CardDef* ldef = catalog.find(ps.library[i - 1]);
					if (ldef != nullptr && is_basic_land_card(*ldef) &&
						card_produces_color(*ldef, chosen))
					{
						const std::string lname = ldef->name;
						ps.library.erase(ps.library.begin() + static_cast<std::ptrdiff_t>(i - 1));
						EnterBattlefieldOptions enter_opts;
						enter_opts.tapped = true;
						enter_opts.summoning_sick = false;
						(void)enter_battlefield(state, catalog, controller, *ldef, enter_opts,
												out_triggers);
						shuffle_deck(ps.library, state.rng_state);
						clear_all_undo_state(state);
						append_log(state,
								   player_label(controller) + " fetches " + lname + " (tapped)");
						break;
					}
				}
			}
			else
			{
				clear_all_undo_state(state);
				state.set_pending_choice(PendingLandFetch{controller, std::move(distinct)});
				append_log(state, player_label(controller) + " chooses basic land color");
			}
			break;
		}
		case EffectKind::scry:
		{
			PlayerState& ps = state.players[static_cast<std::size_t>(controller)];
			const int count = std::min(effect.amount, static_cast<int>(ps.library.size()));
			if (count > 0)
			{
				clear_all_undo_state(state);
				PendingScry scry;
				scry.player = controller;
				for (int i = 0; i < count; ++i)
				{
					// Top of library is back().
					scry.cards.push_back(std::move(ps.library.back()));
					ps.library.pop_back();
				}
				state.set_pending_choice(std::move(scry));
				append_log(state, player_label(controller) + " scries " + std::to_string(count));
			}
			break;
		}
		case EffectKind::mill:
		{
			int mill_player = 1 - controller;
			if (target.kind == TargetKind::player && (target.id == 0 || target.id == 1))
			{
				mill_player = target.id;
			}
			PlayerState& target_ps = state.players[static_cast<std::size_t>(mill_player)];
			const int count = std::min(effect.amount, static_cast<int>(target_ps.library.size()));
			for (int i = 0; i < count; ++i)
			{
				std::string milled = std::move(target_ps.library.back());
				target_ps.library.pop_back();
				const bool exiled = move_card_to_graveyard(state, catalog, mill_player, milled);
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::zone_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.player = mill_player;
					ev.card_id = std::move(milled);
					ev.from_zone = MatchZone::library;
					ev.to_zone = exiled ? MatchZone::exile : MatchZone::graveyard;
					ev.zone_reason = ZoneChangeReason::mill;
					emit_event(state, std::move(ev));
				}
			}
			append_log(state, source_label + " mills " + std::to_string(count) + " from " +
								  player_label(mill_player));
			break;
		}
		case EffectKind::discard_opponent:
		{
			const int opp = 1 - controller;
			const int hand_sz =
				static_cast<int>(state.players[static_cast<std::size_t>(opp)].hand.size());
			const int count = std::min(effect.amount, hand_sz);
			if (count > 0)
			{
				clear_all_undo_state(state);
				state.set_pending_choice(PendingDiscard{opp, count});
				append_log(state, player_label(opp) + " must discard " + std::to_string(count));
			}
			break;
		}
		case EffectKind::reanimate_creature:
		case EffectKind::return_from_graveyard:
		{
			PlayerState& ps = state.players[static_cast<std::size_t>(controller)];
			if (target.kind != TargetKind::graveyard_card)
			{
				break;
			}
			const std::optional<std::size_t> gy_index_opt =
				find_graveyard_index_by_target(ps, target.id);
			if (!gy_index_opt.has_value())
			{
				break;
			}
			const std::size_t gy_index = *gy_index_opt;
			if (!target_card_id.empty() && ps.graveyard[gy_index] != target_card_id)
			{
				break;
			}
			if (effect.kind == EffectKind::reanimate_creature)
			{
				const CardDef* check_def = catalog.find(ps.graveyard[gy_index]);
				if (check_def == nullptr || check_def->type != CardType::creature)
				{
					break;
				}
				if (!has_slot_for_creature(state, catalog, controller))
				{
					append_log(state, source_label + " fizzles (no open creature slot)");
					break;
				}
				(void)erase_graveyard_card(state, controller, gy_index);
				EnterBattlefieldOptions enter_opts;
				enter_opts.summoning_sick = true;
				enter_opts.count_summon = true;
				const Permanent* reanimated = enter_battlefield(
					state, catalog, controller, *check_def, enter_opts, out_triggers);
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::zone_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.player = controller;
					ev.card_id = check_def->id;
					ev.perm_id = (reanimated != nullptr) ? reanimated->instance_id : 0;
					ev.from_zone = MatchZone::graveyard;
					ev.to_zone = MatchZone::battlefield;
					ev.zone_reason = ZoneChangeReason::reanimate;
					emit_event(state, std::move(ev));
				}
				append_log(state, source_label + " reanimates " + check_def->name);
			}
			else
			{
				std::string card_id = erase_graveyard_card(state, controller, gy_index);
				append_log(state,
						   source_label + " returns " + card_label(catalog, card_id) + " to hand");
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::zone_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.player = controller;
					ev.card_id = card_id;
					ev.from_zone = MatchZone::graveyard;
					ev.to_zone = MatchZone::hand;
					ev.zone_reason = ZoneChangeReason::return_from_gy;
					emit_event(state, std::move(ev));
				}
				state.players[static_cast<std::size_t>(controller)].hand.push_back(
					std::move(card_id));
			}
			break;
		}
		case EffectKind::add_mana:
			if (effect.amount > 0)
			{
				if (effect.mana_color.has_value())
				{
					state.players[static_cast<std::size_t>(controller)].mana_pool.add(
						*effect.mana_color, effect.amount);
				}
				else
				{
					state.players[static_cast<std::size_t>(controller)].mana_pool.add_colorless(
						effect.amount);
				}
			}
			break;
		case EffectKind::add_plus_counters:
		{
			Permanent* perm = nullptr;
			if (effect.target == EffectTarget::self)
			{
				perm = find_permanent(state, source_permanent_id);
			}
			else if (target.kind == TargetKind::permanent)
			{
				perm = find_permanent(state, target.id);
			}
			if (perm != nullptr && effect.amount > 0)
			{
				perm->plus_one_counters += effect.amount;
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::counter_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.perm_id = perm->instance_id;
					ev.delta = effect.amount;
					emit_event(state, std::move(ev));
				}
				append_log(state, source_label + ": +" + std::to_string(effect.amount) + "/+" +
									  std::to_string(effect.amount) + " counter on " +
									  card_label(catalog, perm->card_id));
			}
			break;
		}
		case EffectKind::add_shield_counters:
		{
			Permanent* perm =
				(effect.target == EffectTarget::self)
					? find_permanent(state, source_permanent_id)
					: (target.kind == TargetKind::permanent ? find_permanent(state, target.id)
															: nullptr);
			if (perm != nullptr && effect.amount > 0)
			{
				perm->shield_counters += effect.amount;
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::counter_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.perm_id = perm->instance_id;
					ev.delta = effect.amount;
					emit_event(state, std::move(ev));
				}
				append_log(state, source_label + ": +" + std::to_string(effect.amount) +
									  " shield counter on " + card_label(catalog, perm->card_id));
			}
			break;
		}
		case EffectKind::add_minus_counters:
		{
			Permanent* perm =
				(effect.target == EffectTarget::self)
					? find_permanent(state, source_permanent_id)
					: (target.kind == TargetKind::permanent ? find_permanent(state, target.id)
															: nullptr);
			if (perm != nullptr && effect.amount > 0)
			{
				perm->minus_one_counters += effect.amount;
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::counter_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.perm_id = perm->instance_id;
					ev.delta = -effect.amount;
					emit_event(state, std::move(ev));
				}
				append_log(state, source_label + ": -" + std::to_string(effect.amount) + "/-" +
									  std::to_string(effect.amount) + " counter on " +
									  card_label(catalog, perm->card_id));
			}
			break;
		}
		case EffectKind::add_keyword_counter:
		{
			Permanent* perm =
				(effect.target == EffectTarget::self)
					? find_permanent(state, source_permanent_id)
					: (target.kind == TargetKind::permanent ? find_permanent(state, target.id)
															: nullptr);
			if (perm != nullptr && !effect.grants_keywords.empty())
			{
				perm->keyword_counters.bits |= effect.grants_keywords.bits;
				append_log(state, source_label + ": keyword counter on " +
									  card_label(catalog, perm->card_id));
			}
			break;
		}
		case EffectKind::add_stun_counters:
		{
			Permanent* perm =
				(effect.target == EffectTarget::self)
					? find_permanent(state, source_permanent_id)
					: (target.kind == TargetKind::permanent ? find_permanent(state, target.id)
															: nullptr);
			if (perm != nullptr && effect.amount > 0)
			{
				perm->stun_counters += effect.amount;
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::counter_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.perm_id = perm->instance_id;
					ev.delta = effect.amount;
					emit_event(state, std::move(ev));
				}
				append_log(state, source_label + ": +" + std::to_string(effect.amount) +
									  " stun counter on " + card_label(catalog, perm->card_id));
			}
			break;
		}
		case EffectKind::add_charge_counters:
		{
			Permanent* perm =
				(effect.target == EffectTarget::self)
					? find_permanent(state, source_permanent_id)
					: (target.kind == TargetKind::permanent ? find_permanent(state, target.id)
															: nullptr);
			if (perm != nullptr && effect.amount > 0)
			{
				perm->charge_counters += effect.amount;
				if (state.record_events)
				{
					MatchEvent ev;
					ev.kind = MatchEventKind::counter_changed;
					ev.turn_number = state.turn_number;
					ev.phase = state.phase;
					ev.perm_id = perm->instance_id;
					ev.delta = effect.amount;
					emit_event(state, std::move(ev));
				}
				append_log(state, source_label + ": +" + std::to_string(effect.amount) +
									  " charge counter on " + card_label(catalog, perm->card_id));
			}
			break;
		}
		case EffectKind::create_tokens:
		{
			const CardDef* token_def = catalog.find(effect.token_card_id);
			if (token_def == nullptr || !token_def->is_token || effect.amount < 1)
			{
				break;
			}
			const bool is_valid_token_type =
				(token_def->type == CardType::creature) ||
				(token_def->type == CardType::artifact) ||
				(token_def->type == CardType::enchantment && !token_def->is_aura);
			if (!is_valid_token_type)
			{
				break;
			}
			if (!has_slot_for_token(state, catalog, controller, effect.token_card_id))
			{
				append_log(state, source_label + ": no open slot for tokens");
				break;
			}
			const int adjusted_amount = apply_token_replacements_impl(
				state, catalog, controller, effect.amount, source_permanent_id);
			const int remaining_board = std::max(0, max_battlefield_permanents -
														static_cast<int>(state.battlefield.size()));
			const int spawn_count =
				std::min({adjusted_amount, max_tokens_per_effect, remaining_board});
			if (spawn_count <= 0)
			{
				append_log(state, source_label + ": battlefield permanent limit reached");
				break;
			}
			const bool is_creature = (token_def->type == CardType::creature);
			const bool entering_is_saga = is_saga(*token_def);
			const int entered_max_ch = entering_is_saga ? saga_max_chapter(*token_def) : 0;
			EnterBattlefieldOptions enter_opts;
			enter_opts.tapped = effect.enters_tapped;
			enter_opts.summoning_sick = is_creature && !effect.haste;
			enter_opts.is_token = true;
			enter_opts.sacrifice_at_end_step = effect.sacrifice_at_end_step;
			enter_opts.grant_haste = effect.haste;
			enter_opts.is_saga_entry = entering_is_saga;
			enter_opts.count_summon = is_creature;
			enter_opts.emit_triggers = false;
			const bool batch_enters_tapped =
				enter_opts.tapped ||
				permanent_enters_tapped(state, catalog, controller, *token_def);
			const int batch_other_plus_counters =
				compute_non_self_enters_with_plus_counters(state, catalog, controller, *token_def);
			std::vector<int> entered_ids;
			entered_ids.reserve(static_cast<std::size_t>(spawn_count));
			std::vector<Permanent> entered_sagas;
			if (entering_is_saga)
			{
				entered_sagas.reserve(static_cast<std::size_t>(spawn_count));
			}
			for (int i = 0; i < spawn_count; ++i)
			{
				const Permanent* spawned = enter_battlefield_impl(
					state, catalog, controller, *token_def, enter_opts, out_triggers,
					&batch_enters_tapped, &batch_other_plus_counters);
				if (spawned != nullptr)
				{
					entered_ids.push_back(spawned->instance_id);
					if (entering_is_saga)
					{
						entered_sagas.push_back(*spawned);
					}
				}
			}
			for (const int entered_id : entered_ids)
			{
				out_triggers.push_back(TriggerSource{controller, token_def->id, entered_id,
													 TriggerEvent::when_enters});
				if (is_creature)
				{
					collect_other_creature_enters_triggers(state, catalog, controller, entered_id,
														   out_triggers);
				}
			}
			append_log(state, source_label + " creates " + std::to_string(spawn_count) + " " +
								  token_def->name + (spawn_count == 1 ? " token" : " tokens"));
			for (const Permanent& saga_perm : entered_sagas)
			{
				queue_entering_saga_chapter_1(state, *token_def, controller, saga_perm,
											  entered_max_ch);
			}
			break;
		}
		case EffectKind::create_token_copy:
		{
			if (effect.use_x && effect.amount <= 0)
			{
				break;
			}
			const Permanent* orig_perm = nullptr;
			if (effect.target == EffectTarget::self)
			{
				orig_perm = find_permanent(state, source_permanent_id);
			}
			else if (target.kind == TargetKind::permanent)
			{
				orig_perm = find_permanent(state, target.id);
			}
			if (orig_perm == nullptr)
			{
				break;
			}
			std::optional<CardDef> orig_def_buf;
			const CardDef* orig_def = resolve_permanent_def(*orig_perm, catalog, orig_def_buf);
			if (orig_def == nullptr || is_aura_card(*orig_def))
			{
				break;
			}
			if (!has_slot_for_token(state, catalog, controller, orig_def->id))
			{
				append_log(state, source_label + ": no open slot for token copy");
				break;
			}
			const int requested = apply_token_replacements_impl(
				state, catalog, controller, std::max(1, effect.amount), source_permanent_id);
			const int remaining_board = std::max(0, max_battlefield_permanents -
														static_cast<int>(state.battlefield.size()));
			const int spawn_count = std::min({requested, max_tokens_per_effect, remaining_board});
			if (spawn_count <= 0)
			{
				append_log(state, source_label + ": battlefield permanent limit reached");
				break;
			}
			const bool is_creature = (orig_def->type == CardType::creature);
			const bool is_land = (orig_def->type == CardType::land);
			const bool entering_is_saga = is_saga(*orig_def);
			const int entered_max_ch = entering_is_saga ? saga_max_chapter(*orig_def) : 0;
			EnterBattlefieldOptions enter_opts;
			enter_opts.tapped = effect.enters_tapped;
			enter_opts.summoning_sick = is_creature && !effect.haste;
			enter_opts.is_token = true;
			enter_opts.sacrifice_at_end_step = effect.sacrifice_at_end_step;
			enter_opts.grant_haste = effect.haste;
			enter_opts.is_saga_entry = entering_is_saga;
			enter_opts.count_summon = is_creature;
			enter_opts.emit_triggers = false;
			enter_opts.transformed = orig_perm->transformed;
			const bool batch_enters_tapped =
				enter_opts.tapped || permanent_enters_tapped(state, catalog, controller, *orig_def);
			const int batch_other_plus_counters =
				compute_non_self_enters_with_plus_counters(state, catalog, controller, *orig_def);
			std::vector<int> entered_ids;
			entered_ids.reserve(static_cast<std::size_t>(spawn_count));
			std::vector<Permanent> entered_sagas;
			if (entering_is_saga)
			{
				entered_sagas.reserve(static_cast<std::size_t>(spawn_count));
			}
			for (int i = 0; i < spawn_count; ++i)
			{
				const Permanent* spawned = enter_battlefield_impl(
					state, catalog, controller, *orig_def, enter_opts, out_triggers,
					&batch_enters_tapped, &batch_other_plus_counters);
				if (spawned != nullptr)
				{
					entered_ids.push_back(spawned->instance_id);
					if (entering_is_saga)
					{
						entered_sagas.push_back(*spawned);
					}
				}
			}
			for (const int entered_id : entered_ids)
			{
				if (is_land)
				{
					collect_land_enters_triggers(state, catalog, controller, orig_def->id,
												 entered_id, out_triggers);
					continue;
				}
				out_triggers.push_back(
					TriggerSource{controller, orig_def->id, entered_id, TriggerEvent::when_enters});
				if (is_creature)
				{
					collect_other_creature_enters_triggers(state, catalog, controller, entered_id,
														   out_triggers);
				}
			}
			append_log(state, source_label + " creates " + std::to_string(spawn_count) + " token " +
								  (spawn_count == 1 ? "copy of " : "copies of ") + orig_def->name);
			for (const Permanent& saga_perm : entered_sagas)
			{
				queue_entering_saga_chapter_1(state, *orig_def, controller, saga_perm,
											  entered_max_ch);
			}
			break;
		}
		}
	}

	void execute_effect(MatchState& state, const CardCatalog& catalog, int controller,
						const SpellEffect& effect, const Target& target, int source_permanent_id,
						const std::string& source_label, std::vector<TriggerSource>& out_triggers,
						const std::string& target_card_id, const Target& secondary_target,
						const CardDef* source_def)
	{
		execute_effect_impl(state, catalog, controller, effect, target, source_permanent_id,
							source_label, out_triggers, target_card_id, secondary_target,
							source_def, KeywordFlags{});
	}

	EffectSequenceResult resolve_effect_sequence(MatchState& state, const CardCatalog& catalog,
												 const std::vector<SpellEffect>& eff_list,
												 const EffectResolutionContext& ctx,
												 std::vector<TriggerSource>& out_triggers)
	{
		EffectSequenceResult result;
		if (eff_list.empty())
		{
			if (ctx.log_resolve)
			{
				append_log(state, player_label(ctx.controller) + " resolves " + ctx.source_label);
			}
			return result;
		}

		// MTG Rule 608.2b: if a spell or ability declared any targets and
		// none of them remain legal on resolution, counter the entire item
		// and skip all remaining effects (including untargeted trailing effects).
		const CardDef* const effective_source_def = ctx.is_emblem_source ? nullptr : ctx.source_def;
		const bool has_declared_target =
			ctx.target.kind != TargetKind::none || ctx.secondary_target.kind != TargetKind::none;
		const bool two_target_fight = ctx.is_spell || ctx.secondary_target.kind != TargetKind::none;

		if (!ctx.skip_initial_target_check && has_declared_target)
		{
			bool primary_legal = false;
			bool secondary_legal = false;
			if (ctx.target.kind != TargetKind::none)
			{
				for (const SpellEffect& eff : eff_list)
				{
					if (eff.kind == EffectKind::fight && two_target_fight)
					{
						const Permanent* p1 = (ctx.target.kind == TargetKind::permanent)
												  ? find_permanent(state, ctx.target.id)
												  : nullptr;
						std::optional<CardDef> d1_buf;
						const CardDef* d1 =
							(p1 != nullptr) ? resolve_permanent_def(*p1, catalog, d1_buf) : nullptr;
						if (p1 != nullptr && p1->controller == ctx.controller &&
							is_targetable_permanent_by(state, catalog, ctx.controller, *p1,
													   effective_source_def) &&
							d1 != nullptr && d1->type == CardType::creature)
						{
							primary_legal = true;
							break;
						}
					}
					else if (effect_requires_target(eff) &&
							 is_valid_effect_target_for_resolution(
								 state, catalog, ctx.controller, eff, ctx.target,
								 ctx.target_card_id, effective_source_def))
					{
						primary_legal = true;
						break;
					}
				}
			}
			if (ctx.secondary_target.kind != TargetKind::none)
			{
				for (const SpellEffect& eff : eff_list)
				{
					if (eff.kind == EffectKind::fight)
					{
						const Permanent* p2 = (ctx.secondary_target.kind == TargetKind::permanent)
												  ? find_permanent(state, ctx.secondary_target.id)
												  : nullptr;
						std::optional<CardDef> d2_buf;
						const CardDef* d2 =
							(p2 != nullptr) ? resolve_permanent_def(*p2, catalog, d2_buf) : nullptr;
						if (p2 != nullptr && ctx.secondary_target.id != ctx.target.id &&
							p2->controller != ctx.controller &&
							is_targetable_permanent_by(state, catalog, ctx.controller, *p2,
													   effective_source_def) &&
							d2 != nullptr && d2->type == CardType::creature)
						{
							secondary_legal = true;
							break;
						}
					}
				}
			}
			if (!primary_legal && !secondary_legal)
			{
				append_log(state, ctx.source_label + " fizzles");
				result.fizzled = true;
				return result;
			}
		}

		for (std::size_t eidx = 0; eidx < eff_list.size(); ++eidx)
		{
			if (match_over(state))
			{
				break;
			}
			const SpellEffect& eff = eff_list[eidx];
			if (eff.kind == EffectKind::fight && two_target_fight)
			{
				const Permanent* p1 = (ctx.target.kind == TargetKind::permanent)
										  ? find_permanent(state, ctx.target.id)
										  : nullptr;
				const Permanent* p2 = (ctx.secondary_target.kind == TargetKind::permanent)
										  ? find_permanent(state, ctx.secondary_target.id)
										  : nullptr;
				std::optional<CardDef> d1_buf;
				std::optional<CardDef> d2_buf;
				const CardDef* d1 =
					(p1 != nullptr) ? resolve_permanent_def(*p1, catalog, d1_buf) : nullptr;
				const CardDef* d2 =
					(p2 != nullptr) ? resolve_permanent_def(*p2, catalog, d2_buf) : nullptr;
				const bool fight_ok = ctx.target.id != ctx.secondary_target.id && p1 != nullptr &&
									  p2 != nullptr && p1->controller == ctx.controller &&
									  p2->controller != ctx.controller &&
									  is_targetable_permanent_by(state, catalog, ctx.controller,
																 *p1, effective_source_def) &&
									  is_targetable_permanent_by(state, catalog, ctx.controller,
																 *p2, effective_source_def) &&
									  d1 != nullptr && d1->type == CardType::creature &&
									  d2 != nullptr && d2->type == CardType::creature;
				if (!fight_ok)
				{
					append_log(state, ctx.source_label + " fight fizzles");
					continue;
				}
			}
			else if (effect_requires_target(eff) &&
					 !is_valid_effect_target_for_resolution(state, catalog, ctx.controller, eff,
															ctx.target, ctx.target_card_id,
															effective_source_def))
			{
				continue;
			}

			if (ctx.log_resolve && !result.any_ran)
			{
				append_log(state, player_label(ctx.controller) + " resolves " + ctx.source_label);
			}
			result.any_ran = true;

			execute_effect_impl(state, catalog, ctx.controller, eff, ctx.target,
								ctx.source_permanent_id, ctx.source_label, out_triggers,
								ctx.target_card_id, ctx.secondary_target, effective_source_def,
								ctx.source_keywords, ctx.resolving_stack_id);

			if (needs_scry_choice(state))
			{
				attach_choice_continuation(*state.pending_scry(), eff_list, eidx + 1, ctx);
				break;
			}
			if (needs_land_fetch(state))
			{
				attach_choice_continuation(*state.pending_land_fetch(), eff_list, eidx + 1, ctx);
				break;
			}
			if (needs_forced_discard(state))
			{
				attach_choice_continuation(*state.pending_discard(), eff_list, eidx + 1, ctx);
				break;
			}
			if (needs_forced_sacrifice(state, catalog))
			{
				attach_choice_continuation(*state.pending_sacrifice(), eff_list, eidx + 1, ctx);
				break;
			}
		}

		if (!result.any_ran && !ctx.skip_initial_target_check && eff_list.size() == 1 &&
			effect_requires_target(eff_list.front()))
		{
			append_log(state, ctx.source_label + " fizzles");
			result.fizzled = true;
		}
		return result;
	}
} // namespace internal

bool resolve_scry_choice(MatchState& state, const CardCatalog& catalog, int player,
						 bool put_on_bottom)
{
	validate_player_index(player);
	PendingScry* scry = state.pending_scry();
	if (!needs_scry_choice(state) || scry == nullptr || scry->player != player)
	{
		return false;
	}
	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	clear_all_undo_state(state);
	std::string card_id = std::move(scry->cards.front());
	scry->cards.erase(scry->cards.begin());
	auto& lib = state.players[static_cast<std::size_t>(player)].library;
	if (put_on_bottom)
	{
		lib.insert(lib.begin(), std::move(card_id));
	}
	else
	{
		lib.push_back(std::move(card_id));
	}
	if (scry->cards.empty())
	{
		PendingScry completed = std::move(*scry);
		DeferredSpellMove deferred = extract_deferred_spell_move(completed);
		state.clear_pending_choice();
		std::vector<TriggerSource> triggers;
		if (!match_over(state) && !completed.after_effects.empty())
		{
			std::optional<CardDef> src_def_buf;
			const EffectResolutionContext ctx =
				make_resumed_context(state, catalog, player, completed, src_def_buf);
			(void)resolve_effect_sequence(state, catalog, completed.after_effects, ctx, triggers);
		}
		finalize_after_effect_sequence_with_deferred(state, catalog, triggers, &deferred);
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::resolve_scry_choice;
	cmd.player = player;
	cmd.flag = put_on_bottom;
	record_command(state, std::move(cmd));
	return true;
}

bool resolve_forced_discard(MatchState& state, const CardCatalog& catalog, int player,
							std::size_t hand_index)
{
	validate_player_index(player);
	PendingDiscard* discard = state.pending_discard();
	if (!needs_forced_discard(state) || discard == nullptr || discard->player != player)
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
	--discard->remaining;
	if (discard->remaining <= 0 || current.hand.empty())
	{
		PendingDiscard completed = std::move(*discard);
		DeferredSpellMove deferred = extract_deferred_spell_move(completed);
		state.clear_pending_choice();
		std::vector<TriggerSource> triggers;
		if (!match_over(state) && !completed.after_effects.empty())
		{
			// PendingDiscard is created by discard_opponent, so the effect controller is 1 -
			// player.
			std::optional<CardDef> src_def_buf;
			const EffectResolutionContext ctx =
				make_resumed_context(state, catalog, 1 - player, completed, src_def_buf);
			(void)resolve_effect_sequence(state, catalog, completed.after_effects, ctx, triggers);
		}
		finalize_after_effect_sequence_with_deferred(state, catalog, triggers, &deferred);
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::resolve_forced_discard;
	cmd.player = player;
	cmd.zone_index = hand_index;
	record_command(state, std::move(cmd));
	return true;
}

bool resolve_forced_sacrifice(MatchState& state, const CardCatalog& catalog, int player,
							  int permanent_id)
{
	validate_player_index(player);
	PendingSacrifice* sacrifice = state.pending_sacrifice();
	if (!needs_forced_sacrifice(state, catalog) || sacrifice == nullptr ||
		sacrifice->player != player)
	{
		return false;
	}
	auto it = std::find_if(state.battlefield.begin(), state.battlefield.end(),
						   [player, permanent_id](const Permanent& p)
						   { return p.instance_id == permanent_id && p.controller == player; });
	if (it == state.battlefield.end())
	{
		return false;
	}
	std::optional<CardDef> pdef_buf;
	const CardDef* pdef = resolve_permanent_def(*it, catalog, pdef_buf);
	if (pdef == nullptr || pdef->type != CardType::creature)
	{
		return false;
	}

	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	clear_all_undo_state(state);
	std::vector<TriggerSource> triggers;
	append_log(state, player_label(player) + " sacrifices " + pdef->name);
	(void)remove_permanent_from_battlefield(state, catalog, permanent_id, LeaveReason::sacrifice,
											triggers);

	--sacrifice->remaining;
	if (sacrifice->remaining <= 0)
	{
		PendingSacrifice completed = std::move(*sacrifice);
		DeferredSpellMove deferred = extract_deferred_spell_move(completed);
		state.clear_pending_choice();
		if (!match_over(state) && !completed.after_effects.empty())
		{
			// PendingSacrifice is created by opponent_sacrifices, so the effect controller is 1 -
			// player.
			std::optional<CardDef> src_def_buf;
			const EffectResolutionContext ctx =
				make_resumed_context(state, catalog, 1 - player, completed, src_def_buf);
			(void)resolve_effect_sequence(state, catalog, completed.after_effects, ctx, triggers);
		}
		finalize_after_effect_sequence_with_deferred(state, catalog, triggers, &deferred);
	}
	else
	{
		// Keep PendingSacrifice active while running SBAs and enqueuing triggers
		// so targeted triggers cannot clobber it, then clear if SBAs (e.g., losing
		// a toughness lord) killed all remaining creatures.
		run_state_based_actions_collect_triggers(state, catalog, triggers);
		enqueue_triggers(state, catalog, triggers);
		reconcile_pending_sacrifice_after_sba(state, catalog);
		if (!match_over(state) && !has_mid_resolution_choice(state) &&
			!state.pending_triggers.empty())
		{
			flush_pending_triggers(state, catalog);
		}
	}
	MatchCommand cmd;
	cmd.turn_number = pre_turn;
	cmd.phase = pre_phase;
	cmd.kind = CommandKind::resolve_forced_sacrifice;
	cmd.player = player;
	cmd.permanent_id = permanent_id;
	record_command(state, std::move(cmd));
	return true;
}

bool resolve_land_fetch(MatchState& state, const CardCatalog& catalog, int player, ManaColor color)
{
	validate_player_index(player);
	PendingLandFetch* fetch = state.pending_land_fetch();
	if (!needs_land_fetch(state) || fetch == nullptr || fetch->player != player)
	{
		return false;
	}
	const auto& avail = fetch->available_colors;
	if (std::find(avail.begin(), avail.end(), color) == avail.end())
	{
		return false;
	}
	const int pre_turn = state.turn_number;
	const Phase pre_phase = state.phase;
	PlayerState& ps = state.players[static_cast<std::size_t>(player)];
	for (std::size_t i = ps.library.size(); i > 0; --i)
	{
		const CardDef* ldef = catalog.find(ps.library[i - 1]);
		if (ldef != nullptr && is_basic_land_card(*ldef) && card_produces_color(*ldef, color))
		{
			clear_all_undo_state(state);
			const std::string lname = ldef->name;
			ps.library.erase(ps.library.begin() + static_cast<std::ptrdiff_t>(i - 1));
			PendingLandFetch completed = std::move(*fetch);
			DeferredSpellMove deferred = extract_deferred_spell_move(completed);
			state.clear_pending_choice();
			std::vector<TriggerSource> triggers;
			EnterBattlefieldOptions enter_opts;
			enter_opts.tapped = true;
			enter_opts.summoning_sick = false;
			(void)enter_battlefield(state, catalog, player, *ldef, enter_opts, triggers);
			shuffle_deck(ps.library, state.rng_state);
			append_log(state, player_label(player) + " fetches " + lname + " (tapped)");
			if (!completed.after_effects.empty() && !match_over(state))
			{
				std::optional<CardDef> src_def_buf;
				const EffectResolutionContext ctx =
					make_resumed_context(state, catalog, player, completed, src_def_buf);
				(void)resolve_effect_sequence(state, catalog, completed.after_effects, ctx,
											  triggers);
			}
			finalize_after_effect_sequence_with_deferred(state, catalog, triggers, &deferred);
			MatchCommand cmd;
			cmd.turn_number = pre_turn;
			cmd.phase = pre_phase;
			cmd.kind = CommandKind::resolve_land_fetch;
			cmd.player = player;
			cmd.mana_color = color;
			record_command(state, std::move(cmd));
			return true;
		}
	}
	return false;
}
} // namespace manaclub::rules
