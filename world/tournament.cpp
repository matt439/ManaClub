#include "world/tournament.h"
#include "rules/compact_sort.h"

#include "rules/catalog.h"
#include "world/modifiers.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <ctime>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>

namespace manaclub::world
{
namespace
{
	std::uint64_t next_rng(std::uint64_t& state) noexcept
	{
		state += 0x9e3779b97f4a7c15ULL;
		std::uint64_t z = state;
		z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
		z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
		return z ^ (z >> 31);
	}

	struct CandidateNpc
	{
		std::size_t club_index = 0;
		const ClubDef* club = nullptr;
		const NpcDef* npc = nullptr;
	};

	struct NpcPools
	{
		std::vector<CandidateNpc> all;
		std::vector<CandidateNpc> members;
		std::vector<CandidateNpc> leaders;
		std::vector<CandidateNpc> champions;
	};

	void add_candidate(NpcPools& pools, std::size_t club_index, const ClubDef& club,
					   const NpcDef& npc)
	{
		const CandidateNpc cand{club_index, &club, &npc};
		pools.all.push_back(cand);
		switch (npc.role)
		{
		case NpcRole::member:
			pools.members.push_back(cand);
			break;
		case NpcRole::leader:
		case NpcRole::rival:
			pools.leaders.push_back(cand);
			break;
		case NpcRole::champion:
			pools.champions.push_back(cand);
			break;
		}
	}

	NpcPools collect_npc_pools(const PackData& pack)
	{
		NpcPools pools;
		NpcPools hidden_pools;
		for (std::size_t ci = 0; ci < pack.clubs.size(); ++ci)
		{
			const ClubDef& club = pack.clubs[ci];
			for (const NpcDef& npc : club.npcs)
			{
				const bool is_hidden =
					npc.unlock_condition.has_value() && npc.unlock_condition->hidden_until_unlocked;
				if (is_hidden)
				{
					add_candidate(hidden_pools, ci, club, npc);
				}
				else
				{
					add_candidate(pools, ci, club, npc);
				}
			}
		}
		return pools.all.empty() ? hidden_pools : pools;
	}

	void collect_fresh_indices(const std::vector<CandidateNpc>& pool,
							   const std::vector<std::string>& used_ids,
							   std::vector<std::size_t>& out)
	{
		out.clear();
		for (std::size_t i = 0; i < pool.size(); ++i)
		{
			if (std::find(used_ids.begin(), used_ids.end(), pool[i].npc->id) == used_ids.end())
			{
				out.push_back(i);
			}
		}
	}

	CandidateNpc pick_unique(const std::vector<CandidateNpc>& pool,
							 const std::vector<CandidateNpc>& fallback_pool,
							 std::vector<std::string>& used_ids, std::uint64_t& rng)
	{
		const std::vector<CandidateNpc>& src = pool.empty() ? fallback_pool : pool;
		std::vector<std::size_t> fresh;
		collect_fresh_indices(src, used_ids, fresh);
		if (!fresh.empty())
		{
			const CandidateNpc pick =
				src[fresh[static_cast<std::size_t>(next_rng(rng) % fresh.size())]];
			used_ids.push_back(pick.npc->id);
			return pick;
		}
		if (&src != &fallback_pool && !fallback_pool.empty())
		{
			collect_fresh_indices(fallback_pool, used_ids, fresh);
			if (!fresh.empty())
			{
				const CandidateNpc pick =
					fallback_pool[fresh[static_cast<std::size_t>(next_rng(rng) % fresh.size())]];
				used_ids.push_back(pick.npc->id);
				return pick;
			}
		}
		return src[static_cast<std::size_t>(next_rng(rng) % src.size())];
	}

	int saturating_add_int(int a, int b) noexcept
	{
		if (b > 0)
		{
			if (a > std::numeric_limits<int>::max() - b)
			{
				return std::numeric_limits<int>::max();
			}
		}
		else if (b < 0)
		{
			if (a < std::numeric_limits<int>::min() - b)
			{
				return std::numeric_limits<int>::min();
			}
		}
		return a + b;
	}

	void add_saturated(int& target, int delta) noexcept
	{
		if (delta > 0)
		{
			target = saturating_add_int(std::max(0, target), delta);
		}
	}

	void inc_saturated(int& target) noexcept
	{
		target = saturating_add_int(std::max(0, target), 1);
	}

	bool has_substantive_duel_activity(const DuelTelemetry& telemetry) noexcept
	{
		return telemetry.damage_dealt > 0 || telemetry.spells_cast > 0 ||
			   telemetry.creatures_summoned > 0 || telemetry.cyclings > 0 ||
			   telemetry.flashbacks > 0 || telemetry.saga_chapters > 0;
	}

	bool add_rational_exact(std::int64_t& num, std::int64_t& den, std::int64_t add_num,
							std::int64_t add_den) noexcept
	{
		if (den <= 0 || add_den <= 0 || add_num < 0 || num < 0)
		{
			return false;
		}
		const std::int64_t g_add = std::gcd(add_num, add_den);
		add_num /= g_add;
		add_den /= g_add;

		const std::int64_t g_den = std::gcd(den, add_den);
		const std::int64_t rhs_scale = add_den / g_den;
		const std::int64_t lhs_scale = den / g_den;
		constexpr std::int64_t max_i64 = std::numeric_limits<std::int64_t>::max();
		if (den > max_i64 / rhs_scale)
		{
			return false;
		}
		const std::int64_t new_den = den * rhs_scale;
		if (add_num > 0 && lhs_scale > max_i64 / add_num)
		{
			return false;
		}
		if (num > 0 && rhs_scale > max_i64 / num)
		{
			return false;
		}
		const std::int64_t lhs_term = num * rhs_scale;
		const std::int64_t rhs_term = add_num * lhs_scale;
		if (lhs_term > max_i64 - rhs_term)
		{
			return false;
		}
		const std::int64_t next_num = lhs_term + rhs_term;
		const std::int64_t g_out = std::gcd(next_num, new_den);
		num = next_num / g_out;
		den = new_den / g_out;
		return true;
	}

	bool is_valid_seat(const TournamentBracket& bracket, int seat) noexcept
	{
		return seat >= 0 && static_cast<std::size_t>(seat) < bracket.entrants.size();
	}

	const BoosterDef* pick_tournament_reward_booster(const CampaignSave& save,
													 const PackData& pack) noexcept
	{
		const BoosterDef* reward_booster = nullptr;
		for (const BoosterDef& booster : pack.boosters)
		{
			if (!is_booster_unlocked(save, pack, booster))
			{
				continue;
			}
			if (reward_booster == nullptr ||
				booster.required_badges > reward_booster->required_badges ||
				(booster.required_badges == reward_booster->required_badges &&
				 booster.price >= reward_booster->price))
			{
				reward_booster = &booster;
			}
		}
		if (reward_booster == nullptr && !pack.boosters.empty())
		{
			reward_booster = &pack.boosters.front();
		}
		return reward_booster;
	}

	void award_reward_booster(CampaignSave& save, const PackData& pack,
							  TournamentRoundSummary& summary)
	{
		if (const BoosterDef* booster = pick_tournament_reward_booster(save, pack))
		{
			if (save.pending_bonus_boosters.size() < max_pending_bonus_boosters)
			{
				save.pending_bonus_boosters.push_back(booster->id);
				summary.bonus_booster_id = booster->id;
			}
		}
	}

	bool npc_deck_legal_for_modifiers(const PackData& pack, const NpcDef& npc, bool use_rematch,
									  rules::ModifierFlags modifiers)
	{
		const std::string& deck_id =
			(use_rematch && !npc.rematch_deck_id.empty()) ? npc.rematch_deck_id : npc.deck_id;
		const DeckDef* deck = find_deck(pack, deck_id);
		return deck != nullptr && !deck->entries.empty() &&
			   validate_deck_for_modifiers(deck->entries, pack, modifiers).legal;
	}

	// Keeps only candidates whose deck is legal under modifiers. The result may be empty (the
	// caller then falls back to another role pool); keep_if_none_legal returns the original
	// pool instead so a bracket can still be built when the whole roster is illegal.
	std::vector<CandidateNpc> filter_pool_for_modifiers(const std::vector<CandidateNpc>& pool,
														const PackData& pack, bool use_rematch,
														rules::ModifierFlags modifiers,
														bool keep_if_none_legal = false)
	{
		if (modifiers.empty())
		{
			return pool;
		}
		std::vector<CandidateNpc> legal;
		for (const CandidateNpc& c : pool)
		{
			if (c.npc != nullptr &&
				npc_deck_legal_for_modifiers(pack, *c.npc, use_rematch, modifiers))
			{
				legal.push_back(c);
			}
		}
		return (legal.empty() && keep_if_none_legal) ? pool : legal;
	}

	std::vector<TournamentEntrant> build_8_entrants(const PackData& pack, const NpcPools& pools,
													std::uint64_t& rng,
													std::string_view loaner_deck_id = {},
													rules::ModifierFlags modifiers = {})
	{
		std::vector<TournamentEntrant> entrants;
		entrants.reserve(static_cast<std::size_t>(tournament_entrant_count));

		TournamentEntrant player;
		player.seat = 0;
		player.is_player = true;
		player.name = "You";
		player.title = "Challenger";
		player.deck_id = std::string(loaner_deck_id);
		if (player.deck_id.empty())
		{
			if (!pack.starter_deck_ids.empty())
			{
				player.deck_id = pack.starter_deck_ids.front();
			}
			else if (!pack.decks.empty())
			{
				player.deck_id = pack.decks.front().id;
			}
		}
		entrants.push_back(std::move(player));

		std::vector<std::string> used;
		// Locked challenge modifiers are enforced on the AI side too: every opponent must field a
		// deck that is legal under them (simulate_ai_match passes the same modifiers to the match).
		const std::vector<CandidateNpc> members_pool =
			filter_pool_for_modifiers(pools.members, pack, false, modifiers);
		const std::vector<CandidateNpc> leaders_pool =
			filter_pool_for_modifiers(pools.leaders, pack, false, modifiers);
		const std::vector<CandidateNpc> all_pool =
			filter_pool_for_modifiers(pools.all, pack, false, modifiers, true);
		std::vector<CandidateNpc> mid_pool = members_pool;
		mid_pool.insert(mid_pool.end(), leaders_pool.begin(), leaders_pool.end());
		const std::vector<CandidateNpc> boss_pool = filter_pool_for_modifiers(
			pools.champions.empty() ? pools.leaders : pools.champions, pack, true, modifiers);

		for (int seat = 1; seat < tournament_entrant_count; ++seat)
		{
			CandidateNpc chosen{};
			if (seat == 1)
			{
				chosen = pick_unique(members_pool, all_pool, used, rng);
			}
			else if (seat == 7)
			{
				chosen = pick_unique(boss_pool, all_pool, used, rng);
			}
			else if (seat >= 5)
			{
				chosen = pick_unique(leaders_pool, all_pool, used, rng);
			}
			else
			{
				chosen = pick_unique(mid_pool, all_pool, used, rng);
			}

			TournamentEntrant e;
			e.seat = seat;
			e.is_player = false;
			e.club_id = chosen.club->id;
			e.npc_id = chosen.npc->id;
			e.name = chosen.npc->name;
			e.title = chosen.npc->title;
			e.portrait = chosen.npc->portrait;
			const bool rematch_mode = (seat == 7 && !chosen.npc->rematch_deck_id.empty());
			e.deck_id = rematch_mode ? chosen.npc->rematch_deck_id : chosen.npc->deck_id;
			e.ai_tier = world::effective_npc_ai_tier(chosen.club_index, *chosen.npc, rematch_mode);
			entrants.push_back(std::move(e));
		}
		return entrants;
	}

	TournamentMatchup matchup_from_entrant(const TournamentEntrant& opp, int round_index,
										   int reward_currency, bool is_final)
	{
		TournamentMatchup m;
		m.round_index = round_index;
		m.club_id = opp.club_id;
		m.npc_id = opp.npc_id;
		m.npc_name = opp.name;
		m.npc_title = opp.title;
		m.portrait = opp.portrait;
		m.deck_id = opp.deck_id;
		m.ai_tier = opp.ai_tier;
		m.reward_currency = reward_currency;
		m.is_final = is_final;
		return m;
	}

	int knockout_round_reward(TournamentFormat format, int round_index) noexcept
	{
		constexpr std::array<int, 3> standard_rewards = {70, 120, 220};
		constexpr std::array<int, 3> daily_rewards = {75, 110, 180};
		constexpr std::array<int, 3> weekly_rewards = {100, 150, 250};
		if (round_index < 0 || round_index >= 3)
		{
			return 60;
		}
		const std::size_t idx = static_cast<std::size_t>(round_index);
		if (format == TournamentFormat::daily_cup)
			return daily_rewards[idx];
		if (format == TournamentFormat::weekly_cup)
			return weekly_rewards[idx];
		return standard_rewards[idx];
	}

	int swiss_round_reward(int round_index) noexcept
	{
		constexpr std::array<int, swiss_round_count> rewards = {50, 70, 90, 120};
		if (round_index < 0 || round_index >= swiss_round_count)
		{
			return 50;
		}
		return rewards[static_cast<std::size_t>(round_index)];
	}

	// Returns >0 if seat_a wins, <0 if seat_b wins, 0 for draw.
	int simulate_ai_match(const PackData& pack, const rules::CardCatalog& catalog,
						  const TournamentEntrant& a, const TournamentEntrant& b,
						  std::uint64_t seed, rules::ModifierFlags modifiers)
	{
		const DeckDef* deck_a = find_deck(pack, a.deck_id);
		const DeckDef* deck_b = find_deck(pack, b.deck_id);
		if (deck_a == nullptr || deck_b == nullptr)
		{
			std::uint64_t rng = seed;
			return (next_rng(rng) & 1ULL) == 0ULL ? 1 : -1;
		}

		const std::vector<std::string> cards_a = expand_deck(*deck_a);
		const std::vector<std::string> cards_b = expand_deck(*deck_b);
		if (cards_a.empty() || cards_b.empty())
		{
			std::uint64_t rng = seed;
			return (next_rng(rng) & 1ULL) == 0ULL ? 1 : -1;
		}

		rules::MatchState match =
			rules::create_match(cards_a, cards_b, seed, std::max(1, pack.max_creature_slots),
								std::max(1, pack.max_support_slots), modifiers);
		match.record_log = false;
		match.record_commands = false;

		constexpr int max_steps = 500;
		for (int step = 0; step < max_steps && !rules::match_over(match); ++step)
		{
			int actor = match.priority_player;
			if (const std::optional<int> pending = match.pending_choice_player())
			{
				actor = *pending;
			}
			else if (match.phase == rules::Phase::combat_attackers ||
					 match.phase == rules::Phase::combat_blockers)
			{
				actor = match.priority_player;
			}
			if (!rules::step_ai(match, catalog, actor, nullptr,
								(actor == 0 ? a.ai_tier : b.ai_tier)))
			{
				const int other = 1 - actor;
				if (!rules::step_ai(match, catalog, other, nullptr,
									(other == 0 ? a.ai_tier : b.ai_tier)))
				{
					break;
				}
			}
		}

		if (match.winner.has_value())
		{
			return (*match.winner == 0) ? 1 : -1;
		}
		if (match.is_draw)
		{
			return 0;
		}
		if (match.players[0].life != match.players[1].life)
		{
			return (match.players[0].life > match.players[1].life) ? 1 : -1;
		}
		std::uint64_t rng = seed ^ 0xA5A5A5A55A5A5A5AULL;
		return (next_rng(rng) & 1ULL) == 0ULL ? 1 : -1;
	}

	void record_match_result(TournamentBracket& bracket, int seat_a, int seat_b, int outcome)
	{
		if (seat_a < 0 || seat_b < 0 ||
			static_cast<std::size_t>(seat_a) >= bracket.entrants.size() ||
			static_cast<std::size_t>(seat_b) >= bracket.entrants.size())
		{
			return;
		}
		TournamentEntrant& a = bracket.entrants[static_cast<std::size_t>(seat_a)];
		TournamentEntrant& b = bracket.entrants[static_cast<std::size_t>(seat_b)];
		a.opponent_seats.push_back(seat_b);
		b.opponent_seats.push_back(seat_a);
		if (outcome > 0)
		{
			++a.match_wins;
			a.match_points += 3;
			++b.match_losses;
		}
		else if (outcome < 0)
		{
			++b.match_wins;
			b.match_points += 3;
			++a.match_losses;
		}
		else
		{
			++a.match_draws;
			++b.match_draws;
			a.match_points += 1;
			b.match_points += 1;
		}
	}

	void recompute_omw(TournamentBracket& bracket) noexcept
	{
		for (TournamentEntrant& e : bracket.entrants)
		{
			std::int64_t num = 0;
			std::int64_t den = 1;
			std::int64_t valid_opps = 0;
			bool exact_ok = true;
			double fallback_sum = 0.0;
			for (const int opp_seat : e.opponent_seats)
			{
				if (opp_seat < 0 || static_cast<std::size_t>(opp_seat) >= bracket.entrants.size())
				{
					continue;
				}
				++valid_opps;
				const TournamentEntrant& opp = bracket.entrants[static_cast<std::size_t>(opp_seat)];
				const std::int64_t played =
					static_cast<std::int64_t>(std::max(0, opp.match_wins)) +
					static_cast<std::int64_t>(std::max(0, opp.match_draws)) +
					static_cast<std::int64_t>(std::max(0, opp.match_losses));
				const std::int64_t points =
					static_cast<std::int64_t>(std::max(0, opp.match_points));
				const bool above_floor = played > 0 && points * 100LL > 99LL * played;
				const std::int64_t add_num = above_floor ? points : 33LL;
				const std::int64_t add_den = above_floor ? (3LL * played) : 100LL;
				fallback_sum +=
					above_floor ? (static_cast<double>(points) / static_cast<double>(3LL * played))
								: 0.33;
				if (exact_ok && !add_rational_exact(num, den, add_num, add_den))
				{
					exact_ok = false;
				}
			}
			if (valid_opps == 0)
			{
				e.omw_pct = 0.0;
				continue;
			}
			if (exact_ok)
			{
				const std::int64_t g_count = std::gcd(num, valid_opps);
				const std::int64_t final_num = num / g_count;
				const std::int64_t count_scaled = valid_opps / g_count;
				if (den <= std::numeric_limits<std::int64_t>::max() / count_scaled)
				{
					e.omw_pct =
						static_cast<double>(final_num) / static_cast<double>(den * count_scaled);
				}
				else
				{
					e.omw_pct = (static_cast<double>(final_num) / static_cast<double>(den)) /
								static_cast<double>(count_scaled);
				}
			}
			else
			{
				e.omw_pct = fallback_sum / static_cast<double>(valid_opps);
			}
		}
	}

	bool have_played(const TournamentEntrant& a, int seat_b) noexcept
	{
		return std::find(a.opponent_seats.begin(), a.opponent_seats.end(), seat_b) !=
			   a.opponent_seats.end();
	}

	bool pair_swiss_backtrack(const TournamentBracket& bracket, const std::vector<int>& order,
							  std::vector<bool>& used, std::vector<std::pair<int, int>>& out_pairs)
	{
		std::size_t first = order.size();
		for (std::size_t i = 0; i < order.size(); ++i)
		{
			if (!used[i])
			{
				first = i;
				break;
			}
		}
		if (first == order.size())
		{
			return true;
		}
		used[first] = true;
		const int seat_a = order[first];
		const TournamentEntrant& ent_a = bracket.entrants[static_cast<std::size_t>(seat_a)];
		for (std::size_t j = first + 1; j < order.size(); ++j)
		{
			if (used[j])
			{
				continue;
			}
			const int seat_b = order[j];
			if (have_played(ent_a, seat_b))
			{
				continue;
			}
			used[j] = true;
			out_pairs.emplace_back(seat_a, seat_b);
			if (pair_swiss_backtrack(bracket, order, used, out_pairs))
			{
				return true;
			}
			out_pairs.pop_back();
			used[j] = false;
		}
		used[first] = false;
		return false;
	}

	void append_swiss_round_pairings(TournamentBracket& bracket, int round_index)
	{
		const std::vector<TournamentStanding> standings = compute_tournament_standings(bracket);
		std::vector<int> order;
		order.reserve(standings.size());
		for (const TournamentStanding& s : standings)
		{
			if (is_valid_seat(bracket, s.seat))
			{
				order.push_back(s.seat);
			}
		}
		std::vector<bool> used(order.size(), false);
		std::vector<std::pair<int, int>> pairs;
		if (!pair_swiss_backtrack(bracket, order, used, pairs))
		{
			// Fallback linear pairing if rematches become unavoidable.
			pairs.clear();
			for (std::size_t i = 0; i + 1 < order.size(); i += 2)
			{
				pairs.emplace_back(order[i], order[i + 1]);
			}
		}

		int player_opp_seat = -1;
		for (std::size_t slot = 0; slot < pairs.size(); ++slot)
		{
			BracketMatchNode node;
			node.match_index = static_cast<int>(bracket.bracket_matches.size());
			node.round_index = round_index;
			node.slot_in_round = static_cast<int>(slot);
			node.seat_a = pairs[slot].first;
			node.seat_b = pairs[slot].second;
			node.is_player_match = (node.seat_a == 0 || node.seat_b == 0);
			node.reward_currency = swiss_round_reward(round_index);
			node.is_final = (round_index == swiss_round_count - 1);
			if (node.is_player_match)
			{
				player_opp_seat = (node.seat_a == 0) ? node.seat_b : node.seat_a;
			}
			bracket.bracket_matches.push_back(std::move(node));
		}

		if (player_opp_seat >= 0 &&
			static_cast<std::size_t>(player_opp_seat) < bracket.entrants.size())
		{
			bracket.rounds.push_back(matchup_from_entrant(
				bracket.entrants[static_cast<std::size_t>(player_opp_seat)], round_index,
				swiss_round_reward(round_index), round_index == swiss_round_count - 1));
		}
	}

	void propagate_knockout_winner(TournamentBracket& bracket, int match_index, int winner_seat)
	{
		if (!is_valid_seat(bracket, winner_seat))
		{
			return;
		}
		if (match_index >= 0 && match_index < 4)
		{
			const std::size_t sf_index = static_cast<std::size_t>(4 + (match_index / 2));
			if (sf_index >= bracket.bracket_matches.size())
			{
				return;
			}
			BracketMatchNode& sf = bracket.bracket_matches[sf_index];
			if ((match_index % 2) == 0)
			{
				sf.seat_a = winner_seat;
			}
			else
			{
				sf.seat_b = winner_seat;
			}
			sf.is_player_match = (sf.seat_a == 0 || sf.seat_b == 0);
		}
		else if (match_index == 4 || match_index == 5)
		{
			if (bracket.bracket_matches.size() <= 6)
			{
				return;
			}
			BracketMatchNode& fin = bracket.bracket_matches[6];
			if (match_index == 4)
			{
				fin.seat_a = winner_seat;
			}
			else
			{
				fin.seat_b = winner_seat;
			}
			fin.is_player_match = (fin.seat_a == 0 || fin.seat_b == 0);
		}
	}

	TournamentBracket build_knockout_internal(const PackData& pack, std::uint64_t seed,
											  TournamentFormat format,
											  rules::ModifierFlags modifiers,
											  std::uint64_t challenge_seed,
											  std::string_view loaner_deck_id)
	{
		TournamentBracket bracket;
		bracket.seed = seed;
		bracket.format = format;
		bracket.total_rounds = 3;
		bracket.challenge_seed = challenge_seed;
		bracket.locked_modifiers = modifiers;
		bracket.loaner_deck_id = std::string(loaner_deck_id);

		const NpcPools pools = collect_npc_pools(pack);
		if (pools.all.empty())
		{
			bracket.finished = true;
			return bracket;
		}

		std::uint64_t rng = seed;
		bracket.entrants = build_8_entrants(pack, pools, rng, loaner_deck_id, modifiers);

		// 7 bracket nodes: 4 QF (0..3), 2 SF (4..5), 1 F (6).
		bracket.bracket_matches.resize(7);
		for (int qf = 0; qf < 4; ++qf)
		{
			BracketMatchNode& node = bracket.bracket_matches[static_cast<std::size_t>(qf)];
			node.match_index = qf;
			node.round_index = 0;
			node.slot_in_round = qf;
			node.seat_a = qf * 2;
			node.seat_b = qf * 2 + 1;
			node.is_player_match = (qf == 0);
			node.reward_currency = knockout_round_reward(format, 0);
		}
		for (int sf = 0; sf < 2; ++sf)
		{
			BracketMatchNode& node = bracket.bracket_matches[static_cast<std::size_t>(4 + sf)];
			node.match_index = 4 + sf;
			node.round_index = 1;
			node.slot_in_round = sf;
			node.reward_currency = knockout_round_reward(format, 1);
		}
		{
			BracketMatchNode& fin = bracket.bracket_matches[6];
			fin.match_index = 6;
			fin.round_index = 2;
			fin.slot_in_round = 0;
			fin.reward_currency = knockout_round_reward(format, 2);
			fin.is_final = true;
		}

		bracket.rounds.push_back(
			matchup_from_entrant(bracket.entrants[1], 0, knockout_round_reward(format, 0), false));
		return bracket;
	}

	std::vector<std::string> collect_legal_loaner_deck_ids(const PackData& pack,
														   rules::ModifierFlags modifiers)
	{
		std::vector<std::string> legal_ids;
		for (const std::string& deck_id : pack.starter_deck_ids)
		{
			const DeckDef* deck = find_deck(pack, deck_id);
			if (deck != nullptr && !deck->entries.empty() &&
				validate_deck_for_modifiers(deck->entries, pack, modifiers).legal)
			{
				legal_ids.push_back(deck->id);
			}
		}
		if (!legal_ids.empty())
		{
			return legal_ids;
		}
		for (const DeckDef& deck : pack.decks)
		{
			if (!deck.entries.empty() &&
				validate_deck_for_modifiers(deck.entries, pack, modifiers).legal)
			{
				legal_ids.push_back(deck.id);
			}
		}
		return legal_ids;
	}

	rules::ModifierFlags pick_challenge_modifiers(const PackData& pack, std::uint64_t seed,
												  bool weekly)
	{
		constexpr std::array<rules::ModifierFlag, 8> pool = {
			rules::ModifierFlag::pauper,	   rules::ModifierFlag::peasant,
			rules::ModifierFlag::singleton,	   rules::ModifierFlag::tribal,
			rules::ModifierFlag::turbo_mana,   rules::ModifierFlag::fast_start,
			rules::ModifierFlag::emblem_power, rules::ModifierFlag::emblem_draw,
		};
		std::vector<rules::ModifierFlag> eligible;
		for (const rules::ModifierFlag flag : pool)
		{
			rules::ModifierFlags single;
			single.add(flag);
			if (!collect_legal_loaner_deck_ids(pack, single).empty())
			{
				eligible.push_back(flag);
			}
		}
		if (eligible.empty())
		{
			eligible.assign(pool.begin(), pool.end());
		}
		std::uint64_t rng = seed ^ 0x51A7CAFE12345678ULL;
		rules::ModifierFlags flags;
		const rules::ModifierFlag first =
			eligible[static_cast<std::size_t>(next_rng(rng) % eligible.size())];
		flags.add(first);
		if (weekly && eligible.size() > 1)
		{
			for (int tries = 0; tries < 16; ++tries)
			{
				const rules::ModifierFlag second =
					eligible[static_cast<std::size_t>(next_rng(rng) % eligible.size())];
				if (second == first)
				{
					continue;
				}
				rules::ModifierFlags candidate = flags;
				candidate.add(second);
				if (!modifiers_conflict(candidate) &&
					!collect_legal_loaner_deck_ids(pack, candidate).empty())
				{
					flags = candidate;
					break;
				}
			}
		}
		return flags;
	}

	std::string pick_loaner_deck_id(const PackData& pack, rules::ModifierFlags modifiers,
									std::uint64_t seed)
	{
		std::uint64_t rng = seed ^ 0xD00DFEED01234567ULL;
		const std::vector<std::string> legal_ids = collect_legal_loaner_deck_ids(pack, modifiers);
		if (!legal_ids.empty())
		{
			return legal_ids[static_cast<std::size_t>(next_rng(rng) % legal_ids.size())];
		}
		if (!pack.starter_deck_ids.empty())
		{
			return pack.starter_deck_ids[static_cast<std::size_t>(next_rng(rng) %
																  pack.starter_deck_ids.size())];
		}
		if (!pack.decks.empty())
		{
			return pack.decks[static_cast<std::size_t>(next_rng(rng) % pack.decks.size())].id;
		}
		return {};
	}
} // namespace

std::string_view to_string(TournamentFormat format) noexcept
{
	switch (format)
	{
	case TournamentFormat::legacy_4:
		return "legacy_4";
	case TournamentFormat::knockout_8:
		return "knockout_8";
	case TournamentFormat::swiss_4:
		return "swiss_4";
	case TournamentFormat::daily_cup:
		return "daily_cup";
	case TournamentFormat::weekly_cup:
		return "weekly_cup";
	}
	return "knockout_8";
}

TournamentFormat parse_tournament_format(std::string_view text)
{
	if (text == "legacy_4")
		return TournamentFormat::legacy_4;
	if (text == "knockout_8")
		return TournamentFormat::knockout_8;
	if (text == "swiss_4")
		return TournamentFormat::swiss_4;
	if (text == "daily_cup")
		return TournamentFormat::daily_cup;
	if (text == "weekly_cup")
		return TournamentFormat::weekly_cup;
	throw std::invalid_argument("Unknown tournament format '" + std::string(text) + "'.");
}

std::uint64_t compute_utc_day_seed(std::int64_t unix_seconds) noexcept
{
	const std::int64_t day = unix_seconds >= 0 ? (unix_seconds / 86400LL) : 0LL;
	std::uint64_t s = static_cast<std::uint64_t>(day) ^ 0xDA117C09E5EED001ULL;
	return next_rng(s);
}

std::uint64_t compute_utc_week_seed(std::int64_t unix_seconds) noexcept
{
	const std::int64_t week = unix_seconds >= 0 ? ((unix_seconds / 86400LL) / 7LL) : 0LL;
	std::uint64_t s = static_cast<std::uint64_t>(week) ^ 0x3EE417C09E5EED07ULL;
	return next_rng(s);
}

std::uint64_t current_utc_day_seed() noexcept
{
	return compute_utc_day_seed(static_cast<std::int64_t>(std::time(nullptr)));
}

std::uint64_t current_utc_week_seed() noexcept
{
	return compute_utc_week_seed(static_cast<std::int64_t>(std::time(nullptr)));
}

TournamentBracket generate_tournament_bracket(const PackData& pack, std::uint64_t seed)
{
	TournamentBracket bracket;
	bracket.seed = seed;
	bracket.format = TournamentFormat::legacy_4;
	bracket.total_rounds = 4;

	const NpcPools pools = collect_npc_pools(pack);
	if (pools.all.empty())
	{
		bracket.finished = true;
		return bracket;
	}

	std::uint64_t rng = seed;
	std::vector<std::string> used;
	constexpr std::array<int, 4> rewards = {60, 90, 130, 220};

	for (int r = 0; r < 4; ++r)
	{
		CandidateNpc chosen{};
		if (r == 0)
		{
			chosen = pick_unique(pools.members, pools.all, used, rng);
		}
		else if (r == 1)
		{
			std::vector<CandidateNpc> mid_pool = pools.members;
			mid_pool.insert(mid_pool.end(), pools.leaders.begin(), pools.leaders.end());
			chosen = pick_unique(mid_pool, pools.all, used, rng);
		}
		else if (r == 2)
		{
			chosen = pick_unique(pools.leaders, pools.all, used, rng);
		}
		else
		{
			const std::vector<CandidateNpc>& boss_pool =
				pools.champions.empty() ? pools.leaders : pools.champions;
			chosen = pick_unique(boss_pool, pools.all, used, rng);
		}

		TournamentMatchup m;
		m.round_index = r;
		m.club_id = chosen.club->id;
		m.npc_id = chosen.npc->id;
		m.npc_name = chosen.npc->name;
		m.npc_title = chosen.npc->title;
		m.portrait = chosen.npc->portrait;
		m.is_final = (r == 3);
		m.reward_currency = rewards[static_cast<std::size_t>(r)];
		if (m.is_final)
		{
			m.ai_tier = rules::AiDifficulty::master;
			m.deck_id = !chosen.npc->rematch_deck_id.empty() ? chosen.npc->rematch_deck_id
															 : chosen.npc->deck_id;
		}
		else if (r == 2 || r == 1)
		{
			m.ai_tier = rules::AiDifficulty::veteran;
			m.deck_id = chosen.npc->deck_id;
		}
		else
		{
			m.ai_tier = rules::AiDifficulty::rookie;
			m.deck_id = chosen.npc->deck_id;
		}
		bracket.rounds.push_back(std::move(m));
	}

	return bracket;
}

TournamentBracket generate_knockout_cup(const PackData& pack, std::uint64_t seed,
										rules::ModifierFlags modifiers)
{
	return build_knockout_internal(pack, seed, TournamentFormat::knockout_8, modifiers, 0, {});
}

TournamentBracket generate_swiss_league(const PackData& pack, std::uint64_t seed,
										rules::ModifierFlags modifiers)
{
	TournamentBracket bracket;
	bracket.seed = seed;
	bracket.format = TournamentFormat::swiss_4;
	bracket.total_rounds = swiss_round_count;
	bracket.locked_modifiers = modifiers;

	const NpcPools pools = collect_npc_pools(pack);
	if (pools.all.empty())
	{
		bracket.finished = true;
		return bracket;
	}

	std::uint64_t rng = seed;
	bracket.entrants = build_8_entrants(pack, pools, rng, {}, modifiers);
	append_swiss_round_pairings(bracket, 0);
	return bracket;
}

TournamentBracket generate_daily_cup(const PackData& pack, std::uint64_t utc_day_seed)
{
	const rules::ModifierFlags mods = pick_challenge_modifiers(pack, utc_day_seed, false);
	const std::string loaner = pick_loaner_deck_id(pack, mods, utc_day_seed);
	return build_knockout_internal(pack, utc_day_seed, TournamentFormat::daily_cup, mods,
								   utc_day_seed, loaner);
}

TournamentBracket generate_weekly_cup(const PackData& pack, std::uint64_t utc_week_seed)
{
	const rules::ModifierFlags mods = pick_challenge_modifiers(pack, utc_week_seed, true);
	const std::string loaner = pick_loaner_deck_id(pack, mods, utc_week_seed);
	return build_knockout_internal(pack, utc_week_seed, TournamentFormat::weekly_cup, mods,
								   utc_week_seed, loaner);
}

TournamentRoundSummary apply_tournament_round_result(CampaignSave& save, const PackData& pack,
													 TournamentBracket& bracket, int outcome,
													 const DuelTelemetry& telemetry)
{
	TournamentRoundSummary summary;
	if (bracket.finished || bracket.current_round < 0 ||
		static_cast<std::size_t>(bracket.current_round) >= bracket.rounds.size())
	{
		return summary;
	}

	if (bracket.format != TournamentFormat::legacy_4)
	{
		if (bracket.entrants.size() != static_cast<std::size_t>(tournament_entrant_count))
		{
			return summary;
		}
		if (bracket.format == TournamentFormat::swiss_4)
		{
			if (bracket.total_rounds <= 0 || bracket.total_rounds > swiss_round_count)
			{
				return summary;
			}
		}
		else if (bracket.bracket_matches.size() < 7 || bracket.total_rounds <= 0 ||
				 bracket.total_rounds > 3)
		{
			return summary;
		}
	}

	add_saturated(save.total_damage_dealt, std::max(0, telemetry.damage_dealt));
	add_saturated(save.total_spells_cast, std::max(0, telemetry.spells_cast));
	add_saturated(save.total_creatures_summoned, std::max(0, telemetry.creatures_summoned));

	if (outcome > 0 || (outcome < 0 && has_substantive_duel_activity(telemetry)))
	{
		advance_shop_rotation_after_duel(save, pack);
	}

	if (bracket.format == TournamentFormat::legacy_4)
	{
		if (outcome < 0)
		{
			inc_saturated(save.losses);
			save.current_win_streak = 0;
			bracket.finished = true;
			bracket.won = false;
			return summary;
		}
		if (outcome == 0)
		{
			inc_saturated(save.draws);
			return summary;
		}

		inc_saturated(save.wins);
		inc_saturated(save.current_win_streak);
		save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);

		const TournamentMatchup& matchup =
			bracket.rounds[static_cast<std::size_t>(bracket.current_round)];
		summary.currency_earned = std::max(0, matchup.reward_currency);
		add_saturated(save.currency, summary.currency_earned);

		save.best_tournament_round =
			std::max(save.best_tournament_round, bracket.current_round + 1);

		++bracket.current_round;
		if (static_cast<std::size_t>(bracket.current_round) >= bracket.rounds.size())
		{
			bracket.finished = true;
			bracket.won = true;
			inc_saturated(save.tournaments_won);
			if (!bracket.locked_modifiers.empty())
			{
				inc_saturated(save.modifier_cups_won);
			}
			summary.tournament_won_now = true;
			award_reward_booster(save, pack, summary);
		}
		return summary;
	}

	const rules::CardCatalog catalog(pack.cards);
	const int round_idx = bracket.current_round;

	if (bracket.format == TournamentFormat::swiss_4)
	{
		if (outcome > 0)
		{
			inc_saturated(save.wins);
			inc_saturated(save.current_win_streak);
			save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);
			save.best_tournament_round = std::max(save.best_tournament_round, round_idx + 1);
			summary.currency_earned = swiss_round_reward(round_idx);
			add_saturated(save.currency, summary.currency_earned);
		}
		else if (outcome < 0)
		{
			inc_saturated(save.losses);
			save.current_win_streak = 0;
		}
		else
		{
			inc_saturated(save.draws);
		}

		for (BracketMatchNode& node : bracket.bracket_matches)
		{
			if (node.round_index != round_idx || node.completed)
			{
				continue;
			}
			if (!is_valid_seat(bracket, node.seat_a) || !is_valid_seat(bracket, node.seat_b))
			{
				continue;
			}
			if (node.is_player_match)
			{
				const int player_outcome = (node.seat_a == 0) ? outcome : -outcome;
				record_match_result(bracket, node.seat_a, node.seat_b, player_outcome);
				node.winner_seat =
					(player_outcome > 0) ? node.seat_a : ((player_outcome < 0) ? node.seat_b : -2);
				node.completed = true;
			}
			else
			{
				const std::uint64_t sim_seed =
					bracket.seed ^
					((static_cast<std::uint64_t>(node.match_index) + 1ULL) * 0x9e3779b97f4a7c15ULL);
				const int sim_out = simulate_ai_match(
					pack, catalog, bracket.entrants[static_cast<std::size_t>(node.seat_a)],
					bracket.entrants[static_cast<std::size_t>(node.seat_b)], sim_seed,
					bracket.locked_modifiers);
				record_match_result(bracket, node.seat_a, node.seat_b, sim_out);
				node.winner_seat = (sim_out > 0) ? node.seat_a : ((sim_out < 0) ? node.seat_b : -2);
				node.completed = true;
			}
		}

		recompute_omw(bracket);
		++bracket.current_round;

		if (bracket.current_round >= bracket.total_rounds)
		{
			bracket.finished = true;
			const std::vector<TournamentStanding> standings = compute_tournament_standings(bracket);
			const bool player_first = !standings.empty() && standings.front().is_player;
			bracket.won = player_first;
			if (player_first)
			{
				inc_saturated(save.swiss_leagues_won);
				inc_saturated(save.tournaments_won);
				if (!bracket.locked_modifiers.empty())
				{
					inc_saturated(save.modifier_cups_won);
				}
				summary.tournament_won_now = true;
				add_saturated(summary.currency_earned, 150);
				add_saturated(save.currency, 150);
				award_reward_booster(save, pack, summary);
			}
		}
		else
		{
			append_swiss_round_pairings(bracket, bracket.current_round);
		}
		return summary;
	}

	// Knockout 8 / Daily Cup / Weekly Cup (QF -> SF -> F).
	if (outcome == 0)
	{
		inc_saturated(save.draws);
		// Knockout draws replay the match cleanly without eliminating.
		return summary;
	}

	const bool is_daily_replay = bracket.format == TournamentFormat::daily_cup &&
								 bracket.challenge_seed != 0 &&
								 save.completed_daily_seed == bracket.challenge_seed;
	const bool is_weekly_replay = bracket.format == TournamentFormat::weekly_cup &&
								  bracket.challenge_seed != 0 &&
								  save.completed_weekly_seed == bracket.challenge_seed;
	const bool challenge_seed_already_cleared = is_daily_replay || is_weekly_replay;

	const int player_outcome = outcome;
	for (BracketMatchNode& node : bracket.bracket_matches)
	{
		if (node.round_index != round_idx || node.completed)
		{
			continue;
		}
		if (!is_valid_seat(bracket, node.seat_a) || !is_valid_seat(bracket, node.seat_b))
		{
			continue;
		}
		if (node.is_player_match)
		{
			const int seat_out = (node.seat_a == 0) ? player_outcome : -player_outcome;
			record_match_result(bracket, node.seat_a, node.seat_b, seat_out);
			node.winner_seat = (seat_out >= 0) ? node.seat_a : node.seat_b;
			node.completed = true;
			propagate_knockout_winner(bracket, node.match_index, node.winner_seat);
		}
		else
		{
			const std::uint64_t sim_seed =
				bracket.seed ^
				((static_cast<std::uint64_t>(node.match_index) + 1ULL) * 0xbf58476d1ce4e5b9ULL);
			int sim_out = simulate_ai_match(pack, catalog,
											bracket.entrants[static_cast<std::size_t>(node.seat_a)],
											bracket.entrants[static_cast<std::size_t>(node.seat_b)],
											sim_seed, bracket.locked_modifiers);
			if (sim_out == 0)
			{
				sim_out = ((sim_seed & 1ULL) == 0ULL) ? 1 : -1;
			}
			record_match_result(bracket, node.seat_a, node.seat_b, sim_out);
			node.winner_seat = (sim_out > 0) ? node.seat_a : node.seat_b;
			node.completed = true;
			propagate_knockout_winner(bracket, node.match_index, node.winner_seat);
		}
	}

	if (player_outcome < 0)
	{
		inc_saturated(save.losses);
		save.current_win_streak = 0;

		// Finish simulating remaining bracket rounds so the tree displays a champion.
		int max_round = round_idx;
		for (const BracketMatchNode& node : bracket.bracket_matches)
		{
			max_round = std::max(max_round, node.round_index);
		}
		const int end_round = std::min(bracket.total_rounds - 1, max_round);
		for (int future_r = round_idx; future_r < end_round;)
		{
			++future_r;
			for (BracketMatchNode& node : bracket.bracket_matches)
			{
				if (node.round_index != future_r || node.completed ||
					!is_valid_seat(bracket, node.seat_a) || !is_valid_seat(bracket, node.seat_b))
				{
					continue;
				}
				const std::uint64_t sim_seed =
					bracket.seed ^
					((static_cast<std::uint64_t>(node.match_index) + 1ULL) * 0x94d049bb133111ebULL);
				int sim_out = simulate_ai_match(
					pack, catalog, bracket.entrants[static_cast<std::size_t>(node.seat_a)],
					bracket.entrants[static_cast<std::size_t>(node.seat_b)], sim_seed,
					bracket.locked_modifiers);
				if (sim_out == 0)
				{
					sim_out = ((sim_seed & 1ULL) == 0ULL) ? 1 : -1;
				}
				record_match_result(bracket, node.seat_a, node.seat_b, sim_out);
				node.winner_seat = (sim_out > 0) ? node.seat_a : node.seat_b;
				node.completed = true;
				propagate_knockout_winner(bracket, node.match_index, node.winner_seat);
			}
		}

		recompute_omw(bracket);
		bracket.finished = true;
		bracket.won = false;
		bracket.challenge_score = compute_challenge_cup_score(bracket, 0);
		if (bracket.format == TournamentFormat::daily_cup)
		{
			save.daily_cup_best_score =
				std::max(save.daily_cup_best_score, bracket.challenge_score);
		}
		return summary;
	}

	// Player won this knockout round!
	inc_saturated(save.wins);
	inc_saturated(save.current_win_streak);
	save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);

	if (!challenge_seed_already_cleared)
	{
		std::uint64_t* paid_seed = nullptr;
		std::uint32_t* paid_mask = nullptr;
		if (bracket.challenge_seed != 0 && round_idx >= 0 && round_idx < 32)
		{
			if (bracket.format == TournamentFormat::daily_cup)
			{
				paid_seed = &save.daily_paid_seed;
				paid_mask = &save.daily_paid_rounds_mask;
			}
			else if (bracket.format == TournamentFormat::weekly_cup)
			{
				paid_seed = &save.weekly_paid_seed;
				paid_mask = &save.weekly_paid_rounds_mask;
			}
		}
		bool round_already_paid = false;
		if (paid_seed != nullptr && paid_mask != nullptr)
		{
			if (*paid_seed != bracket.challenge_seed)
			{
				*paid_seed = bracket.challenge_seed;
				*paid_mask = 0u;
			}
			const std::uint32_t round_bit = 1u << static_cast<unsigned>(round_idx);
			round_already_paid = (*paid_mask & round_bit) != 0u;
			*paid_mask |= round_bit;
		}
		if (!round_already_paid)
		{
			const int reward = knockout_round_reward(bracket.format, round_idx);
			summary.currency_earned = reward;
			add_saturated(save.currency, reward);
		}
	}
	save.best_tournament_round = std::max(save.best_tournament_round, round_idx + 1);

	recompute_omw(bracket);
	++bracket.current_round;

	if (bracket.current_round >= bracket.total_rounds)
	{
		bracket.finished = true;
		bracket.won = true;
		bracket.challenge_score =
			compute_challenge_cup_score(bracket, std::max(0, telemetry.final_player_life));
		if (!challenge_seed_already_cleared)
		{
			inc_saturated(save.tournaments_won);
			if (!bracket.locked_modifiers.empty())
			{
				inc_saturated(save.modifier_cups_won);
			}
			summary.tournament_won_now = true;
			award_reward_booster(save, pack, summary);
		}
		if (bracket.format == TournamentFormat::daily_cup)
		{
			if (bracket.challenge_seed != 0)
			{
				save.completed_daily_seed = bracket.challenge_seed;
			}
			save.daily_cup_best_score =
				std::max(save.daily_cup_best_score, bracket.challenge_score);
		}
		else if (bracket.format == TournamentFormat::weekly_cup)
		{
			if (bracket.challenge_seed != 0)
			{
				save.completed_weekly_seed = bracket.challenge_seed;
			}
		}
		return summary;
	}

	// Queue player's next matchup using the actual simulated winner of the paired branch.
	for (const BracketMatchNode& node : bracket.bracket_matches)
	{
		if (node.round_index == bracket.current_round && node.is_player_match)
		{
			const int opp_seat = (node.seat_a == 0) ? node.seat_b : node.seat_a;
			if (is_valid_seat(bracket, opp_seat))
			{
				bracket.rounds.push_back(matchup_from_entrant(
					bracket.entrants[static_cast<std::size_t>(opp_seat)], bracket.current_round,
					knockout_round_reward(bracket.format, bracket.current_round),
					bracket.current_round == bracket.total_rounds - 1));
			}
			break;
		}
	}
	return summary;
}

std::vector<TournamentStanding> compute_tournament_standings(const TournamentBracket& bracket)
{
	std::vector<TournamentStanding> standings;
	standings.reserve(bracket.entrants.size());
	for (const TournamentEntrant& e : bracket.entrants)
	{
		TournamentStanding s;
		s.seat = e.seat;
		s.name = e.name;
		s.is_player = e.is_player;
		s.match_points = e.match_points;
		s.wins = e.match_wins;
		s.draws = e.match_draws;
		s.losses = e.match_losses;
		s.omw_pct = e.omw_pct;
		standings.push_back(std::move(s));
	}
	rules::compact_sort(standings.begin(), standings.end(),
						[](const TournamentStanding& a, const TournamentStanding& b)
						{
							if (a.match_points != b.match_points)
								return a.match_points > b.match_points;
							if (a.omw_pct != b.omw_pct)
								return a.omw_pct > b.omw_pct;
							if (a.wins != b.wins)
								return a.wins > b.wins;
							return a.seat < b.seat;
						});
	for (std::size_t i = 0; i < standings.size(); ++i)
	{
		standings[i].rank = static_cast<int>(i) + 1;
	}
	return standings;
}

const TournamentEntrant* find_tournament_entrant(const TournamentBracket& bracket,
												 int seat) noexcept
{
	for (const TournamentEntrant& e : bracket.entrants)
	{
		if (e.seat == seat)
		{
			return &e;
		}
	}
	return nullptr;
}

EntrantScoutReport scout_tournament_entrant(const PackData& pack, const TournamentEntrant& entrant)
{
	EntrantScoutReport report;
	report.ai_tier = entrant.ai_tier;
	const DeckDef* deck = find_deck(pack, entrant.deck_id);
	if (deck == nullptr)
	{
		return report;
	}
	CustomDeck tmp;
	tmp.name = deck->name;
	tmp.entries = deck->entries;
	report.stats = compute_deck_stats(tmp, pack);

	std::vector<const rules::CardDef*> non_lands;
	for (const DeckEntry& entry : deck->entries)
	{
		if (entry.count <= 0)
			continue;
		const rules::CardDef* card = find_card(pack, entry.card_id);
		if (card == nullptr || card->type == rules::CardType::land || card->is_token)
		{
			continue;
		}
		if (std::find(non_lands.begin(), non_lands.end(), card) == non_lands.end())
		{
			non_lands.push_back(card);
		}
	}
	rules::compact_sort(non_lands.begin(), non_lands.end(),
						[](const rules::CardDef* a, const rules::CardDef* b)
						{
							const int ra = static_cast<int>(a->rarity);
							const int rb = static_cast<int>(b->rarity);
							if (ra != rb)
								return ra > rb;
							const int mva = a->cost.total();
							const int mvb = b->cost.total();
							if (mva != mvb)
								return mva > mvb;
							return a->id < b->id;
						});
	const std::size_t take = std::min<std::size_t>(3, non_lands.size());
	for (std::size_t i = 0; i < take; ++i)
	{
		report.signature_card_ids.push_back(non_lands[i]->id);
	}
	return report;
}

int compute_challenge_cup_score(const TournamentBracket& bracket, int remaining_life_bonus) noexcept
{
	std::int64_t wins = 0;
	if (!bracket.entrants.empty() && bracket.entrants.front().is_player)
	{
		wins = static_cast<std::int64_t>(std::max(0, bracket.entrants.front().match_wins));
	}
	else
	{
		wins = static_cast<std::int64_t>(std::max(0, bracket.current_round));
	}
	std::int64_t score = wins * 250LL;
	if (bracket.won)
	{
		score += 500LL;
	}
	score += static_cast<std::int64_t>(std::max(0, bracket.locked_modifiers.count())) * 100LL;
	score += static_cast<std::int64_t>(std::max(0, remaining_life_bonus)) * 5LL;
	constexpr std::int64_t max_score = static_cast<std::int64_t>(std::numeric_limits<int>::max());
	return static_cast<int>(std::clamp<std::int64_t>(score, 0LL, max_score));
}
} // namespace manaclub::world
