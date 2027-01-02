#pragma once

#include "rules/ai.h"
#include "rules/catalog.h"
#include "rules/match.h"
#include "rules/view.h"

#include <cstdint>
#include <span>
#include <string>

namespace manaclub::rules
{
// Reconstructs an invariant-valid MatchState strictly from a PlayerMatchView.
// Never inspects or leaks the real opponent hand or library order: opponent
// hidden cards are sampled deterministically without replacement from unseen
// cards in `opp_prior_pool` (or from catalog cards matching the opponent's
// revealed colors when `opp_prior_pool` is empty or exhausted).
void sample_determinization(const PlayerMatchView& view, const CardCatalog& catalog,
							std::span<const std::string> opp_prior_pool, std::uint64_t seed,
							MatchState& out_state);

// Inserts `decision` into `job.top_candidates`, keeping at most the top
// `job.profile.search_beam_width` entries sorted deterministically by score.
void record_beam_candidate(AiThinkJob& job, const AiDecision& decision, int base_score);

// Advances the persistent top-K determinized ISMCTS beam stage in `job`,
// executing at most `budget - sims_this_tick` simulations and strictly
// reusing `job.sim_scratch`. Returns true when the beam stage is complete,
// false when paused mid-stage due to reaching `budget`.
bool step_ismcts_beam(AiThinkJob& job, const MatchState& state, const CardCatalog& catalog,
					  const AiProfile& profile, int budget, int& sims_this_tick,
					  std::span<const std::string> opp_prior_pool = {});
} // namespace manaclub::rules
