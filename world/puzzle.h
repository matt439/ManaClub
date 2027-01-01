#pragma once

#include "rules/ai.h"
#include "rules/card.h"
#include "rules/match.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	enum class PuzzleDifficulty : std::uint8_t
	{
		easy,
		medium,
		hard,
	};

	std::string_view to_string(PuzzleDifficulty difficulty) noexcept;
	PuzzleDifficulty parse_puzzle_difficulty(std::string_view text);

	struct PuzzlePermanentSetup
	{
		std::string card_id;
		bool tapped = false;
		bool summoning_sick = false;
		int plus_one_counters = 0;
		int damage = 0;
		int attached_to_index = -1;
		bool is_token = false;
		// Wave 2A v4.0 counter setup fields:
		int minus_one_counters = 0;
		int saga_lore_counters = 0;
		int shield_counters = 0;
		rules::KeywordFlags keyword_counters{};
		int stun_counters = 0;
		int charge_counters = 0;
	};

	struct PuzzleSideSetup
	{
		int life = 20;
		std::vector<std::string> hand;
		std::vector<PuzzlePermanentSetup> battlefield;
		std::vector<std::string> graveyard;
		std::vector<std::string> library;
		std::vector<std::string> exile;
	};

	struct PuzzleStackItemSetup
	{
		std::string card_id;
		int controller = 0;
		rules::Target target{};
		rules::Target secondary_target{};
		int chosen_x = 0;
		int chosen_mode = -1;
		bool from_flashback = false;
	};

	struct PuzzleDef
	{
		std::string id;
		std::string title;
		PuzzleDifficulty difficulty = PuzzleDifficulty::easy;
		std::string description;
		std::string hint;
		int reward_currency = 25;
		int turn_limit = 1;
		rules::Phase starting_phase = rules::Phase::main_1;
		rules::AiDifficulty opponent_ai_tier = rules::AiDifficulty::master;
		PuzzleSideSetup player;
		PuzzleSideSetup opponent;
		std::vector<std::string> hints;
		int par_actions = 0; // 0 = unspecified
		// Wave 2A / Milestone 11A additive fields:
		rules::PuzzleGoal goal = rules::PuzzleGoal::lethal;
		std::optional<int> starting_active_player{};
		std::vector<PuzzleStackItemSetup> starting_stack;
		rules::ModifierFlags modifiers{};
		rules::MatchRuleOverrides overrides{};
		bool is_lesson = false;
	};

	struct LessonDef
	{
		std::string id;
		std::string title;
		std::string summary;
		std::string focus_topic;
		std::vector<std::string> coaching_steps;
		int reward_currency = 15;
		rules::PuzzleGoal goal = rules::PuzzleGoal::lethal;
		int turn_limit = 2;
	};

	// Returns progressive clues: `hints` when populated, else single `hint` if non-empty.
	std::vector<std::string> resolved_puzzle_hints(const PuzzleDef& puzzle);

	// Converts a validated PuzzleDef into a deterministic rules::PuzzleSpec.
	// Attached battlefield entries (attached_to_index >= 0) are folded into
	// their host permanent's attached_card_ids list.
	rules::PuzzleSpec to_rules_puzzle_spec(const PuzzleDef& puzzle);

	// Validates puzzle metadata, starting phase, side life totals, card IDs,
	// zone legality (no tokens in hand/library/graveyard/exile; no instants/sorceries
	// on the battlefield), counters/damage bounds, saga lore, stack items,
	// starting_active_player, overrides, and attachment indices/types.
	// Throws std::runtime_error naming the puzzle ID and offending field/card ID.
	void validate_puzzle(const PuzzleDef& puzzle, const std::vector<rules::CardDef>& cards);

	// Fixed catalog of 6 pack-agnostic interactive Academy micro-lessons.
	const std::vector<LessonDef>& all_lessons();
	const LessonDef* find_lesson(std::string_view lesson_id) noexcept;

	// Dynamically synthesizes a fixed PuzzleSpec for `lesson_id` using eligible
	// cards from `cards` (zero hardcoded card IDs). Returns std::nullopt if the
	// lesson ID is unknown or `cards` lacks minimal playable cards.
	std::optional<rules::PuzzleSpec> build_lesson_puzzle_spec(
		std::string_view lesson_id,
		const std::vector<rules::CardDef>& cards);
}
