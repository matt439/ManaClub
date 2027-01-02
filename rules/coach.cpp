#include "rules/coach.h"

#include "rules/ai.h"
#include "rules/ai_ismcts.h"
#include "rules/compact_sort.h"
#include "rules/view.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace manaclub::rules
{
namespace
{
	constexpr int coach_eval_scale = 10;
	constexpr int coach_terminal_eval = 10000;
	constexpr int coach_nonterminal_eval_cap = 8000;
	constexpr int coach_lethal_threshold = 9000;
	constexpr int coach_max_sims_per_decision = 24;

	std::uint64_t hash_u64(std::uint64_t h, std::uint64_t v) noexcept
	{
		h ^= v;
		h *= 1099511628211ULL;
		return h;
	}

	std::uint64_t view_coach_seed(const PlayerMatchView& view, std::size_t command_index) noexcept
	{
		std::uint64_t h = 14695981039346656037ULL;
		h = hash_u64(h, static_cast<std::uint64_t>(command_index));
		h = hash_u64(h, static_cast<std::uint64_t>(view.turn_number));
		h = hash_u64(h, static_cast<std::uint64_t>(view.phase));
		h = hash_u64(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(view.life[0])));
		h = hash_u64(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(view.life[1])));
		h = hash_u64(h, static_cast<std::uint64_t>(view.own_hand.size()));
		h = hash_u64(h, static_cast<std::uint64_t>(view.opponent_hand_size));
		h = hash_u64(h, static_cast<std::uint64_t>(view.battlefield.size()));
		h = hash_u64(h, static_cast<std::uint64_t>(view.stack.size()));
		h = hash_u64(h, static_cast<std::uint64_t>(view.viewer));
		return h;
	}

	int evaluate_coach_score(const MatchState& state, const CardCatalog& catalog, int player,
							 const AiProfile& profile) noexcept
	{
		if (state.winner.has_value())
		{
			return (*state.winner == player) ? coach_terminal_eval : -coach_terminal_eval;
		}
		if (state.is_draw)
		{
			return 0;
		}
		const int raw = evaluate_board(state, catalog, player, &profile);
		const std::int64_t scaled =
			static_cast<std::int64_t>(raw) * static_cast<std::int64_t>(coach_eval_scale);
		return static_cast<int>(std::clamp<std::int64_t>(
			scaled, -coach_nonterminal_eval_cap, coach_nonterminal_eval_cap));
	}

	bool has_any_legal_attacker(const MatchState& state, const CardCatalog& catalog,
								int player) noexcept
	{
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player || perm.tapped)
			{
				continue;
			}
			const CardDef* def = catalog.find(perm.card_id);
			if (def == nullptr || def->type != CardType::creature)
			{
				continue;
			}
			const KeywordFlags kw = effective_keywords(state, perm, catalog);
			if (kw.has(Keyword::defender) || kw.has(Keyword::cant_attack))
			{
				continue;
			}
			if (perm.summoning_sick && !kw.has(Keyword::haste))
			{
				continue;
			}
			return true;
		}
		return false;
	}

	bool has_any_legal_blocker(const MatchState& state, const CardCatalog& catalog,
							   int player) noexcept
	{
		if (state.combat.attackers.empty())
		{
			return false;
		}
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player || perm.tapped)
			{
				continue;
			}
			const CardDef* def = catalog.find(perm.card_id);
			if (def == nullptr || def->type != CardType::creature)
			{
				continue;
			}
			const KeywordFlags kw = effective_keywords(state, perm, catalog);
			if (kw.has(Keyword::cant_block))
			{
				continue;
			}
			return true;
		}
		return false;
	}

	bool has_any_proactive_action(const MatchState& state, const CardCatalog& catalog, int player)
	{
		const PlayerState& ps = state.players[static_cast<std::size_t>(player)];
		for (std::size_t i = 0; i < ps.hand.size(); ++i)
		{
			if (can_cast_card(state, catalog, player, i) ||
				can_cycle_card(state, catalog, player, i))
			{
				return true;
			}
		}
		for (std::size_t i = 0; i < ps.graveyard.size(); ++i)
		{
			if (can_cast_flashback(state, catalog, player, i))
			{
				return true;
			}
		}
		for (const Permanent& perm : state.battlefield)
		{
			if (perm.controller != player)
			{
				continue;
			}
			const CardDef* def = catalog.find(perm.card_id);
			if (def == nullptr)
			{
				continue;
			}
			for (std::size_t ai = 0; ai < def->activated_abilities.size(); ++ai)
			{
				if (can_activate_ability(state, catalog, player, perm.instance_id, ai))
				{
					return true;
				}
			}
			if (def->is_equipment)
			{
				for (const Permanent& target_perm : state.battlefield)
				{
					if (can_activate_equip(state, catalog, player, perm.instance_id,
										   target_perm.instance_id))
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	bool is_nontrivial_decision(const MatchState& state, const CardCatalog& catalog, int player,
								const MatchCommand& cmd)
	{
		if (cmd.player != player || match_over(state))
		{
			return false;
		}
		switch (cmd.kind)
		{
		case CommandKind::pass_priority:
			return has_any_proactive_action(state, catalog, player);
		case CommandKind::cast_spell:
		case CommandKind::cast_flashback:
		case CommandKind::cycle_card:
		case CommandKind::activate_ability:
		case CommandKind::activate_equip:
			return true;
		case CommandKind::declare_attackers:
			return has_any_legal_attacker(state, catalog, player);
		case CommandKind::declare_blockers:
			return has_any_legal_blocker(state, catalog, player);
		case CommandKind::order_blockers:
			return state.combat.blocks.size() >= 2;
		case CommandKind::choose_trigger_target:
		case CommandKind::resolve_scry_choice:
		case CommandKind::resolve_forced_discard:
		case CommandKind::resolve_forced_sacrifice:
		case CommandKind::resolve_land_fetch:
			return true;
		case CommandKind::mulligan_hand:
		case CommandKind::keep_hand:
		case CommandKind::put_hand_card_on_bottom:
		case CommandKind::tap_land_for_mana:
		case CommandKind::undo_last_land_tap:
		case CommandKind::undo_all_manual_land_taps:
		case CommandKind::undo_last_action:
		case CommandKind::play_land:
		case CommandKind::discard_card:
		case CommandKind::set_phase_stop:
		case CommandKind::set_auto_pass_mode:
			return false;
		case CommandKind::cast_escape:
		case CommandKind::cast_adventure_exile:
		case CommandKind::activate_loyalty_ability:
			return true;
		}
		return false;
	}

	bool is_combat_command(CommandKind kind) noexcept
	{
		return kind == CommandKind::declare_attackers || kind == CommandKind::declare_blockers ||
			   kind == CommandKind::order_blockers;
	}

	// Advances a coach simulation strictly through resolution of the current
	// stack/pending choice/combat step without letting an AI take new proactive
	// spells for `analyzed_player` (so a missed lethal stays accurately scored).
	void advance_coach_sim(MatchState& sim, const CardCatalog& catalog, int analyzed_player,
						   bool resolve_combat_phase)
	{
		const int opp = 1 - analyzed_player;
		AiProfile fast_profile = AiProfile::from_difficulty(AiDifficulty::rookie);
		fast_profile.use_lookahead = false;
		fast_profile.search_beam_width = 0;
		fast_profile.ismcts_determinizations = 0;
		fast_profile.max_instant_lookahead_sims = 0;

		const int start_turn = sim.turn_number;
		bool opp_responded = false;
		for (int step = 0; step < 32 && !match_over(sim); ++step)
		{
			if (sim.turn_number != start_turn)
			{
				break;
			}
			if (needs_scry_choice(sim))
			{
				const PendingScry* scry = sim.pending_scry();
				if (scry == nullptr)
				{
					break;
				}
				const int p = scry->player;
				const AiDecision d =
					choose_ai_action(sim, catalog, p, AiDifficulty::rookie, &fast_profile);
				if (!apply_ai_decision(sim, catalog, p, d))
				{
					break;
				}
				continue;
			}
			if (needs_forced_discard(sim))
			{
				const PendingDiscard* disc = sim.pending_discard();
				if (disc == nullptr)
				{
					break;
				}
				const int p = disc->player;
				const AiDecision d =
					choose_ai_action(sim, catalog, p, AiDifficulty::rookie, &fast_profile);
				if (!apply_ai_decision(sim, catalog, p, d))
				{
					break;
				}
				continue;
			}
			if (needs_forced_sacrifice(sim, catalog))
			{
				const PendingSacrifice* sac = sim.pending_sacrifice();
				if (sac == nullptr)
				{
					break;
				}
				const int p = sac->player;
				const AiDecision d =
					choose_ai_action(sim, catalog, p, AiDifficulty::rookie, &fast_profile);
				if (!apply_ai_decision(sim, catalog, p, d))
				{
					break;
				}
				continue;
			}
			if (needs_land_fetch(sim))
			{
				const PendingLandFetch* fetch = sim.pending_land_fetch();
				if (fetch == nullptr)
				{
					break;
				}
				const int p = fetch->player;
				const AiDecision d =
					choose_ai_action(sim, catalog, p, AiDifficulty::rookie, &fast_profile);
				if (!apply_ai_decision(sim, catalog, p, d))
				{
					break;
				}
				continue;
			}
			if (needs_trigger_target(sim))
			{
				if (sim.pending_triggers.empty())
				{
					break;
				}
				const int p = sim.pending_triggers.front().controller;
				const AiDecision d =
					choose_ai_action(sim, catalog, p, AiDifficulty::rookie, &fast_profile);
				if (!apply_ai_decision(sim, catalog, p, d))
				{
					break;
				}
				continue;
			}
			if (!sim.stack.empty())
			{
				if (!pass_priority(sim, catalog, sim.priority_player))
				{
					break;
				}
				continue;
			}
			if (resolve_combat_phase)
			{
				if (needs_blocker_declaration(sim))
				{
					const int def_p = 1 - sim.active_player;
					const AiDecision d =
						choose_ai_action(sim, catalog, def_p, AiDifficulty::rookie, &fast_profile);
					if (!apply_ai_decision(sim, catalog, def_p, d))
					{
						break;
					}
					continue;
				}
				if (needs_blocker_order(sim))
				{
					const int atk_p = sim.active_player;
					const AiDecision d =
						choose_ai_action(sim, catalog, atk_p, AiDifficulty::rookie, &fast_profile);
					if (!apply_ai_decision(sim, catalog, atk_p, d))
					{
						break;
					}
					continue;
				}
				const bool in_combat = sim.phase == Phase::combat_attackers ||
									   sim.phase == Phase::combat_blockers ||
									   sim.phase == Phase::combat_damage;
				if (in_combat)
				{
					if (!pass_priority(sim, catalog, sim.priority_player))
					{
						break;
					}
					continue;
				}
				break;
			}
			// Non-combat command: allow the opponent one symmetric response
			// window once stack and pending choices are clear, regardless of
			// how many steps the player's own stack took to resolve.
			if (sim.priority_player == opp && !opp_responded)
			{
				opp_responded = true;
				const AiDecision d =
					choose_ai_action(sim, catalog, opp, AiDifficulty::rookie, &fast_profile);
				if (d.kind == AiActionKind::pass)
				{
					break;
				}
				if (!apply_ai_decision(sim, catalog, opp, d))
				{
					break;
				}
				continue;
			}
			break;
		}
	}

	std::string summarize_command(const MatchState& state, const CardCatalog& catalog,
								  const MatchCommand& cmd)
	{
		const PlayerState& ps = state.players[static_cast<std::size_t>(cmd.player)];
		auto card_name = [&](const std::string& cid) -> std::string
		{
			if (const CardDef* def = catalog.find(cid))
			{
				return def->name;
			}
			return cid;
		};
		switch (cmd.kind)
		{
		case CommandKind::pass_priority:
			return state.stack.empty() ? "Pass priority" : "Let stack resolve";
		case CommandKind::cast_spell:
			if (cmd.zone_index < ps.hand.size())
			{
				return "Cast " + card_name(ps.hand[cmd.zone_index]);
			}
			return "Cast spell";
		case CommandKind::cast_flashback:
			if (cmd.zone_index < ps.graveyard.size())
			{
				return "Flashback " + card_name(ps.graveyard[cmd.zone_index]);
			}
			return "Cast flashback";
		case CommandKind::cycle_card:
			if (cmd.zone_index < ps.hand.size())
			{
				return "Cycle " + card_name(ps.hand[cmd.zone_index]);
			}
			return "Cycle card";
		case CommandKind::activate_ability:
			if (const Permanent* perm = find_permanent(state, cmd.permanent_id))
			{
				return "Activate " + card_name(perm->card_id);
			}
			return "Activate ability";
		case CommandKind::activate_equip:
			if (const Permanent* perm = find_permanent(state, cmd.permanent_id))
			{
				return "Equip " + card_name(perm->card_id);
			}
			return "Equip";
		case CommandKind::declare_attackers:
			return cmd.attacker_ids.empty()
					   ? "Declare no attackers"
					   : "Attack with " + std::to_string(cmd.attacker_ids.size()) + " creature(s)";
		case CommandKind::declare_blockers:
			return cmd.blocks.empty()
					   ? "Declare no blockers"
					   : "Assign " + std::to_string(cmd.blocks.size()) + " block(s)";
		case CommandKind::order_blockers:
			return "Order blockers";
		case CommandKind::choose_trigger_target:
			return "Choose trigger target";
		case CommandKind::resolve_scry_choice:
			return cmd.flag ? "Scry to bottom" : "Keep scry on top";
		case CommandKind::resolve_forced_discard:
			return "Discard a card";
		case CommandKind::resolve_forced_sacrifice:
			return "Sacrifice a creature";
		case CommandKind::resolve_land_fetch:
			return "Fetch a basic land";
		case CommandKind::mulligan_hand:
		case CommandKind::keep_hand:
		case CommandKind::put_hand_card_on_bottom:
		case CommandKind::tap_land_for_mana:
		case CommandKind::undo_last_land_tap:
		case CommandKind::undo_all_manual_land_taps:
		case CommandKind::undo_last_action:
		case CommandKind::play_land:
		case CommandKind::discard_card:
		case CommandKind::set_phase_stop:
		case CommandKind::set_auto_pass_mode:
		case CommandKind::cast_escape:
		case CommandKind::cast_adventure_exile:
		case CommandKind::activate_loyalty_ability:
			return std::string(to_string(cmd.kind));
		}
		return "Play";
	}

	std::string clean_ai_summary(const std::string& summary)
	{
		if (summary.rfind("AI ", 0) == 0 && summary.size() > 3)
		{
			std::string out = summary.substr(3);
			if (out[0] >= 'a' && out[0] <= 'z')
			{
				out[0] = static_cast<char>(out[0] - ('a' - 'A'));
			}
			return out;
		}
		return summary;
	}

	std::string classify_blunder(CommandKind played_kind, bool stack_was_empty,
								 const AiDecision& rec, int eval_after, int best_alt_eval)
	{
		if (best_alt_eval >= coach_lethal_threshold && eval_after < coach_lethal_threshold)
		{
			return "MISSED LETHAL";
		}
		if (is_combat_command(played_kind))
		{
			return "COMBAT BLUNDER";
		}
		if (played_kind == CommandKind::pass_priority && stack_was_empty &&
			(rec.kind == AiActionKind::cast_spell || rec.kind == AiActionKind::cast_flashback ||
			 rec.kind == AiActionKind::activate_ability ||
			 rec.kind == AiActionKind::activate_equip || rec.kind == AiActionKind::cycle_card))
		{
			return "MANA EFFICIENCY";
		}
		return "BETTER PLAY";
	}
} // namespace

std::vector<BlunderMoment> analyze_match_blunders(const MatchState& initial_state,
												  std::span<const MatchCommand> commands,
												  const CardCatalog& catalog, int analyzed_player,
												  std::size_t max_moments, int min_swing)
{
	std::vector<BlunderMoment> moments;
	if ((analyzed_player != 0 && analyzed_player != 1) || max_moments == 0)
	{
		return moments;
	}

	MatchState state;
	copy_for_sim(initial_state, state);

	AiProfile coach_profile = AiProfile::from_difficulty(AiDifficulty::master);
	coach_profile.search_beam_width = 4;
	coach_profile.ismcts_determinizations = 2;
	coach_profile.max_instant_lookahead_sims = 4;

	MatchState det_state;
	MatchState played_sim;
	MatchState rec_sim;
	AiThinkJob think_job;
	std::optional<BlunderMoment> divergence_notice;

	for (std::size_t i = 0; i < commands.size(); ++i)
	{
		if (match_over(state))
		{
			break;
		}
		const MatchCommand& cmd = commands[i];
		if (is_nontrivial_decision(state, catalog, analyzed_player, cmd))
		{
			const PlayerMatchView view = make_player_view(state, analyzed_player, &catalog);
			const std::uint64_t seed = view_coach_seed(view, i);
			sample_determinization(view, catalog, {}, seed, det_state);
			det_state.players[0].adventure_exile = state.players[0].adventure_exile;
			det_state.players[1].adventure_exile = state.players[1].adventure_exile;

			const int eval_before =
				evaluate_coach_score(det_state, catalog, analyzed_player, coach_profile);
			const bool resolve_combat = is_combat_command(cmd.kind);
			const bool stack_was_empty = det_state.stack.empty();

			copy_for_sim(det_state, played_sim);
			if (apply_command(played_sim, catalog, cmd))
			{
				advance_coach_sim(played_sim, catalog, analyzed_player, resolve_combat);
				const int eval_after =
					evaluate_coach_score(played_sim, catalog, analyzed_player, coach_profile);

				begin_ai_think(think_job, det_state, analyzed_player, AiDifficulty::master,
							   &coach_profile);
				const bool finished = step_ai_think(think_job, det_state, catalog,
													coach_max_sims_per_decision, &coach_profile);
				if (finished || think_job.has_best_decision)
				{
					const AiDecision& rec = think_job.best_decision;
					copy_for_sim(det_state, rec_sim);
					if (apply_ai_decision(rec_sim, catalog, analyzed_player, rec))
					{
						advance_coach_sim(rec_sim, catalog, analyzed_player, resolve_combat);
						const int best_alt_eval =
							evaluate_coach_score(rec_sim, catalog, analyzed_player, coach_profile);
						const int swing = best_alt_eval - eval_after;
						if (swing >= min_swing)
						{
							BlunderMoment moment;
							moment.command_index = i;
							moment.turn_number = view.turn_number;
							moment.phase = view.phase;
							moment.eval_before = eval_before;
							moment.eval_after = eval_after;
							moment.best_alt_eval = best_alt_eval;
							moment.swing = swing;
							moment.played_summary = summarize_command(det_state, catalog, cmd);
							moment.recommended_summary = clean_ai_summary(rec.summary);
							moment.category = classify_blunder(cmd.kind, stack_was_empty, rec,
															   eval_after, best_alt_eval);
							moments.push_back(std::move(moment));
						}
					}
				}
			}
		}

		if (!apply_command(state, catalog, cmd))
		{
			BlunderMoment div;
			div.command_index = i;
			div.turn_number = state.turn_number;
			div.phase = state.phase;
			div.swing = 0;
			div.played_summary =
				"Replay diverged at command " + std::to_string(i) + " (" +
				summarize_command(state, catalog, cmd) + ")";
			div.recommended_summary =
				"Skipped remaining " + std::to_string(commands.size() - i) + " command(s)";
			div.category = "REPLAY DIVERGENCE";
			divergence_notice = std::move(div);
			break;
		}
	}

	compact_sort(moments.begin(), moments.end(),
				 [](const BlunderMoment& a, const BlunderMoment& b) noexcept
				 {
					 if (a.swing != b.swing)
					 {
						 return a.swing > b.swing;
					 }
					 return a.command_index < b.command_index;
				 });
	const std::size_t blunder_cap =
		(divergence_notice.has_value() && max_moments > 0) ? (max_moments - 1) : max_moments;
	if (moments.size() > blunder_cap)
	{
		moments.resize(blunder_cap);
	}
	if (divergence_notice.has_value())
	{
		moments.push_back(std::move(*divergence_notice));
	}
	return moments;
}
} // namespace manaclub::rules
