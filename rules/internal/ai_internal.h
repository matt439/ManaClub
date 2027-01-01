#pragma once

#include "rules/ai.h"
#include "rules/internal/effect_helpers.h"
#include "rules/internal/match_internal.h"

#include <algorithm>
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

	// ai_eval.cpp
	int creature_value(const SnapshotEntry& entry) noexcept;
	int creature_value(
		const MatchState& state,
		const Permanent& perm,
		const CardCatalog& catalog) noexcept;
	bool creature_kills(
		const SnapshotEntry& source,
		const SnapshotEntry& target) noexcept;
	bool creature_kills(
		const MatchState& state,
		const Permanent& source,
		const Permanent& target,
		const CardCatalog& catalog) noexcept;
	int trigger_effect_score(
		const SpellEffect& effect,
		const CardCatalog& catalog) noexcept;
	int trigger_attack_bonus(
		const CardDef& def,
		const CardCatalog& catalog) noexcept;
	int trigger_combat_damage_bonus(
		const CardDef& def,
		const CardCatalog& catalog) noexcept;
	int count_lands_in_hand(const PlayerState& player, const CardCatalog& catalog) noexcept;
	int count_total_lands(
		const MatchState& state,
		const CardCatalog& catalog,
		int player) noexcept;
	bool is_in_combat_as_attacker_or_blocker(const MatchState& state, int perm_id) noexcept;
	std::size_t choose_discard_or_bottom_index(
		const MatchState& state,
		const CardCatalog& catalog,
		int player,
		int land_keep_threshold) noexcept;
	AiDecision choose_land_play(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player);
	bool choose_scry_put_on_bottom(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		const std::string& card_id);
	bool choose_additional_cost_options(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		const CardDef& def,
		std::size_t zone_index,
		bool is_flashback,
		int spell_score,
		int& out_sac_perm_id,
		std::optional<std::size_t>& out_disc_hand_index) noexcept;

	// ai_combat.cpp
	std::vector<int> choose_attackers(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player);
	std::vector<BlockAssignment> choose_blockers(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player);

	// ai_targeting.cpp
	bool evaluate_spell_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		CardType card_type,
		const ManaCost& cast_cost,
		std::span<const SpellEffect> effects,
		Target& out_target,
		Target& out_secondary_target,
		int& out_score,
		const CardDef* source_card = nullptr);
	Target choose_best_trigger_target(
		const MatchState& state,
		const CardCatalog& catalog,
		int ai_player,
		const PendingTrigger& trigger);
}
