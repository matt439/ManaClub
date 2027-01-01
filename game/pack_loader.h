#pragma once

#include "world/pack.h"

#include <cstddef>
#include <string>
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
	};

	// Reads `<content_root>/active_pack.json` and returns the active pack id.
	// Throws std::runtime_error on missing file, unknown keys, size/depth limit
	// violations, or invalid ASCII slug id.
	std::string read_active_pack_id(const std::string& content_root);

	// Scans `<content_root>/packs/*` for directories containing `pack.json`,
	// validating slugs, folder-name match, containment, and uniqueness. Malformed
	// or duplicate packs are quarantined with `valid = false` and diagnostic
	// details in `error_summary` rather than throwing.
	std::vector<StagedPackInfo> discover_staged_packs(const std::string& content_root);

	// Loads pack JSON files (`pack.json`, `palette.json`, `cards.json`,
	// `decks.json`, `clubs.json`, optional `boosters.json`, and optional
	// `puzzles.json`) from `pack_dir` without running validate_pack() so
	// callers such as ManaClubPackValidator can run multi-error lint_pack()
	// across schema, cross-reference, PNG, audio, and sprite checks.
	world::PackData load_pack_from_directory_unvalidated(const std::string& pack_dir);

	// Loads and validates pack JSON files (`pack.json`, `palette.json`,
	// `cards.json`, `decks.json`, `clubs.json`, optional `boosters.json`, and
	// optional `puzzles.json`) from `pack_dir`. When `boosters.json` is absent,
	// synthesizes a default core booster from non-land cards before validation.
	// Runs multi-error lint_pack() and throws std::runtime_error listing all
	// error diagnostics if any are found.
	world::PackData load_pack_from_directory(const std::string& pack_dir);
}
