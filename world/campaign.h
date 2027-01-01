#pragma once

#include "rules/match.h"
#include "world/achievements.h"
#include "world/bounties.h"
#include "world/limited.h"
#include "world/pack.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	inline constexpr int current_save_schema_version = 7;
	inline constexpr std::size_t max_custom_deck_slots = 4;
	inline constexpr int pity_uncommon_threshold = 4;
	inline constexpr int pity_rare_threshold = 5;
	inline constexpr int bulk_booster_discount_count = 5;
	inline constexpr int bulk_booster_discount_percent = 10;

	enum class DisplayFilter : std::uint8_t
	{
		off,
		lcd,
		crt,
	};

	std::string_view to_string(DisplayFilter filter) noexcept;
	DisplayFilter parse_display_filter(std::string_view text);

	enum class AiSpeed : std::uint8_t
	{
		normal,
		fast,
	};

	std::string_view to_string(AiSpeed speed) noexcept;
	AiSpeed parse_ai_speed(std::string_view text);

	struct DuelTelemetry
	{
		int damage_dealt = 0;
		int spells_cast = 0;
		int creatures_summoned = 0;
		int final_player_life = 0;
		bool mono_color_deck = false;
		int cyclings = 0;
		int flashbacks = 0;
		int saga_chapters = 0;
		rules::DuelModifier modifier = rules::DuelModifier::none;
	};

	struct DeckStats
	{
		int total_cards = 0;
		int lands = 0;
		int creatures = 0;
		int spells = 0;
		int supports = 0;
		std::array<int, 7> mana_curve{}; // 0, 1, 2, 3, 4, 5, 6+
		std::array<int, rules::mana_color_count> color_pips{};
	};

	struct CustomDeck
	{
		std::string name;
		std::vector<DeckEntry> entries;
	};

	struct BoosterPull
	{
		std::string card_id;
		rules::CardRarity rarity = rules::CardRarity::common;
		bool is_new = false;
		bool converted_to_currency = false;
		int refund_currency = 0;
	};

	struct BoosterOpenResult
	{
		std::string booster_id;
		std::string booster_name;
		std::vector<BoosterPull> pulls;
		int total_refund = 0;
	};

	struct DeckValidationResult
	{
		bool valid = false;
		int total_cards = 0;
		std::string error;
	};

	struct CampaignSave
	{
		int schema_version = current_save_schema_version;
		std::string pack_id;
		std::string selected_deck_id;
		int currency = 0;
		int wins = 0;
		int losses = 0;
		int draws = 0;
		std::vector<std::string> defeated_npc_ids;
		std::vector<std::string> earned_badge_club_ids;
		std::map<std::string, int> collection;
		std::vector<CustomDeck> custom_decks;
		int active_deck_slot = 0;
		std::vector<std::string> pending_bonus_boosters;
		bool champion_defeated = false;
		float sfx_volume = 0.8f;
		float music_volume = 0.6f;
		bool muted = false;
		DisplayFilter display_filter = DisplayFilter::off;
		bool reduce_motion = false;
		bool colorblind_mode = false;
		bool rumble_enabled = true;
		int tournaments_won = 0;
		int best_tournament_round = 0;
		int current_win_streak = 0;
		int best_win_streak = 0;
		int total_damage_dealt = 0;
		int total_spells_cast = 0;
		int total_creatures_summoned = 0;
		std::vector<std::string> rematch_defeated_npc_ids;
		AiSpeed ai_speed = AiSpeed::normal;
		std::vector<std::string> solved_puzzle_ids;
		int limited_runs_completed = 0;
		int limited_trophies = 0;
		int best_limited_wins = 0;
		std::vector<std::string> unlocked_achievement_ids;
		std::vector<ActiveBounty> active_bounties;
		std::uint64_t bounty_rotation_seed = 0x51A7BEEF12345678ULL;
		bool bounty_reroll_available = true;
		int bounties_completed = 0;
		int skirmishes_played = 0;
		int modifier_cups_won = 0;
		int bounty_streak = 0;
		int pity_uncommon = 0;
		int pity_rare = 0;
	};

	struct PostDuelProgressionResult
	{
		AchievementUnlockSummary achievements;
		BountyUpdateResult bounties;
		int total_bonus_currency = 0;
	};

	struct LimitedRoundSummary
	{
		int currency_earned = 0;
		bool run_finished = false;
		bool run_won_now = false;
		std::optional<std::string> bonus_booster_id;
	};

	struct DuelRewardSummary
	{
		int currency_earned = 0;
		bool first_npc_win = false;
		std::optional<std::string> new_badge_name;
		std::optional<std::string> bonus_booster_id;
		bool champion_defeated_now = false;
	};

	CampaignSave make_new_game_save(const PackData& pack, std::string_view starter_deck_id);
	CampaignSave make_default_save(const PackData& pack);

	// Transparently migrates v1..v6 saves to v7, normalizes schema/slot counts/volumes/pity/streak,
	// strips unknown card, NPC, club, booster, puzzle, and achievement IDs, preserves claimable
	// completed bounties, and ensures 3 active bounties.
	void sanitize_save(CampaignSave& save, const PackData& pack);

	bool is_deck_mono_color(
		const std::vector<std::string>& deck_cards,
		const PackData& pack) noexcept;

	PostDuelProgressionResult apply_post_duel_progression(
		CampaignSave& save,
		const PackData& pack,
		const BountyMatchReport& report,
		bool won_last_duel);

	BountyClaimResult claim_bounty(
		CampaignSave& save,
		std::size_t slot_index,
		const PackData* pack = nullptr);
	BountyClaimResult claim_completed_bounties(
		CampaignSave& save,
		const PackData* pack = nullptr);

	bool is_unlimited_land(const rules::CardDef& card) noexcept;
	int owned_card_count(const CampaignSave& save, const PackData& pack, std::string_view card_id) noexcept;
	int collection_unique_owned(const CampaignSave& save, const PackData& pack) noexcept;
	int collection_total_unique(const PackData& pack) noexcept;

	int single_card_price(const PackData& pack, const rules::CardDef& card) noexcept;
	bool can_buy_single_card(
		const CampaignSave& save,
		const PackData& pack,
		std::string_view card_id) noexcept;
	std::optional<int> buy_single_card(
		CampaignSave& save,
		const PackData& pack,
		std::string_view card_id);

	DeckValidationResult validate_custom_deck(
		const CustomDeck& deck,
		const CampaignSave& save,
		const PackData& pack);
	DeckStats compute_deck_stats(
		const CustomDeck& deck,
		const PackData& pack) noexcept;
	int auto_fill_lands(
		CustomDeck& deck,
		const CampaignSave& save,
		const PackData& pack);
	std::vector<std::string> resolve_active_player_deck(
		const CampaignSave& save,
		const PackData& pack,
		std::string* out_name = nullptr);

	bool is_npc_defeated(const CampaignSave& save, std::string_view npc_id) noexcept;
	bool has_club_badge(const CampaignSave& save, std::string_view club_id) noexcept;
	bool is_puzzle_solved(const CampaignSave& save, std::string_view puzzle_id) noexcept;
	int mark_puzzle_solved(
		CampaignSave& save,
		const PackData& pack,
		std::string_view puzzle_id);
	int earned_regular_badge_count(const CampaignSave& save, const PackData& pack) noexcept;
	bool is_club_unlocked(const CampaignSave& save, const PackData& pack, std::string_view club_id) noexcept;
	bool is_npc_unlocked(
		const CampaignSave& save,
		const PackData& pack,
		std::string_view club_id,
		std::string_view npc_id) noexcept;
	bool is_champion_unlocked(const CampaignSave& save, const PackData& pack) noexcept;
	bool is_booster_unlocked(
		const CampaignSave& save,
		const PackData& pack,
		const BoosterDef& booster) noexcept;

	int booster_bulk_price(const BoosterDef& booster, int count) noexcept;

	std::optional<BoosterOpenResult> open_booster(
		CampaignSave& save,
		const PackData& pack,
		std::string_view booster_id,
		std::uint64_t seed,
		bool spend_currency);

	// Opens `count` copies of `booster_id` sequentially, merging all pulls and refunds
	// into one BoosterOpenResult. Applies bulk_booster_discount_percent at
	// count >= bulk_booster_discount_count when spend_currency is true.
	std::optional<BoosterOpenResult> open_boosters_bulk(
		CampaignSave& save,
		const PackData& pack,
		std::string_view booster_id,
		int count,
		std::uint64_t seed,
		bool spend_currency);

	// Records duel outcome: 1 = player win, -1 = player loss, 0 = draw.
	// On win, awards NPC reward currency, records first-time defeat and bonus
	// booster grants, updates champion victory state, and grants club badges.
	DuelRewardSummary apply_duel_result(
		CampaignSave& save,
		const PackData& pack,
		std::string_view club_id,
		std::string_view npc_id,
		int outcome);

	DuelRewardSummary apply_duel_result(
		CampaignSave& save,
		const PackData& pack,
		std::string_view club_id,
		std::string_view npc_id,
		int outcome,
		bool rematch_mode,
		const DuelTelemetry& telemetry);

	LimitedRoundSummary apply_limited_round_result(
		CampaignSave& save,
		const PackData& pack,
		LimitedRunState& run,
		int outcome,
		const DuelTelemetry& telemetry = {});
}
