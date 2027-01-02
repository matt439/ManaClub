#pragma once

#include "rules/mana.h"
#include "rules/match.h"
#include "world/narrative.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
// Closed, engine-free metric enum for pack-authored achievements,
// bounty templates, and club-linked quests (no scripting language).
enum class PredicateMetric : std::uint8_t
{
	wins,
	losses,
	draws,
	badges_earned,
	all_badges_earned,
	champion_defeated,
	rematch_wins,
	win_streak,
	collection_unique_owned,
	collection_percent,
	tournaments_won,
	modifier_cups_won,
	limited_runs_completed,
	limited_trophies,
	puzzles_solved,
	all_puzzles_solved,
	bounties_completed,
	skirmishes_played,
	total_damage_dealt,
	total_spells_cast,
	total_creatures_summoned,
	win_duel,
	win_mono_color,
	win_high_life,
	cast_spells_in_duel,
	summon_creatures_in_duel,
	deal_damage_in_duel,
	use_cycling_or_flashback,
	win_with_modifier,
	win_with_color,
	defeat_npc,
	defeat_club,
	defeat_club_with_modifier,
	solve_puzzle,
	solve_puzzle_set,
	win_cup_round,
	play_limited_match,
	win_rematch,
	win_with_subtype,
	spire_clears,
	spire_floor_reached,
};

std::string_view to_string(PredicateMetric metric) noexcept;
PredicateMetric parse_predicate_metric(std::string_view text);
bool is_cumulative_predicate_metric(PredicateMetric metric) noexcept;

struct ProgressionPredicate
{
	PredicateMetric metric = PredicateMetric::wins;
	int min_value = 1;
	std::optional<rules::DuelModifier> modifier{};
	std::optional<rules::ManaColor> color{};
	std::string subtype{};
	std::string club_id{};
	std::string npc_id{};
	std::string puzzle_id{};
};

struct AchievementDef
{
	std::string id;
	std::string name;
	std::string description;
	int reward_currency = 25;
	std::optional<ProgressionPredicate> predicate{};
};

struct QuestDef
{
	std::string id;
	std::string title;
	std::string description;
	std::string club_id;
	int required_badges = 0;
	ProgressionPredicate objective;
	int reward_currency = 50;
	std::string reward_booster_id;
	std::string reward_cosmetic_id;
	std::string unlocks_npc_id;
	std::string prerequisite_quest_id;
	std::string exclusive_group_id;
	std::string requires_story_flag;
	std::vector<QuestChoiceDef> choices;
};

struct QuestUpdateResult
{
	std::vector<std::string> newly_completed_ids;
	std::vector<std::string> unlocked_cosmetic_ids;
	std::vector<std::string> granted_booster_ids;
	int total_reward_currency = 0;
	int refunded_cosmetic_currency = 0;
	int refunded_cosmetic_shards = 0;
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
	rules::ModifierFlags last_modifiers{};

	// Wave 2A predicate context (all defaulted for compatibility).
	std::vector<std::string> defeated_npc_ids;
	std::vector<std::string> earned_badge_club_ids;
	std::vector<std::string> solved_puzzle_ids;
	std::string last_club_id;
	std::string last_npc_id;
	std::string last_puzzle_id;
	std::array<bool, rules::mana_color_count> last_deck_colors{};
	std::vector<std::string> last_deck_subtypes;
	bool last_is_puzzle = false;
	bool last_is_skirmish = false;
	bool last_is_cup = false;
	bool last_is_limited = false;
	bool last_is_rematch = false;
	int last_damage_dealt = 0;
	int last_creatures_summoned = 0;
	int spire_clears = 0;
	int spire_highest_floor = 0;
};

struct AchievementUnlockSummary
{
	std::vector<std::string> newly_unlocked_ids;
	int total_reward_currency = 0;
};

// Returns the fixed catalog of 18 pack-agnostic built-in achievements.
const std::vector<AchievementDef>& all_achievements();

// Returns built-in achievements followed by any non-duplicate pack-defined ones.
std::vector<AchievementDef>
merged_achievements(const std::vector<AchievementDef>& pack_achievements);

// Looks up a built-in achievement definition by ID, or returns nullptr if unknown.
const AchievementDef* find_achievement(std::string_view id) noexcept;

// Looks up an achievement definition in built-ins or pack_achievements.
const AchievementDef*
find_achievement(std::string_view id,
				 const std::vector<AchievementDef>& pack_achievements) noexcept;

// Returns the per-duel delta (for cumulative metrics) or current snapshot
// value (for non-cumulative metrics) represented by `pred`.
int evaluate_predicate_value(const ProgressionPredicate& pred,
							 const AchievementEvalContext& ctx) noexcept;

// Returns true when `pred` is satisfied by `ctx`.
bool evaluate_predicate(const ProgressionPredicate& pred,
						const AchievementEvalContext& ctx) noexcept;

// Evaluates built-in and optional pack-authored achievements against ctx,
// appends newly satisfied IDs not already present in unlocked_ids, and
// returns the summary with total reward.
AchievementUnlockSummary
evaluate_achievements(const AchievementEvalContext& ctx, std::vector<std::string>& unlocked_ids,
					  const std::vector<AchievementDef>& pack_achievements = {});
} // namespace manaclub::world
