#pragma once

#include "rules/catalog.h"
#include "rules/match.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::rules
{
	enum class AiDifficulty : std::uint8_t
	{
		rookie,
		veteran,
		master,
	};

	std::string_view to_string(AiDifficulty difficulty) noexcept;
	AiDifficulty parse_ai_difficulty(std::string_view text);

	enum class AiActionKind : std::uint8_t
	{
		pass,
		mulligan,
		keep,
		bottom_card,
		play_land,
		cast_spell,
		declare_attackers,
		declare_blockers,
		discard_card,
		choose_trigger_target,
		activate_ability,
		scry_choice,
		forced_discard,
		forced_sacrifice,
		land_fetch,
		cycle_card,
		cast_flashback,
	};

	struct AiDecision
	{
		AiActionKind kind = AiActionKind::pass;
		std::size_t hand_index = 0;
		std::size_t graveyard_index = 0;
		Target target;
		Target secondary_target;
		int chosen_x = 0;
		int chosen_mode = -1;
		int additional_cost_perm_id = 0;
		std::optional<std::size_t> additional_cost_hand_index;
		std::vector<int> attackers;
		std::vector<BlockAssignment> blocks;
		int perm_id = 0;
		std::size_t ability_index = 0;
		bool scry_put_on_bottom = false;
		ManaColor land_fetch_color = ManaColor::white;
		std::string summary;
	};

	int evaluate_board(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept;

	AiDecision choose_ai_action(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		AiDifficulty difficulty = AiDifficulty::veteran);

	bool apply_ai_decision(
		MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		const AiDecision& decision);

	// Chooses and executes one legal deterministic AI action. Returns false if
	// the match is over or the AI is not the player expected to act.
	bool step_ai(
		MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		std::string* out_summary = nullptr,
		AiDifficulty difficulty = AiDifficulty::veteran);
}
