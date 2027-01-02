#include "rules/ai_ismcts.h"

#include "rules/compact_sort.h"
#include "rules/internal/ai_internal.h"
#include "rules/mana.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace manaclub::rules
{
namespace
{
	std::uint64_t splitmix64_next(std::uint64_t& state) noexcept
	{
		state += 0x9E3779B97F4A7C15ULL;
		std::uint64_t z = state;
		z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
		z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
		return z ^ (z >> 31U);
	}

	template <typename T> void deterministic_shuffle(std::vector<T>& items, std::uint64_t& rng)
	{
		if (items.size() <= 1)
		{
			return;
		}
		for (std::size_t i = items.size() - 1; i > 0; --i)
		{
			const std::size_t j = static_cast<std::size_t>(splitmix64_next(rng) % (i + 1));
			std::swap(items[i], items[j]);
		}
	}

	std::uint64_t hash_mix(std::uint64_t seed, std::uint64_t value) noexcept
	{
		seed ^= value + 0x9E3779B97F4A7C15ULL + (seed << 6U) + (seed >> 2U);
		return seed;
	}

	bool is_basic_land_def(const CardDef& def) noexcept
	{
		if (def.type != CardType::land || def.enters_tapped)
		{
			return false;
		}
		if (card_mana_colors(def).size() != 1)
		{
			return false;
		}
		return !card_has_subtype(def, "Nonbasic");
	}

	ManaColorFlags reveal_card_colors(const CardDef& def) noexcept
	{
		ManaColorFlags flags = card_color_flags(def);
		if (def.type == CardType::land)
		{
			for (const ManaColor mc : card_mana_colors(def))
			{
				flags.add(mc);
			}
		}
		return flags;
	}

	ManaColorFlags collect_player_revealed_colors(const PlayerMatchView& view,
												  const CardCatalog& catalog, int player,
												  bool include_own_hand) noexcept
	{
		ManaColorFlags colors{};
		auto add_id = [&](std::string_view cid) noexcept
		{
			if (const CardDef* def = catalog.find(cid))
			{
				colors.bits |= reveal_card_colors(*def).bits;
			}
		};
		for (const Permanent& perm : view.battlefield)
		{
			if (perm.controller == player && !perm.is_token)
			{
				add_id(perm.card_id);
			}
		}
		const std::size_t p_idx = static_cast<std::size_t>(player);
		for (const std::string& cid : view.graveyards[p_idx])
		{
			add_id(cid);
		}
		for (const std::string& cid : view.exiles[p_idx])
		{
			add_id(cid);
		}
		for (const StackItem& item : view.stack)
		{
			if (item.controller == player && item.kind == StackItemKind::spell)
			{
				add_id(item.card_id);
			}
		}
		if (include_own_hand && player == view.viewer)
		{
			for (const std::string& cid : view.own_hand)
			{
				add_id(cid);
			}
		}
		return colors;
	}

	bool card_matches_color_filter(const CardDef& def, ManaColorFlags colors) noexcept
	{
		if (colors.bits == 0)
		{
			return true;
		}
		const ManaColorFlags card_cols = reveal_card_colors(def);
		if (card_cols.bits == 0)
		{
			// Colorless cards (artifacts / colorless spells) fit any deck.
			return def.type != CardType::land;
		}
		// Require every color on the card to be within the revealed color set.
		return (card_cols.bits & ~colors.bits) == 0;
	}

	std::vector<std::string> build_color_matched_pool(const CardCatalog& catalog,
													  ManaColorFlags colors)
	{
		std::vector<std::string> pool;
		pool.reserve(catalog.size());
		for (const CardDef& def : catalog.all())
		{
			if (!def.is_token && card_matches_color_filter(def, colors))
			{
				pool.push_back(def.id);
			}
		}
		if (pool.empty())
		{
			for (const CardDef& def : catalog.all())
			{
				if (!def.is_token)
				{
					pool.push_back(def.id);
				}
			}
		}
		return pool;
	}

	std::vector<std::string> draw_without_replacement(std::vector<std::string>& primary_pool,
													  const std::vector<std::string>& refill_pool,
													  std::size_t count, std::uint64_t& rng)
	{
		std::vector<std::string> drawn;
		drawn.reserve(count);
		if (count == 0)
		{
			return drawn;
		}
		while (drawn.size() < count)
		{
			if (primary_pool.empty())
			{
				if (refill_pool.empty())
				{
					break;
				}
				primary_pool = refill_pool;
				deterministic_shuffle(primary_pool, rng);
			}
			drawn.push_back(std::move(primary_pool.back()));
			primary_pool.pop_back();
		}
		return drawn;
	}

	bool beam_candidate_better(const AiBeamCandidate& a, const AiBeamCandidate& b) noexcept
	{
		if (a.base_score != b.base_score)
		{
			return a.base_score > b.base_score;
		}
		if (a.decision.kind != b.decision.kind)
		{
			return static_cast<unsigned>(a.decision.kind) < static_cast<unsigned>(b.decision.kind);
		}
		if (a.decision.hand_index != b.decision.hand_index)
		{
			return a.decision.hand_index < b.decision.hand_index;
		}
		if (a.decision.graveyard_index != b.decision.graveyard_index)
		{
			return a.decision.graveyard_index < b.decision.graveyard_index;
		}
		if (a.decision.perm_id != b.decision.perm_id)
		{
			return a.decision.perm_id < b.decision.perm_id;
		}
		if (a.decision.ability_index != b.decision.ability_index)
		{
			return a.decision.ability_index < b.decision.ability_index;
		}
		if (a.decision.chosen_mode != b.decision.chosen_mode)
		{
			return a.decision.chosen_mode < b.decision.chosen_mode;
		}
		if (a.decision.chosen_x != b.decision.chosen_x)
		{
			return a.decision.chosen_x < b.decision.chosen_x;
		}
		if (a.decision.scry_put_on_bottom != b.decision.scry_put_on_bottom)
		{
			return a.decision.scry_put_on_bottom < b.decision.scry_put_on_bottom;
		}
		if (a.decision.target.kind != b.decision.target.kind)
		{
			return static_cast<unsigned>(a.decision.target.kind) <
				   static_cast<unsigned>(b.decision.target.kind);
		}
		return a.decision.target.id < b.decision.target.id;
	}

	bool same_beam_action(const AiDecision& a, const AiDecision& b) noexcept
	{
		return a.kind == b.kind && a.hand_index == b.hand_index &&
			   a.graveyard_index == b.graveyard_index && a.perm_id == b.perm_id &&
			   a.ability_index == b.ability_index && a.chosen_mode == b.chosen_mode &&
			   a.chosen_x == b.chosen_x && a.scry_put_on_bottom == b.scry_put_on_bottom &&
			   a.target == b.target && a.secondary_target == b.secondary_target &&
			   a.blocks == b.blocks;
	}

	void advance_shallow_ismcts_rollout(MatchState& sim, const CardCatalog& catalog, int ai_player)
	{
		const int opp = 1 - ai_player;
		internal::advance_sim_after_action(sim, catalog, ai_player, 12);

		AiProfile reply_profile = AiProfile::from_difficulty(AiDifficulty::rookie);
		reply_profile.use_lookahead = false;
		reply_profile.search_beam_width = 0;
		reply_profile.ismcts_determinizations = 0;
		reply_profile.max_instant_lookahead_sims = 0;

		// Simulate up to 6 shallow half-steps covering the opponent's best
		// determinized reply and resolving any stack/pending choice it creates.
		for (int step = 0; step < 6 && !match_over(sim); ++step)
		{
			if (needs_scry_choice(sim))
			{
				const PendingScry* scry = sim.pending_scry();
				if (scry == nullptr || scry->player != opp)
				{
					break;
				}
				const AiDecision d =
					choose_ai_action(sim, catalog, opp, AiDifficulty::rookie, &reply_profile);
				if (!apply_ai_decision(sim, catalog, opp, d))
				{
					break;
				}
				continue;
			}
			if (needs_forced_discard(sim))
			{
				const PendingDiscard* disc = sim.pending_discard();
				if (disc == nullptr || disc->player != opp)
				{
					break;
				}
				const AiDecision d =
					choose_ai_action(sim, catalog, opp, AiDifficulty::rookie, &reply_profile);
				if (!apply_ai_decision(sim, catalog, opp, d))
				{
					break;
				}
				continue;
			}
			if (needs_forced_sacrifice(sim, catalog))
			{
				const PendingSacrifice* sac = sim.pending_sacrifice();
				if (sac == nullptr || sac->player != opp)
				{
					break;
				}
				const AiDecision d =
					choose_ai_action(sim, catalog, opp, AiDifficulty::rookie, &reply_profile);
				if (!apply_ai_decision(sim, catalog, opp, d))
				{
					break;
				}
				continue;
			}
			if (needs_land_fetch(sim))
			{
				const PendingLandFetch* fetch = sim.pending_land_fetch();
				if (fetch == nullptr || fetch->player != opp)
				{
					break;
				}
				const AiDecision d =
					choose_ai_action(sim, catalog, opp, AiDifficulty::rookie, &reply_profile);
				if (!apply_ai_decision(sim, catalog, opp, d))
				{
					break;
				}
				continue;
			}
			if (needs_trigger_target(sim))
			{
				if (sim.pending_triggers.empty() || sim.pending_triggers.front().controller != opp)
				{
					break;
				}
				const AiDecision d =
					choose_ai_action(sim, catalog, opp, AiDifficulty::rookie, &reply_profile);
				if (!apply_ai_decision(sim, catalog, opp, d))
				{
					break;
				}
				continue;
			}
			if (needs_blocker_declaration(sim) && (1 - sim.active_player) == opp)
			{
				const AiDecision d =
					choose_ai_action(sim, catalog, opp, AiDifficulty::rookie, &reply_profile);
				if (!apply_ai_decision(sim, catalog, opp, d))
				{
					break;
				}
				continue;
			}
			if (sim.priority_player == opp)
			{
				const AiDecision d =
					choose_ai_action(sim, catalog, opp, AiDifficulty::rookie, &reply_profile);
				if (d.kind == AiActionKind::pass)
				{
					if (!pass_priority(sim, catalog, opp))
					{
						break;
					}
					internal::advance_sim_after_action(sim, catalog, ai_player, 8);
					break;
				}
				if (!apply_ai_decision(sim, catalog, opp, d))
				{
					break;
				}
				internal::advance_sim_after_action(sim, catalog, ai_player, 8);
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
			break;
		}
	}
} // namespace

void sample_determinization(const PlayerMatchView& view, const CardCatalog& catalog,
							std::span<const std::string> opp_prior_pool, std::uint64_t seed,
							MatchState& out_state)
{
	const int viewer = (view.viewer == 1) ? 1 : 0;
	const int opp = 1 - viewer;

	out_state = MatchState{};
	out_state.record_log = false;
	out_state.record_commands = false;
	out_state.record_events = false;
	out_state.initial_seed = seed;
	out_state.rng_state = (seed != 0) ? seed : 0x9E3779B97F4A7C15ULL;
	out_state.active_player = (view.active_player == 1) ? 1 : 0;
	out_state.priority_player = (view.priority_player == 1) ? 1 : 0;
	out_state.starting_player = (view.starting_player == 1) ? 1 : 0;
	out_state.turn_number = std::max(1, view.turn_number);
	out_state.phase = view.phase;
	out_state.winner = view.winner;
	out_state.is_draw = view.is_draw;
	out_state.battlefield = view.battlefield; // preserves loyalty_counters, loyalty_activated_this_turn, transformed
	out_state.stack = view.stack;
	out_state.combat = view.combat; // preserves attacker_ally_targets
	out_state.pending_choice = view.pending_choice;
	out_state.stats = view.stats;
	out_state.config = view.config; // preserves max_ally_slots
	// Note: PlayerMatchView does not yet carry adventure_exile (outside Wave 2
	// header scope); step_ismcts_beam copies the public adventure_exile zones
	// from the live MatchState immediately after sample_determinization().
	out_state.next_command_seq = 1;
	out_state.next_event_seq = 1;

	int max_instance_id = 0;
	for (const Permanent& perm : out_state.battlefield)
	{
		max_instance_id = std::max(max_instance_id, perm.instance_id);
	}
	int max_stack_id = 0;
	for (const StackItem& item : out_state.stack)
	{
		max_stack_id = std::max(max_stack_id, item.stack_id);
		max_instance_id = std::max(max_instance_id, item.source_permanent_id);
	}
	for (std::size_t p = 0; p < 2; ++p)
	{
		PlayerState& ps = out_state.players[p];
		ps.life = view.life[p];
		ps.graveyard = view.graveyards[p];
		ps.graveyard_ids = view.graveyard_ids[p];
		for (const int gid : ps.graveyard_ids)
		{
			max_instance_id = std::max(max_instance_id, gid);
		}
		ps.exile = view.exiles[p];
		ps.mana_pool = view.mana_pools[p];
		ps.lands_played_this_turn = std::max(0, view.lands_played_this_turn[p]);
		ps.mulligan_kept = (view.phase != Phase::mulligan);
	}
	out_state.next_instance_id = std::max(1, max_instance_id + 1);
	out_state.next_stack_id = std::max(1, max_stack_id + 1);

	// Copy the viewer's own known hand verbatim.
	out_state.players[static_cast<std::size_t>(viewer)].hand = view.own_hand;

	// Build opponent's revealed card counts to sample unseen cards without replacement.
	std::uint64_t opp_rng = hash_mix(out_state.rng_state, 0xD1B54A32D192ED03ULL);
	std::unordered_map<std::string, int, TransparentStringHash, std::equal_to<>> opp_revealed;
	auto mark_revealed = [&](const std::string& cid)
	{
		if (!cid.empty() && catalog.find(cid) != nullptr)
		{
			++opp_revealed[cid];
		}
	};
	for (const Permanent& perm : view.battlefield)
	{
		if (perm.controller == opp && !perm.is_token)
		{
			mark_revealed(perm.card_id);
		}
	}
	for (const std::string& cid : view.graveyards[static_cast<std::size_t>(opp)])
	{
		mark_revealed(cid);
	}
	for (const std::string& cid : view.exiles[static_cast<std::size_t>(opp)])
	{
		mark_revealed(cid);
	}
	for (const StackItem& item : view.stack)
	{
		if (item.controller == opp && item.kind == StackItemKind::spell)
		{
			mark_revealed(item.card_id);
		}
	}

	std::vector<std::string> opp_refill_pool;
	std::vector<std::string> opp_unseen_pool;
	if (!opp_prior_pool.empty())
	{
		opp_refill_pool.reserve(opp_prior_pool.size());
		opp_unseen_pool.reserve(opp_prior_pool.size());
		for (const std::string& cid : opp_prior_pool)
		{
			if (catalog.find(cid) == nullptr)
			{
				continue;
			}
			opp_refill_pool.push_back(cid);
			auto it = opp_revealed.find(cid);
			if (it != opp_revealed.end() && it->second > 0)
			{
				--it->second;
			}
			else
			{
				opp_unseen_pool.push_back(cid);
			}
		}
	}
	if (opp_refill_pool.empty())
	{
		const ManaColorFlags opp_colors =
			collect_player_revealed_colors(view, catalog, opp, false);
		opp_refill_pool = build_color_matched_pool(catalog, opp_colors);
		opp_unseen_pool = opp_refill_pool;
	}

	deterministic_shuffle(opp_unseen_pool, opp_rng);
	const std::size_t opp_total_hidden = view.opponent_hand_size + view.opponent_library_size;
	std::vector<std::string> opp_drawn =
		draw_without_replacement(opp_unseen_pool, opp_refill_pool, opp_total_hidden, opp_rng);
	PlayerState& opp_ps = out_state.players[static_cast<std::size_t>(opp)];
	opp_ps.hand.assign(opp_drawn.begin(),
					   opp_drawn.begin() + static_cast<std::ptrdiff_t>(
											   std::min(view.opponent_hand_size, opp_drawn.size())));
	if (opp_drawn.size() > view.opponent_hand_size)
	{
		opp_ps.library.assign(
			opp_drawn.begin() + static_cast<std::ptrdiff_t>(view.opponent_hand_size),
			opp_drawn.end());
	}

	// Sample viewer's own hidden library strictly from revealed view info.
	if (view.own_library_size > 0)
	{
		std::uint64_t own_rng = hash_mix(out_state.rng_state, 0x94D049BB133111EBULL);
		const ManaColorFlags own_colors =
			collect_player_revealed_colors(view, catalog, viewer, true);
		std::vector<std::string> own_refill_pool = build_color_matched_pool(catalog, own_colors);
		std::vector<std::string> own_unseen_pool = own_refill_pool;
		deterministic_shuffle(own_unseen_pool, own_rng);
		PlayerState& own_ps = out_state.players[static_cast<std::size_t>(viewer)];
		own_ps.library = draw_without_replacement(own_unseen_pool, own_refill_pool,
												  view.own_library_size, own_rng);

		if (view.own_library_has_basic_land && !own_ps.library.empty())
		{
			bool has_basic = false;
			for (const std::string& cid : own_ps.library)
			{
				if (const CardDef* def = catalog.find(cid);
					def != nullptr && is_basic_land_def(*def))
				{
					has_basic = true;
					break;
				}
			}
			if (!has_basic)
			{
				std::string fallback_basic;
				for (const CardDef& def : catalog.all())
				{
					if (def.is_token || !is_basic_land_def(def))
					{
						continue;
					}
					if (own_colors.bits == 0 ||
						(reveal_card_colors(def).bits & own_colors.bits) != 0)
					{
						fallback_basic = def.id;
						break;
					}
					if (fallback_basic.empty())
					{
						fallback_basic = def.id;
					}
				}
				if (!fallback_basic.empty())
				{
					own_ps.library.back() = std::move(fallback_basic);
				}
			}
		}
	}

	// Maintain PendingChoice invariants on the reconstructed state.
	if (out_state.pending_choice.has_value())
	{
		if (PendingScry* scry = std::get_if<PendingScry>(&*out_state.pending_choice))
		{
			if (scry->cards.empty())
			{
				const PlayerState& sp = out_state.players[static_cast<std::size_t>(scry->player)];
				if (!sp.library.empty())
				{
					scry->cards.push_back(sp.library.back());
				}
				else
				{
					out_state.pending_choice.reset();
				}
			}
		}
		else if (PendingDiscard* disc = std::get_if<PendingDiscard>(&*out_state.pending_choice))
		{
			const PlayerState& dp = out_state.players[static_cast<std::size_t>(disc->player)];
			if (disc->remaining <= 0 || dp.hand.empty())
			{
				out_state.pending_choice.reset();
			}
		}
		else if (PendingSacrifice* sac = std::get_if<PendingSacrifice>(&*out_state.pending_choice))
		{
			bool has_creature = false;
			for (const Permanent& perm : out_state.battlefield)
			{
				if (perm.controller != sac->player)
				{
					continue;
				}
				if (const CardDef* def = catalog.find(perm.card_id);
					def != nullptr && def->type == CardType::creature)
				{
					has_creature = true;
					break;
				}
			}
			if (sac->remaining <= 0 || !has_creature)
			{
				out_state.pending_choice.reset();
			}
		}
		else if (PendingLandFetch* fetch =
					 std::get_if<PendingLandFetch>(&*out_state.pending_choice))
		{
			if (fetch->available_colors.empty())
			{
				out_state.pending_choice.reset();
			}
		}
		else if (std::holds_alternative<PendingTriggerTarget>(*out_state.pending_choice))
		{
			if (out_state.pending_triggers.empty())
			{
				out_state.pending_choice.reset();
			}
		}
	}
}

void record_beam_candidate(AiThinkJob& job, const AiDecision& decision, int base_score)
{
	if (job.profile.search_beam_width <= 0 || job.profile.ismcts_determinizations <= 0 ||
		!job.profile.use_lookahead)
	{
		return;
	}
	const std::size_t max_k = static_cast<std::size_t>(job.profile.search_beam_width);
	for (AiBeamCandidate& existing : job.top_candidates)
	{
		if (same_beam_action(existing.decision, decision))
		{
			if (base_score > existing.base_score)
			{
				existing.decision = decision;
				existing.base_score = base_score;
				compact_sort(job.top_candidates.begin(), job.top_candidates.end(),
							 [](const AiBeamCandidate& a, const AiBeamCandidate& b) noexcept
							 { return beam_candidate_better(a, b); });
			}
			return;
		}
	}
	AiBeamCandidate cand;
	cand.decision = decision;
	cand.base_score = base_score;
	if (job.top_candidates.size() < max_k)
	{
		job.top_candidates.push_back(std::move(cand));
		compact_sort(job.top_candidates.begin(), job.top_candidates.end(),
					 [](const AiBeamCandidate& a, const AiBeamCandidate& b) noexcept
					 { return beam_candidate_better(a, b); });
		return;
	}
	if (beam_candidate_better(cand, job.top_candidates.back()))
	{
		job.top_candidates.back() = std::move(cand);
		compact_sort(job.top_candidates.begin(), job.top_candidates.end(),
					 [](const AiBeamCandidate& a, const AiBeamCandidate& b) noexcept
					 { return beam_candidate_better(a, b); });
	}
}

bool step_ismcts_beam(AiThinkJob& job, const MatchState& state, const CardCatalog& catalog,
					  const AiProfile& profile, int budget, int& sims_this_tick,
					  std::span<const std::string> opp_prior_pool)
{
	const std::size_t det_count =
		static_cast<std::size_t>(std::max(0, profile.ismcts_determinizations));
	const std::size_t beam_size = job.top_candidates.size();
	if (det_count == 0 || beam_size < 2 || !profile.use_lookahead)
	{
		return true;
	}
	if (job.beam_score_sums.size() != beam_size)
	{
		job.beam_score_sums.assign(beam_size, 0);
		job.beam_eval_counts.assign(beam_size, 0);
		job.beam_win_counts.assign(beam_size, 0);
		job.beam_cursor = 0;
		job.beam_det_cursor = 0;
	}

	const PlayerMatchView view = make_player_view(state, job.ai_player, &catalog);
	while (job.beam_det_cursor < det_count)
	{
		while (job.beam_cursor < beam_size)
		{
			if (sims_this_tick >= budget)
			{
				return false;
			}
			const std::size_t ci = job.beam_cursor;
			const std::uint64_t det_seed =
				hash_mix(job.state_fingerprint, static_cast<std::uint64_t>(job.beam_det_cursor + 1));
			sample_determinization(view, catalog, opp_prior_pool, det_seed, job.sim_scratch);
			// Preserve public face-up adventure exile zones pending PlayerMatchView::adventure_exile.
			job.sim_scratch.players[0].adventure_exile = state.players[0].adventure_exile;
			job.sim_scratch.players[1].adventure_exile = state.players[1].adventure_exile;
			const AiBeamCandidate& cand = job.top_candidates[ci];
			if (apply_ai_decision(job.sim_scratch, catalog, job.ai_player, cand.decision))
			{
				advance_shallow_ismcts_rollout(job.sim_scratch, catalog, job.ai_player);
				const int eval =
					evaluate_board(job.sim_scratch, catalog, job.ai_player, &profile);
				if (job.sim_scratch.winner.has_value())
				{
					if (*job.sim_scratch.winner == job.ai_player)
					{
						++job.beam_win_counts[ci];
					}
					else
					{
						--job.beam_win_counts[ci];
					}
				}
				// Clamp non-terminal noise cleanly while still rewarding wins and
				// heavily penalizing losses.
				const int raw_delta = eval - job.base_board_score;
				const int clamped_delta = std::clamp(raw_delta, -2000, 2000);
				job.beam_score_sums[ci] += static_cast<std::int64_t>(clamped_delta);
				++job.beam_eval_counts[ci];
			}
			++sims_this_tick;
			++job.sims_executed;
			++job.beam_cursor;
		}
		job.beam_cursor = 0;
		++job.beam_det_cursor;
	}

	// Pick the best evaluated candidate across determinizations (net wins
	// minus losses first, then combined heuristic + determinized board delta).
	// Skip candidates with eval_cnt == 0 so unverified/illegal actions never
	// win on a stale base_score.
	bool found_valid = false;
	std::size_t best_idx = 0;
	int best_wins = std::numeric_limits<int>::min();
	std::int64_t best_combined = std::numeric_limits<std::int64_t>::min();
	for (std::size_t i = 0; i < beam_size; ++i)
	{
		const int eval_cnt = job.beam_eval_counts[i];
		if (eval_cnt <= 0)
		{
			continue;
		}
		const int wins = job.beam_win_counts[i];
		const std::int64_t mean_delta =
			job.beam_score_sums[i] / static_cast<std::int64_t>(eval_cnt);
		// base_score from evaluate_card_mode already bakes in single-world
		// delta / 2; weight mean_delta by 1/2 so the rollout delta is not
		// double-counted against base_score.
		const std::int64_t combined =
			static_cast<std::int64_t>(job.top_candidates[i].base_score) + (mean_delta / 2);
		const bool better = !found_valid || (wins > best_wins) ||
							(wins == best_wins && combined > best_combined);
		if (better)
		{
			found_valid = true;
			best_wins = wins;
			best_combined = combined;
			best_idx = i;
		}
	}

	// Preserve any higher-scoring baseline decision only if the beam itself
	// found zero valid evaluations; otherwise adopt the beam winner.
	if (found_valid)
	{
		const AiBeamCandidate& winner = job.top_candidates[best_idx];
		job.best_decision = winner.decision;
		job.best_score = winner.base_score;
		job.has_best_decision = true;
	}
	return true;
}
} // namespace manaclub::rules
