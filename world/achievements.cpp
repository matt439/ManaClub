#include "world/achievements.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
namespace
{
	constexpr int k_high_life_threshold = 15;

	bool contains_string(const std::vector<std::string>& list, std::string_view value) noexcept
	{
		return std::find(list.begin(), list.end(), value) != list.end();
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

	bool matches_modifier(const ProgressionPredicate& pred, rules::DuelModifier actual,
						  rules::ModifierFlags actual_flags) noexcept
	{
		rules::ModifierFlags combined = actual_flags;
		combined.add(actual);
		if (pred.modifier.has_value() && *pred.modifier != rules::DuelModifier::none)
		{
			return combined.has(*pred.modifier);
		}
		return !combined.empty();
	}

	bool is_builtin_achievement_satisfied(std::string_view id,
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
			return ctx.collection_total > 0 && ctx.collection_owned >= ctx.collection_total;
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
			return ctx.has_duel_report && ctx.won_last_duel && ctx.last_final_life >= 20;
		}
		if (id == "spellslinger")
		{
			return ctx.has_duel_report && ctx.won_last_duel && ctx.last_spells_cast >= 5;
		}
		if (id == "v3_tactician")
		{
			return ctx.has_duel_report && ctx.won_last_duel &&
				   (ctx.last_cyclings > 0 || ctx.last_flashbacks > 0 || ctx.last_saga_chapters > 0);
		}
		return false;
	}
} // namespace

std::string_view to_string(PredicateMetric metric) noexcept
{
	switch (metric)
	{
	case PredicateMetric::wins:
		return "wins";
	case PredicateMetric::losses:
		return "losses";
	case PredicateMetric::draws:
		return "draws";
	case PredicateMetric::badges_earned:
		return "badges_earned";
	case PredicateMetric::all_badges_earned:
		return "all_badges_earned";
	case PredicateMetric::champion_defeated:
		return "champion_defeated";
	case PredicateMetric::rematch_wins:
		return "rematch_wins";
	case PredicateMetric::win_streak:
		return "win_streak";
	case PredicateMetric::collection_unique_owned:
		return "collection_unique_owned";
	case PredicateMetric::collection_percent:
		return "collection_percent";
	case PredicateMetric::tournaments_won:
		return "tournaments_won";
	case PredicateMetric::modifier_cups_won:
		return "modifier_cups_won";
	case PredicateMetric::limited_runs_completed:
		return "limited_runs_completed";
	case PredicateMetric::limited_trophies:
		return "limited_trophies";
	case PredicateMetric::puzzles_solved:
		return "puzzles_solved";
	case PredicateMetric::all_puzzles_solved:
		return "all_puzzles_solved";
	case PredicateMetric::bounties_completed:
		return "bounties_completed";
	case PredicateMetric::skirmishes_played:
		return "skirmishes_played";
	case PredicateMetric::total_damage_dealt:
		return "total_damage_dealt";
	case PredicateMetric::total_spells_cast:
		return "total_spells_cast";
	case PredicateMetric::total_creatures_summoned:
		return "total_creatures_summoned";
	case PredicateMetric::win_duel:
		return "win_duel";
	case PredicateMetric::win_mono_color:
		return "win_mono_color";
	case PredicateMetric::win_high_life:
		return "win_high_life";
	case PredicateMetric::cast_spells_in_duel:
		return "cast_spells_in_duel";
	case PredicateMetric::summon_creatures_in_duel:
		return "summon_creatures_in_duel";
	case PredicateMetric::deal_damage_in_duel:
		return "deal_damage_in_duel";
	case PredicateMetric::use_cycling_or_flashback:
		return "use_cycling_or_flashback";
	case PredicateMetric::win_with_modifier:
		return "win_with_modifier";
	case PredicateMetric::win_with_color:
		return "win_with_color";
	case PredicateMetric::defeat_npc:
		return "defeat_npc";
	case PredicateMetric::defeat_club:
		return "defeat_club";
	case PredicateMetric::defeat_club_with_modifier:
		return "defeat_club_with_modifier";
	case PredicateMetric::solve_puzzle:
		return "solve_puzzle";
	case PredicateMetric::solve_puzzle_set:
		return "solve_puzzle_set";
	case PredicateMetric::win_cup_round:
		return "win_cup_round";
	case PredicateMetric::play_limited_match:
		return "play_limited_match";
	case PredicateMetric::win_rematch:
		return "win_rematch";
	case PredicateMetric::win_with_subtype:
		return "win_with_subtype";
	case PredicateMetric::spire_clears:
		return "spire_clears";
	case PredicateMetric::spire_floor_reached:
		return "spire_floor_reached";
	}
	return "wins";
}

PredicateMetric parse_predicate_metric(std::string_view text)
{
	if (text == "wins")
		return PredicateMetric::wins;
	if (text == "losses")
		return PredicateMetric::losses;
	if (text == "draws")
		return PredicateMetric::draws;
	if (text == "badges_earned")
		return PredicateMetric::badges_earned;
	if (text == "all_badges_earned")
		return PredicateMetric::all_badges_earned;
	if (text == "champion_defeated")
		return PredicateMetric::champion_defeated;
	if (text == "rematch_wins")
		return PredicateMetric::rematch_wins;
	if (text == "win_streak")
		return PredicateMetric::win_streak;
	if (text == "collection_unique_owned")
		return PredicateMetric::collection_unique_owned;
	if (text == "collection_percent")
		return PredicateMetric::collection_percent;
	if (text == "tournaments_won")
		return PredicateMetric::tournaments_won;
	if (text == "modifier_cups_won")
		return PredicateMetric::modifier_cups_won;
	if (text == "limited_runs_completed")
		return PredicateMetric::limited_runs_completed;
	if (text == "limited_trophies")
		return PredicateMetric::limited_trophies;
	if (text == "puzzles_solved")
		return PredicateMetric::puzzles_solved;
	if (text == "all_puzzles_solved")
		return PredicateMetric::all_puzzles_solved;
	if (text == "bounties_completed")
		return PredicateMetric::bounties_completed;
	if (text == "skirmishes_played")
		return PredicateMetric::skirmishes_played;
	if (text == "total_damage_dealt")
		return PredicateMetric::total_damage_dealt;
	if (text == "total_spells_cast")
		return PredicateMetric::total_spells_cast;
	if (text == "total_creatures_summoned")
		return PredicateMetric::total_creatures_summoned;
	if (text == "win_duel")
		return PredicateMetric::win_duel;
	if (text == "win_mono_color")
		return PredicateMetric::win_mono_color;
	if (text == "win_high_life")
		return PredicateMetric::win_high_life;
	if (text == "cast_spells_in_duel")
		return PredicateMetric::cast_spells_in_duel;
	if (text == "summon_creatures_in_duel")
		return PredicateMetric::summon_creatures_in_duel;
	if (text == "deal_damage_in_duel")
		return PredicateMetric::deal_damage_in_duel;
	if (text == "use_cycling_or_flashback")
		return PredicateMetric::use_cycling_or_flashback;
	if (text == "win_with_modifier")
		return PredicateMetric::win_with_modifier;
	if (text == "win_with_color")
		return PredicateMetric::win_with_color;
	if (text == "defeat_npc")
		return PredicateMetric::defeat_npc;
	if (text == "defeat_club")
		return PredicateMetric::defeat_club;
	if (text == "defeat_club_with_modifier")
		return PredicateMetric::defeat_club_with_modifier;
	if (text == "solve_puzzle")
		return PredicateMetric::solve_puzzle;
	if (text == "solve_puzzle_set")
		return PredicateMetric::solve_puzzle_set;
	if (text == "win_cup_round")
		return PredicateMetric::win_cup_round;
	if (text == "play_limited_match")
		return PredicateMetric::play_limited_match;
	if (text == "win_rematch")
		return PredicateMetric::win_rematch;
	if (text == "win_with_subtype")
		return PredicateMetric::win_with_subtype;
	if (text == "spire_clears")
		return PredicateMetric::spire_clears;
	if (text == "spire_floor_reached")
		return PredicateMetric::spire_floor_reached;
	throw std::invalid_argument("Unknown PredicateMetric '" + std::string(text) + "'.");
}

bool is_cumulative_predicate_metric(PredicateMetric metric) noexcept
{
	switch (metric)
	{
	case PredicateMetric::win_duel:
	case PredicateMetric::win_mono_color:
	case PredicateMetric::win_high_life:
	case PredicateMetric::cast_spells_in_duel:
	case PredicateMetric::summon_creatures_in_duel:
	case PredicateMetric::deal_damage_in_duel:
	case PredicateMetric::use_cycling_or_flashback:
	case PredicateMetric::win_with_modifier:
	case PredicateMetric::win_with_color:
	case PredicateMetric::defeat_club_with_modifier:
	case PredicateMetric::solve_puzzle:
	case PredicateMetric::win_cup_round:
	case PredicateMetric::play_limited_match:
	case PredicateMetric::win_rematch:
	case PredicateMetric::win_with_subtype:
		return true;
	default:
		return false;
	}
}

const std::vector<AchievementDef>& all_achievements()
{
	static const std::vector<AchievementDef> catalog = {
		{"first_win", "First Victory", "Win your first duel.", 25, std::nullopt},
		{"first_badge", "Badge Holder", "Earn your first club badge.", 30, std::nullopt},
		{"all_badges", "Club Circuit", "Earn every club badge.", 100, std::nullopt},
		{"beat_champion", "Grand Champion", "Defeat the league champion.", 125, std::nullopt},
		{"rematch_slayer", "Rematch Slayer", "Win a club rematch duel.", 40, std::nullopt},
		{"streak_3", "Hot Streak", "Win 3 duels in a row.", 35, std::nullopt},
		{"streak_5", "Unstoppable", "Win 5 duels in a row.", 60, std::nullopt},
		{"collector_50", "Halfway Collector", "Own at least half of all unique cards.", 50,
		 std::nullopt},
		{"collector_100", "Master Collector", "Own every unique card in the set.", 120,
		 std::nullopt},
		{"cup_champion", "Cup Champion", "Win a 4-round knockout cup.", 75, std::nullopt},
		{"modifier_cup_winner", "Rules Bender", "Win a Modifier Cup tournament.", 85, std::nullopt},
		{"limited_trophy", "Limited Legend", "Earn a Limited format trophy.", 80, std::nullopt},
		{"puzzle_solver", "Puzzle Solver", "Solve your first duel puzzle.", 30, std::nullopt},
		{"bounty_hunter", "Bounty Hunter", "Complete your first club bounty.", 30, std::nullopt},
		{"mono_color_win", "Single Spectrum", "Win a duel with a mono-color deck.", 40,
		 std::nullopt},
		{"flawless_win", "Untouched", "Win a duel with 20 or more life.", 45, std::nullopt},
		{"spellslinger", "Spellslinger", "Cast 5 or more spells in a winning duel.", 40,
		 std::nullopt},
		{"v3_tactician", "Versatile Strategist", "Win after using Cycling, Flashback, or a Saga.",
		 45, std::nullopt},
	};
	return catalog;
}

std::vector<AchievementDef>
merged_achievements(const std::vector<AchievementDef>& pack_achievements)
{
	std::vector<AchievementDef> merged = all_achievements();
	merged.reserve(merged.size() + pack_achievements.size());
	for (const AchievementDef& def : pack_achievements)
	{
		if (def.id.empty() || find_achievement(def.id) != nullptr)
		{
			continue;
		}
		bool dup = false;
		for (const AchievementDef& existing : merged)
		{
			if (existing.id == def.id)
			{
				dup = true;
				break;
			}
		}
		if (!dup)
		{
			merged.push_back(def);
		}
	}
	return merged;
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

const AchievementDef*
find_achievement(std::string_view id, const std::vector<AchievementDef>& pack_achievements) noexcept
{
	if (const AchievementDef* builtin = find_achievement(id))
	{
		return builtin;
	}
	for (const AchievementDef& def : pack_achievements)
	{
		if (def.id == id)
		{
			return &def;
		}
	}
	return nullptr;
}

int evaluate_predicate_value(const ProgressionPredicate& pred,
							 const AchievementEvalContext& ctx) noexcept
{
	switch (pred.metric)
	{
	case PredicateMetric::wins:
		return std::max(0, ctx.wins);
	case PredicateMetric::losses:
		return std::max(0, ctx.losses);
	case PredicateMetric::draws:
		return std::max(0, ctx.draws);
	case PredicateMetric::badges_earned:
		return std::max(0, ctx.badges_earned);
	case PredicateMetric::all_badges_earned:
		return (ctx.total_badges > 0 && ctx.badges_earned >= ctx.total_badges) ? 1 : 0;
	case PredicateMetric::champion_defeated:
		return ctx.champion_defeated ? 1 : 0;
	case PredicateMetric::rematch_wins:
		return std::max(0, ctx.rematch_wins);
	case PredicateMetric::win_streak:
		return std::max(ctx.current_win_streak, ctx.best_win_streak);
	case PredicateMetric::collection_unique_owned:
		return std::max(0, ctx.collection_owned);
	case PredicateMetric::collection_percent:
		if (ctx.collection_total <= 0)
		{
			return 0;
		}
		return static_cast<int>(
			(static_cast<std::int64_t>(std::max(0, ctx.collection_owned)) * 100) /
			static_cast<std::int64_t>(ctx.collection_total));
	case PredicateMetric::tournaments_won:
		return std::max(0, ctx.tournaments_won);
	case PredicateMetric::modifier_cups_won:
		return std::max(0, ctx.modifier_cups_won);
	case PredicateMetric::limited_runs_completed:
		return std::max(0, ctx.limited_runs_completed);
	case PredicateMetric::limited_trophies:
		return std::max(0, ctx.limited_trophies);
	case PredicateMetric::puzzles_solved:
		return std::max(0, ctx.puzzles_solved);
	case PredicateMetric::all_puzzles_solved:
		return (ctx.total_puzzles > 0 && ctx.puzzles_solved >= ctx.total_puzzles) ? 1 : 0;
	case PredicateMetric::bounties_completed:
		return std::max(0, ctx.bounties_completed);
	case PredicateMetric::skirmishes_played:
		return std::max(0, ctx.skirmishes_played);
	case PredicateMetric::total_damage_dealt:
		return std::max(0, ctx.total_damage_dealt);
	case PredicateMetric::total_spells_cast:
		return std::max(0, ctx.total_spells_cast);
	case PredicateMetric::total_creatures_summoned:
		return std::max(0, ctx.total_creatures_summoned);
	case PredicateMetric::win_duel:
		return (ctx.has_duel_report && ctx.won_last_duel &&
				(pred.club_id.empty() || ctx.last_club_id == pred.club_id) &&
				(pred.npc_id.empty() || ctx.last_npc_id == pred.npc_id))
				   ? 1
				   : 0;
	case PredicateMetric::win_mono_color:
		return (ctx.has_duel_report && ctx.won_last_duel && ctx.last_mono_color) ? 1 : 0;
	case PredicateMetric::win_high_life:
		return (ctx.has_duel_report && ctx.won_last_duel &&
				ctx.last_final_life >= k_high_life_threshold)
				   ? 1
				   : 0;
	case PredicateMetric::cast_spells_in_duel:
		return ctx.has_duel_report ? std::max(0, ctx.last_spells_cast) : 0;
	case PredicateMetric::summon_creatures_in_duel:
		return ctx.has_duel_report ? std::max(0, ctx.last_creatures_summoned) : 0;
	case PredicateMetric::deal_damage_in_duel:
		return ctx.has_duel_report ? std::max(0, ctx.last_damage_dealt) : 0;
	case PredicateMetric::use_cycling_or_flashback:
		return ctx.has_duel_report
				   ? (std::max(0, ctx.last_cyclings) + std::max(0, ctx.last_flashbacks) +
					  std::max(0, ctx.last_saga_chapters))
				   : 0;
	case PredicateMetric::win_with_modifier:
		return (ctx.has_duel_report && ctx.won_last_duel &&
				matches_modifier(pred, ctx.last_modifier, ctx.last_modifiers))
				   ? 1
				   : 0;
	case PredicateMetric::win_with_color:
		if (!ctx.has_duel_report || !ctx.won_last_duel || !pred.color.has_value())
		{
			return 0;
		}
		return ctx.last_deck_colors[rules::color_index(*pred.color)] ? 1 : 0;
	case PredicateMetric::defeat_npc:
		if (pred.npc_id.empty())
		{
			return static_cast<int>(ctx.defeated_npc_ids.size());
		}
		return (contains_string(ctx.defeated_npc_ids, pred.npc_id) ||
				(ctx.has_duel_report && ctx.won_last_duel && ctx.last_npc_id == pred.npc_id))
				   ? 1
				   : 0;
	case PredicateMetric::defeat_club:
		if (pred.club_id.empty())
		{
			return std::max(0, ctx.badges_earned);
		}
		return contains_string(ctx.earned_badge_club_ids, pred.club_id) ? 1 : 0;
	case PredicateMetric::defeat_club_with_modifier:
		if (!ctx.has_duel_report || !ctx.won_last_duel ||
			!matches_modifier(pred, ctx.last_modifier, ctx.last_modifiers))
		{
			return 0;
		}
		if (pred.club_id.empty())
		{
			return (!ctx.last_club_id.empty() &&
					contains_string(ctx.earned_badge_club_ids, ctx.last_club_id))
					   ? 1
					   : 0;
		}
		return (ctx.last_club_id == pred.club_id &&
				contains_string(ctx.earned_badge_club_ids, pred.club_id))
				   ? 1
				   : 0;
	case PredicateMetric::solve_puzzle:
		if (pred.puzzle_id.empty())
		{
			return (ctx.has_duel_report && ctx.won_last_duel && ctx.last_is_puzzle) ? 1 : 0;
		}
		return (contains_string(ctx.solved_puzzle_ids, pred.puzzle_id) ||
				(ctx.has_duel_report && ctx.won_last_duel && ctx.last_is_puzzle &&
				 ctx.last_puzzle_id == pred.puzzle_id))
				   ? 1
				   : 0;
	case PredicateMetric::solve_puzzle_set:
		return std::max(0, ctx.puzzles_solved);
	case PredicateMetric::win_cup_round:
		return (ctx.has_duel_report && ctx.won_last_duel && ctx.last_is_cup) ? 1 : 0;
	case PredicateMetric::play_limited_match:
		return (ctx.has_duel_report && ctx.last_is_limited) ? 1 : 0;
	case PredicateMetric::win_rematch:
		return (ctx.has_duel_report && ctx.won_last_duel && ctx.last_is_rematch) ? 1 : 0;
	case PredicateMetric::win_with_subtype:
		if (!ctx.has_duel_report || !ctx.won_last_duel || pred.subtype.empty())
		{
			return 0;
		}
		return contains_string(ctx.last_deck_subtypes, pred.subtype) ? 1 : 0;
	case PredicateMetric::spire_clears:
		return std::max(0, ctx.spire_clears);
	case PredicateMetric::spire_floor_reached:
		return std::max(0, ctx.spire_highest_floor);
	}
	return 0;
}

bool evaluate_predicate(const ProgressionPredicate& pred,
						const AchievementEvalContext& ctx) noexcept
{
	const int target = std::max(1, pred.min_value);
	return evaluate_predicate_value(pred, ctx) >= target;
}

AchievementUnlockSummary evaluate_achievements(const AchievementEvalContext& ctx,
											   std::vector<std::string>& unlocked_ids,
											   const std::vector<AchievementDef>& pack_achievements)
{
	AchievementUnlockSummary summary;
	for (const AchievementDef& def : all_achievements())
	{
		if (contains_string(unlocked_ids, def.id))
		{
			continue;
		}
		const bool satisfied = def.predicate.has_value()
								   ? evaluate_predicate(*def.predicate, ctx)
								   : is_builtin_achievement_satisfied(def.id, ctx);
		if (satisfied)
		{
			unlocked_ids.push_back(def.id);
			summary.newly_unlocked_ids.push_back(def.id);
			summary.total_reward_currency =
				saturating_add_int(summary.total_reward_currency, std::max(0, def.reward_currency));
		}
	}

	for (const AchievementDef& def : pack_achievements)
	{
		if (def.id.empty() || !def.predicate.has_value() || find_achievement(def.id) != nullptr ||
			contains_string(unlocked_ids, def.id))
		{
			continue;
		}
		if (evaluate_predicate(*def.predicate, ctx))
		{
			unlocked_ids.push_back(def.id);
			summary.newly_unlocked_ids.push_back(def.id);
			summary.total_reward_currency =
				saturating_add_int(summary.total_reward_currency, std::max(0, def.reward_currency));
		}
	}
	return summary;
}
} // namespace manaclub::world
