#pragma once

#include "rules/catalog.h"
#include "rules/events.h"
#include "rules/match.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace manaclub::game
{
struct DuelFeedbackSignals
{
	bool has_lifelink_gain = false;
	bool has_counter_spell = false;
	bool has_bounce = false;
	bool has_trigger_queued = false;
	bool has_shield_prevent = false;
	bool has_exile_replacement = false;
	bool has_saga_chapter = false;
	bool has_permanent_transformed = false;
	bool has_ally_loyalty_changed = false;
	bool has_match_ended = false;
	float recommended_hitstop_s = 0.0f;
	bool trigger_counter_sfx = false;
	bool trigger_flip_sfx = false;
	int haptic_duration_ms = 0;
	float haptic_intensity = 0.0f;
	std::vector<int> transformed_perm_ids;
	std::vector<int> loyalty_changed_perm_ids;
	std::vector<rules::MatchEvent> new_events;

	bool any_signal() const noexcept
	{
		return this->has_lifelink_gain || this->has_counter_spell || this->has_bounce ||
			   this->has_trigger_queued || this->has_shield_prevent ||
			   this->has_exile_replacement || this->has_saga_chapter ||
			   this->has_permanent_transformed || this->has_ally_loyalty_changed ||
			   this->has_match_ended || this->trigger_counter_sfx || this->trigger_flip_sfx ||
			   this->recommended_hitstop_s > 0.0f || this->haptic_duration_ms > 0 ||
			   !this->new_events.empty();
	}
};

class DuelFeedbackObserver
{
public:
	void reset() noexcept;
	void reset(const rules::MatchState& match, const rules::CardCatalog* catalog = nullptr);

	DuelFeedbackSignals consume(const rules::MatchState& match,
								const rules::CardCatalog* catalog = nullptr);

	std::uint64_t last_event_seq() const noexcept
	{
		return this->last_event_seq_;
	}

	// Returns true when `log_index` in `match.action_log` was appended
	// alongside a typed `trigger_queued` event (zero English scraping).
	bool has_trigger_event_for_log_highlight(std::size_t log_index) const noexcept;

	// Pure typed query over `match.events` for trigger activity in a turn/phase.
	static bool has_trigger_event_for_turn_phase(const rules::MatchState& match, int turn_number,
												 rules::Phase phase) noexcept;

	// Pure typed query over `match.events` for a specific source permanent.
	static bool has_trigger_event_for_permanent(const rules::MatchState& match,
												int source_permanent_id) noexcept;

private:
	void sync_log_cursor(const rules::MatchState& match, bool mark_new_as_trigger);
	void record_known_allies(const rules::MatchState& match,
							 const rules::CardCatalog* catalog);
	bool is_known_ally(const rules::MatchState& match, const rules::CardCatalog* catalog,
					   int perm_id) const noexcept;

	std::uint64_t last_event_seq_ = 0;
	std::vector<std::uint64_t> last_log_hashes_;
	std::vector<std::uint8_t> log_trigger_flags_;
	std::vector<int> known_ally_perm_ids_;
	// (perm_id, loyalty_counters) snapshot from the previous consume/reset, used to tell
	// loyalty changes apart from other counter_changed events on the same ally.
	std::vector<std::pair<int, int>> ally_loyalty_snapshots_;
};
} // namespace manaclub::game
