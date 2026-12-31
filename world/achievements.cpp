#include "world/achievements.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	namespace
	{
		bool is_already_unlocked(
			const std::vector<std::string>& unlocked_ids,
			std::string_view id) noexcept
		{
			return std::find(unlocked_ids.begin(), unlocked_ids.end(), id) !=
				unlocked_ids.end();
		}

		bool is_achievement_satisfied(
			std::string_view id,
			const AchievementEvalContext& ctx) noexcept
		{
			if (id == "first_win")
			{
				return ctx.wins >= 1;
			}
			if (id == "first_badge")
			{
				return ctx.badges_earned >= 1;
			}
			if (id == "all_badges")
			{
				return ctx.total_badges > 0 && ctx.badges_earned >= ctx.total_badges;
			}
			if (id == "beat_champion")
			{
				return ctx.champion_defeated;
			}
			if (id == "rematch_slayer")
			{
				return ctx.rematch_wins >= 1;
			}
			if (id == "streak_3")
			{
				return ctx.current_win_streak >= 3 || ctx.best_win_streak >= 3;
			}
			if (id == "streak_5")
			{
				return ctx.current_win_streak >= 5 || ctx.best_win_streak >= 5;
			}
			if (id == "collector_50")
			{
				if (ctx.collection_total <= 0)
				{
					return false;
				}
				return static_cast<std::int64_t>(ctx.collection_owned) * 2 >=
					static_cast<std::int64_t>(ctx.collection_total);
			}
			if (id == "collector_100")
			{
				return ctx.collection_total > 0 &&
					ctx.collection_owned >= ctx.collection_total;
			}
			if (id == "cup_champion")
			{
				return ctx.tournaments_won >= 1;
			}
			if (id == "modifier_cup_winner")
			{
				return ctx.modifier_cups_won >= 1;
			}
			if (id == "limited_trophy")
			{
				return ctx.limited_trophies >= 1;
			}
			if (id == "puzzle_solver")
			{
				return ctx.puzzles_solved >= 1;
			}
			if (id == "bounty_hunter")
			{
				return ctx.bounties_completed >= 1;
			}
			if (id == "mono_color_win")
			{
				return ctx.has_duel_report && ctx.won_last_duel && ctx.last_mono_color;
			}
			if (id == "flawless_win")
			{
				return ctx.has_duel_report && ctx.won_last_duel &&
					ctx.last_final_life >= 20;
			}
			if (id == "spellslinger")
			{
				return ctx.has_duel_report && ctx.won_last_duel &&
					ctx.last_spells_cast >= 5;
			}
			if (id == "v3_tactician")
			{
				return ctx.has_duel_report && ctx.won_last_duel &&
					(ctx.last_cyclings > 0 || ctx.last_flashbacks > 0 ||
					 ctx.last_saga_chapters > 0);
			}
			return false;
		}
	}

	const std::vector<AchievementDef>& all_achievements()
	{
		static const std::vector<AchievementDef> catalog = {
			{"first_win", "First Victory", "Win your first duel.", 25},
			{"first_badge", "Badge Holder", "Earn your first club badge.", 30},
			{"all_badges", "Club Circuit", "Earn every club badge.", 100},
			{"beat_champion", "Grand Champion", "Defeat the league champion.", 125},
			{"rematch_slayer", "Rematch Slayer", "Win a club rematch duel.", 40},
			{"streak_3", "Hot Streak", "Win 3 duels in a row.", 35},
			{"streak_5", "Unstoppable", "Win 5 duels in a row.", 60},
			{"collector_50", "Halfway Collector", "Own at least half of all unique cards.", 50},
			{"collector_100", "Master Collector", "Own every unique card in the set.", 120},
			{"cup_champion", "Cup Champion", "Win a 4-round knockout cup.", 75},
			{"modifier_cup_winner", "Rules Bender", "Win a Modifier Cup tournament.", 85},
			{"limited_trophy", "Limited Legend", "Earn a Limited format trophy.", 80},
			{"puzzle_solver", "Puzzle Solver", "Solve your first duel puzzle.", 30},
			{"bounty_hunter", "Bounty Hunter", "Complete your first club bounty.", 30},
			{"mono_color_win", "Single Spectrum", "Win a duel with a mono-color deck.", 40},
			{"flawless_win", "Untouched", "Win a duel with 20 or more life.", 45},
			{"spellslinger", "Spellslinger", "Cast 5 or more spells in a winning duel.", 40},
			{"v3_tactician", "Versatile Strategist", "Win after using Cycling, Flashback, or a Saga.", 45},
		};
		return catalog;
	}

	const AchievementDef* find_achievement(std::string_view id) noexcept
	{
		const std::vector<AchievementDef>& catalog = all_achievements();
		for (const AchievementDef& def : catalog)
		{
			if (def.id == id)
			{
				return &def;
			}
		}
		return nullptr;
	}

	AchievementUnlockSummary evaluate_achievements(
		const AchievementEvalContext& ctx,
		std::vector<std::string>& unlocked_ids)
	{
		AchievementUnlockSummary summary;
		const std::vector<AchievementDef>& catalog = all_achievements();
		for (const AchievementDef& def : catalog)
		{
			if (is_already_unlocked(unlocked_ids, def.id))
			{
				continue;
			}
			if (is_achievement_satisfied(def.id, ctx))
			{
				unlocked_ids.push_back(def.id);
				summary.newly_unlocked_ids.push_back(def.id);
				summary.total_reward_currency += def.reward_currency;
			}
		}
		return summary;
	}
}
