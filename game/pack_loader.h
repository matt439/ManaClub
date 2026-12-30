#pragma once

#include "world/pack.h"

#include <string>

namespace manaclub::game
{
	// Reads `<content_root>/active_pack.json` and returns the active pack id.
	// Throws std::runtime_error on missing file, unknown keys, or empty id.
	std::string read_active_pack_id(const std::string& content_root);

	// Loads and validates pack JSON files (`pack.json`, `palette.json`,
	// `cards.json`, `decks.json`, `clubs.json`, and optional `boosters.json`)
	// from `pack_dir`. When `boosters.json` is absent, synthesizes a default
	// core booster from non-land cards before validation.
	world::PackData load_pack_from_directory(const std::string& pack_dir);
}
