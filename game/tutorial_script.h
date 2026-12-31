#pragma once

#include "rules/catalog.h"
#include "rules/match.h"
#include "world/club.h"
#include "world/pack.h"

#include <cstdint>
#include <string>
#include <vector>

namespace manaclub::game
{
	inline constexpr const char* tutorial_npc_id = "__tutorial_coach__";

	struct TutorialDuelSetup
	{
		std::vector<std::string> player_deck;
		std::vector<std::string> opp_deck;
		world::NpcDef tutor_npc;
		std::uint64_t seed = 1001;
	};

	// Builds a pack-agnostic practice duel setup picking real cards from `pack`
	// (starter colors, basic lands, low-cost creatures, a token-creator if
	// available, and an instant/sorcery if available).
	TutorialDuelSetup build_tutorial_setup(const world::PackData& pack);

	// Builds a deterministic tutorial MatchState starting in Phase::mulligan
	// with player 0's opening 7 cards pre-arranged at library.back() so the
	// first hand contains lands, low-cost creatures, and a spell/token-creator
	// when the pack provides them.
	rules::MatchState create_tutorial_match(
		const world::PackData& pack,
		TutorialDuelSetup& out_setup);

	// Returns a concise, portrait-fitting (<= ~46 chars) 1-line coaching hint
	// describing the best next step for the current duel state.
	std::string tutorial_hint_for_state(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		bool targeting,
		bool has_selected_hand);
}
