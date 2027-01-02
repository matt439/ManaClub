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
inline constexpr int current_save_schema_version = 10;
inline constexpr std::size_t max_custom_deck_slots = 12;
inline constexpr std::size_t max_sideboard_cards = 15;
inline constexpr int pity_uncommon_threshold = 4;
inline constexpr int pity_rare_threshold = 5;
inline constexpr int bulk_booster_discount_count = 5;
inline constexpr int bulk_booster_discount_percent = 10;
inline constexpr int casual_assist_consolation_currency = 15;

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

enum class ShopDealKind : std::uint8_t
{
	single_card,
	booster,
};

std::string_view to_string(ShopDealKind kind) noexcept;

struct ShopDeal
{
	std::size_t slot_index = 0;
	ShopDealKind kind = ShopDealKind::single_card;
	std::string item_id;
	std::string label;
	int base_price = 0;
	int sale_price = 0;
	int discount_percent = 0;
	bool sold_out = false;
};

struct SalvageResult
{
	bool ok = false;
	int cards_salvaged = 0;
	int currency_earned = 0;
	int shards_earned = 0;
};

struct LimitedExportResult
{
	bool ok = false;
	std::string error;
	std::size_t slot_index = 0;
	int total_cards = 0;
	int missing_cards = 0;
};

struct KeeperPoolGrantResult
{
	int cards_added = 0;
	int duplicates_converted = 0;
	int currency_refunded = 0;
	int shards_refunded = 0;
};

struct RivalProgress
{
	int current_stage = 0;
	int wins = 0;
	int losses = 0;
	int highest_stage_won = -1;
	bool last_match_lost = false;
};

struct DeckUpgradeSuggestion
{
	std::string add_card_id;
	std::string remove_card_id;
	int score_delta = 0;
	std::string reason;
};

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
	rules::ModifierFlags modifiers{};
	std::array<bool, rules::mana_color_count> deck_colors{};
	std::vector<std::string> deck_subtypes{};
	std::string club_id{};
	std::string npc_id{};
	std::string puzzle_id{};
	bool is_puzzle = false;
	bool is_skirmish = false;
	bool is_cup = false;
	bool is_limited = false;

	rules::ModifierFlags effective_modifiers() const noexcept
	{
		rules::ModifierFlags out = this->modifiers;
		out.add(this->modifier);
		return out;
	}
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
	int sideboard_cards = 0;
};

struct CustomDeck
{
	std::string name{};
	std::vector<DeckEntry> entries{};
	std::vector<DeckEntry> sideboard{};
};

struct BoosterPull
{
	std::string card_id;
	rules::CardRarity rarity = rules::CardRarity::common;
	bool is_new = false;
	bool converted_to_currency = false;
	int refund_currency = 0;
	int refund_shards = 0;
};

struct BoosterOpenResult
{
	std::string booster_id;
	std::string booster_name;
	std::vector<BoosterPull> pulls;
	int total_refund = 0;
	int total_refund_shards = 0;
};

struct DeckValidationResult
{
	bool valid = false;
	int total_cards = 0;
	std::string error;
	int sideboard_cards = 0;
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
	bool muted = false; // Legacy combined flag kept synced with (sfx_muted && music_muted).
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

	// Save schema v8 fields:
	int crafting_shards = 0;
	std::uint64_t shop_rotation_seed = 0x7A3D19C54B2E8F01ULL;
	int duels_since_shop_refresh = 0;
	std::vector<std::string> purchased_shop_deals;
	std::vector<std::string> completed_quest_ids;
	std::map<std::string, int> quest_progress;
	std::vector<std::string> unlocked_cosmetic_ids;
	std::vector<std::string> foil_card_ids;
	std::string equipped_playmat_id;
	std::string equipped_card_back_id;
	std::string equipped_avatar_id;
	std::map<std::string, RivalProgress> rival_stage_progress;
	std::map<std::string, int> puzzle_best_actions;
	bool sfx_muted = false;
	bool music_muted = false;
	bool high_contrast = false;
	bool large_text = false;
	bool tap_only_mode = false;
	bool left_handed_hud = false;
	bool casual_assist = false;
	bool auto_resume_on_launch = false;

	// Save schema v9 fields (Milestone 11A):
	int master_league_tier = 0;
	int title_defenses = 0;
	std::vector<std::string> ng_plus_badge_club_ids;
	std::vector<std::string> completed_lesson_ids;
	std::uint64_t completed_daily_seed = 0;
	std::uint64_t completed_weekly_seed = 0;
	int daily_cup_best_score = 0;
	int swiss_leagues_won = 0;
	std::vector<std::string> unlocked_secret_npc_ids;
	std::uint64_t trader_last_swap_seed = 0;
	// Optional additive Save v9 fields (per-seed Daily/Weekly Cup payout tracking):
	std::uint64_t daily_paid_seed = 0;
	std::uint32_t daily_paid_rounds_mask = 0;
	std::uint64_t weekly_paid_seed = 0;
	std::uint32_t weekly_paid_rounds_mask = 0;

	// Save schema v10 fields (Milestone 13):
	std::vector<std::string> story_flags;
	std::vector<std::string> seen_beat_ids;
	std::map<std::string, std::string> quest_branch_choices;
	int spire_runs_completed = 0;
	int spire_highest_floor = 0;
	int spire_clears = 0;
	std::string active_locale;
	std::string active_mood_id;
	bool adaptive_bgm_enabled = true;
};

struct TitleDefenseChallenger
{
	std::string club_id;
	std::string npc_id;
	std::string name;
	std::string title;
	std::string portrait;
	std::string deck_id;
	rules::AiDifficulty ai_tier = rules::AiDifficulty::master;
	rules::ModifierFlags modifiers{};
	int reward_currency = 250;
	std::string reward_booster_id;
};

struct PostDuelProgressionResult
{
	AchievementUnlockSummary achievements;
	BountyUpdateResult bounties;
	int total_bonus_currency = 0;
	QuestUpdateResult quests;
};

struct LimitedRoundSummary
{
	int currency_earned = 0;
	bool run_finished = false;
	bool run_won_now = false;
	std::optional<std::string> bonus_booster_id;
	int bonus_booster_count = 0;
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

// Applies field-level schema upgrades (e.g., pre-v8 legacy mute split) for a
// save parsed from `from_version`. Idempotent and safe to call before or
// during sanitize_save().
void migrate_save_fields(CampaignSave& save, int from_version) noexcept;

// Transparently migrates v1..v9 saves to v10, normalizes schema/slot counts/volumes/
// mutes/pity/streak/shards/sideboards/v9/v10 progression fields, strips unknown IDs,
// preserves claimable completed bounties, and ensures 3 active bounties.
void sanitize_save(CampaignSave& save, const PackData& pack);

// Save schema v10 story flags, branching quest choices, and Relic Spire progress.
bool has_story_flag(const CampaignSave& save, std::string_view flag) noexcept;
void set_story_flag(CampaignSave& save, std::string_view flag, bool value = true);
bool apply_quest_branch_choice(CampaignSave& save, const PackData& pack, std::string_view quest_id,
							   std::string_view choice_id, std::string_view sets_story_flag = {},
							   int reward_currency = 0, std::string_view reward_booster_id = {},
							   std::string_view reward_cosmetic_id = {});
AchievementUnlockSummary record_spire_run_progress(CampaignSave& save, const PackData& pack,
												   int highest_floor_reached, bool run_finished,
												   bool run_cleared);

bool is_deck_mono_color(const std::vector<std::string>& deck_cards, const PackData& pack) noexcept;

PostDuelProgressionResult apply_post_duel_progression(CampaignSave& save, const PackData& pack,
													  const BountyMatchReport& report,
													  bool won_last_duel);

BountyRollContext make_bounty_roll_context(const CampaignSave& save, const PackData& pack);

BountyClaimResult claim_bounty(CampaignSave& save, std::size_t slot_index,
							   const PackData* pack = nullptr);
BountyClaimResult claim_completed_bounties(CampaignSave& save, const PackData* pack = nullptr);

bool is_unlimited_land(const rules::CardDef& card) noexcept;
int owned_card_count(const CampaignSave& save, const PackData& pack,
					 std::string_view card_id) noexcept;
int collection_unique_owned(const CampaignSave& save, const PackData& pack) noexcept;
int collection_total_unique(const PackData& pack) noexcept;

int single_card_price(const PackData& pack, const rules::CardDef& card) noexcept;
bool can_buy_single_card(const CampaignSave& save, const PackData& pack,
						 std::string_view card_id) noexcept;
std::optional<int> buy_single_card(CampaignSave& save, const PackData& pack,
								   std::string_view card_id);

// Crafting shards & duplicate salvage helpers.
int shard_refund_for_rarity(const PackData& pack, rules::CardRarity rarity) noexcept;
int single_card_craft_cost(const PackData& pack, const rules::CardDef& card) noexcept;
bool can_craft_single_card(const CampaignSave& save, const PackData& pack,
						   std::string_view card_id) noexcept;
std::optional<int> craft_single_card(CampaignSave& save, const PackData& pack,
									 std::string_view card_id);
bool can_salvage_card(const CampaignSave& save, const PackData& pack,
					  std::string_view card_id) noexcept;
SalvageResult salvage_card_copies(CampaignSave& save, const PackData& pack,
								  std::string_view card_id, int count = 1);
SalvageResult salvage_surplus_collection(CampaignSave& save, const PackData& pack);

// Deterministic rotating shop specials derived from save.shop_rotation_seed.
std::string shop_deal_key(ShopDealKind kind, std::string_view item_id);
bool is_shop_deal_purchased(const CampaignSave& save, ShopDealKind kind,
							std::string_view item_id) noexcept;
bool is_shop_deal_purchased(const CampaignSave& save, const ShopDeal& deal) noexcept;
std::vector<ShopDeal> current_shop_deals(const CampaignSave& save, const PackData& pack);
bool buy_shop_deal(CampaignSave& save, const PackData& pack, std::size_t slot_index,
				   ShopDeal* out_deal = nullptr);
bool reroll_shop_deals(CampaignSave& save, const PackData& pack, bool charge_fee = true);
void advance_shop_rotation_after_duel(CampaignSave& save, const PackData& pack);

// Cosmetics & foil upgrade helpers.
bool is_cosmetic_unlocked(const CampaignSave& save, const PackData& pack,
						  std::string_view cosmetic_id) noexcept;
bool buy_cosmetic(CampaignSave& save, const PackData& pack, std::string_view cosmetic_id);
bool equip_cosmetic(CampaignSave& save, const PackData& pack, std::string_view cosmetic_id);
void unequip_cosmetic(CampaignSave& save, CosmeticKind kind);
int foil_upgrade_price(const PackData& pack, const rules::CardDef& card) noexcept;
bool is_card_foiled(const CampaignSave& save, std::string_view card_id) noexcept;
bool buy_foil_upgrade(CampaignSave& save, const PackData& pack, std::string_view card_id);

// Keeper Limited entry & collection grant helpers.
int limited_keeper_entry_fee(const PackData& pack, LimitedFormat format) noexcept;
bool can_start_keeper_limited(const CampaignSave& save, const PackData& pack,
							  LimitedFormat format) noexcept;
std::optional<LimitedRunState>
start_limited_run_with_entry(CampaignSave& save, const PackData& pack, LimitedFormat format,
							 std::uint64_t seed, bool is_keeper = false,
							 std::string_view cube_id = {});
KeeperPoolGrantResult grant_keeper_limited_pool(CampaignSave& save, const PackData& pack,
												LimitedRunState& run);
LimitedExportResult export_limited_deck_to_slot(CampaignSave& save, const PackData& pack,
												const LimitedRunState& run, std::size_t slot_index,
												std::string deck_name = {});

// Recurring rival progression & contextual dialogue helpers.
std::vector<std::pair<const RivalArcDef*, const RivalStageDef*>>
active_rival_stages_in_club(const CampaignSave& save, const PackData& pack,
							std::string_view club_id);
DuelRewardSummary apply_rival_duel_result(CampaignSave& save, const PackData& pack,
										  std::string_view rival_id, int outcome,
										  const DuelTelemetry& telemetry = {});
DialogueContext build_dialogue_context(const CampaignSave& save, const PackData& pack,
									   std::string_view club_id, std::string_view npc_id,
									   bool rematch_mode = false,
									   bool lost_last_match = false) noexcept;

DeckValidationResult validate_custom_deck(const CustomDeck& deck, const CampaignSave& save,
										  const PackData& pack);
DeckStats compute_deck_stats(const CustomDeck& deck, const PackData& pack) noexcept;
int auto_fill_lands(CustomDeck& deck, const CampaignSave& save, const PackData& pack);
CustomDeck auto_build_constructed_deck(const CampaignSave& save, const PackData& pack,
									   const std::vector<rules::ManaColor>& preferred_colors = {},
									   std::string deck_name = "Auto Deck");
std::vector<DeckUpgradeSuggestion> suggest_deck_upgrades(const CustomDeck& deck,
														 const CampaignSave& save,
														 const PackData& pack,
														 std::size_t max_suggestions = 5);
std::vector<std::string> resolve_active_player_deck(const CampaignSave& save, const PackData& pack,
													std::string* out_name = nullptr);

bool is_npc_defeated(const CampaignSave& save, std::string_view npc_id) noexcept;
bool has_club_badge(const CampaignSave& save, std::string_view club_id) noexcept;
bool is_puzzle_solved(const CampaignSave& save, std::string_view puzzle_id) noexcept;
int mark_puzzle_solved(CampaignSave& save, const PackData& pack, std::string_view puzzle_id);
int mark_puzzle_solved(CampaignSave& save, const PackData& pack, std::string_view puzzle_id,
					   int action_count);
bool is_puzzle_par_achieved(const CampaignSave& save, const PackData& pack,
							std::string_view puzzle_id) noexcept;
int earned_regular_badge_count(const CampaignSave& save, const PackData& pack) noexcept;
bool is_club_unlocked(const CampaignSave& save, const PackData& pack,
					  std::string_view club_id) noexcept;
bool is_npc_unlocked(const CampaignSave& save, const PackData& pack, std::string_view club_id,
					 std::string_view npc_id) noexcept;
bool is_npc_visible(const CampaignSave& save, const PackData& pack, std::string_view club_id,
					std::string_view npc_id) noexcept;
bool check_npc_unlock_condition(const CampaignSave& save, const PackData& pack,
								const NpcUnlockCondition& cond) noexcept;
std::vector<std::string> refresh_unlocked_secret_npcs(CampaignSave& save, const PackData& pack);

// Master League / New Game+ progression helpers.
bool can_enter_master_league(const CampaignSave& save) noexcept;
bool can_advance_master_league(const CampaignSave& save, const PackData& pack) noexcept;
bool enter_master_league(CampaignSave& save, const PackData& pack);
bool has_ng_plus_badge(const CampaignSave& save, std::string_view club_id) noexcept;
TitleDefenseChallenger current_title_defense_challenger(const CampaignSave& save,
														const PackData& pack);
DuelRewardSummary apply_title_defense_result(CampaignSave& save, const PackData& pack, int outcome,
											 const DuelTelemetry& telemetry = {});

// Interactive 6-lesson Academy completion tracking.
bool is_lesson_completed(const CampaignSave& save, std::string_view lesson_id) noexcept;
int mark_lesson_completed(CampaignSave& save, std::string_view lesson_id);

// Deterministic Hub visitors (Club Scout & Rotating Card Trader).
std::uint64_t current_trader_rotation_seed(const CampaignSave& save) noexcept;
std::vector<HubVisitorDef> build_hub_visitors(const CampaignSave& save, const PackData& pack);
HubTraderOffer current_hub_trader_offer(const CampaignSave& save, const PackData& pack);
bool execute_hub_trader_swap(CampaignSave& save, const PackData& pack);
bool is_champion_unlocked(const CampaignSave& save, const PackData& pack) noexcept;
bool is_booster_unlocked(const CampaignSave& save, const PackData& pack,
						 const BoosterDef& booster) noexcept;

int booster_bulk_price(const BoosterDef& booster, int count) noexcept;

std::optional<BoosterOpenResult> open_booster(CampaignSave& save, const PackData& pack,
											  std::string_view booster_id, std::uint64_t seed,
											  bool spend_currency);

// Opens `count` copies of `booster_id` sequentially, merging all pulls and refunds
// into one BoosterOpenResult. Applies bulk_booster_discount_percent at
// count >= bulk_booster_discount_count when spend_currency is true.
std::optional<BoosterOpenResult> open_boosters_bulk(CampaignSave& save, const PackData& pack,
													std::string_view booster_id, int count,
													std::uint64_t seed, bool spend_currency);

int effective_npc_reward(int base_reward, bool rematch_mode, int master_league_tier) noexcept;

// Records duel outcome: 1 = player win, -1 = player loss, 0 = draw.
// On win, awards NPC reward currency, records first-time defeat and bonus
// booster grants, updates champion victory state, and grants club badges.
DuelRewardSummary apply_duel_result(CampaignSave& save, const PackData& pack,
									std::string_view club_id, std::string_view npc_id, int outcome);

DuelRewardSummary apply_duel_result(CampaignSave& save, const PackData& pack,
									std::string_view club_id, std::string_view npc_id, int outcome,
									bool rematch_mode, const DuelTelemetry& telemetry);

LimitedRoundSummary apply_limited_round_result(CampaignSave& save, const PackData& pack,
											   LimitedRunState& run, int outcome,
											   const DuelTelemetry& telemetry = {});
} // namespace manaclub::world
