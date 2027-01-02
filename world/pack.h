#pragma once

#include "rules/card.h"
#include "world/achievements.h"
#include "world/bounties.h"
#include "world/club.h"
#include "world/localization.h"
#include "world/narrative.h"
#include "world/puzzle.h"
#include "world/spire.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
inline constexpr int max_tokens_per_effect = 20;
inline constexpr std::size_t max_deck_code_length = 8192;
inline constexpr std::size_t max_deck_code_payload_bytes = 4096;
inline constexpr std::size_t max_slug_length = 64;
inline constexpr std::size_t max_tutorial_hint_length = 46;
inline constexpr int max_total_deck_cards_cap = 10000;
inline constexpr std::size_t max_pending_bonus_boosters = 4096;

enum class PackDiagnosticSeverity : std::uint8_t
{
	warning,
	error,
};

std::string_view to_string(PackDiagnosticSeverity severity) noexcept;

enum class CosmeticKind : std::uint8_t
{
	playmat,
	card_back,
	avatar,
	foil_upgrade,
};

std::string_view to_string(CosmeticKind kind) noexcept;
CosmeticKind parse_cosmetic_kind(std::string_view text);

struct CosmeticDef
{
	std::string id;
	std::string name;
	std::string description;
	CosmeticKind kind = CosmeticKind::playmat;
	int price = 150;
	int required_badges = 0;
	std::string art_key;
	std::string primary_hex;
	std::string secondary_hex;
	std::string accent_hex;
	bool default_unlocked = false;
	std::string target_card_id; // Optional target card ID when kind == foil_upgrade.
	bool quest_only = false;	// Earned only via quest/mission rewards; cannot be purchased.
};

struct FoilPricingConfig
{
	int common = 100;
	int uncommon = 250;
	int rare = 500;
};

struct CraftingShardsConfig
{
	int refund_common = 1;
	int refund_uncommon = 3;
	int refund_rare = 8;
	int cost_common = 24;
	int cost_uncommon = 64;
	int cost_rare = 160;
};

struct ShopDealsConfig
{
	int deal_count = 3;
	int discount_percent = 25;
	int refresh_interval_duels = 3;
	int reroll_cost = 30;
};

struct LimitedEntryFeesConfig
{
	int keeper_draft_fee = 200;
	int keeper_sealed_fee = 250;
};

struct LimitedCubeDef
{
	std::string id;
	std::string name;
	std::string description;
	bool singleton = true;
	int pack_count = 3;
	int pack_size = 10;
	int sealed_pool_size = 36;
	std::vector<std::string> card_ids;
};

struct PackDiagnostic
{
	PackDiagnosticSeverity severity = PackDiagnosticSeverity::error;
	std::string file;
	std::string entity_id;
	std::string field;
	std::string message;
	std::string suggestion{};
};

struct PackPngInfo
{
	std::string stem;
	int color_count = 0;			 // Measured unique colors (0 if unknown).
	bool exceeds_256_colors = false; // True when header/scan confirms >256 colors.
};

struct PackAssetInventory
{
	bool populated = false; // Set true when caller scanned pack art/audio directories.
	std::map<std::string, std::set<std::string>>
		sprite_frames;					// sheet stem -> frame names from art/<stem>.json
	std::set<std::string> audio_stems;	// stems present as audio/<stem>.ogg
	std::vector<PackPngInfo> png_files; // PNG metadata for art/*.png
};

struct MoodThemeDef
{
	std::string id;
	std::string name;
	float strength = 0.0f;
	int quantize_levels = 0;
	float dither_strength = 0.0f;
	float contrast = 1.0f;
	float saturation = 1.0f;
	std::string shadow_hex;
	std::string mid_dark_hex;
	std::string mid_light_hex;
	std::string highlight_hex;
	float accent_preserve = 0.65f;
};

struct PaletteInfo
{
	std::string name;
	int max_colors = 256;
	std::string bg_hex;
	std::string panel_hex;
	std::string border_hex;
	std::string accent_hex;
	std::string text_hex;
	std::vector<MoodThemeDef> moods;
};

struct BoosterSlot
{
	rules::CardRarity rarity = rules::CardRarity::common;
	int count = 1;
	std::vector<rules::ManaColor> colors;
	bool allow_colorless = false;
	bool allow_dual_lands = false;
};

struct BoosterDef
{
	std::string id;
	std::string name;
	int price = 100;
	int required_badges = 0;
	std::vector<BoosterSlot> slots;
};

struct AdaptiveBgmLayerDef
{
	std::string tension_stem;
	std::string low_life_stem;
};

struct PackAudioConfig
{
	std::string club_bgm;
	std::string duel_bgm;
	std::string boss_bgm;
	std::string cup_bgm;
	std::string puzzle_bgm;
	std::string victory_bgm;
	std::string spire_bgm;
	std::map<std::string, AdaptiveBgmLayerDef> adaptive_layers;
};

struct PackArtSheets
{
	std::string card_art;
	std::string portraits;
	std::string badges;
	std::string overworld;
	std::string card_back;
	std::string card_frames;
};

struct DuplicateRefundConfig
{
	int common = 2;
	int uncommon = 4;
	int rare = 8;
};

struct SinglesPricing
{
	int common = 40;
	int uncommon = 100;
	int rare = 220;
};

struct TutorialHintRule
{
	std::optional<rules::Phase> phase;
	std::optional<int> min_turn;
	std::optional<int> max_turn;
	std::optional<bool> targeting;
	std::optional<bool> has_selected_hand;
	std::optional<bool> stack_nonempty;
	std::optional<bool> has_playable_land;
	std::optional<bool> has_castable_spell;
	std::optional<bool> has_attackers;
	std::string text; // max 46 chars for portrait canvas readability
};

struct TutorialDef
{
	std::uint64_t seed = 1001;
	NpcDef tutor_npc;
	PuzzleSideSetup player;
	PuzzleSideSetup opponent;
	std::vector<TutorialHintRule> hints;
};

struct PackData
{
	std::string id;
	std::string display_name;
	std::string currency_name;
	int schema_version = 1;
	int min_deck_size = 40;
	int max_copies_per_card = 4;
	int max_creature_slots = 4;
	int max_support_slots = 4;
	PaletteInfo palette;
	PackAudioConfig audio;
	PackArtSheets art_sheets;
	DuplicateRefundConfig duplicate_refund;
	SinglesPricing singles_pricing;
	std::vector<rules::CardDef> cards;
	std::vector<DeckDef> decks;
	std::vector<std::string> starter_deck_ids;
	std::vector<BoosterDef> boosters;
	std::vector<ClubDef> clubs;
	std::vector<PuzzleDef> puzzles;

	// Wave 2A optional additive pack metadata & systems.
	CraftingShardsConfig crafting_shards;
	ShopDealsConfig shop_deals;
	FoilPricingConfig foil_pricing;
	LimitedEntryFeesConfig limited_entry_fees;
	std::vector<CosmeticDef> cosmetics;
	std::vector<LimitedCubeDef> limited_cubes;
	std::vector<AchievementDef> pack_achievements;
	std::vector<BountyTemplateDef> pack_bounties;
	std::vector<QuestDef> quests;
	std::vector<RivalArcDef> rival_arcs;
	std::vector<SpireRelicDef> spire_relics;
	std::vector<SpireEncounterDef> spire_encounters;
	std::vector<BeatSheetDef> beat_sheets;
	std::vector<LocaleManifestEntry> locale_entries;
	std::map<std::string, LocaleTable> locales;
	bool has_tutorial = false;
	TutorialDef tutorial;
	std::string author;
	std::string version;
	std::string description;
	std::string icon;
};

// Validates a strict ASCII slug ([a-z0-9_-]+, length 1..64; rejects '.', '..', '/', '\', ':').
bool is_valid_slug(std::string_view slug) noexcept;

// True for basic lands (non-token, non-enters_tapped land without the
// "Nonbasic" subtype producing exactly one mana color).
bool is_basic_land(const rules::CardDef& card) noexcept;

// Returns the maximum total cards permitted in a deck
// (clamp(min_deck_size * 4, 250, max_total_deck_cards_cap)).
int max_total_deck_cards(const PackData& pack) noexcept;

const rules::CardDef* find_card(const PackData& pack, std::string_view card_id) noexcept;
const DeckDef* find_deck(const PackData& pack, std::string_view deck_id) noexcept;
const ClubDef* find_club(const PackData& pack, std::string_view club_id) noexcept;
const BoosterDef* find_booster(const PackData& pack, std::string_view booster_id) noexcept;
const PuzzleDef* find_puzzle(const PackData& pack, std::string_view puzzle_id) noexcept;
const CosmeticDef* find_cosmetic(const PackData& pack, std::string_view cosmetic_id) noexcept;
const LimitedCubeDef* find_limited_cube(const PackData& pack, std::string_view cube_id) noexcept;
const QuestDef* find_quest(const PackData& pack, std::string_view quest_id) noexcept;
const RivalArcDef* find_rival_arc(const PackData& pack, std::string_view rival_id) noexcept;
const MoodThemeDef* find_mood(const PackData& pack, std::string_view mood_id) noexcept;
// Returns the first matching declarative hint rule text from `tutorial.hints`,
// or std::nullopt when no rule matches.
std::optional<std::string_view> match_tutorial_hint(const TutorialDef& tutorial, rules::Phase phase,
													int turn_number, bool targeting,
													bool has_selected_hand, bool stack_nonempty,
													bool has_playable_land, bool has_castable_spell,
													bool has_attackers) noexcept;
bool card_matches_booster_slot(const rules::CardDef& card, const BoosterSlot& slot) noexcept;
std::vector<std::string> expand_deck(const DeckDef& deck);

// Returns the maximum Coin duplicate refund for a booster (full playset owned).
std::int64_t booster_max_duplicate_refund(const PackData& pack, const BoosterDef& booster) noexcept;

// Returns the maximum Coin EV from liquidating a booster's duplicate shard
// refunds via the highest-yield craft->salvage rarity (rounded up).
std::int64_t booster_max_shard_coin_ev(const PackData& pack, const BoosterDef& booster) noexcept;

// Returns booster_max_duplicate_refund + booster_max_shard_coin_ev (saturating).
std::int64_t booster_max_total_coin_ev(const PackData& pack, const BoosterDef& booster) noexcept;

// Case-insensitive Damerau-Levenshtein (optimal string alignment) closest match.
// Max allowed edit distance is clamp(input.size() / 3 + 1, 1, 3).
// Returns an empty view when no candidate matches or on Emscripten builds.
std::string_view closest_match(std::string_view input,
							   std::span<const std::string_view> candidates) noexcept;

// Creates a safe "core_booster" from non-land cards when pack.boosters is
// empty and at least one non-land card exists.
void synthesize_default_boosters(PackData& pack);

// Collects all schema/cross-reference errors and soft authoring warnings in a
// single non-throwing pass, optionally cross-checking art/audio inventory.
std::vector<PackDiagnostic> lint_pack(const PackData& pack,
									  const PackAssetInventory& inventory = {});

// Validates schema version, slug IDs/asset stems, palette constraints, unique IDs,
// card legality, effect/trigger constraints, duplicate refund & singles pricing,
// deck sizes/copy limits, starter deck references, boosters, club NPC/room
// reachability, cosmetics, cubes, quests, achievements, bounties, and rivals.
// Throws std::runtime_error naming the offending entity on failure.
void validate_pack(const PackData& pack);
} // namespace manaclub::world
