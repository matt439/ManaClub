#pragma once

#include "rules/catalog.h"
#include "rules/match.h"

#include <cstddef>
#include <string>
#include <vector>

namespace manaclub::rules
{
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
	};

	struct AiDecision
	{
		AiActionKind kind = AiActionKind::pass;
		std::size_t hand_index = 0;
		Target target;
		std::vector<int> attackers;
		std::vector<BlockAssignment> blocks;
		std::string summary;
	};

	AiDecision choose_ai_action(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player);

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
		std::string* out_summary = nullptr);
}
