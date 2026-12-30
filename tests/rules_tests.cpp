#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "rules/card.h"
#include "rules/mana.h"
#include "rules/match.h"

#include <stdexcept>
#include <string>
#include <vector>

using namespace manaclub::rules;

TEST_CASE("mana cost parsing and formatting")
{
	const ManaCost empty = parse_mana_cost("");
	CHECK(empty.empty());
	CHECK(empty.total() == 0);
	CHECK(format_mana_cost(empty) == "0");

	const ManaCost red = parse_mana_cost("R");
	CHECK(red.generic == 0);
	CHECK(red.colored[color_index(ManaColor::red)] == 1);
	CHECK(red.total() == 1);
	CHECK(format_mana_cost(red) == "R");

	const ManaCost spell = parse_mana_cost("10BBG");
	CHECK(spell.generic == 10);
	CHECK(spell.colored[color_index(ManaColor::black)] == 2);
	CHECK(spell.colored[color_index(ManaColor::green)] == 1);
	CHECK(spell.total() == 13);
	CHECK(format_mana_cost(spell) == "10BBG");

	CHECK_THROWS_AS(parse_mana_cost("1X"), std::invalid_argument);
	CHECK_THROWS_AS(parse_mana_cost("-1R"), std::invalid_argument);
	CHECK_THROWS_AS(parse_mana_cost("r"), std::invalid_argument);
}

TEST_CASE("mana pool pays colored first then generic")
{
	ManaPool pool;
	pool.add(ManaColor::blue, 2);
	pool.add(ManaColor::red, 1);
	pool.add_colorless(1);

	const ManaCost spell = parse_mana_cost("2U");
	CHECK(pool.can_pay(spell));
	CHECK(pool.pay(spell));
	CHECK(pool.colorless == 0);
	CHECK(pool.colored[color_index(ManaColor::blue)] == 0);
	CHECK(pool.colored[color_index(ManaColor::red)] == 1);

	const ManaCost too_expensive = parse_mana_cost("RR");
	CHECK_FALSE(pool.can_pay(too_expensive));
	CHECK_FALSE(pool.pay(too_expensive));
	CHECK(pool.colored[color_index(ManaColor::red)] == 1);
}

TEST_CASE("match creation is deterministic and deals 7 cards")
{
	std::vector<std::string> deck;
	for (int i = 0; i < 40; ++i)
	{
		deck.push_back("card_" + std::to_string(i));
	}

	const MatchState a = create_match(deck, deck, 12345);
	const MatchState b = create_match(deck, deck, 12345);
	const MatchState c = create_match(deck, deck, 99999);

	CHECK(a.players[0].hand == b.players[0].hand);
	CHECK(a.players[1].hand == b.players[1].hand);
	CHECK(a.players[0].hand.size() == 7);
	CHECK(a.players[1].hand.size() == 7);
	CHECK(a.players[0].library.size() == 33);
	CHECK(a.players[1].library.size() == 33);
	CHECK(a.active_player == 0);
	CHECK(a.turn_number == 1);
	CHECK(a.phase == Phase::main_1);
	CHECK(a.players[0].hand != c.players[0].hand);
}

TEST_CASE("play_land enforces once per turn and untap resets")
{
	CardDef land;
	land.id = "mountain";
	land.name = "Mountain";
	land.type = CardType::land;
	land.produces = ManaColor::red;

	std::vector<std::string> deck(40, land.id);
	MatchState match = create_match(deck, deck, 7);

	CHECK(play_land(match, 0, 0, land));
	CHECK(match.battlefield.size() == 1);
	CHECK(match.players[0].hand.size() == 6);
	CHECK_FALSE(play_land(match, 0, 0, land));

	match.battlefield[0].tapped = true;
	untap_step(match, 0);
	CHECK_FALSE(match.battlefield[0].tapped);
	CHECK(match.players[0].lands_played_this_turn == 0);
	CHECK(play_land(match, 0, 0, land));
	CHECK(match.battlefield.size() == 2);
}

TEST_CASE("state-based actions detect 0 life and empty library draw")
{
	std::vector<std::string> deck(8, "card");
	MatchState match = create_match(deck, deck, 1);

	match.players[1].life = 0;
	check_state_based_actions(match);
	REQUIRE(match.winner.has_value());
	CHECK(*match.winner == 0);

	MatchState deck_out = create_match(deck, deck, 2);
	CHECK(draw_card(deck_out, 0));
	CHECK_FALSE(draw_card(deck_out, 0));
	REQUIRE(deck_out.winner.has_value());
	CHECK(*deck_out.winner == 1);
}
