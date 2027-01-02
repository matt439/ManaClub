#pragma once

#include "world/pack.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	inline constexpr std::size_t max_pack_json_bytes = 4u * 1024u * 1024u;
	inline constexpr std::size_t max_json_nesting_depth = 32u;

	struct StagedPackInfo
	{
		std::string id;
		std::string display_name;
		std::string dir;
		bool valid = true;
		std::string error_summary;
		// Origin root label: "bundled", "executable", "user", "env", or "extra".
		std::string source = "bundled";
	};

	// Reads `<content_root>/active_pack.json` and returns the active pack id.
	// Throws std::runtime_error on missing file, symlink, unknown keys,
	// size/depth limit violations, or invalid ASCII slug id.
	std::string read_active_pack_id(const std::string& content_root);

	// Returns `<user_save_directory("ManaClub")>/active_pack.json`, or
	// `<dir>/active_pack.json` when an explicit directory is provided.
	std::string persisted_active_pack_path();
	std::string persisted_active_pack_path(std::string_view dir);

	// Reads `<user_save_directory("ManaClub")>/active_pack.json` (or
	// `<dir>/active_pack.json`) and returns the persisted active pack id.
	// Throws std::runtime_error on missing file, symlink, unknown keys,
	// size/depth limit violations, or invalid ASCII slug.
	std::string read_persisted_active_pack_id();
	std::string read_persisted_active_pack_id(std::string_view dir);

	// Atomically persists `{ "active_pack": "<pack_id>" }` to
	// `<user_save_directory("ManaClub")>/active_pack.json` (syncing IDBFS) or
	// `<dir>/active_pack.json` (without syncing the global user save dir).
	// Throws std::runtime_error if `pack_id` is not a valid ASCII slug.
	void write_persisted_active_pack_id(std::string_view pack_id);
	void write_persisted_active_pack_id(
		std::string_view pack_id,
		std::string_view dir);

	// Scans `<content_root>/packs/*` and (when `include_default_roots` is true)
	// merges `<executable_directory>/packs/*`, `<user_save_directory("ManaClub")>/packs/*`,
	// `MANACLUB_PACKS_DIR` env var (if set), and optional `extra_packs_dir`.
	// Validates slugs, folder-name match, symlink/containment checks, and
	// uniqueness across merged roots. Malformed or duplicate packs are
	// quarantined with `valid = false` and diagnostic details in `error_summary`
	// rather than throwing.
	std::vector<StagedPackInfo> discover_staged_packs(
		const std::string& content_root,
		const std::string& extra_packs_dir = {},
		bool include_default_roots = true);

	struct PackLoadResult
	{
		world::PackData pack;
		std::vector<world::PackDiagnostic> diagnostics;
	};

	// Loads pack JSON files (`pack.json`, `palette.json`, `cards.json`,
	// `decks.json`, `clubs.json`, and optional `boosters.json`, `puzzles.json`,
	// `achievements.json`, `bounties.json`, `quests.json`, `rivals.json`,
	// `tutorial.json`) from `pack_dir`, aggregating per-file and per-entity
	// schema/parse error diagnostics rather than throwing on recoverable errors.
	PackLoadResult load_pack_from_directory_diagnosed(const std::string& pack_dir);

	// Loads pack JSON files (`pack.json`, `palette.json`, `cards.json`,
	// `decks.json`, `clubs.json`, and optional `boosters.json`, `puzzles.json`,
	// `achievements.json`, `bounties.json`, `quests.json`, `rivals.json`,
	// `tutorial.json`) from
	// `pack_dir` without running validate_pack() so callers such as
	// ManaClubPackValidator can run multi-error lint_pack() across schema,
	// cross-reference, PNG, audio, and sprite checks.
	world::PackData load_pack_from_directory_unvalidated(const std::string& pack_dir);

	// Loads and validates all pack JSON files (including optional
	// `boosters.json`, `puzzles.json`, `achievements.json`, `bounties.json`,
	// `quests.json`, `rivals.json`, and `tutorial.json`) from `pack_dir`. When
	// `boosters.json` is absent, synthesizes a default core booster from
	// non-land cards before validation. Runs multi-error lint_pack() and throws
	// std::runtime_error listing all error diagnostics if any are found.
	world::PackData load_pack_from_directory(const std::string& pack_dir);
}
