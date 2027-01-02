#pragma once

#include "rules/mana.h"
#include "rules/match.h"
#include "world/achievements.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	inline constexpr std::size_t active_bounty_count = 3;
	inline constexpr std::array<int, 3> bounty_streak_milestones = { 3, 6, 10 };
	inline constexpr std::array<int, 3> bounty_streak_milestone_rewards = { 50, 100, 200 };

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
		win_cup_round,
		play_limited_match,
		win_rematch,
	};

	std::string_view to_string(BountyKind kind) noexcept;
	BountyKind parse_bounty_kind(std::string_view text);

	struct BountyTemplateDef
	{
		std::string id;
		BountyKind kind = BountyKind::win_duels;
		std::string label;
		// Authoritative completion target; must match predicate->min_value when predicate is set.
		int target_value = 1;
		int reward_currency = 40;
		std::optional<ProgressionPredicate> predicate{};
	};

	struct ActiveBounty
	{
		std::string id{};
		BountyKind kind = BountyKind::win_duels;
		std::string label{};
		// Authoritative completion target (progress >= target_value).
		int target_value = 1;
		int progress = 0;
		int reward_currency = 40;
		bool completed = false;
		std::string template_id{};
		std::optional<ProgressionPredicate> predicate{};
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
		rules::ModifierFlags modifiers{};
		bool is_cup = false;
		bool is_limited = false;
		bool is_rematch = false;
		std::array<bool, rules::mana_color_count> deck_colors{};
		std::vector<std::string> deck_subtypes{};
		std::string club_id{};
		std::string npc_id{};
		std::string puzzle_id{};
		std::vector<std::string> defeated_npc_ids{};
		std::vector<std::string> earned_badge_club_ids{};
		std::vector<std::string> solved_puzzle_ids{};

		rules::ModifierFlags effective_modifiers() const noexcept
		{
			rules::ModifierFlags out = this->modifiers;
			out.add(this->modifier);
			return out;
		}
	};

	struct BountyUpdateResult
	{
		std::vector<std::string> completed_labels;
		// Pending-claim currency total for newly completed bounties this duel
		// (awarded when claimed via claim_bounty / claim_completed_bounties).
		int total_reward_currency = 0;
		int completed_count = 0;
	};

	struct BountyClaimResult
	{
		bool claimed = false;
		int claimed_count = 0;
		std::vector<std::string> claimed_labels;
		int base_reward_currency = 0;
		int milestone_bonus_currency = 0;
		int total_reward_currency = 0;
		int hit_milestone = 0; // 3, 6, 10, or 0 if no milestone was crossed.
	};

	struct BountyRollContext
	{
		bool has_puzzles = true;
		bool has_unsolved_puzzles = true;
		bool has_cycling_or_flashback = true;
		std::vector<std::string> solved_puzzle_ids{};
	};

	std::string bounty_label(BountyKind kind, int target_value);

	// Returns milestone bonus currency for reaching `streak` (repeatable every 10 claims
	// at steps 3, 6, and 10), or 0 otherwise.
	int bounty_streak_milestone_bonus(int streak) noexcept;

	// Returns progress in [0, 10] for the 3/6/10 bounty streak milestone meter.
	int bounty_streak_meter_value(int streak) noexcept;

	// Returns the number of active bounties currently completed and awaiting claim.
	int claimable_bounty_count(const std::vector<ActiveBounty>& active) noexcept;

	// Sanitizes/clamps existing entries and fills up to active_bounty_count (3)
	// distinct slots using the deterministic splitmix64 rotation_seed, merging
	// any optional pack-defined extra_templates with built-ins.
	void ensure_active_bounties(
		std::vector<ActiveBounty>& active,
		std::uint64_t& rotation_seed,
		const std::vector<BountyTemplateDef>& extra_templates = {},
		const BountyRollContext& roll_ctx = {});

	// Advances bounty progress from report, marks newly completed bounties as
	// visible/claimable (without replacing them), records their pending reward sum,
	// and resets reroll_available to true.
	BountyUpdateResult evaluate_bounties_after_duel(
		std::vector<ActiveBounty>& active,
		std::uint64_t& rotation_seed,
		bool& reroll_available,
		const BountyMatchReport& report,
		const std::vector<BountyTemplateDef>& extra_templates = {},
		const BountyRollContext& roll_ctx = {});

	// Claims active[slot_index] if completed, increments bounty_streak, awards any
	// 3/6/10 milestone bonus, and rotates in a fresh distinct replacement bounty.
	BountyClaimResult claim_bounty(
		std::vector<ActiveBounty>& active,
		std::size_t slot_index,
		std::uint64_t& rotation_seed,
		int& bounty_streak,
		const std::vector<BountyTemplateDef>& extra_templates = {},
		const BountyRollContext& roll_ctx = {});

	// Claims every completed slot in active, summing base rewards and milestone bonuses,
	// incrementing bounty_streak per claimed slot, and rotating fresh replacements.
	BountyClaimResult claim_completed_bounties(
		std::vector<ActiveBounty>& active,
		std::uint64_t& rotation_seed,
		int& bounty_streak,
		const std::vector<BountyTemplateDef>& extra_templates = {},
		const BountyRollContext& roll_ctx = {});

	// Replaces active[slot_index] with a distinct slot if reroll_available
	// is true, slot_index is in range, and the slot is not completed/claimable.
	bool reroll_bounty(
		std::vector<ActiveBounty>& active,
		std::size_t slot_index,
		std::uint64_t& rotation_seed,
		bool& reroll_available,
		const std::vector<BountyTemplateDef>& extra_templates = {},
		const BountyRollContext& roll_ctx = {});
}
