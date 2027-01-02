#include "game/duel_feedback_observer.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace manaclub::game
{
namespace
{
	std::uint64_t fnv1a_hash(std::string_view text) noexcept
	{
		std::uint64_t h = 14695981039346656037ULL;
		h ^= static_cast<std::uint64_t>(text.size());
		h *= 1099511628211ULL;
		for (const unsigned char ch : text)
		{
			h ^= static_cast<std::uint64_t>(ch);
			h *= 1099511628211ULL;
		}
		return h;
	}

	std::uint64_t current_match_event_cursor(const rules::MatchState& match) noexcept
	{
		std::uint64_t seq = (match.next_event_seq > 0u) ? (match.next_event_seq - 1u) : 0u;
		if (!match.events.empty() && match.events.back().seq > seq)
		{
			seq = match.events.back().seq;
		}
		return seq;
	}

	std::size_t find_new_hash_start(const std::vector<std::uint64_t>& prev,
									const std::vector<std::uint64_t>& cur, bool& out_reset,
									std::size_t& out_shift) noexcept
	{
		out_reset = false;
		out_shift = 0u;
		if (prev.empty())
		{
			return 0u;
		}
		if (cur.size() < prev.size())
		{
			out_reset = true;
			return cur.size();
		}
		for (std::size_t shift = 0u; shift <= prev.size(); ++shift)
		{
			const std::size_t overlap = prev.size() - shift;
			if (overlap > cur.size())
			{
				continue;
			}
			bool matched = true;
			for (std::size_t i = 0u; i < overlap; ++i)
			{
				if (prev[shift + i] != cur[i])
				{
					matched = false;
					break;
				}
			}
			if (matched)
			{
				if (overlap == 0u)
				{
					out_reset = true;
					return cur.size();
				}
				out_shift = shift;
				return overlap;
			}
		}
		out_reset = true;
		return cur.size();
	}
} // namespace

void DuelFeedbackObserver::reset() noexcept
{
	this->last_event_seq_ = 0u;
	this->last_log_hashes_.clear();
	this->log_trigger_flags_.clear();
	this->known_ally_perm_ids_.clear();
	this->ally_loyalty_snapshots_.clear();
}

void DuelFeedbackObserver::reset(const rules::MatchState& match, const rules::CardCatalog* catalog)
{
	this->last_event_seq_ = current_match_event_cursor(match);
	this->last_log_hashes_.clear();
	this->last_log_hashes_.reserve(match.action_log.size());
	for (const std::string& entry : match.action_log)
	{
		this->last_log_hashes_.push_back(fnv1a_hash(entry));
	}
	this->log_trigger_flags_.assign(match.action_log.size(), 0u);
	this->known_ally_perm_ids_.clear();
	this->ally_loyalty_snapshots_.clear();
	this->record_known_allies(match, catalog);
}

void DuelFeedbackObserver::record_known_allies(const rules::MatchState& match,
											   const rules::CardCatalog* catalog)
{
	std::vector<std::pair<int, int>> current;
	for (const rules::Permanent& perm : match.battlefield)
	{
		bool is_ally = (perm.loyalty_counters > 0 || perm.loyalty_activated_this_turn);
		if (!is_ally && catalog != nullptr)
		{
			const rules::CardDef def = rules::effective_card_def(perm, *catalog);
			is_ally = (def.type == rules::CardType::ally);
		}
		if (is_ally && std::find(this->known_ally_perm_ids_.begin(),
								 this->known_ally_perm_ids_.end(),
								 perm.instance_id) == this->known_ally_perm_ids_.end())
		{
			this->known_ally_perm_ids_.push_back(perm.instance_id);
		}
		if (is_ally)
		{
			current.emplace_back(perm.instance_id, perm.loyalty_counters);
		}
	}
	this->ally_loyalty_snapshots_ = std::move(current);
}

bool DuelFeedbackObserver::is_known_ally(const rules::MatchState& match,
										 const rules::CardCatalog* catalog,
										 int perm_id) const noexcept
{
	if (perm_id <= 0)
	{
		return false;
	}
	if (const rules::Permanent* perm = rules::find_permanent(match, perm_id))
	{
		if (catalog != nullptr)
		{
			return rules::effective_card_def(*perm, *catalog).type == rules::CardType::ally;
		}
		if (perm->loyalty_counters > 0 || perm->loyalty_activated_this_turn)
		{
			return true;
		}
	}
	return std::find(this->known_ally_perm_ids_.begin(), this->known_ally_perm_ids_.end(),
					 perm_id) != this->known_ally_perm_ids_.end();
}

DuelFeedbackSignals DuelFeedbackObserver::consume(const rules::MatchState& match,
												  const rules::CardCatalog* catalog)
{
	DuelFeedbackSignals signals;

	// Handle match restart or puzzle-undo rewinding next_event_seq behind our cursor.
	if (match.next_event_seq <= this->last_event_seq_)
	{
		this->reset(match, catalog);
		return signals;
	}

	// Allies are (re)recorded after the event loop so snapshots reflect the *previous* tick.
	std::vector<int> entered_ally_ids;
	std::vector<std::pair<int, int>> loyalty_budgets; // perm_id -> unexplained loyalty delta

	auto is_loyalty_event = [&](const rules::MatchEvent& e) -> bool
	{
		if (e.perm_id <= 0 || e.delta == 0)
		{
			return false;
		}
		const bool entered = std::find(entered_ally_ids.begin(), entered_ally_ids.end(),
									   e.perm_id) != entered_ally_ids.end();
		if (!entered && !this->is_known_ally(match, catalog, e.perm_id))
		{
			return false;
		}
		const auto snap = std::find_if(this->ally_loyalty_snapshots_.begin(),
									   this->ally_loyalty_snapshots_.end(),
									   [&e](const std::pair<int, int>& entry)
									   { return entry.first == e.perm_id; });
		if (snap == this->ally_loyalty_snapshots_.end())
		{
			// Entered this tick (no baseline): every counter change on a fresh ally counts.
			return true;
		}
		auto budget = std::find_if(loyalty_budgets.begin(), loyalty_budgets.end(),
								   [&e](const std::pair<int, int>& entry)
								   { return entry.first == e.perm_id; });
		if (budget == loyalty_budgets.end())
		{
			const rules::Permanent* perm = rules::find_permanent(match, e.perm_id);
			const int now = (perm != nullptr) ? perm->loyalty_counters : 0;
			loyalty_budgets.emplace_back(e.perm_id, now - snap->second);
			budget = loyalty_budgets.end() - 1;
		}
		const int remaining = budget->second;
		if (remaining == 0 || (remaining > 0) != (e.delta > 0) ||
			std::abs(e.delta) > std::abs(remaining))
		{
			return false; // +1/+1, shield, stun, charge... counters never moved loyalty.
		}
		budget->second -= e.delta;
		return true;
	};

	auto bump_hitstop = [&signals](float sec) noexcept
	{
		if (sec > signals.recommended_hitstop_s)
		{
			signals.recommended_hitstop_s = sec > 0.065f ? 0.065f : sec;
		}
	};
	auto bump_haptic = [&signals](int ms, float intensity) noexcept
	{
		if (intensity > signals.haptic_intensity ||
			(intensity == signals.haptic_intensity && ms > signals.haptic_duration_ms))
		{
			signals.haptic_intensity = intensity;
			signals.haptic_duration_ms = ms;
		}
	};

	for (const rules::MatchEvent& ev : match.events)
	{
		if (ev.seq <= this->last_event_seq_)
		{
			continue;
		}
		this->last_event_seq_ = ev.seq;

		switch (ev.kind)
		{
		case rules::MatchEventKind::life_changed:
			if (ev.life_cause == rules::LifeChangeCause::lifelink && ev.delta > 0)
			{
				signals.has_lifelink_gain = true;
			}
			else if (ev.delta <= -5)
			{
				bump_hitstop(0.045f);
				bump_haptic(50, 0.72f);
			}
			break;
		case rules::MatchEventKind::damage_dealt:
			if (ev.prevented_by_shield)
			{
				signals.has_shield_prevent = true;
				bump_haptic(25, 0.35f);
			}
			else if (ev.is_lethal || ev.amount >= 5)
			{
				bump_hitstop(ev.is_lethal ? 0.060f : 0.045f);
				bump_haptic(ev.is_lethal ? 65 : 45, ev.is_lethal ? 0.90f : 0.65f);
			}
			else if (ev.amount >= 2)
			{
				bump_hitstop(0.025f);
				bump_haptic(28, 0.38f);
			}
			break;
		case rules::MatchEventKind::zone_changed:
			if (catalog != nullptr && ev.to_zone == rules::MatchZone::battlefield && ev.perm_id > 0 &&
				!ev.card_id.empty())
			{
				const rules::CardDef* entered_def = catalog->find(ev.card_id);
				if (entered_def != nullptr && entered_def->type == rules::CardType::ally)
				{
					entered_ally_ids.push_back(ev.perm_id);
				}
			}
			if (ev.zone_reason == rules::ZoneChangeReason::bounce ||
				(ev.from_zone == rules::MatchZone::battlefield &&
				 ev.to_zone == rules::MatchZone::hand))
			{
				signals.has_bounce = true;
			}
			else if (ev.zone_reason == rules::ZoneChangeReason::destroy ||
					 ev.zone_reason == rules::ZoneChangeReason::exile)
			{
				bump_hitstop(0.032f);
				bump_haptic(35, 0.50f);
			}
			break;
		case rules::MatchEventKind::stack_resolved:
			if (ev.countered_by_stack_id > 0)
			{
				signals.has_counter_spell = true;
				signals.trigger_counter_sfx = true;
				bump_hitstop(0.050f);
				bump_haptic(55, 0.80f);
			}
			break;
		case rules::MatchEventKind::trigger_queued:
			signals.has_trigger_queued = true;
			if (ev.saga_chapter > 0)
			{
				signals.has_saga_chapter = true;
			}
			break;
		case rules::MatchEventKind::replacement_applied:
			if (ev.replacement_kind == rules::ReplacementKind::exile_instead_of_graveyard)
			{
				signals.has_exile_replacement = true;
				bump_hitstop(0.032f);
				bump_haptic(35, 0.50f);
			}
			else if (ev.replacement_kind == rules::ReplacementKind::none)
			{
				// Shield counter absorbing destruction emits replacement_applied with kind none.
				signals.has_shield_prevent = true;
				bump_haptic(25, 0.35f);
			}
			break;
		case rules::MatchEventKind::match_ended:
			signals.has_match_ended = true;
			bump_hitstop(0.065f);
			bump_haptic(ev.is_draw ? 50 : 80, ev.is_draw ? 0.55f : 0.95f);
			break;
		case rules::MatchEventKind::permanent_transformed:
			signals.has_permanent_transformed = true;
			signals.trigger_flip_sfx = true;
			if (ev.perm_id > 0)
			{
				signals.transformed_perm_ids.push_back(ev.perm_id);
			}
			bump_hitstop(0.025f);
			bump_haptic(30, 0.45f);
			break;
		case rules::MatchEventKind::counter_changed:
			if (is_loyalty_event(ev))
			{
				signals.has_ally_loyalty_changed = true;
				signals.loyalty_changed_perm_ids.push_back(ev.perm_id);
				bump_haptic(ev.delta < 0 ? 32 : 20, ev.delta < 0 ? 0.48f : 0.30f);
			}
			break;
		case rules::MatchEventKind::turn_started:
		case rules::MatchEventKind::phase_changed:
		case rules::MatchEventKind::card_drawn:
		case rules::MatchEventKind::stack_pushed:
		case rules::MatchEventKind::combat_step_resolved:
		case rules::MatchEventKind::attachment_changed:
			break;
		}

		signals.new_events.push_back(ev);
	}

	this->record_known_allies(match, catalog);

	// Keep cursor aligned even if events were disabled or trimmed past max_match_events.
	const std::uint64_t latest = current_match_event_cursor(match);
	if (latest > this->last_event_seq_)
	{
		this->last_event_seq_ = latest;
	}

	this->sync_log_cursor(match, signals.has_trigger_queued);
	return signals;
}

bool DuelFeedbackObserver::has_trigger_event_for_log_highlight(std::size_t log_index) const noexcept
{
	return log_index < this->log_trigger_flags_.size() && this->log_trigger_flags_[log_index] != 0u;
}

bool DuelFeedbackObserver::has_trigger_event_for_turn_phase(const rules::MatchState& match,
															int turn_number,
															rules::Phase phase) noexcept
{
	for (const rules::MatchEvent& ev : match.events)
	{
		if (ev.kind == rules::MatchEventKind::trigger_queued && ev.turn_number == turn_number &&
			ev.phase == phase)
		{
			return true;
		}
	}
	return false;
}

bool DuelFeedbackObserver::has_trigger_event_for_permanent(const rules::MatchState& match,
														   int source_permanent_id) noexcept
{
	if (source_permanent_id <= 0)
	{
		return false;
	}
	for (const rules::MatchEvent& ev : match.events)
	{
		if (ev.kind == rules::MatchEventKind::trigger_queued &&
			ev.source_permanent_id == source_permanent_id)
		{
			return true;
		}
	}
	return false;
}

void DuelFeedbackObserver::sync_log_cursor(const rules::MatchState& match, bool mark_new_as_trigger)
{
	std::vector<std::uint64_t> cur_hashes;
	cur_hashes.reserve(match.action_log.size());
	for (const std::string& entry : match.action_log)
	{
		cur_hashes.push_back(fnv1a_hash(entry));
	}

	bool log_reset = false;
	std::size_t shift = 0u;
	const std::size_t new_start =
		find_new_hash_start(this->last_log_hashes_, cur_hashes, log_reset, shift);

	if (log_reset)
	{
		this->log_trigger_flags_.assign(cur_hashes.size(), 0u);
	}
	else
	{
		if (shift > 0u && shift <= this->log_trigger_flags_.size())
		{
			this->log_trigger_flags_.erase(this->log_trigger_flags_.begin(),
										   this->log_trigger_flags_.begin() +
											   static_cast<std::ptrdiff_t>(shift));
		}
		if (this->log_trigger_flags_.size() < cur_hashes.size())
		{
			this->log_trigger_flags_.resize(cur_hashes.size(), mark_new_as_trigger ? 1u : 0u);
		}
		else if (new_start < cur_hashes.size() && mark_new_as_trigger)
		{
			for (std::size_t i = new_start; i < cur_hashes.size(); ++i)
			{
				this->log_trigger_flags_[i] = 1u;
			}
		}
	}

	this->last_log_hashes_.swap(cur_hashes);
}
} // namespace manaclub::game
