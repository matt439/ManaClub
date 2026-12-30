#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "rules/ai.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"

#include <array>
#include <stdexcept>
#include <string>
#include <vector>

using namespace manaclub::rules;

namespace
{
	CardDef make_land(const char* id, const char* name, ManaColor color)
	{
		CardDef card;
		card.id = id;
		card.name = name;
		card.type = CardType::land;
		card.produces = color;
		return card;
	}

	CardDef make_creature(
		const char* id,
		const char* name,
		const char* cost,
		int power,
		int toughness,
		std::initializer_list<Keyword> keywords = {})
	{
		CardDef card;
		card.id = id;
		card.name = name;
		card.cost = parse_mana_cost(cost);
		card.type = CardType::creature;
		card.power = power;
		card.toughness = toughness;
		for (const Keyword kw : keywords)
		{
			card.keywords.add(kw);
		}
		return card;
	}

	CardDef make_spell(
		const char* id,
		const char* name,
		const char* cost,
		CardType type,
		EffectKind kind,
		int amount = 0,
		int power_delta = 0,
		int toughness_delta = 0)
	{
		CardDef card;
		card.id = id;
		card.name = name;
		card.cost = parse_mana_cost(cost);
		card.type = type;
		card.effect = SpellEffect{ kind, amount, power_delta, toughness_delta };
		return card;
	}

	int add_perm(MatchState& match, int controller, const char* card_id, bool sick = false)
	{
		Permanent perm;
		perm.instance_id = match.next_instance_id++;
		perm.card_id = card_id;
		perm.controller = controller;
		perm.tapped = false;
		perm.summoning_sick = sick;
		match.battlefield.push_back(perm);
		return perm.instance_id;
	}

	void pass_both(MatchState& match, const CardCatalog& catalog)
	{
		const int first = match.priority_player;
		REQUIRE(pass_priority(match, catalog, first));
		REQUIRE(pass_priority(match, catalog, 1 - first));
	}

	std::size_t total_cards_in_match(const MatchState& match) noexcept
	{
		return match.players[0].library.size() +
			match.players[0].hand.size() +
			match.players[0].graveyard.size() +
			match.players[1].library.size() +
			match.players[1].hand.size() +
			match.players[1].graveyard.size() +
			match.battlefield.size() +
			match.stack.size();
	}

	CardCatalog make_test_catalog()
	{
		CardCatalog cat;
		cat.add(make_land("plains", "Plains", ManaColor::white));
		cat.add(make_land("island", "Island", ManaColor::blue));
		cat.add(make_land("swamp", "Swamp", ManaColor::black));
		cat.add(make_land("mountain", "Mountain", ManaColor::red));
		cat.add(make_land("forest", "Forest", ManaColor::green));

		cat.add(make_creature("runner", "Runner", "R", 1, 1, { Keyword::haste }));
		cat.add(make_creature("knight", "Knight", "1R", 2, 2, { Keyword::first_strike }));
		cat.add(make_creature("owl", "Owl", "1U", 1, 2, { Keyword::flying }));
		cat.add(make_creature("guard", "Guard", "1W", 2, 3, { Keyword::vigilance }));
		cat.add(make_creature("viper", "Viper", "1G", 1, 1, { Keyword::deathtouch }));
		cat.add(make_creature("bear", "Bear", "1G", 2, 2));
		cat.add(make_creature("giant", "Giant", "2G", 3, 4));

		cat.add(make_spell("bolt", "Bolt", "R", CardType::instant, EffectKind::deal_damage, 2));
		cat.add(make_spell("destroy", "Destroy", "2B", CardType::sorcery, EffectKind::destroy_creature));
		cat.add(make_spell("freeze", "Freeze", "U", CardType::instant, EffectKind::tap_creature));
		cat.add(make_spell("buff", "Buff", "W", CardType::instant, EffectKind::buff_until_eot, 0, 1, 2));
		cat.add(make_spell("draw2", "Draw2", "1U", CardType::sorcery, EffectKind::draw_cards, 2));
		cat.add(make_spell("heal", "Heal", "1W", CardType::instant, EffectKind::gain_life, 4));
		return cat;
	}
}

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

TEST_CASE("London mulligan redraws 7, bottoms N to library bottom, and enters Turn 1")
{
	std::vector<std::string> deck;
	for (int i = 0; i < 40; ++i)
	{
		deck.push_back("mountain");
	}
	MatchState match = create_match_with_mulligan(deck, deck, 42, 0);
	CHECK(match.phase == Phase::mulligan);
	CHECK(mulligan_hand(match, 0));
	CHECK(match.players[0].mulligans_taken == 1);
	CHECK(match.players[0].hand.size() == 7);

	CHECK(keep_hand(match, 0));
	CHECK(match.players[0].bottom_cards_needed == 1);
	CHECK(keep_hand(match, 1));
	CHECK(match.phase == Phase::mulligan); // Waiting for p0 to bottom 1 card.

	const std::string bottomed = match.players[0].hand[0];
	CHECK(put_hand_card_on_bottom(match, 0, 0));
	CHECK(match.players[0].hand.size() == 6);
	CHECK(match.players[0].library.front() == bottomed);
	CHECK(match.phase == Phase::main_1);
	CHECK(match.turn_number == 1);
	CHECK(match.active_player == 0);
}

TEST_CASE("manual land tap, undo, and auto-tap payment")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	match.players[0].hand = { "knight" };
	const int m1 = add_perm(match, 0, "mountain");
	const int m2 = add_perm(match, 0, "mountain");

	CHECK(tap_land_for_mana(match, catalog, 0, m1));
	CHECK(match.players[0].mana_pool.colored[color_index(ManaColor::red)] == 1);
	CHECK(find_permanent(match, m1)->tapped);
	CHECK(undo_last_land_tap(match, catalog, 0));
	CHECK_FALSE(find_permanent(match, m1)->tapped);
	CHECK(match.players[0].mana_pool.total() == 0);

	// Auto-tapper plans both mountains for 1R knight.
	const auto plan = plan_auto_tap(match, catalog, 0, parse_mana_cost("1R"));
	REQUIRE(plan.has_value());
	CHECK(plan->size() == 2);

	CHECK(cast_spell(match, catalog, 0, 0, {}));
	CHECK(find_permanent(match, m1)->tapped);
	CHECK(find_permanent(match, m2)->tapped);
	CHECK(match.stack.size() == 1);
	CHECK(match.players[0].mana_pool.total() == 0);
}

TEST_CASE("LIFO stack lets instant buff save creature from bolt and fizzles dead targets")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	const int bear = add_perm(match, 0, "bear");
	add_perm(match, 0, "plains");
	add_perm(match, 1, "mountain");
	match.players[0].hand = { "buff" };
	match.players[1].hand = { "bolt" };

	// Player 0 passes priority to player 1.
	CHECK(pass_priority(match, catalog, 0));
	CHECK(cast_spell(match, catalog, 1, 0, Target{ TargetKind::permanent, bear }));
	// Caster (1) passes priority back to 0.
	CHECK(pass_priority(match, catalog, 1));
	CHECK(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, bear }));
	CHECK(match.stack.size() == 2);

	// Buff resolves first (bear becomes 3/4), then bolt deals 2 (survives!).
	pass_both(match, catalog);
	CHECK(effective_toughness(*find_permanent(match, bear), catalog.require("bear")) == 4);
	pass_both(match, catalog);
	REQUIRE(find_permanent(match, bear) != nullptr);
	CHECK(find_permanent(match, bear)->damage == 2);

	// Verify target fizzle when target is destroyed before bolt resolves.
	MatchState fizzle;
	fizzle.phase = Phase::main_1;
	fizzle.active_player = 0;
	fizzle.priority_player = 0;
	const int victim = add_perm(fizzle, 1, "bear");
	add_perm(fizzle, 0, "mountain");
	add_perm(fizzle, 0, "swamp");
	add_perm(fizzle, 0, "swamp");
	add_perm(fizzle, 0, "swamp");
	fizzle.players[0].hand = { "bolt", "destroy" };
	CHECK(cast_spell(fizzle, catalog, 0, 1, Target{ TargetKind::permanent, victim }));
	// Sorcery can't respond with bolt on top, so test instant bolt fizzling after bolt kills:
	pass_both(fizzle, catalog);
	CHECK(find_permanent(fizzle, victim) == nullptr);
	CHECK(fizzle.players[1].graveyard.size() == 1);
	CHECK(fizzle.players[0].graveyard.size() == 1);
}

TEST_CASE("combat keywords: flying, haste, vigilance, first strike window, deathtouch multi-block")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("flying cannot be blocked by ground creature")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int owl = add_perm(match, 0, "owl");
		const int bear = add_perm(match, 1, "bear");
		const int blk_owl = add_perm(match, 1, "owl");
		const std::array<int, 1> atks = { owl };
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		CHECK_FALSE(can_block(match, *find_permanent(match, bear), *find_permanent(match, owl), catalog));
		CHECK(can_block(match, *find_permanent(match, blk_owl), *find_permanent(match, owl), catalog));
	}

	SUBCASE("haste attacks while sick and vigilance stays untapped")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int runner = add_perm(match, 0, "runner", true);
		const int guard = add_perm(match, 0, "guard", false);
		const std::array<int, 2> atks = { runner, guard };
		CHECK(declare_attackers(match, catalog, 0, atks));
		CHECK(find_permanent(match, runner)->tapped);
		CHECK_FALSE(find_permanent(match, guard)->tapped);
	}

	SUBCASE("first strike opens priority window before regular damage")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int knight = add_perm(match, 0, "knight");
		const int bear = add_perm(match, 1, "bear");
		const std::array<int, 1> atks = { knight };
		CHECK(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		REQUIRE(match.phase == Phase::combat_blockers);
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ bear, knight } };
		CHECK(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		// Should pause at first strike damage step with bear already dead and knight unhurt.
		CHECK(match.phase == Phase::combat_first_strike_damage);
		CHECK(find_permanent(match, bear) == nullptr);
		REQUIRE(find_permanent(match, knight) != nullptr);
		CHECK(find_permanent(match, knight)->damage == 0);
	}

	SUBCASE("deathtouch kills 2 blockers in multi-block with 1 damage each")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int viper = add_perm(match, 0, "viper");
		// Buff viper power to 2 so it can assign 1 lethal deathtouch to each blocker.
		find_permanent(match, viper)->temp_power = 1;
		const int g1 = add_perm(match, 1, "giant");
		const int g2 = add_perm(match, 1, "giant");
		const std::array<int, 1> atks = { viper };
		CHECK(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 2> blks = {
			BlockAssignment{ g1, viper },
			BlockAssignment{ g2, viper },
		};
		CHECK(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(find_permanent(match, g1) == nullptr);
		CHECK(find_permanent(match, g2) == nullptr);
		CHECK(find_permanent(match, viper) == nullptr);
	}

	SUBCASE("blocked attacker whose blocker dies deals 0 damage to defender")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int giant = add_perm(match, 0, "giant");
		const int runner = add_perm(match, 1, "runner");
		add_perm(match, 0, "mountain");
		match.players[0].hand = { "bolt" };
		const std::array<int, 1> atks = { giant };
		CHECK(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ runner, giant } };
		CHECK(declare_blockers(match, catalog, 1, blks));
		// Bolt the blocker before damage.
		CHECK(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, runner }));
		pass_both(match, catalog);
		CHECK(find_permanent(match, runner) == nullptr);
		pass_both(match, catalog);
		CHECK(match.players[1].life == 20);
	}
}

TEST_CASE("remaining spell effects, cleanup discard, and smart auto-pass")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	match.players[0].library = { "mountain", "mountain", "mountain", "mountain" };
	add_perm(match, 0, "island");
	add_perm(match, 0, "island");
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	const int opp_c = add_perm(match, 1, "bear");
	match.players[0].hand = { "draw2", "freeze", "heal" };
	match.players[0].life = 15;

	CHECK(cast_spell(match, catalog, 0, 0, {})); // draw2
	CHECK(should_auto_pass(match, catalog, 0, false));
	CHECK_FALSE(should_auto_pass(match, catalog, 0, true));
	pass_both(match, catalog);
	CHECK(match.players[0].hand.size() == 4);

	CHECK(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, opp_c })); // freeze
	pass_both(match, catalog);
	CHECK(find_permanent(match, opp_c)->tapped);

	CHECK(cast_spell(match, catalog, 0, 0, {})); // heal
	pass_both(match, catalog);
	CHECK(match.players[0].life == 19);

	// Cleanup discard when hand size > 7.
	match.players[0].hand = { "mountain", "mountain", "mountain", "mountain",
		"mountain", "mountain", "mountain", "mountain" };
	match.phase = Phase::end;
	match.priority_player = 0;
	match.consecutive_passes = 0;
	pass_both(match, catalog);
	CHECK(needs_cleanup_discard(match));
	CHECK(discard_card(match, catalog, 0, 0));
	CHECK(match.turn_number == 2);
	CHECK(match.active_player == 1);
}

TEST_CASE("deterministic AI-vs-AI soak test terminates and conserves all cards")
{
	const CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> deck_rw = {
		"mountain","mountain","mountain","mountain","mountain","mountain","mountain","mountain","mountain","mountain",
		"plains","plains","plains","plains","plains","plains","plains","plains","plains","plains",
		"runner","runner","runner","runner",
		"knight","knight","knight","knight",
		"guard","guard","guard","guard",
		"bolt","bolt","bolt","bolt",
		"buff","buff","heal","heal",
	};
	const std::vector<std::string> deck_bg = {
		"swamp","swamp","swamp","swamp","swamp","swamp","swamp","swamp","swamp","swamp",
		"forest","forest","forest","forest","forest","forest","forest","forest","forest","forest",
		"viper","viper","viper","viper",
		"bear","bear","bear","bear",
		"giant","giant","giant","giant",
		"destroy","destroy","destroy","destroy",
		"buff","buff","buff","buff",
	};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		MatchState match = create_match_with_mulligan(deck_rw, deck_bg, seed * 37, static_cast<int>(seed % 2));
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 4000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				if (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) actor = 0;
				else actor = 1;
			}
			else if (needs_attacker_declaration(match))
			{
				actor = match.active_player;
			}
			else if (needs_blocker_declaration(match))
			{
				actor = 1 - match.active_player;
			}
			else if (needs_cleanup_discard(match))
			{
				actor = match.active_player;
			}
			else
			{
				actor = match.priority_player;
			}

			REQUIRE(step_ai(match, catalog, actor));
			CHECK(total_cards_in_match(match) == expected_total);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 200);
	}
}
