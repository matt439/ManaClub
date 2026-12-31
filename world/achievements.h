#pragma once

#include "rules/match.h"

#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	struct AchievementDef
	{
		std::string id;
		std::string name;
		std::string description;
		int reward_currency = 25;
	};

	struct AchievementEvalContext
	{
		// Campaign and lifetime counts.
		int wins = 0;
		int losses = 0;
		int draws = 0;
		int badges_earned = 0;
		int total_badges = 0;
		bool champion_defeated = false;
		int rematch_wins = 0;
		int current_win_streak = 0;
		int best_win_streak = 0;
		int collection_owned = 0;
		int collection_total = 0;
		int tournaments_won = 0;
		int modifier_cups_won = 0;
		int limited_runs_completed = 0;
		int limited_trophies = 0;
		int puzzles_solved = 0;
		int total_puzzles = 0;
		int bounties_completed = 0;
		int skirmishes_played = 0;
		int total_damage_dealt = 0;
		int total_spells_cast = 0;
		int total_creatures_summoned = 0;

		// Optional post-duel snapshot flags.
		bool has_duel_report = false;
		bool won_last_duel = false;
		int last_final_life = 0;
		bool last_mono_color = false;
		int last_spells_cast = 0;
		int last_cyclings = 0;
		int last_flashbacks = 0;
		int last_saga_chapters = 0;
		rules::DuelModifier last_modifier = rules::DuelModifier::none;
	};

	struct AchievementUnlockSummary
	{
		std::vector<std::string> newly_unlocked_ids;
		int total_reward_currency = 0;
	};

	// Returns the fixed catalog of 18 pack-agnostic achievements.
	const std::vector<AchievementDef>& all_achievements();

	// Looks up an achievement definition by ID, or returns nullptr if unknown.
	const AchievementDef* find_achievement(std::string_view id) noexcept;

	// Evaluates all achievements against ctx, appends newly satisfied IDs not
	// already present in unlocked_ids, and returns the summary with total reward.
	AchievementUnlockSummary evaluate_achievements(
		const AchievementEvalContext& ctx,
		std::vector<std::string>& unlocked_ids);
}
