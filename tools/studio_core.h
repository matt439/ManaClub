#pragma once

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#define MANACLUB_STUDIO_API EMSCRIPTEN_KEEPALIVE
#else
#define MANACLUB_STUDIO_API
#endif

#ifdef __cplusplus
extern "C"
{
#endif

	// Validates a virtual pack represented as a JSON object mapping relative pack
	// file paths (e.g. "pack.json", "cards.json", "locales/en.json") to UTF-8
	// file contents. Returns a heap-allocated UTF-8 JSON string that must be
	// released with studio_free_string().
	MANACLUB_STUDIO_API char* studio_validate_pack_json(const char* files_map_json);

	// Loads a virtual pack and runs deterministic bounded search on every puzzle
	// in puzzles.json (`max_nodes` clamped to [1, 200000]). Returns a
	// heap-allocated UTF-8 JSON string freed with studio_free_string().
	MANACLUB_STUDIO_API char* studio_solve_puzzles_json(const char* files_map_json, int max_nodes);

	// Loads a virtual pack, selects up to `max_decks` (clamped to [2, 8]) legal
	// decks (preferring starter_decks), and runs `games_per_pair` (clamped to
	// [1, 4]) deterministic AI-vs-AI games per pair. Returns a heap-allocated
	// UTF-8 JSON string freed with studio_free_string().
	MANACLUB_STUDIO_API char* studio_run_quick_balance_json(const char* files_map_json,
															int games_per_pair, int max_decks);

	// Generates a minimal valid starter pack (with 2 legal starter decks and 1
	// solvable lethal puzzle) for slug `pack_id`. Returns a heap-allocated
	// UTF-8 JSON string freed with studio_free_string().
	MANACLUB_STUDIO_API char* studio_scaffold_starter_pack_json(const char* pack_id,
																const char* display_name);

	// Releases a string previously returned by any studio_* function. Safe on
	// nullptr.
	MANACLUB_STUDIO_API void studio_free_string(char* ptr);

#ifdef __cplusplus
} // extern "C"
#endif
