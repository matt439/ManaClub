#pragma once

#include "rules/match.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	inline constexpr std::size_t active_bounty_count = 3;

	enum class BountyKind : std::uint8_t
	{
		win_duels,
		mono_color_win,
		high_life_win,
		cast_spells,
		summon_creatures,
		deal_damage,
		win_with_modifier,
		solve_puzzle,
		play_skirmish,
		use_cycling_or_flashback,
	};

	std::string_view to_string(BountyKind kind) noexcept;
	BountyKind parse_bounty_kind(std::string_view text);

	struct ActiveBounty
	{
		std::string id;
		BountyKind kind = BountyKind::win_duels;
		std::string label;
		int target_value = 1;
		int progress = 0;
		int reward_currency = 40;
		bool completed = false;
	};

	struct BountyMatchReport
	{
		bool won = false;
		bool is_puzzle = false;
		bool is_skirmish = false;
		bool mono_color_deck = false;
		int final_player_life = 0;
		int spells_cast = 0;
		int creatures_summoned = 0;
		int damage_dealt = 0;
		int cyclings = 0;
		int flashbacks = 0;
		int saga_chapters = 0;
		rules::DuelModifier modifier = rules::DuelModifier::none;
	};

	struct BountyUpdateResult
	{
		std::vector<std::string> completed_labels;
		int total_reward_currency = 0;
		int completed_count = 0;
	};

	std::string bounty_label(BountyKind kind, int target_value);

	// Sanitizes/clamps existing entries and fills up to active_bounty_count (3)
	// distinct BountyKind slots using the deterministic splitmix64 rotation_seed.
	void ensure_active_bounties(std::vector<ActiveBounty>& active, std::uint64_t& rotation_seed);

	// Advances bounty progress from report, marks completed bounties, sums awarded
	// currency, immediately rotates in fresh distinct replacements for completed
	// slots, and resets reroll_available to true.
	BountyUpdateResult evaluate_bounties_after_duel(
		std::vector<ActiveBounty>& active,
		std::uint64_t& rotation_seed,
		bool& reroll_available,
		const BountyMatchReport& report);

	// Replaces active[slot_index] with a distinct BountyKind if reroll_available
	// is true and slot_index is in range, consuming the reroll.
	bool reroll_bounty(
		std::vector<ActiveBounty>& active,
		std::size_t slot_index,
		std::uint64_t& rotation_seed,
		bool& reroll_available);
}
