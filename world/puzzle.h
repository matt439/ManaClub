#pragma once

#include "rules/ai.h"
#include "rules/card.h"
#include "rules/match.h"

#include <cstdint>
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
	};

	struct PuzzleSideSetup
	{
		int life = 20;
		std::vector<std::string> hand;
		std::vector<PuzzlePermanentSetup> battlefield;
		std::vector<std::string> graveyard;
		std::vector<std::string> library;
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
	};

	// Returns progressive clues: `hints` when populated, else single `hint` if non-empty.
	std::vector<std::string> resolved_puzzle_hints(const PuzzleDef& puzzle);

	// Converts a validated PuzzleDef into a deterministic rules::PuzzleSpec.
	// Attached battlefield entries (attached_to_index >= 0) are folded into
	// their host permanent's attached_card_ids list.
	rules::PuzzleSpec to_rules_puzzle_spec(const PuzzleDef& puzzle);

	// Validates puzzle metadata, starting phase, side life totals, card IDs,
	// zone legality (no tokens in hand/library/graveyard; no instants/sorceries
	// on the battlefield), counters/damage bounds, and attachment indices/types.
	// Throws std::runtime_error naming the puzzle ID and offending field/card ID.
	void validate_puzzle(const PuzzleDef& puzzle, const std::vector<rules::CardDef>& cards);
}
