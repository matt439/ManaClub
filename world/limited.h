#pragma once

#include "rules/ai.h"
#include "world/pack.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
inline constexpr std::size_t limited_seat_count = 4;
inline constexpr int draft_pack_count = 3;
inline constexpr int draft_pack_size = 10;
inline constexpr int sealed_pool_size = 36;
inline constexpr int limited_round_count = 3;
inline constexpr std::array<int, limited_round_count> phantom_round_rewards = {50, 80, 130};
inline constexpr std::array<int, limited_round_count> keeper_round_rewards = {80, 120, 200};

int limited_round_reward_currency(bool is_keeper, int round_index) noexcept;

enum class LimitedFormat : std::uint8_t
{
	sealed,
	draft,
};

std::string_view to_string(LimitedFormat format) noexcept;
LimitedFormat parse_limited_format(std::string_view text);

enum class LimitedStage : std::uint8_t
{
	drafting,
	deck_building,
	gauntlet,
	finished,
};

std::string_view to_string(LimitedStage stage) noexcept;
LimitedStage parse_limited_stage(std::string_view text);

struct LimitedDeckValidationResult
{
	bool valid = false;
	int total_cards = 0;
	std::string error;
};

struct LimitedMatchup
{
	int round_index = 0;
	std::string opponent_name;
	std::vector<std::string> deck;
	rules::AiDifficulty ai_tier = rules::AiDifficulty::rookie;
	int reward_currency = 0;
	bool completed = false;
	bool won = false;
};

struct DraftSeatMemory
{
	std::array<float, rules::mana_color_count> signal_weights{};
	std::array<float, rules::mana_color_count> picked_weights{};
	int primary_color = -1;
	int secondary_color = -1;
	int picks_made = 0;
};

struct LimitedRunState
{
	LimitedFormat format = LimitedFormat::sealed;
	LimitedStage stage = LimitedStage::deck_building;
	std::uint64_t seed = 0;
	std::vector<std::string> player_pool;

	// Booster Draft fields (4 seats, 3 packs of 10 cards).
	int pack_index = 0;
	int pick_index = 0;
	std::array<std::vector<std::string>, limited_seat_count> seat_pools;
	std::array<std::vector<std::string>, limited_seat_count> current_packs;
	std::array<DraftSeatMemory, limited_seat_count> seat_memories{};

	// Built limited deck (pool cards + unlimited basic lands).
	std::vector<DeckEntry> player_deck;

	// 3-round pod gauntlet.
	std::vector<LimitedMatchup> rounds;
	int current_round = 0;
	int wins = 0;
	int losses = 0;
	bool finished = false;
	bool won = false;

	// Wave 2A Keeper mode & Cube pool metadata.
	bool is_keeper = false;
	std::string cube_id;
	bool pool_granted_to_collection = false;
};

// Deterministic Limited pack generator. Uses the active cube (when cube_id matches
// pack.limited_cubes) or pack.boosters slot definitions scaled to `pack_size`,
// with automatic fallback to eligible cards in pack.cards. Never emits tokens.
std::vector<std::string> generate_limited_pack(const PackData& pack, std::uint64_t seed,
											   int pack_size = draft_pack_size,
											   std::string_view cube_id = {});

// Deterministic Sealed pool generator (3x12 standard packs or active cube pool).
std::vector<std::string> generate_sealed_pool(const PackData& pack, std::uint64_t seed,
											  std::string_view cube_id = {});

// Color-aware AI drafter balancing card power, rarity, color commitment,
// upstream open-color signals (via optional DraftSeatMemory), lane cutting
// in Packs 2-3, mana curve, creature ratio, removal, and synergy.
std::size_t choose_ai_draft_pick(const PackData& pack, const std::vector<std::string>& current_pack,
								 const std::vector<std::string>& seat_pool, std::uint64_t seed,
								 const DraftSeatMemory* memory = nullptr);

// Builds the best 2-color Limited deck from `pool`, adding basic lands
// matching mana-curve color pips up to pack.min_deck_size.
std::vector<DeckEntry> build_ai_limited_deck(const PackData& pack,
											 const std::vector<std::string>& pool);

LimitedRunState start_sealed_run(const PackData& pack, std::uint64_t seed, bool is_keeper = false,
								 std::string_view cube_id = {});
LimitedRunState start_draft_run(const PackData& pack, std::uint64_t seed, bool is_keeper = false,
								std::string_view cube_id = {});

// Player (seat 0) picks card_index from current_packs[0]; AI seats 1..3
// pick from their packs; packs pass L/R/L; advances pack/stage when done.
bool make_draft_pick(LimitedRunState& run, const PackData& pack, std::size_t card_index);

std::vector<DeckEntry> auto_build_limited_deck(const LimitedRunState& run, const PackData& pack);

LimitedDeckValidationResult validate_limited_deck(const LimitedRunState& run, const PackData& pack);

// Validates `entries` against run.player_pool and pack.min_deck_size, moves
// stage to gauntlet, and generates 3 pod opponents/decks.
bool confirm_limited_deck(LimitedRunState& run, const PackData& pack,
						  std::vector<DeckEntry> entries, std::string* out_error = nullptr);

// Records round outcome: >0 win, <0 loss, 0 draw (replay same round).
// Does not touch CampaignSave; world/campaign.* handles reward application.
void advance_limited_round(LimitedRunState& run, int outcome);
} // namespace manaclub::world
