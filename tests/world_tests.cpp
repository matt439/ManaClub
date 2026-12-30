#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "world/pack.h"

#include <stdexcept>

using namespace manaclub;

namespace
{
	world::PackData make_valid_pack()
	{
		world::PackData pack;
		pack.schema_version = 1;
		pack.id = "unit_pack";
		pack.display_name = "Unit Pack";
		pack.currency_name = "Tokens";
		pack.min_deck_size = 4;
		pack.max_copies_per_card = 2;
		pack.palette = {
			"Unit 256", 256, "111111", "222222", "333333", "444444", "ffffff"
		};

		rules::CardDef land;
		land.id = "land_r";
		land.name = "Peak";
		land.type = rules::CardType::land;
		land.produces = rules::ManaColor::red;
		pack.cards.push_back(land);

		rules::CardDef creature;
		creature.id = "imp";
		creature.name = "Spark Imp";
		creature.cost = rules::parse_mana_cost("R");
		creature.type = rules::CardType::creature;
		creature.power = 1;
		creature.toughness = 1;
		pack.cards.push_back(creature);

		world::DeckDef deck;
		deck.id = "starter";
		deck.name = "Starter";
		deck.entries = {
			{ "land_r", 2 },
			{ "imp", 2 },
		};
		pack.decks.push_back(deck);
		pack.starter_deck_ids = { "starter" };

		world::ClubDef club;
		club.id = "hall";
		club.name = "Test Hall";
		club.badge_name = "Badge";
		club.npcs.push_back({ "npc_1", "Alex", "Host", "starter", "Hello!", 25 });
		pack.clubs.push_back(club);
		return pack;
	}
}

TEST_CASE("valid pack passes validation")
{
	const world::PackData pack = make_valid_pack();
	CHECK_NOTHROW(world::validate_pack(pack));
	REQUIRE(world::find_deck(pack, "starter") != nullptr);
	CHECK(world::expand_deck(*world::find_deck(pack, "starter")).size() == 4);
}

TEST_CASE("pack validation rejects broken references and illegal counts")
{
	SUBCASE("unknown card in deck")
	{
		world::PackData pack = make_valid_pack();
		pack.decks[0].entries.push_back({ "missing_card", 1 });
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("undersized deck")
	{
		world::PackData pack = make_valid_pack();
		pack.decks[0].entries[1].count = 1;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("too many copies of non-land card")
	{
		world::PackData pack = make_valid_pack();
		pack.decks[0].entries[1].count = 3;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("unknown NPC deck")
	{
		world::PackData pack = make_valid_pack();
		pack.clubs[0].npcs[0].deck_id = "missing_deck";
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("invalid palette color count")
	{
		world::PackData pack = make_valid_pack();
		pack.palette.max_colors = 300;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}
}
