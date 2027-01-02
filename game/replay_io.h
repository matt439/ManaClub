#pragma once

#include "rules/match.h"
#include "world/pack.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
inline constexpr int current_replay_schema_version = 1;
inline constexpr std::size_t max_replay_json_bytes = 512u * 1024u;
inline constexpr std::size_t max_replay_json_nesting_depth = 32u;
inline constexpr std::size_t max_saved_replays_per_pack = 10u;

struct ReplayMetadata
{
	std::string replay_id;
	std::string pack_id;
	std::uint64_t timestamp_utc = 0;
	std::string mode;
	std::string player_deck_name;
	std::string opp_name;
	std::string opp_deck_name;
	std::optional<int> winner;
	bool is_draw = false;
	int turn_count = 0;
	std::size_t command_count = 0;
	int schema_version = 1;
};

struct ReplayEnvelope
{
	int schema_version = 1;
	ReplayMetadata meta;
	std::vector<std::string> deck_0;
	std::vector<std::string> deck_1;
	std::uint64_t seed = 0;
	int starting_player = 0;
	bool with_mulligan = true;
	rules::MatchRulesConfig config{};
	std::vector<rules::MatchCommand> commands;
};

std::string serialize_replay_envelope(const ReplayEnvelope& env);
ReplayEnvelope parse_replay_envelope(std::string_view json,
									 std::string_view source_name = "replay.json");
void validate_replay_envelope(const ReplayEnvelope& env, const world::PackData& pack);

// Directory path: <user_save_directory("ManaClub")>replays/<pack_id>/
std::string replay_directory_path(std::string_view pack_id);
// Saves `<dir>/<replay_id>.json` atomically and enforces the rolling cap of
// `max_saved_replays_per_pack` by pruning oldest saved replays for that pack.
bool save_replay_envelope(const ReplayEnvelope& env);
std::optional<ReplayEnvelope> load_replay_envelope(const world::PackData& pack,
												   std::string_view replay_id,
												   std::string* out_error = nullptr);
// Returns saved replay metadata sorted newest-first (timestamp_utc DESC, replay_id DESC).
std::vector<ReplayMetadata> list_saved_replays(std::string_view pack_id);
bool delete_saved_replay(std::string_view pack_id, std::string_view replay_id);

// Rebuilds the exact deterministic starting MatchState for ReplayState and
// analyze_match_blunders().
rules::MatchState reconstruct_initial_match(const ReplayEnvelope& env);
} // namespace manaclub::game
