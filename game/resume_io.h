#pragma once

#include "rules/ai.h"
#include "rules/match.h"
#include "world/club.h"
#include "world/limited.h"
#include "world/pack.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	inline constexpr int current_resume_schema_version = 1;

	enum class DuelResumeKind : std::uint8_t
	{
		campaign,
		tournament,
		limited,
	};

	std::string_view to_string(DuelResumeKind kind) noexcept;
	DuelResumeKind parse_duel_resume_kind(std::string_view text);

	struct DuelResumeContext
	{
		DuelResumeKind kind = DuelResumeKind::campaign;
		std::string club_id;
		world::NpcDef npc;
		std::uint64_t seed = 0;
		rules::AiDifficulty ai_tier = rules::AiDifficulty::veteran;
		bool boss_bgm = false;
		bool rematch_mode = false;
		int round_index = 0;
		std::string player_deck_name;
		std::vector<std::string> player_deck_cards;
		std::vector<std::string> opp_deck_cards;
	};

	struct ResumeSnapshot
	{
		int schema_version = current_resume_schema_version;
		std::string pack_id;
		std::optional<DuelResumeContext> duel_context;
		std::optional<rules::MatchState> match_state;
		std::optional<world::LimitedRunState> limited_run;
	};

	// Isolated checkpoint path: user_save_directory("ManaClub") + "resume_<pack_id>.json".
	// Never touches save_<pack_id>.json.
	std::string resume_snapshot_path(std::string_view pack_id);

	std::string serialize_resume_snapshot(const ResumeSnapshot& snapshot);
	ResumeSnapshot parse_resume_snapshot(
		std::string_view json,
		std::string_view source_name = "resume.json");

	// Verifies schema_version, pack_id match, player/seat index bounds, and that
	// every card ID referenced in duel_context, match_state, or limited_run
	// exists in `pack`. Throws std::runtime_error naming the field and ID.
	void validate_resume_snapshot(
		const ResumeSnapshot& snapshot,
		const world::PackData& pack);

	bool resume_snapshot_exists(std::string_view pack_id);

	// Loads and validates resume_<pack_id>.json. Returns std::nullopt if the file
	// is missing, corrupt, or incompatible with `pack`. When non-null, `out_error`
	// receives the failure reason (empty if the file simply does not exist).
	std::optional<ResumeSnapshot> load_resume_snapshot(
		const world::PackData& pack,
		std::string* out_error = nullptr);

	void save_resume_snapshot(const ResumeSnapshot& snapshot);
	void clear_resume_snapshot(std::string_view pack_id);
}
