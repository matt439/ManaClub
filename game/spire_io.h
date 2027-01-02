#pragma once

#include "world/pack.h"
#include "world/spire.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace manaclub::game
{
inline constexpr int current_spire_run_schema_version = 1;
inline constexpr std::size_t max_spire_run_json_bytes = 256u * 1024u;
inline constexpr std::size_t max_spire_run_json_nesting_depth = 32u;

// Isolated checkpoint path: user_save_directory("ManaClub") + "spire_run_<pack_id>.json".
std::string spire_run_path(std::string_view pack_id);

std::string serialize_spire_run(const world::SpireRunState& run);
world::SpireRunState parse_spire_run(std::string_view json,
									 std::string_view source_name = "spire_run.json");
void validate_spire_run(const world::SpireRunState& run, const world::PackData& pack);

bool spire_run_exists(std::string_view pack_id);
// Loads and validates spire_run_<pack_id>.json, falling back to `.bak` if primary
// is missing, corrupt, or incompatible. Returns std::nullopt if absent or both fail.
std::optional<world::SpireRunState> load_spire_run(const world::PackData& pack,
												   std::string* out_error = nullptr);
void save_spire_run(const world::SpireRunState& run);
void clear_spire_run(std::string_view pack_id);
} // namespace manaclub::game
