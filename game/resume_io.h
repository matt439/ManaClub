#pragma once

#include "rules/ai.h"
#include "rules/match.h"
#include "world/club.h"
#include "world/limited.h"
#include "world/pack.h"
#include "world/tournament.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
inline constexpr int current_resume_schema_version = 5;
inline constexpr std::size_t max_resume_json_bytes = 1u * 1024u * 1024u;
inline constexpr std::size_t max_resume_json_nesting_depth = 32u;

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
	// Optional additive v4 flag (defaults false when omitted in older v4 snapshots).
	bool is_title_defense = false;
	int round_index = 0;
	std::string player_deck_name;
	std::vector<std::string> player_deck_cards;
	std::vector<std::string> opp_deck_cards;
	std::optional<rules::AiProfile> ai_profile;
};

struct ResumeSnapshot
{
	int schema_version = current_resume_schema_version;
	std::string pack_id;
	std::optional<DuelResumeContext> duel_context;
	std::optional<rules::MatchState> match_state;
	std::optional<world::LimitedRunState> limited_run;
	std::optional<world::TournamentBracket> tournament;
	rules::DuelModifier cup_modifier = rules::DuelModifier::none;
	rules::ModifierFlags cup_modifiers{};
	std::vector<int> pending_attackers;
	std::vector<rules::BlockAssignment> pending_blocks;
};

// Isolated checkpoint path: user_save_directory("ManaClub") + "resume_<pack_id>.json".
// Never touches save_<pack_id>.json.
std::string resume_snapshot_path(std::string_view pack_id);

std::string serialize_resume_snapshot(const ResumeSnapshot& snapshot);
// Parses v2, v3, v4, or v5 resume snapshots, additively migrating older
// versions to current_resume_schema_version with per-field defaults.
// Throws on breaking/unsupported schema versions or unknown keys for that version.
ResumeSnapshot parse_resume_snapshot(std::string_view json,
									 std::string_view source_name = "resume.json");

// Verifies schema_version (2..current_resume_schema_version), pack_id match,
// player/seat index bounds, deep MatchState/LimitedRunState/TournamentBracket
// invariants, cup_modifier/cup_modifiers validity, pending combat selections,
// and that every card/deck/club/cube ID referenced exists in `pack`.
// Throws std::runtime_error naming the field and offending ID.
void validate_resume_snapshot(const ResumeSnapshot& snapshot, const world::PackData& pack);

bool resume_snapshot_exists(std::string_view pack_id);

// Loads and validates resume_<pack_id>.json (additively migrating v2/v3/v4 -> v5),
// falling back to resume_<pack_id>.json.bak if the primary is missing, corrupt,
// or incompatible. Legacy breaking v1 snapshots are safely discarded without
// touching save_<pack_id>.json. Returns std::nullopt if neither yields a valid
// snapshot. When non-null, `out_error` receives the failure or backup-recovery
// reason (empty on a clean load or when no snapshot exists).
std::optional<ResumeSnapshot> load_resume_snapshot(const world::PackData& pack,
												   std::string* out_error = nullptr);

void save_resume_snapshot(const ResumeSnapshot& snapshot);
void clear_resume_snapshot(std::string_view pack_id);
} // namespace manaclub::game
