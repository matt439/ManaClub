#pragma once

#include "rules/card.h"
#include "rules/mana.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::rules
{
	enum class Phase : std::uint8_t
	{
		untap,
		draw,
		main_1,
		combat_attackers,
		combat_blockers,
		combat_damage,
		main_2,
		end,
	};

	struct Permanent
	{
		int instance_id = 0;
		std::string card_id;
		int controller = 0;
		bool tapped = false;
		bool summoning_sick = true;
		int damage = 0;
		int temp_power = 0;
		int temp_toughness = 0;
	};

	struct PlayerState
	{
		int life = 20;
		std::vector<std::string> library;
		std::vector<std::string> hand;
		std::vector<std::string> graveyard;
		ManaPool mana_pool;
		int lands_played_this_turn = 0;
		bool lost_by_empty_draw = false;
	};

	struct MatchState
	{
		std::array<PlayerState, 2> players;
		std::vector<Permanent> battlefield;
		int active_player = 0;
		int turn_number = 1;
		Phase phase = Phase::main_1;
		std::optional<int> winner;
		int next_instance_id = 1;
	};

	// Starts a deterministic match: shuffles both decks with `seed`, deals
	// opening hands of 7 cards, and starts player 0 at turn 1 main_1 (skipping
	// the opening draw as in authentic Magic).
	MatchState create_match(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed);

	// Draws one card from the top (back) of `player`'s library. Sets
	// lost_by_empty_draw and checks state-based actions if the library is empty.
	bool draw_card(MatchState& state, int player);

	// Plays a land from `hand_index` onto the battlefield if it is `player`'s
	// main phase, they have not played a land this turn, and `def` is a land
	// matching the card id in hand.
	bool play_land(
		MatchState& state,
		int player,
		std::size_t hand_index,
		const CardDef& def);

	// Untaps all permanents controlled by `player`, clears summoning sickness,
	// and resets lands_played_this_turn.
	void untap_step(MatchState& state, int player);

	// Evaluates life totals and empty-library draw loss flags, setting winner
	// when one player remains.
	void check_state_based_actions(MatchState& state);
}
