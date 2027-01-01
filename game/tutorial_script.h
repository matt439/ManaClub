#pragma once

#include "rules/catalog.h"
#include "rules/match.h"
#include "world/club.h"
#include "world/pack.h"
#include "world/puzzle.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	inline constexpr const char* tutorial_npc_id = "__tutorial_coach__";
	inline constexpr const char* tutorial_lesson_2_npc_id = "__tutorial_coach_2__";
	inline constexpr const char* academy_lesson_npc_prefix = "__academy_lesson_";

	enum class TutorialLesson : std::uint8_t
	{
		basics,
		keywords_and_blocking,
	};

	std::string_view to_string(TutorialLesson lesson) noexcept;
	bool is_tutorial_npc_id(std::string_view npc_id) noexcept;

	// 6-Lesson Interactive Academy (pack-agnostic fixed-board drills aligned 1:1
	// with world::all_lessons() and CampaignSave::completed_lesson_ids).
	enum class AcademyLessonId : std::uint8_t
	{
		basics_combat,
		stack_instants,
		equipment_auras,
		modal_cycling,
		graveyard_flashback,
		sagas_triggers,
	};

	const std::vector<AcademyLessonId>& all_academy_lesson_ids() noexcept;
	std::string_view to_string(AcademyLessonId id) noexcept;
	std::optional<AcademyLessonId> parse_academy_lesson_id(std::string_view lesson_id) noexcept;
	std::string academy_lesson_npc_id(AcademyLessonId id);

	struct AcademyLessonPreset
	{
		AcademyLessonId id = AcademyLessonId::basics_combat;
		std::string lesson_id;
		std::string title;
		std::string summary;
		std::string focus_topic;
		std::vector<std::string> coaching_steps;
		int reward_currency = 15;
		int turn_limit = 1;
		rules::PuzzleGoal goal = rules::PuzzleGoal::lethal;
		bool used_fallback = false;
		std::string fallback_note;
		std::vector<std::string> featured_card_ids;
		world::PuzzleDef puzzle_def;
		rules::PuzzleSpec spec;
		std::uint64_t seed = 3001;
	};

	// Builds a pack-agnostic fixed-board preset for the requested Academy lesson
	// using structural role lookups over `pack.cards` (zero hardcoded card IDs).
	// Falls back gracefully when a custom pack lacks a lesson's primary mechanic.
	AcademyLessonPreset build_academy_lesson(
		const world::PackData& pack,
		AcademyLessonId id);

	std::optional<AcademyLessonPreset> build_academy_lesson(
		const world::PackData& pack,
		std::string_view lesson_id);

	std::vector<AcademyLessonPreset> build_all_academy_lessons(
		const world::PackData& pack);

	// Constructs a deterministic MatchState ready to play the Academy lesson.
	rules::MatchState create_academy_lesson_match(
		const world::PackData& pack,
		AcademyLessonId id,
		AcademyLessonPreset& out_preset);

	// Returns a concise, portrait-fitting plain-English coaching hint tailored
	// to the active Academy lesson (falling back to tutorial_hint_for_state).
	std::string academy_lesson_hint_for_state(
		AcademyLessonId id,
		const AcademyLessonPreset& preset,
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		bool targeting,
		bool has_selected_hand);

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

	// Returns a concise, portrait-fitting plain-English coaching hint using
	// declarative `pack.tutorial.hints` when `pack.has_tutorial` is true,
	// falling back to `tutorial_hint_for_state()` when omitted or unmatched.
	std::string tutorial_hint_for_pack(
		const world::PackData& pack,
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		bool targeting,
		bool has_selected_hand);

	// Returns a concise, portrait-fitting plain-English coaching hint
	// (action + reason) for the current duel state.
	std::string tutorial_hint_for_state(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		bool targeting,
		bool has_selected_hand);
}
