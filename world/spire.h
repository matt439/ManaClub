#pragma once

#include "rules/ai.h"
#include "rules/card.h"
#include "rules/match.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
struct PackData;

enum class SpireNodeKind : std::uint8_t
{
	battle,
	elite,
	rest_camp,
	relic_shrine,
	card_draft,
	merchant,
	boss,
};

std::string_view to_string(SpireNodeKind kind) noexcept;
SpireNodeKind parse_spire_node_kind(std::string_view text);

struct SpireRelicDef
{
	std::string id;
	std::string name;
	std::string description;
	rules::CardRarity rarity = rules::CardRarity::uncommon;
	std::string icon_key;
	rules::EmblemDef emblem;
	int life_bonus = 0;
	int starting_hand_bonus = 0;
	int shop_price = 75;
};

struct SpireEncounterDef
{
	std::string id;
	int floor_min = 0;
	int floor_max = 8;
	std::string tier; // "standard", "elite", or "boss"
	std::string name;
	std::string title;
	std::string portrait;
	std::string deck_id;
	rules::AiDifficulty ai_tier = rules::AiDifficulty::veteran;
	std::optional<rules::AiProfile> ai_profile;
	rules::ModifierFlags modifiers{};
	std::vector<rules::EmblemDef> enemy_emblems;
	int reward_currency = 40;
	std::string mood_id;
};

struct SpireNodeDef
{
	int floor = 0;
	int lane = 0;
	SpireNodeKind kind = SpireNodeKind::battle;
	std::string encounter_id;
	std::string label;
	std::vector<int> next_lanes;
	bool cleared = false;
};

struct SpireRunState
{
	int schema_version = 1;
	std::string pack_id;
	std::uint64_t seed = 0;
	int current_floor = 0;
	int current_lane = 0;
	int total_floors = 9;
	int player_hp = 20;
	int max_hp = 20;
	int spire_gold = 60;
	std::vector<std::string> deck_cards;
	std::vector<std::string> relic_ids;
	std::vector<SpireNodeDef> nodes;
	bool awaiting_reward = false;
	std::vector<std::string> reward_card_choices;
	std::vector<std::string> reward_relic_choices;
	std::vector<std::string> merchant_relic_ids;
	std::vector<std::string> merchant_card_ids;
	bool finished = false;
	bool won = false;
	int active_node_index = -1;
};

// Built-in procedural fallback relics used when a pack does not define custom relics.
const std::vector<SpireRelicDef>& default_spire_relics();

// Builds deterministic fallback encounters from the pack's decks/clubs when a pack
// does not author custom Spire encounters.
std::vector<SpireEncounterDef> default_spire_encounters(const PackData& pack);

const SpireRelicDef* find_spire_relic(std::span<const SpireRelicDef> relics,
									  std::string_view relic_id) noexcept;
const SpireEncounterDef* find_spire_encounter(std::span<const SpireEncounterDef> encounters,
											  std::string_view encounter_id) noexcept;

// Resolves the encounter for `node_index` (battle/elite/boss). If the node's
// encounter_id is found in `encounters`, returns that pointer; otherwise fills
// `out_fallback` deterministically and returns `&out_fallback`.
const SpireEncounterDef* resolve_spire_node_encounter(const SpireRunState& run, int node_index,
													  const PackData& pack,
													  std::span<const SpireEncounterDef> encounters,
													  SpireEncounterDef& out_fallback);

int spire_card_shop_price(const PackData& pack, std::string_view card_id) noexcept;

// Initializes a new Relic Spire run with a connected branching DAG of `total_floors` floors.
SpireRunState start_spire_run(const PackData& pack, std::vector<std::string> starter_deck_cards,
							  std::uint64_t seed,
							  std::span<const SpireEncounterDef> encounters = {},
							  int total_floors = 9);

// Returns indices into `run.nodes` for nodes the player can legally enter next.
std::vector<int> available_next_nodes(const SpireRunState& run);

// Enters a legal node from `available_next_nodes(run)`.
// Battle/elite/boss/rest_camp/merchant leave `active_node_index` set until resolved.
// Relic shrines and card drafts populate reward choices and set `awaiting_reward = true`.
bool enter_spire_node(SpireRunState& run, const PackData& pack, int node_index,
					  std::span<const SpireRelicDef> relics = {});

// Composes player relics -> sides[0].emblems, player starting_hand_bonus ->
// sides[0].starting_hand_size, player_hp -> sides[0].starting_life, and optional
// enemy encounter emblems -> sides[1].emblems.
rules::MatchRuleOverrides build_spire_match_overrides(const SpireRunState& run,
													  const SpireEncounterDef* encounter = nullptr,
													  std::span<const SpireRelicDef> relics = {});

// Finalizes an active battle/elite/boss node.
bool complete_spire_battle(SpireRunState& run, const PackData& pack, bool won, int ending_player_hp,
						   std::span<const SpireRelicDef> relics = {},
						   std::span<const SpireEncounterDef> encounters = {});

bool pick_spire_card_reward(SpireRunState& run, std::size_t index);
bool pick_spire_relic_reward(SpireRunState& run, std::size_t index,
							 std::span<const SpireRelicDef> relics = {});
bool skip_spire_reward(SpireRunState& run);

bool apply_spire_camp_heal(SpireRunState& run);
bool apply_spire_camp_trim(SpireRunState& run, std::size_t card_index);

bool buy_spire_merchant_item(SpireRunState& run, const PackData& pack, bool is_relic,
							 std::size_t index, std::span<const SpireRelicDef> relics = {});
bool leave_spire_merchant(SpireRunState& run);
} // namespace manaclub::world
