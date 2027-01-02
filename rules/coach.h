#pragma once

#include "rules/catalog.h"
#include "rules/match.h"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace manaclub::rules
{
struct BlunderMoment
{
	std::size_t command_index = 0;
	int turn_number = 1;
	Phase phase = Phase::main_1;
	// Scores are in coach evaluation units (10x evaluate_board, with terminal
	// wins/losses mapped to +10000 / -10000 so obvious missed lethals and
	// major tactical mistakes exceed the default min_swing = 120).
	int eval_before = 0;
	int eval_after = 0;
	int best_alt_eval = 0;
	// Positive magnitude of score lost relative to the best fair alternative:
	// swing = best_alt_eval - eval_after.
	int swing = 0;
	std::string played_summary;
	std::string recommended_summary;
	// One of: "MISSED LETHAL", "COMBAT BLUNDER", "BETTER PLAY", "MANA EFFICIENCY".
	std::string category;
};

// Replays `commands` deterministically from `initial_state` and evaluates each
// non-trivial decision by `analyzed_player` strictly through a fair
// PlayerMatchView-scoped beam search (zero hidden-state leakage).
// Returns up to `max_moments` largest blunders (swing >= min_swing), sorted
// descending by severity.
std::vector<BlunderMoment> analyze_match_blunders(const MatchState& initial_state,
												  std::span<const MatchCommand> commands,
												  const CardCatalog& catalog, int analyzed_player,
												  std::size_t max_moments = 5, int min_swing = 120);
} // namespace manaclub::rules
