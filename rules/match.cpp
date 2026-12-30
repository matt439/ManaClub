#include "rules/match.h"

#include <stdexcept>
#include <utility>

namespace manaclub::rules
{
	namespace
	{
		constexpr std::size_t opening_hand_size = 7;

		std::uint64_t next_random(std::uint64_t& state) noexcept
		{
			state += 0x9E3779B97F4A7C15ull;
			std::uint64_t z = state;
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
			return z ^ (z >> 31);
		}

		void shuffle_deck(std::vector<std::string>& library, std::uint64_t& rng)
		{
			for (std::size_t i = library.size(); i > 1; --i)
			{
				const std::size_t j =
					static_cast<std::size_t>(next_random(rng) % i);
				std::swap(library[i - 1], library[j]);
			}
		}

		void validate_player_index(int player)
		{
			if (player < 0 || player > 1)
			{
				throw std::out_of_range("Player index must be 0 or 1.");
			}
		}
	}

	MatchState create_match(
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed)
	{
		MatchState match;
		match.players[0].library = deck_0;
		match.players[1].library = deck_1;

		std::uint64_t rng = seed;
		shuffle_deck(match.players[0].library, rng);
		shuffle_deck(match.players[1].library, rng);

		for (int player = 0; player < 2; ++player)
		{
			for (std::size_t i = 0; i < opening_hand_size; ++i)
			{
				if (!draw_card(match, player))
				{
					break;
				}
			}
		}

		match.active_player = 0;
		match.turn_number = 1;
		match.phase = Phase::main_1;
		return match;
	}

	bool draw_card(MatchState& state, int player)
	{
		validate_player_index(player);
		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.library.empty())
		{
			current.lost_by_empty_draw = true;
			check_state_based_actions(state);
			return false;
		}
		current.hand.push_back(std::move(current.library.back()));
		current.library.pop_back();
		return true;
	}

	bool play_land(
		MatchState& state,
		int player,
		std::size_t hand_index,
		const CardDef& def)
	{
		validate_player_index(player);
		if (state.winner.has_value())
		{
			return false;
		}
		if (state.active_player != player)
		{
			return false;
		}
		if (state.phase != Phase::main_1 && state.phase != Phase::main_2)
		{
			return false;
		}
		if (def.type != CardType::land)
		{
			return false;
		}

		PlayerState& current = state.players[static_cast<std::size_t>(player)];
		if (current.lands_played_this_turn >= 1)
		{
			return false;
		}
		if (hand_index >= current.hand.size())
		{
			return false;
		}
		if (current.hand[hand_index] != def.id)
		{
			return false;
		}

		Permanent land;
		land.instance_id = state.next_instance_id++;
		land.card_id = current.hand[hand_index];
		land.controller = player;
		land.tapped = false;
		land.summoning_sick = false;
		state.battlefield.push_back(std::move(land));

		current.hand.erase(current.hand.begin() + static_cast<std::ptrdiff_t>(hand_index));
		++current.lands_played_this_turn;
		return true;
	}

	void untap_step(MatchState& state, int player)
	{
		validate_player_index(player);
		for (Permanent& permanent : state.battlefield)
		{
			if (permanent.controller == player)
			{
				permanent.tapped = false;
				permanent.summoning_sick = false;
			}
		}
		state.players[static_cast<std::size_t>(player)].lands_played_this_turn = 0;
	}

	void check_state_based_actions(MatchState& state)
	{
		if (state.winner.has_value())
		{
			return;
		}

		const bool p0_lost = state.players[0].life <= 0 || state.players[0].lost_by_empty_draw;
		const bool p1_lost = state.players[1].life <= 0 || state.players[1].lost_by_empty_draw;

		if (p0_lost && !p1_lost)
		{
			state.winner = 1;
		}
		else if (p1_lost && !p0_lost)
		{
			state.winner = 0;
		}
	}
}
