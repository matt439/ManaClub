#pragma once

#include "rules/catalog.h"
#include "rules/match.h"
#include "world/club.h"
#include "world/pack.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	inline constexpr const char* tutorial_npc_id = "__tutorial_coach__";
	inline constexpr const char* tutorial_lesson_2_npc_id = "__tutorial_coach_2__";

	enum class TutorialLesson : std::uint8_t
	{
		basics,
		keywords_and_blocking,
	};

	std::string_view to_string(TutorialLesson lesson) noexcept;
	bool is_tutorial_npc_id(std::string_view npc_id) noexcept;

	struct TutorialDuelSetup
	{
		TutorialLesson lesson = TutorialLesson::basics;
		std::vector<std::string> player_deck;
		std::vector<std::string> opp_deck;
		world::NpcDef tutor_npc;
		std::uint64_t seed = 1001;
	};

	// Builds a pack-agnostic practice duel setup picking real cards from `pack`
	// (starter colors, basic lands, low-cost creatures, a token-creator if
	// available, and an instant/sorcery if available).
	TutorialDuelSetup build_tutorial_setup(const world::PackData& pack);

	// Builds a pack-agnostic practice duel setup for the requested lesson
	// (Lesson 1: basics; Lesson 2: keywords, instants, and blocking).
	TutorialDuelSetup build_tutorial_setup(
		const world::PackData& pack,
		TutorialLesson lesson);

	// Builds a deterministic tutorial MatchState starting in Phase::mulligan
	// with player 0's opening 7 cards pre-arranged at library.back() so the
	// first hand matches the lesson objectives when the pack provides them.
	rules::MatchState create_tutorial_match(
		const world::PackData& pack,
		TutorialDuelSetup& out_setup);

	rules::MatchState create_tutorial_match(
		const world::PackData& pack,
		TutorialLesson lesson,
		TutorialDuelSetup& out_setup);

	// Returns a concise, portrait-fitting plain-English coaching hint
	// (action + reason) for the current duel state.
	std::string tutorial_hint_for_state(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		bool targeting,
		bool has_selected_hand);
}
