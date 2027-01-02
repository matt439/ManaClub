#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
struct BeatConditionDef
{
	int min_badges = 0;
	int max_badges = 99;
	bool require_champion = false;
	int min_spire_clears = 0;
	std::string requires_story_flag;
	std::string forbids_story_flag;
	std::string requires_completed_quest_id;
};

struct BeatChoiceDef
{
	std::string id;
	std::string label;
	std::string response_line;
	std::string sets_story_flag;
	int reward_currency = 0;
	std::string unlocks_quest_id;
};

struct BeatStepDef
{
	std::string speaker_name;
	std::string speaker_portrait;
	std::string speaker_npc_id;
	std::string line;
	std::vector<BeatChoiceDef> choices;
	std::string mood_id;
};

struct BeatSheetDef
{
	std::string id;
	std::string club_id;
	int priority = 0;
	bool repeatable = false;
	BeatConditionDef condition;
	std::vector<BeatStepDef> steps;
};

struct QuestChoiceDef
{
	std::string id;
	std::string label;
	std::string summary;
	std::string sets_story_flag;
	std::string next_quest_id;
	int reward_currency = 0;
	std::string reward_booster_id;
	std::string reward_cosmetic_id;
};

struct BeatContext
{
	int badges_earned = 0;
	bool champion_defeated = false;
	int spire_clears = 0;
	std::vector<std::string> story_flags;
	std::vector<std::string> completed_quest_ids;
};

bool evaluate_beat_condition(const BeatConditionDef& cond, const BeatContext& ctx) noexcept;

const BeatSheetDef* select_next_beat(std::span<const BeatSheetDef> beats, std::string_view club_id,
									 std::span<const std::string> seen_ids,
									 const BeatContext& ctx) noexcept;

const BeatSheetDef* find_beat_sheet(std::span<const BeatSheetDef> beats,
									std::string_view beat_id) noexcept;

const BeatChoiceDef* find_beat_choice(const BeatSheetDef& beat, std::size_t step_index,
									  std::string_view choice_id) noexcept;
} // namespace manaclub::world
