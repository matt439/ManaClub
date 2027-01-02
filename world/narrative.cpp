#include "world/narrative.h"

#include <string_view>

namespace manaclub::world
{
namespace
{
	bool contains_string(std::span<const std::string> list, std::string_view target) noexcept
	{
		for (const std::string& item : list)
		{
			if (item == target)
			{
				return true;
			}
		}
		return false;
	}
} // namespace

bool evaluate_beat_condition(const BeatConditionDef& cond, const BeatContext& ctx) noexcept
{
	if (ctx.badges_earned < cond.min_badges || ctx.badges_earned > cond.max_badges)
	{
		return false;
	}
	if (cond.require_champion && !ctx.champion_defeated)
	{
		return false;
	}
	if (ctx.spire_clears < cond.min_spire_clears)
	{
		return false;
	}
	if (!cond.requires_story_flag.empty() &&
		!contains_string(ctx.story_flags, cond.requires_story_flag))
	{
		return false;
	}
	if (!cond.forbids_story_flag.empty() &&
		contains_string(ctx.story_flags, cond.forbids_story_flag))
	{
		return false;
	}
	if (!cond.requires_completed_quest_id.empty() &&
		!contains_string(ctx.completed_quest_ids, cond.requires_completed_quest_id))
	{
		return false;
	}
	return true;
}

const BeatSheetDef* select_next_beat(std::span<const BeatSheetDef> beats, std::string_view club_id,
									 std::span<const std::string> seen_ids,
									 const BeatContext& ctx) noexcept
{
	const BeatSheetDef* best = nullptr;
	for (const BeatSheetDef& beat : beats)
	{
		if (beat.club_id != club_id)
		{
			continue;
		}
		if (!beat.repeatable && contains_string(seen_ids, beat.id))
		{
			continue;
		}
		if (!evaluate_beat_condition(beat.condition, ctx))
		{
			continue;
		}
		if (best == nullptr || beat.priority > best->priority)
		{
			best = &beat;
		}
	}
	return best;
}

const BeatSheetDef* find_beat_sheet(std::span<const BeatSheetDef> beats,
									std::string_view beat_id) noexcept
{
	for (const BeatSheetDef& beat : beats)
	{
		if (beat.id == beat_id)
		{
			return &beat;
		}
	}
	return nullptr;
}

const BeatChoiceDef* find_beat_choice(const BeatSheetDef& beat, std::size_t step_index,
									  std::string_view choice_id) noexcept
{
	if (step_index >= beat.steps.size())
	{
		return nullptr;
	}
	for (const BeatChoiceDef& choice : beat.steps[step_index].choices)
	{
		if (choice.id == choice_id)
		{
			return &choice;
		}
	}
	return nullptr;
}
} // namespace manaclub::world
