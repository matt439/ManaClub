#pragma once

#include "rules/ai.h"
#include "rules/internal/effect_helpers.h"
#include "rules/internal/match_internal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace manaclub::rules::internal
{
inline bool ai_contains_id(const std::vector<int>& ids, int id) noexcept
{
	return std::find(ids.begin(), ids.end(), id) != ids.end();
}

inline int scale_ai_weight(int value, float weight) noexcept
{
	const int pct = static_cast<int>(std::clamp(weight, 0.0f, 2.0f) * 100.0f + 0.5f);
	return (value * pct) / 100;
}

struct BoardPosture
{
	int my_creatures = 0;
	int opp_creatures = 0;
	int my_power = 0;
	int opp_power = 0;
	int my_clock = 99;
	int opp_clock = 99;
	int opp_untapped_lands = 0;
	bool ahead = false;
	bool behind = false;
	bool sweeper_risk = false;
	bool combat_non_trivial = false;
};

struct ReservedManaPlan
{
	bool has_primary = false;
	std::size_t primary_hand_index = 0;
	ManaCost primary_cost{};
	ManaCost secondary_cost{};
};

// ai_eval.cpp
int keyword_grant_bonus(KeywordFlags existing, KeywordFlags granted, int power, bool in_combat,
						bool summoning_sick_own_main1) noexcept;
int creature_value(const SnapshotEntry& entry) noexcept;
int creature_value(const MatchState& state, const Permanent& perm,
				   const CardCatalog& catalog) noexcept;
bool creature_kills(const SnapshotEntry& source, const SnapshotEntry& target) noexcept;
bool creature_kills(const MatchState& state, const Permanent& source, const Permanent& target,
					const CardCatalog& catalog) noexcept;
int trigger_effect_score(const SpellEffect& effect, const CardCatalog& catalog) noexcept;
int remaining_saga_value(const CardDef& def, int current_lore, const CardCatalog& catalog) noexcept;
int trigger_attack_bonus(const CardDef& def, const CardCatalog& catalog) noexcept;
int trigger_combat_damage_bonus(const CardDef& def, const CardCatalog& catalog) noexcept;
int available_token_slots(const MatchState& state, const CardCatalog& catalog, int player,
						  std::string_view token_card_id) noexcept;
int count_lands_in_hand(const PlayerState& player, const CardCatalog& catalog) noexcept;
int count_total_lands(const MatchState& state, const CardCatalog& catalog, int player) noexcept;
int count_lands_on_battlefield(const MatchState& state, const CardCatalog& catalog,
							   int player) noexcept;
std::array<int, mana_color_count> count_owned_land_colors(const MatchState& state,
														  const CardCatalog& catalog, int player,
														  bool include_hand) noexcept;
bool card_colors_supported(const CardDef& def,
						   const std::array<int, mana_color_count>& owned_colors) noexcept;
BoardPosture compute_board_posture(const MatchState& state, const CardCatalog& catalog,
								   int ai_player) noexcept;
bool is_in_combat_as_attacker_or_blocker(const MatchState& state, int perm_id) noexcept;
bool is_urgent_removal_target(const MatchState& state, const SnapshotEntry& entry,
							  int ai_player) noexcept;
bool should_keep_mulligan_hand(const MatchState& state, const CardCatalog& catalog, int ai_player,
							   AiDifficulty difficulty,
							   const AiProfile* profile = nullptr) noexcept;
std::size_t choose_discard_or_bottom_index(const MatchState& state, const CardCatalog& catalog,
										   int player, int land_keep_threshold) noexcept;
ManaColor choose_land_fetch_color(const MatchState& state, const CardCatalog& catalog,
								  int ai_player,
								  std::span<const ManaColor> available_colors) noexcept;
AiDecision choose_land_play(const MatchState& state, const CardCatalog& catalog, int ai_player);
bool choose_scry_put_on_bottom(const MatchState& state, const CardCatalog& catalog, int ai_player,
							   const std::string& card_id);
bool choose_additional_cost_options(const MatchState& state, const CardCatalog& catalog,
									int ai_player, const CardDef& def, std::size_t zone_index,
									bool is_flashback, int spell_score, int& out_sac_perm_id,
									std::optional<std::size_t>& out_disc_hand_index) noexcept;

// ai_combat.cpp
std::vector<int> choose_attackers(const MatchState& state, const CardCatalog& catalog,
								  int ai_player, const AiProfile* profile = nullptr,
								  AiTellKind* out_tell = nullptr);
std::vector<BlockAssignment> choose_blockers(const MatchState& state, const CardCatalog& catalog,
											 int ai_player, const AiProfile* profile = nullptr,
											 AiTellKind* out_tell = nullptr);

// ai_targeting.cpp
bool evaluate_spell_target(const MatchState& state, const CardCatalog& catalog, int ai_player,
						   CardType card_type, const ManaCost& cast_cost,
						   std::span<const SpellEffect> effects, Target& out_target,
						   Target& out_secondary_target, int& out_score,
						   const CardDef* source_card = nullptr,
						   AiDifficulty difficulty = AiDifficulty::veteran,
						   const ActivatedAbilityDef* source_ability = nullptr,
						   int source_permanent_id = 0,
						   std::optional<std::size_t> excluded_graveyard_index = std::nullopt,
						   const AiProfile* profile = nullptr);
Target choose_best_trigger_target(const MatchState& state, const CardCatalog& catalog,
								  int ai_player, const PendingTrigger& trigger);

// ai_decision.cpp
bool card_affordable_with_mana_pool(const MatchState& state, const CardCatalog& catalog,
									int ai_player, const CardDef& def, const ManaPool& pool,
									const std::vector<MultiColorLandOption>& base_lands,
									int excluded_land_id);
void collect_base_lands(const MatchState& state, const CardCatalog& catalog, int ai_player,
						std::vector<MultiColorLandOption>& out_lands);
bool can_afford_with_reservation(const MatchState& state, const CardCatalog& catalog, int ai_player,
								 const ManaCost& action_cost, const ManaCost& reserved_cost);
void advance_sim_after_action(MatchState& sim_scratch, const CardCatalog& catalog, int ai_player,
							  int max_steps = 16);
} // namespace manaclub::rules::internal
