#include "world/tournament.h"

#include <algorithm>
#include <array>
#include <cstddef>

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

		CandidateNpc pick_unique(
			const std::vector<CandidateNpc>& pool,
			const std::vector<CandidateNpc>& fallback_pool,
			std::vector<std::string>& used_ids,
			std::uint64_t& rng)
		{
			const auto& src = pool.empty() ? fallback_pool : pool;
			std::vector<std::size_t> fresh;
			for (std::size_t i = 0; i < src.size(); ++i)
			{
				if (std::find(used_ids.begin(), used_ids.end(), src[i].npc->id) == used_ids.end())
				{
					fresh.push_back(i);
				}
			}
			if (!fresh.empty())
			{
				const CandidateNpc pick = src[fresh[next_rng(rng) % fresh.size()]];
				used_ids.push_back(pick.npc->id);
				return pick;
			}
			return src[next_rng(rng) % src.size()];
		}
	}

	TournamentBracket generate_tournament_bracket(
		const PackData& pack,
		std::uint64_t seed)
	{
		TournamentBracket bracket;
		bracket.seed = seed;

		std::vector<CandidateNpc> all_npcs;
		std::vector<CandidateNpc> members;
		std::vector<CandidateNpc> leaders;
		std::vector<CandidateNpc> champions;

		for (std::size_t ci = 0; ci < pack.clubs.size(); ++ci)
		{
			const ClubDef& club = pack.clubs[ci];
			for (const NpcDef& npc : club.npcs)
			{
				const CandidateNpc cand{ ci, &club, &npc };
				all_npcs.push_back(cand);
				switch (npc.role)
				{
				case NpcRole::member:
					members.push_back(cand);
					break;
				case NpcRole::leader:
				case NpcRole::rival:
					leaders.push_back(cand);
					break;
				case NpcRole::champion:
					champions.push_back(cand);
					break;
				}
			}
		}

		if (all_npcs.empty())
		{
			bracket.finished = true;
			return bracket;
		}

		std::uint64_t rng = seed;
		std::vector<std::string> used;
		constexpr std::array<int, 4> rewards = { 60, 90, 130, 220 };

		for (int r = 0; r < 4; ++r)
		{
			CandidateNpc chosen{};
			if (r == 0)
			{
				chosen = pick_unique(members, all_npcs, used, rng);
			}
			else if (r == 1)
			{
				std::vector<CandidateNpc> mid_pool = members;
				mid_pool.insert(mid_pool.end(), leaders.begin(), leaders.end());
				chosen = pick_unique(mid_pool, all_npcs, used, rng);
			}
			else if (r == 2)
			{
				chosen = pick_unique(leaders, all_npcs, used, rng);
			}
			else
			{
				std::vector<CandidateNpc> boss_pool = champions;
				if (boss_pool.empty())
				{
					boss_pool = leaders;
				}
				chosen = pick_unique(boss_pool, all_npcs, used, rng);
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
				m.deck_id = !chosen.npc->rematch_deck_id.empty()
					? chosen.npc->rematch_deck_id
					: chosen.npc->deck_id;
			}
			else if (r == 2)
			{
				m.ai_tier = rules::AiDifficulty::veteran;
				m.deck_id = chosen.npc->deck_id;
			}
			else if (r == 1)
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

	TournamentRoundSummary apply_tournament_round_result(
		CampaignSave& save,
		const PackData& pack,
		TournamentBracket& bracket,
		int outcome,
		const DuelTelemetry& telemetry)
	{
		TournamentRoundSummary summary;
		if (bracket.finished || bracket.current_round < 0 ||
			static_cast<std::size_t>(bracket.current_round) >= bracket.rounds.size())
		{
			return summary;
		}

		save.total_damage_dealt += std::max(0, telemetry.damage_dealt);
		save.total_spells_cast += std::max(0, telemetry.spells_cast);
		save.total_creatures_summoned += std::max(0, telemetry.creatures_summoned);

		if (outcome < 0)
		{
			++save.losses;
			save.current_win_streak = 0;
			bracket.finished = true;
			bracket.won = false;
			return summary;
		}
		if (outcome == 0)
		{
			++save.draws;
			// A draw lets the player replay the same round.
			return summary;
		}

		++save.wins;
		++save.current_win_streak;
		save.best_win_streak = std::max(save.best_win_streak, save.current_win_streak);

		const TournamentMatchup& matchup =
			bracket.rounds[static_cast<std::size_t>(bracket.current_round)];
		summary.currency_earned = std::max(0, matchup.reward_currency);
		save.currency += summary.currency_earned;

		const int completed_round_num = bracket.current_round + 1;
		save.best_tournament_round = std::max(save.best_tournament_round, completed_round_num);

		++bracket.current_round;
		if (static_cast<std::size_t>(bracket.current_round) >= bracket.rounds.size())
		{
			bracket.finished = true;
			bracket.won = true;
			++save.tournaments_won;
			summary.tournament_won_now = true;

			// Award highest unlocked booster (or first available booster).
			const BoosterDef* reward_booster = nullptr;
			for (const BoosterDef& booster : pack.boosters)
			{
				if (is_booster_unlocked(save, pack, booster))
				{
					reward_booster = &booster;
				}
			}
			if (reward_booster == nullptr && !pack.boosters.empty())
			{
				reward_booster = &pack.boosters.front();
			}
			if (reward_booster != nullptr)
			{
				save.pending_bonus_boosters.push_back(reward_booster->id);
				summary.bonus_booster_id = reward_booster->id;
			}
		}

		return summary;
	}
}
