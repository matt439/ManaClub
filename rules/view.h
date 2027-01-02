#pragma once

#include "rules/match.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::rules
{
inline constexpr std::string_view unknown_card_id = "__unknown_card__";

constexpr bool is_unknown_card_id(std::string_view card_id) noexcept
{
	return card_id == unknown_card_id;
}

struct PlayerMatchView
{
	int viewer = 0;
	int active_player = 0;
	int priority_player = 0;
	int starting_player = 0;
	int turn_number = 1;
	Phase phase = Phase::main_1;
	std::optional<int> winner{};
	bool is_draw = false;
	bool own_library_has_basic_land = false;
	std::vector<std::string> own_hand{};
	std::size_t own_library_size = 0;
	std::size_t opponent_hand_size = 0;
	std::size_t opponent_library_size = 0;
	std::array<int, 2> life{20, 20};
	std::array<std::vector<std::string>, 2> graveyards{};
	std::array<std::vector<int>, 2> graveyard_ids{};
	std::array<std::vector<std::string>, 2> exiles{};
	std::array<std::vector<std::string>, 2> adventure_exiles{};
	std::array<ManaPool, 2> mana_pools{};
	std::array<int, 2> lands_played_this_turn{0, 0};
	std::vector<Permanent> battlefield{};
	std::vector<StackItem> stack{};
	std::vector<PendingTrigger> pending_triggers{};
	CombatState combat{};
	std::optional<PendingChoice> pending_choice{};
	int consecutive_passes = 0;
	MatchStats stats{};
	MatchRulesConfig config{};
};

PlayerMatchView make_player_view(const MatchState& state, int viewer,
								 const CardCatalog* catalog = nullptr);

void redact_match_for_player(const MatchState& src, int viewer, MatchState& dst,
							 std::uint64_t det_seed, const CardCatalog* catalog = nullptr);
} // namespace manaclub::rules
