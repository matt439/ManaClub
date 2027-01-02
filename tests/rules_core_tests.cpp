#include "tests/rules_test_helpers.h"

#include <doctest/doctest.h>

#include "rules/ai.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace manaclub::rules;
using namespace manaclub::rules::test_helpers;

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
	land.produces_colors = {ManaColor::red};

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
	match.players[0].hand = {"knight"};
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

	CHECK(cast_spell(match, catalog, 0, 0, Target{}));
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
	match.players[0].hand = {"buff"};
	match.players[1].hand = {"bolt"};

	// Player 0 passes priority to player 1.
	CHECK(pass_priority(match, catalog, 0));
	CHECK(cast_spell(match, catalog, 1, 0, Target{TargetKind::permanent, bear}));
	// Caster (1) passes priority back to 0.
	CHECK(pass_priority(match, catalog, 1));
	CHECK(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, bear}));
	CHECK(match.stack.size() == 2);

	// Buff resolves first (bear becomes 3/4), then bolt deals 2 (survives!).
	pass_both(match, catalog);
	CHECK(effective_toughness(*find_permanent(match, bear), catalog.require("bear")) == 4);
	pass_both(match, catalog);
	REQUIRE(find_permanent(match, bear) != nullptr);
	CHECK(find_permanent(match, bear)->damage == 2);

	// Verify target fizzle when target is destroyed before bottom bolt resolves.
	MatchState fizzle;
	fizzle.phase = Phase::main_1;
	fizzle.active_player = 0;
	fizzle.priority_player = 0;
	const int victim = add_perm(fizzle, 1, "bear");
	add_perm(fizzle, 0, "mountain");
	add_perm(fizzle, 0, "mountain");
	fizzle.players[0].hand = {"bolt", "bolt"};
	REQUIRE(cast_spell(fizzle, catalog, 0, 0, Target{TargetKind::permanent, victim}));
	REQUIRE(cast_spell(fizzle, catalog, 0, 0, Target{TargetKind::permanent, victim}));
	REQUIRE(fizzle.stack.size() == 2);
	pass_both(fizzle, catalog); // top bolt kills bear
	CHECK(find_permanent(fizzle, victim) == nullptr);
	CHECK(fizzle.players[1].graveyard == std::vector<std::string>{"bear"});
	CHECK(fizzle.players[0].graveyard == std::vector<std::string>{"bolt"});
	REQUIRE(fizzle.stack.size() == 1);
	pass_both(fizzle, catalog); // bottom bolt fizzles cleanly into caster's graveyard
	CHECK(fizzle.stack.empty());
	CHECK(fizzle.players[0].graveyard == std::vector<std::string>{"bolt", "bolt"});
	CHECK(fizzle.players[1].life == 20);
}

TEST_CASE("remaining spell effects, cleanup discard, and smart auto-pass")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	match.players[0].library = {"mountain", "mountain", "mountain", "mountain"};
	add_perm(match, 0, "island");
	add_perm(match, 0, "island");
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	const int opp_c = add_perm(match, 1, "bear");
	match.players[0].hand = {"draw2", "freeze", "heal"};
	match.players[0].life = 15;

	CHECK(cast_spell(match, catalog, 0, 0, Target{})); // draw2
	CHECK(should_auto_pass(match, catalog, 0, false));
	CHECK_FALSE(should_auto_pass(match, catalog, 0, true));
	pass_both(match, catalog);
	CHECK(match.players[0].hand.size() == 4);

	CHECK(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, opp_c})); // freeze
	pass_both(match, catalog);
	CHECK(find_permanent(match, opp_c)->tapped);

	CHECK(cast_spell(match, catalog, 0, 0, Target{})); // heal
	pass_both(match, catalog);
	CHECK(match.players[0].life == 19);

	// Cleanup discard when hand size > 7.
	match.players[0].hand = {"mountain", "mountain", "mountain", "mountain",
							 "mountain", "mountain", "mountain", "mountain"};
	match.phase = Phase::end;
	match.priority_player = 0;
	match.consecutive_passes = 0;
	pass_both(match, catalog);
	CHECK(needs_cleanup_discard(match));
	CHECK(discard_card(match, catalog, 0, 0));
	CHECK(match.turn_number == 2);
	CHECK(match.active_player == 1);
}

TEST_CASE("v1.1 card metadata enum parsing and formatting")
{
	CHECK(to_string(CardRarity::common) == "common");
	CHECK(to_string(CardRarity::uncommon) == "uncommon");
	CHECK(to_string(CardRarity::rare) == "rare");
	CHECK(parse_card_rarity("rare") == CardRarity::rare);
	CHECK_THROWS_AS(parse_card_rarity("mythic"), std::invalid_argument);

	CHECK(to_string(TriggerEvent::when_enters) == "when_enters");
	CHECK(to_string(TriggerEvent::when_dies) == "when_dies");
	CHECK(parse_trigger_event("when_dies") == TriggerEvent::when_dies);
	CHECK_THROWS_AS(parse_trigger_event("on_attack"), std::invalid_argument);

	CHECK(to_string(EffectTarget::default_target) == "default_target");
	CHECK(to_string(EffectTarget::self) == "self");
	CHECK(to_string(EffectTarget::creature) == "creature");
	CHECK(to_string(EffectTarget::friendly_creature) == "friendly_creature");
	CHECK(to_string(EffectTarget::any) == "any");
	CHECK(parse_effect_target("friendly_creature") == EffectTarget::friendly_creature);
	CHECK_THROWS_AS(parse_effect_target("opponent"), std::invalid_argument);

	CHECK(to_string(EffectKind::add_plus_counters) == "add_plus_counters");
	CHECK(parse_effect_kind("add_plus_counters") == EffectKind::add_plus_counters);
	CHECK(effect_requires_target(EffectKind::add_plus_counters));
	CHECK_FALSE(effect_requires_target(
		SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self}));
	CHECK(effect_requires_target(
		SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::friendly_creature}));
}

TEST_CASE("+1/+1 counters survive cleanup and affect combat and SBAs")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;

	const int bear = add_perm(match, 0, "bear");
	const int opp_bear = add_perm(match, 1, "bear");
	add_perm(match, 0, "forest");
	add_perm(match, 0, "forest");
	match.players[0].hand = {"surge"};

	// Surge is friendly_creature only: cannot target opponent bear.
	CHECK_FALSE(is_valid_target(match, catalog, 0, catalog.require("surge"),
								Target{TargetKind::permanent, opp_bear}));
	CHECK(is_valid_target(match, catalog, 0, catalog.require("surge"),
						  Target{TargetKind::permanent, bear}));
	CHECK_FALSE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, opp_bear}));
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, bear}));
	pass_both(match, catalog);

	REQUIRE(find_permanent(match, bear) != nullptr);
	CHECK(find_permanent(match, bear)->plus_one_counters == 1);
	CHECK(effective_power(*find_permanent(match, bear), catalog.require("bear")) == 3);
	CHECK(effective_toughness(*find_permanent(match, bear), catalog.require("bear")) == 3);

	// 2 damage is NOT lethal to a 2/2 with a +1/+1 counter.
	find_permanent(match, bear)->damage = 2;
	check_state_based_actions(match, catalog);
	REQUIRE(find_permanent(match, bear) != nullptr);

	// Advance through end/cleanup into next turn: damage clears, counter persists!
	match.phase = Phase::end;
	match.players[1].library = {"mountain"};
	pass_both(match, catalog);
	REQUIRE(match.turn_number == 2);
	REQUIRE(find_permanent(match, bear) != nullptr);
	CHECK(find_permanent(match, bear)->damage == 0);
	CHECK(find_permanent(match, bear)->plus_one_counters == 1);
	CHECK(effective_power(*find_permanent(match, bear), catalog.require("bear")) == 3);
	CHECK(effective_toughness(*find_permanent(match, bear), catalog.require("bear")) == 3);

	// Combat: 3/3 kills 2/2 and survives with 2 damage.
	match.active_player = 0;
	match.priority_player = 0;
	match.phase = Phase::combat_attackers;
	const std::array<int, 1> atks = {bear};
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	pass_both(match, catalog);
	const std::array<BlockAssignment, 1> blks = {BlockAssignment{opp_bear, bear}};
	REQUIRE(declare_blockers(match, catalog, 1, blks));
	pass_both(match, catalog);
	CHECK(find_permanent(match, opp_bear) == nullptr);
	REQUIRE(find_permanent(match, bear) != nullptr);
	CHECK(find_permanent(match, bear)->damage == 2);
}

TEST_CASE("when_enters triggers: self counter, targeted friendly counter, draw, and damage")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("self counter enters and stacks non-targeted trigger")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = {"grow_self"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		REQUIRE(match.battlefield.size() == 3);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.back().kind == StackItemKind::triggered_ability);
		CHECK_FALSE(needs_trigger_target(match));

		pass_both(match, catalog);
		CHECK(match.stack.empty());
		CHECK(match.players[0].graveyard.empty()); // Trigger never hits graveyard.
		const Permanent& perm = match.battlefield.back();
		CHECK(perm.card_id == "grow_self");
		CHECK(perm.plus_one_counters == 1);
		CHECK(effective_power(perm, catalog.require("grow_self")) == 2);
		CHECK(effective_toughness(perm, catalog.require("grow_self")) == 2);
	}

	SUBCASE("targeted friendly counter pauses priority until target chosen")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		const int own_bear = add_perm(match, 0, "bear");
		const int opp_bear = add_perm(match, 1, "bear");
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		match.players[0].hand = {"mentor"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		REQUIRE(needs_trigger_target(match));
		CHECK_FALSE(pass_priority(match, catalog, 0));
		CHECK_FALSE(
			choose_trigger_target(match, catalog, 1, Target{TargetKind::permanent, own_bear}));
		CHECK_FALSE(
			choose_trigger_target(match, catalog, 0, Target{TargetKind::permanent, opp_bear}));

		const auto legal =
			legal_targets_for_pending_trigger(match, catalog, match.pending_triggers.front());
		CHECK(legal.size() == 2); // own_bear + mentor itself
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{TargetKind::permanent, own_bear}));
		CHECK_FALSE(needs_trigger_target(match));
		REQUIRE(match.stack.size() == 1);
		pass_both(match, catalog);
		CHECK(find_permanent(match, own_bear)->plus_one_counters == 1);
	}

	SUBCASE("when_enters draw and damage")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"island", "mountain"};
		add_perm(match, 0, "island");
		add_perm(match, 0, "island");
		add_perm(match, 0, "mountain");
		add_perm(match, 0, "mountain");
		match.players[0].hand = {"courier", "spark_etb"};

		REQUIRE(cast_spell(match, catalog, 0, 0)); // courier (draw 1)
		pass_both(match, catalog);
		REQUIRE(match.stack.size() == 1);
		pass_both(match, catalog);
		CHECK(match.players[0].hand.size() == 2); // spark_etb + drawn mountain

		REQUIRE(cast_spell(match, catalog, 0, 0)); // spark_etb (1 damage)
		pass_both(match, catalog);
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{TargetKind::player, 1}));
		pass_both(match, catalog);
		CHECK(match.players[1].life == 19);
	}
}

TEST_CASE("when_dies triggers: destroy_creature, 0-toughness SBA, lethal damage SBA")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("destroy_creature queues when_dies")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		const int victim = add_perm(match, 1, "death_ping");
		add_perm(match, 0, "swamp");
		add_perm(match, 0, "swamp");
		add_perm(match, 0, "swamp");
		match.players[0].hand = {"destroy"};

		REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, victim}));
		pass_both(match, catalog);
		CHECK(find_permanent(match, victim) == nullptr);
		REQUIRE(needs_trigger_target(match));
		CHECK(match.pending_triggers.front().controller == 1);
		REQUIRE(choose_trigger_target(match, catalog, 1, Target{TargetKind::player, 0}));
		pass_both(match, catalog);
		CHECK(match.players[0].life == 18);
		CHECK(match.players[1].graveyard.size() == 1);
	}

	SUBCASE("0-toughness creature dies to SBA and triggers when_dies")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "swamp");
		match.players[0].hand = {"fragile_boom"};
		match.players[0].life = 15;

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		CHECK(match.battlefield.size() == 1); // Only swamp remains.
		CHECK(match.players[0].graveyard.size() == 1);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.back().kind == StackItemKind::triggered_ability);
		pass_both(match, catalog);
		CHECK(match.players[0].life == 18);
	}

	SUBCASE("lethal damage SBA queues when_dies")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"mountain"};
		const int dc = add_perm(match, 0, "death_draw");
		find_permanent(match, dc)->damage = 1;
		check_state_based_actions(match, catalog);
		CHECK(find_permanent(match, dc) == nullptr);
		REQUIRE(match.stack.size() == 1);
		pass_both(match, catalog);
		CHECK(match.players[0].hand.size() == 1);
	}
}

TEST_CASE("APNAP simultaneous death trigger resolution order: NAP resolves first")
{
	const CardCatalog catalog = make_test_catalog();

	MatchState match;
	match.phase = Phase::combat_attackers;
	match.active_player = 0;
	match.priority_player = 0;
	match.players[0].life = 2;
	match.players[1].life = 2;

	// Both are 2/1 death_ping: they trade in combat and die simultaneously.
	const int p0_ping = add_perm(match, 0, "death_ping");
	const int p1_ping = add_perm(match, 1, "death_ping");
	const std::array<int, 1> atks = {p0_ping};
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	pass_both(match, catalog);
	const std::array<BlockAssignment, 1> blks = {BlockAssignment{p1_ping, p0_ping}};
	REQUIRE(declare_blockers(match, catalog, 1, blks));
	pass_both(match, catalog);

	// Both died simultaneously. AP (P0) queued first so P0 chooses target first,
	// pushing to bottom of stack; NAP (P1) chooses second, pushing on TOP.
	REQUIRE(find_permanent(match, p0_ping) == nullptr);
	REQUIRE(find_permanent(match, p1_ping) == nullptr);
	REQUIRE(needs_trigger_target(match));
	CHECK(match.pending_triggers.size() == 2);
	CHECK(match.pending_triggers[0].controller == 0);
	CHECK(match.pending_triggers[1].controller == 1);

	REQUIRE(choose_trigger_target(match, catalog, 0, Target{TargetKind::player, 1}));
	REQUIRE(needs_trigger_target(match));
	CHECK(match.pending_triggers.front().controller == 1);
	REQUIRE(choose_trigger_target(match, catalog, 1, Target{TargetKind::player, 0}));
	CHECK_FALSE(needs_trigger_target(match));

	REQUIRE(match.stack.size() == 2);
	CHECK(match.stack[0].controller == 0); // Bottom (AP)
	CHECK(match.stack[1].controller == 1); // Top (NAP)

	// NAP resolves FIRST and kills AP (life 2 -> 0), winning the game!
	pass_both(match, catalog);
	CHECK(match.players[0].life == 0);
	CHECK(match.players[1].life == 2);
	REQUIRE(match.winner.has_value());
	CHECK(*match.winner == 1);
}

TEST_CASE("trigger target fizzling and 0-legal-target skip")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("0 legal targets skips trigger cleanly (MTG 603.3d)")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		const int dc = add_perm(match, 0, "death_counter");
		add_perm(match, 1, "bear"); // Enemy creature is NOT a friendly_creature target.
		find_permanent(match, dc)->damage = 1;
		check_state_based_actions(match, catalog);
		CHECK(find_permanent(match, dc) == nullptr);
		CHECK_FALSE(needs_trigger_target(match));
		CHECK(match.pending_triggers.empty());
		CHECK(match.stack.empty());
	}

	SUBCASE("trigger fizzles when its target leaves battlefield before resolution")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		const int target_bear = add_perm(match, 1, "bear");
		const int dd = add_perm(match, 0, "death_destroy");
		add_perm(match, 1, "mountain");
		match.players[1].hand = {"bolt"};

		find_permanent(match, dd)->damage = 1;
		check_state_based_actions(match, catalog);
		REQUIRE(needs_trigger_target(match));
		REQUIRE(
			choose_trigger_target(match, catalog, 0, Target{TargetKind::permanent, target_bear}));
		REQUIRE(match.stack.size() == 1);

		// Player 1 bolts their own bear before death_destroy trigger resolves.
		REQUIRE(pass_priority(match, catalog, 0));
		REQUIRE(cast_spell(match, catalog, 1, 0, Target{TargetKind::permanent, target_bear}));
		pass_both(match, catalog);
		CHECK(find_permanent(match, target_bear) == nullptr);
		// Trigger resolves and fizzles cleanly, leaving nothing in graveyard except dead creatures
		// & bolt.
		const std::size_t gy0_before = match.players[0].graveyard.size();
		pass_both(match, catalog);
		CHECK(match.stack.empty());
		CHECK(match.players[0].graveyard.size() == gy0_before);
	}
}

TEST_CASE("trigger-depth safety cap and bounded action log")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	match.players[0].life = 1000;
	match.players[1].life = 1000;

	// Flood triggers past max_triggers_per_turn using fragile_boom SBA deaths.
	for (int i = 0; i < max_triggers_per_turn + 20; ++i)
	{
		add_perm(match, 0, "fragile_boom");
	}
	check_state_based_actions(match, catalog);
	CHECK(match.triggers_queued_this_turn == max_triggers_per_turn);
	CHECK(match.stack.size() == static_cast<std::size_t>(max_triggers_per_turn));
	CHECK(match.action_log.size() == 64);

	// New turn resets trigger counter.
	match.stack.clear();
	match.players[1].library = {"mountain"};
	match.phase = Phase::end;
	match.priority_player = 0;
	match.consecutive_passes = 0;
	pass_both(match, catalog);
	CHECK(match.turn_number == 2);
	CHECK(match.triggers_queued_this_turn == 0);
	CHECK(match.action_log.size() <= 64);
}

TEST_CASE("4-slot creature cap enforces limits, fizzles full board on resolution, and frees slots "
		  "on death")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.config.max_creature_slots = 4;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	add_perm(match, 0, "forest");
	add_perm(match, 0, "forest");
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	add_perm(match, 0, "island");
	add_perm(match, 0, "island");

	add_perm(match, 0, "bear");
	add_perm(match, 0, "bear");
	const int b3 = add_perm(match, 0, "bear");
	CHECK(occupied_creature_slots(match, catalog, 0) == 3);
	CHECK(has_slot_for_creature(match, catalog, 0));

	// Cast 4th creature: allowed, and while it is on the stack fill the 4th slot with instant
	// tokens!
	match.players[0].hand = {"bear", "instant_spirits"};
	REQUIRE(can_cast_card(match, catalog, 0, 0));
	REQUIRE(cast_spell(match, catalog, 0, 0));
	// Now cast instant_spirits while bear is on the stack.
	REQUIRE(cast_spell(match, catalog, 0, 0));
	pass_both(match, catalog); // instant_spirits resolves -> 2 spirit tokens fill slot 4/4!
	CHECK(occupied_creature_slots(match, catalog, 0) == 4);
	CHECK_FALSE(has_slot_for_creature(match, catalog, 0));

	// Bear on the stack now resolves into a full board and fizzles to graveyard!
	const std::size_t gy_before = match.players[0].graveyard.size();
	pass_both(match, catalog);
	CHECK(occupied_creature_slots(match, catalog, 0) == 4);
	CHECK(match.players[0].graveyard.size() == gy_before + 1);
	CHECK(match.players[0].graveyard.back() == "bear");

	// Cannot cast another creature at 4/4 even with full mana available.
	untap_step(match, 0);
	match.players[0].hand = {"bear"};
	CHECK_FALSE(can_cast_card(match, catalog, 0, 0));

	// Killing a creature frees a slot.
	find_permanent(match, b3)->damage = 2;
	check_state_based_actions(match, catalog);
	CHECK(occupied_creature_slots(match, catalog, 0) == 3);
	CHECK(has_slot_for_creature(match, catalog, 0));
	CHECK(can_cast_card(match, catalog, 0, 0));
}

TEST_CASE(
	"same-name tokens stack into 1 slot, bypass cap when stack exists, and never enter graveyard")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.config.max_creature_slots = 4;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	add_perm(match, 0, "island");
	add_perm(match, 0, "island");
	add_perm(match, 0, "red_unused_check"); // harmless unknown ignored by slot count
	match.battlefield.pop_back();

	// 3 non-token creatures occupy 3 slots.
	add_perm(match, 0, "bear");
	add_perm(match, 0, "bear");
	add_perm(match, 0, "bear");
	CHECK(occupied_creature_slots(match, catalog, 0) == 3);

	// Casting muster creates 2 Soldier tokens -> occupies 1 slot (4/4 total).
	match.players[0].hand = {"muster", "muster", "instant_spirits"};
	REQUIRE(cast_spell(match, catalog, 0, 0));
	pass_both(match, catalog);
	CHECK(occupied_creature_slots(match, catalog, 0) == 4);
	CHECK(has_token_stack(match, catalog, 0, "tok_soldier"));
	CHECK_FALSE(has_token_stack(match, catalog, 0, "tok_spirit"));

	// Casting a SECOND muster is allowed at 4/4 because Soldiers already have a stack!
	CHECK(has_slot_for_token(match, catalog, 0, "tok_soldier"));
	CHECK(can_cast_card(match, catalog, 0, 0));
	REQUIRE(cast_spell(match, catalog, 0, 0));
	pass_both(match, catalog);
	CHECK(occupied_creature_slots(match, catalog, 0) == 4);

	int soldier_count = 0;
	for (const Permanent& p : match.battlefield)
	{
		if (p.controller == 0 && p.is_token && p.card_id == "tok_soldier")
			++soldier_count;
	}
	CHECK(soldier_count == 4);

	// Casting a DIFFERENT token type (Spirits) is blocked at 4/4.
	CHECK_FALSE(has_slot_for_token(match, catalog, 0, "tok_spirit"));
	CHECK_FALSE(can_cast_card(match, catalog, 0, 0));

	// Token dying triggers when_dies and NEVER enters graveyard.
	MatchState m2;
	m2.phase = Phase::main_1;
	m2.active_player = 0;
	m2.priority_player = 0;
	add_perm(m2, 0, "mountain");
	add_perm(m2, 0, "mountain");
	m2.players[0].hand = {"spark_swarm"};
	REQUIRE(cast_spell(m2, catalog, 0, 0));
	pass_both(m2, catalog);
	const std::size_t gy_after_cast = m2.players[0].graveyard.size();
	REQUIRE(gy_after_cast == 1); // spark_swarm sorcery only

	int ping_id = -1;
	for (const Permanent& p : m2.battlefield)
	{
		if (p.is_token && p.card_id == "tok_ping")
		{
			ping_id = p.instance_id;
			break;
		}
	}
	REQUIRE(ping_id > 0);
	find_permanent(m2, ping_id)->damage = 1;
	check_state_based_actions(m2, catalog);
	CHECK(find_permanent(m2, ping_id) == nullptr);
	CHECK(m2.players[0].graveyard.size() == gy_after_cast); // Token vanished!
	REQUIRE(needs_trigger_target(m2));
	REQUIRE(choose_trigger_target(m2, catalog, 0, Target{TargetKind::player, 1}));
	pass_both(m2, catalog);
	CHECK(m2.players[1].life == 19);
}

TEST_CASE("v1.2-v1.4 enum parsing, formatting, and land color helpers")
{
	CHECK(to_string(CardType::artifact) == "artifact");
	CHECK(to_string(CardType::enchantment) == "enchantment");
	CHECK(parse_card_type("artifact") == CardType::artifact);
	CHECK(parse_card_type("enchantment") == CardType::enchantment);

	CHECK(to_string(Keyword::trample) == "trample");
	CHECK(to_string(Keyword::lifelink) == "lifelink");
	CHECK(to_string(Keyword::reach) == "reach");
	CHECK(parse_keyword("trample") == Keyword::trample);
	CHECK(parse_keyword("lifelink") == Keyword::lifelink);
	CHECK(parse_keyword("reach") == Keyword::reach);

	CHECK(to_string(TriggerEvent::when_attacks) == "when_attacks");
	CHECK(parse_trigger_event("when_attacks") == TriggerEvent::when_attacks);

	CHECK(to_string(EffectKind::exile_creature) == "exile_creature");
	CHECK(to_string(EffectKind::counter_spell) == "counter_spell");
	CHECK(parse_effect_kind("exile_creature") == EffectKind::exile_creature);
	CHECK(parse_effect_kind("counter_spell") == EffectKind::counter_spell);
	CHECK(effect_requires_target(EffectKind::exile_creature));
	CHECK(effect_requires_target(EffectKind::counter_spell));

	const CardCatalog catalog = make_test_catalog();
	CHECK(card_produces_color(catalog.require("plains"), ManaColor::white));
	CHECK_FALSE(card_produces_color(catalog.require("plains"), ManaColor::blue));
	CHECK(card_mana_colors(catalog.require("dual_wu")).size() == 2);
	CHECK(card_produces_color(catalog.require("dual_wu"), ManaColor::white));
	CHECK(card_produces_color(catalog.require("dual_wu"), ManaColor::blue));
	CHECK_FALSE(card_produces_color(catalog.require("dual_wu"), ManaColor::red));
}

TEST_CASE("v2.5 card enum parsing and formatting")
{
	CHECK(to_string(Keyword::double_strike) == "double_strike");
	CHECK(to_string(Keyword::prowess) == "prowess");
	CHECK(to_string(Keyword::cant_attack) == "cant_attack");
	CHECK(to_string(Keyword::cant_block) == "cant_block");
	CHECK(parse_keyword("double_strike") == Keyword::double_strike);
	CHECK(parse_keyword("prowess") == Keyword::prowess);
	CHECK(parse_keyword("cant_attack") == Keyword::cant_attack);
	CHECK(parse_keyword("cant_block") == Keyword::cant_block);

	CHECK(to_string(TriggerEvent::when_deals_combat_damage) == "when_deals_combat_damage");
	CHECK(to_string(TriggerEvent::at_upkeep) == "at_upkeep");
	CHECK(to_string(TriggerEvent::at_end_step) == "at_end_step");
	CHECK(to_string(TriggerEvent::when_cast_noncreature) == "when_cast_noncreature");
	CHECK(to_string(TriggerEvent::when_gains_life) == "when_gains_life");
	CHECK(to_string(TriggerEvent::when_any_creature_dies) == "when_any_creature_dies");
	CHECK(parse_trigger_event("when_deals_combat_damage") ==
		  TriggerEvent::when_deals_combat_damage);
	CHECK(parse_trigger_event("at_upkeep") == TriggerEvent::at_upkeep);
	CHECK(parse_trigger_event("at_end_step") == TriggerEvent::at_end_step);
	CHECK(parse_trigger_event("when_cast_noncreature") == TriggerEvent::when_cast_noncreature);
	CHECK(parse_trigger_event("when_gains_life") == TriggerEvent::when_gains_life);
	CHECK(parse_trigger_event("when_any_creature_dies") == TriggerEvent::when_any_creature_dies);

	CHECK(to_string(EffectKind::fight) == "fight");
	CHECK(to_string(EffectKind::opponent_sacrifices) == "opponent_sacrifices");
	CHECK(to_string(EffectKind::drain_life) == "drain_life");
	CHECK(to_string(EffectKind::fetch_basic_land) == "fetch_basic_land");
	CHECK(parse_effect_kind("fight") == EffectKind::fight);
	CHECK(parse_effect_kind("opponent_sacrifices") == EffectKind::opponent_sacrifices);
	CHECK(parse_effect_kind("drain_life") == EffectKind::drain_life);
	CHECK(parse_effect_kind("fetch_basic_land") == EffectKind::fetch_basic_land);

	CHECK(effect_requires_target(EffectKind::fight));
	CHECK_FALSE(effect_requires_target(EffectKind::opponent_sacrifices));
	CHECK_FALSE(effect_requires_target(EffectKind::drain_life));
	CHECK_FALSE(effect_requires_target(EffectKind::fetch_basic_land));
}

TEST_CASE("v2.5 create_puzzle_match preserves exact board, hand, ordered library, and attachments")
{
	const CardCatalog catalog = make_test_catalog();
	PuzzleSpec spec;
	spec.starting_phase = Phase::main_1;
	spec.active_player = 0;
	spec.turn_number = 5;
	spec.player.life = 4;
	spec.player.hand = {"bolt"};
	spec.player.graveyard = {"bear"};
	spec.player.library = {"plains", "mountain"}; // mountain is top
	spec.player.battlefield.push_back(
		PuzzlePermanentSpec{"guard", false, false, false, 2, 1, {"wings"}});
	spec.opponent.life = 3;
	spec.opponent.battlefield.push_back(PuzzlePermanentSpec{"giant", true, false, false, 0, 0, {}});

	const MatchState m = create_puzzle_match(spec);
	CHECK(m.turn_number == 5);
	CHECK(m.phase == Phase::main_1);
	CHECK(m.players[0].life == 4);
	CHECK(m.players[1].life == 3);
	CHECK(m.players[0].hand == std::vector<std::string>{"bolt"});
	CHECK(m.players[0].library.back() == "mountain");
	REQUIRE(m.battlefield.size() == 3);
	CHECK(m.battlefield[0].card_id == "guard");
	CHECK(m.battlefield[0].plus_one_counters == 2);
	CHECK(m.battlefield[0].damage == 1);
	CHECK(m.battlefield[1].card_id == "wings");
	CHECK(m.battlefield[1].attached_to == m.battlefield[0].instance_id);
	CHECK(effective_keywords(m, m.battlefield[0], catalog).has(Keyword::flying));
	CHECK(m.battlefield[2].card_id == "giant");
	CHECK(m.battlefield[2].tapped);
}

TEST_CASE("v3.0 enum string round-trips")
{
	CHECK(to_string(AdditionalCostKind::none) == "none");
	CHECK(to_string(AdditionalCostKind::sacrifice_creature) == "sacrifice_creature");
	CHECK(to_string(AdditionalCostKind::discard_card) == "discard_card");
	CHECK(parse_additional_cost_kind("none") == AdditionalCostKind::none);
	CHECK(parse_additional_cost_kind("sacrifice_creature") ==
		  AdditionalCostKind::sacrifice_creature);
	CHECK(parse_additional_cost_kind("discard_card") == AdditionalCostKind::discard_card);
	CHECK_THROWS_AS(parse_additional_cost_kind("bad"), std::invalid_argument);

	CHECK(to_string(DuelModifier::none) == "none");
	CHECK(to_string(DuelModifier::pauper) == "pauper");
	CHECK(to_string(DuelModifier::singleton) == "singleton");
	CHECK(to_string(DuelModifier::turbo_mana) == "turbo_mana");
	CHECK(to_string(DuelModifier::fast_start) == "fast_start");
	CHECK(to_string(DuelModifier::emblem_power) == "emblem_power");
	CHECK(to_string(DuelModifier::emblem_draw) == "emblem_draw");
	CHECK(parse_duel_modifier("turbo_mana") == DuelModifier::turbo_mana);
	CHECK(parse_duel_modifier("emblem_power") == DuelModifier::emblem_power);
	CHECK(parse_duel_modifier("emblem_draw") == DuelModifier::emblem_draw);
	CHECK(parse_duel_modifier("") == DuelModifier::none);
	CHECK_THROWS_AS(parse_duel_modifier("unknown_mod"), std::invalid_argument);
}

TEST_CASE("wave1d: PhaseStopMask, AutoPassMode, upkeep/combat windows, and cycle_card priority")
{
	CardCatalog catalog = make_test_catalog();

	CardDef cycler = make_creature("cycler_bear", "Cycler", "3G", 3, 3);
	cycler.cycling_cost = parse_mana_cost("1");
	catalog.add(cycler);

	SUBCASE("PhaseStopMask bit manipulation and command recording")
	{
		PhaseStopMask mask;
		CHECK_FALSE(mask.has_stop(Phase::upkeep, true));
		mask.set_stop(Phase::upkeep, true, true);
		CHECK(mask.has_stop(Phase::upkeep, true));
		CHECK_FALSE(mask.has_stop(Phase::upkeep, false));
		mask.toggle_stop(Phase::upkeep, true);
		CHECK_FALSE(mask.has_stop(Phase::upkeep, true));
		mask.set_stop(Phase::combat_attackers, false, true);
		mask.clear();
		CHECK_FALSE(mask.has_stop(Phase::combat_attackers, false));

		MatchState m;
		set_phase_stop(m, 1, Phase::upkeep, false, true);
		CHECK(has_phase_stop(m, 1, Phase::upkeep));
		CHECK_FALSE(has_phase_stop(m, 0, Phase::upkeep));
		m.active_player = 0;
		CHECK(any_phase_stop_armed(m, Phase::upkeep));
		toggle_phase_stop(m, 1, Phase::upkeep, false);
		CHECK_FALSE(any_phase_stop_armed(m, Phase::upkeep));
		CHECK(m.command_log.size() == 2);
	}

	SUBCASE("hold_priority_once and pass_to_end govern should_auto_pass and auto-reset")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"bolt"};
		add_perm(m, 0, "mountain");
		m.players[0].library = {"plains"};
		m.players[1].library = {"plains"};

		CHECK(has_any_legal_priority_action(m, catalog, 0));
		CHECK_FALSE(should_auto_pass(m, catalog, 0, false));

		// Empty hand: smart_auto auto-passes, hold_priority_once stops auto-pass and resets on
		// pass.
		m.players[0].hand.clear();
		CHECK(should_auto_pass(m, catalog, 0, false));
		set_auto_pass_mode(m, 0, AutoPassMode::hold_priority_once);
		CHECK_FALSE(should_auto_pass(m, catalog, 0, false));
		REQUIRE(pass_priority(m, catalog, 0));
		CHECK(m.player_controls[0].auto_pass_mode == AutoPassMode::smart_auto);

		// pass_to_end skips player's priority even with legal action, except vs opponent stack
		// item.
		m.priority_player = 0;
		m.consecutive_passes = 0;
		m.players[0].hand = {"bolt"};
		set_auto_pass_mode(m, 0, AutoPassMode::pass_to_end);
		CHECK(should_auto_pass(m, catalog, 0, false));

		StackItem opp_item;
		opp_item.stack_id = m.next_stack_id++;
		opp_item.card_id = "bolt";
		opp_item.controller = 1;
		opp_item.kind = StackItemKind::spell;
		opp_item.target = Target{TargetKind::player, 0};
		m.stack.push_back(opp_item);
		CHECK_FALSE(should_auto_pass(m, catalog, 0, false));
		m.stack.clear();

		// Entering Phase::end clears pass_to_end back to smart_auto.
		pass_both(m, catalog); // main_1 -> main_2
		REQUIRE(m.phase == Phase::main_2);
		pass_both(m, catalog); // main_2 -> end
		REQUIRE(m.phase == Phase::end);
		CHECK(m.player_controls[0].auto_pass_mode == AutoPassMode::smart_auto);
	}

	SUBCASE("explicit upkeep stop pauses turn transition; no stop skips upkeep")
	{
		MatchState no_stop;
		no_stop.phase = Phase::end;
		no_stop.active_player = 0;
		no_stop.priority_player = 0;
		no_stop.players[0].library = {"plains", "plains"};
		no_stop.players[1].library = {"plains", "plains"};
		pass_both(no_stop, catalog);
		CHECK(no_stop.turn_number == 2);
		CHECK(no_stop.phase == Phase::main_1);

		MatchState with_stop;
		with_stop.phase = Phase::end;
		with_stop.active_player = 0;
		with_stop.priority_player = 0;
		with_stop.players[0].library = {"plains", "plains"};
		with_stop.players[1].library = {"plains", "plains"};
		set_phase_stop(with_stop, 1, Phase::upkeep, true, true);
		pass_both(with_stop, catalog);
		CHECK(with_stop.turn_number == 2);
		CHECK(with_stop.phase == Phase::upkeep);
		CHECK(with_stop.priority_player == 1);
		pass_both(with_stop, catalog);
		CHECK(with_stop.phase == Phase::main_1);
	}

	SUBCASE("post-attackers window and cycle_card priority parity")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "bear");
		add_perm(m, 1, "plains");
		m.players[1].hand = {"cycler_bear"};
		m.players[1].library = {"island"};

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{atk}));
		CHECK(m.priority_player == 0);
		REQUIRE(pass_priority(m, catalog, 0));
		CHECK(m.priority_player == 1);
		CHECK(has_any_legal_priority_action(m, catalog, 1));
		CHECK(can_cycle_card(m, catalog, 1, 0));
		CHECK_FALSE(can_cycle_card(m, catalog, 0, 0));

		// Cycling works at instant speed during combat priority, resets consecutive_passes, keeps
		// priority.
		REQUIRE(cycle_card(m, catalog, 1, 0));
		CHECK(m.consecutive_passes == 0);
		CHECK(m.priority_player == 1);
		CHECK(m.players[1].hand == std::vector<std::string>{"island"});
		CHECK(m.players[1].graveyard == std::vector<std::string>{"cycler_bear"});
		CHECK(m.stats.total_cyclings[1] == 1);
		CHECK_FALSE(has_any_legal_priority_action(m, catalog, 1));
	}
}

TEST_CASE("wave1d: hidden-info-safe pre-commit undo and strict invalidation")
{
	CardCatalog catalog = make_test_catalog();

	CardDef mana_elf = make_creature("mana_elf", "Mana Elf", "G", 1, 1);
	ActivatedAbilityDef tap_g;
	tap_g.label = "Add G";
	tap_g.tap = true;
	tap_g.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green}};
	mana_elf.activated_abilities.push_back(tap_g);
	catalog.add(mana_elf);

	CardDef sac_mana = make_creature("sac_mana", "Sac Lotus", "0", 0, 1);
	ActivatedAbilityDef sac_r;
	sac_r.label = "Sac for R";
	sac_r.sacrifice_self = true;
	sac_r.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red}};
	sac_mana.activated_abilities.push_back(sac_r);
	catalog.add(sac_mana);

	CardDef lf_watch = make_creature("lf_ping_u", "LF Watcher", "1G", 1, 1);
	lf_watch.triggers.push_back(
		TriggerDef{TriggerEvent::when_land_enters,
				   {SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
	catalog.add(lf_watch);

	CardDef filter_art;
	filter_art.id = "filter_art";
	filter_art.name = "Mana Filter";
	filter_art.cost = parse_mana_cost("1");
	filter_art.type = CardType::artifact;
	ActivatedAbilityDef filt;
	filt.label = "Filter to U";
	filt.mana_cost = parse_mana_cost("W");
	filt.tap = true;
	filt.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::blue}};
	filter_art.activated_abilities.push_back(filt);
	catalog.add(filter_art);

	SUBCASE("play_land, tap_land_for_mana, and non-sacrificing pure mana ability undo cleanly")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"forest", "bear"};
		const int elf_id = add_perm(m, 0, "mana_elf");
		const int filt_id = add_perm(m, 0, "filter_art");
		const int plains_id = add_perm(m, 0, "plains");

		REQUIRE(play_land(m, catalog, 0, 0, catalog.require("forest")));
		const int forest_id = find_perm_id_by_card(m, "forest", 0);
		REQUIRE(forest_id > 0);
		CHECK(can_undo_safely(m, 0));
		CHECK(next_undo_action_kind(m, 0) == UndoActionKind::play_land);
		// undo_last_land_tap must not pop a play_land entry.
		CHECK_FALSE(undo_last_land_tap(m, catalog, 0));

		REQUIRE(tap_land_for_mana(m, catalog, 0, forest_id));
		REQUIRE(activate_ability(m, catalog, 0, elf_id, 0));
		REQUIRE(activate_ability(m, catalog, 0, filt_id, 0)); // auto-taps plains
		CHECK(m.player_controls[0].manual_mana_taps.size() == 3);
		CHECK(find_permanent(m, plains_id)->tapped);
		CHECK(next_undo_action_kind(m, 0) == UndoActionKind::mana_ability);

		// Undo filter ability -> restores plains and mana pool (preserving earlier G mana).
		REQUIRE(undo_last_action(m, catalog, 0));
		CHECK_FALSE(find_permanent(m, filt_id)->tapped);
		CHECK_FALSE(find_permanent(m, plains_id)->tapped);
		CHECK(m.players[0].mana_pool.colored[color_index(ManaColor::blue)] == 0);
		CHECK(m.players[0].mana_pool.colored[color_index(ManaColor::green)] == 2);
		CHECK(m.player_controls[0].manual_mana_taps.size() == 2);

		// undo_all_manual_land_taps unwinds both elf mana ability and forest tap, leaving
		// play_land.
		undo_all_manual_land_taps(m, catalog, 0);
		CHECK_FALSE(find_permanent(m, elf_id)->tapped);
		CHECK_FALSE(find_permanent(m, forest_id)->tapped);
		CHECK(m.players[0].mana_pool.total() == 0);
		CHECK(m.player_controls[0].manual_mana_taps.empty());
		CHECK(next_undo_action_kind(m, 0) == UndoActionKind::play_land);

		// Undo play_land restores exact hand position and lands_played_this_turn.
		REQUIRE(undo_last_action(m, catalog, 0));
		CHECK(m.players[0].hand == std::vector<std::string>{"forest", "bear"});
		CHECK(m.players[0].lands_played_this_turn == 0);
		CHECK(find_permanent(m, forest_id) == nullptr);
		CHECK_FALSE(can_undo_safely(m, 0));
	}

	SUBCASE(
		"sacrifice mana ability, landfall trigger, RNG change, and priority pass invalidate undo")
	{
		MatchState m_sac;
		m_sac.phase = Phase::main_1;
		m_sac.active_player = 0;
		m_sac.priority_player = 0;
		const int lot_id = add_perm(m_sac, 0, "sac_mana");
		REQUIRE(activate_ability(m_sac, catalog, 0, lot_id, 0));
		CHECK_FALSE(can_undo_safely(m_sac, 0));
		CHECK_FALSE(undo_last_action(m_sac, catalog, 0));

		MatchState m_lf;
		m_lf.phase = Phase::main_1;
		m_lf.active_player = 0;
		m_lf.priority_player = 0;
		add_perm(m_lf, 0, "lf_ping_u");
		m_lf.players[0].hand = {"forest"};
		REQUIRE(play_land(m_lf, catalog, 0, 0, catalog.require("forest")));
		CHECK_FALSE(can_undo_safely(m_lf, 0));

		MatchState m_rng;
		m_rng.phase = Phase::main_1;
		m_rng.active_player = 0;
		m_rng.priority_player = 0;
		m_rng.rng_state = 42;
		const int f_id = add_perm(m_rng, 0, "forest");
		REQUIRE(tap_land_for_mana(m_rng, catalog, 0, f_id));
		REQUIRE(can_undo_safely(m_rng, 0));
		m_rng.rng_state = 43; // simulate hidden-info shuffle / RNG mutation
		CHECK_FALSE(can_undo_safely(m_rng, 0));
		CHECK_FALSE(undo_last_action(m_rng, catalog, 0));

		m_rng.rng_state = 42;
		REQUIRE(can_undo_safely(m_rng, 0));
		REQUIRE(pass_priority(m_rng, catalog, 0));
		CHECK_FALSE(can_undo_safely(m_rng, 0));
	}

	SUBCASE("clear_all_undo_state clears manual_tapped_lands so legacy fallback cannot fire")
	{
		MatchState m_legacy;
		m_legacy.phase = Phase::main_1;
		m_legacy.active_player = 0;
		m_legacy.priority_player = 0;
		m_legacy.rng_state = 7;
		const int tap_forest_id = add_perm(m_legacy, 0, "forest");
		add_perm(m_legacy, 0, "lf_ping_u");
		m_legacy.players[0].hand = {"forest"};

		REQUIRE(tap_land_for_mana(m_legacy, catalog, 0, tap_forest_id));
		REQUIRE(m_legacy.player_controls[0].manual_tapped_lands.size() == 1);
		REQUIRE(m_legacy.player_controls[0].manual_tapped_colors.size() == 1);
		REQUIRE(m_legacy.player_controls[0].manual_mana_taps.size() == 1);
		REQUIRE(m_legacy.player_controls[0].undo_stack.size() == 1);

		// Playing a land that triggers landfall calls clear_all_undo_state() without
		// directly calling clear_manual_mana_taps().
		REQUIRE(play_land(m_legacy, catalog, 0, 0, catalog.require("forest")));
		CHECK(m_legacy.player_controls[0].undo_stack.empty());
		CHECK(m_legacy.player_controls[0].manual_tapped_lands.empty());
		CHECK(m_legacy.player_controls[0].manual_tapped_colors.empty());
		CHECK(m_legacy.player_controls[0].manual_mana_taps.empty());
		CHECK_FALSE(can_undo_safely(m_legacy, 0));
		CHECK_FALSE(undo_last_land_tap(m_legacy, catalog, 0));
		CHECK(find_permanent(m_legacy, tap_forest_id)->tapped);
		CHECK(m_legacy.players[0].mana_pool.colored[color_index(ManaColor::green)] == 1);
	}
}

TEST_CASE("wave1b: compute_open_mana handles lands, dorks, rocks, Treasures, exclusions, and "
		  "leaves auto-tap land-only")
{
	CardCatalog catalog = make_test_catalog();

	CardDef mana_dork = make_creature("mana_dork", "Leaf Tender", "G", 0, 1);
	ActivatedAbilityDef dork_ab;
	dork_ab.label = "Add G";
	dork_ab.tap = true;
	dork_ab.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green}};
	mana_dork.activated_abilities.push_back(dork_ab);
	catalog.add(mana_dork);

	CardDef hasty_dork = make_creature("hasty_dork", "Swift Tender", "G", 1, 1, {Keyword::haste});
	hasty_dork.activated_abilities.push_back(dork_ab);
	catalog.add(hasty_dork);

	CardDef mana_rock;
	mana_rock.id = "mana_rock";
	mana_rock.name = "Brass Signet";
	mana_rock.cost = parse_mana_cost("2");
	mana_rock.type = CardType::artifact;
	ActivatedAbilityDef rock_ab;
	rock_ab.label = "Add 2";
	rock_ab.tap = true;
	rock_ab.effects = {SpellEffect{EffectKind::add_mana, 2, 0, 0, EffectTarget::default_target}};
	mana_rock.activated_abilities.push_back(rock_ab);
	catalog.add(mana_rock);

	CardDef treasure;
	treasure.id = "treasure_tok";
	treasure.name = "Treasure";
	treasure.type = CardType::artifact;
	treasure.is_token = true;
	ActivatedAbilityDef tr_red;
	tr_red.label = "Sac for R";
	tr_red.tap = true;
	tr_red.sacrifice_self = true;
	tr_red.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red}};
	ActivatedAbilityDef tr_white = tr_red;
	tr_white.label = "Sac for W";
	if (tr_white.effects.empty())
		tr_white.effects.emplace_back();
	tr_white.effects[0].mana_color = ManaColor::white;
	treasure.activated_abilities = {tr_red, tr_white};
	catalog.add(treasure);

	CardDef excluded_rock;
	excluded_rock.id = "excl_rock";
	excluded_rock.name = "Filtered Relic";
	excluded_rock.cost = parse_mana_cost("1");
	excluded_rock.type = CardType::artifact;
	ActivatedAbilityDef once_ab;
	once_ab.label = "Once U";
	once_ab.once_per_turn = true;
	once_ab.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::blue}};
	ActivatedAbilityDef costed_ab;
	costed_ab.label = "Filter BB";
	costed_ab.mana_cost = parse_mana_cost("1");
	costed_ab.effects = {SpellEffect{
		EffectKind::add_mana, 2, 0, 0, EffectTarget::default_target, {}, ManaColor::black}};
	ActivatedAbilityDef sorc_ab;
	sorc_ab.label = "Sorcery W";
	sorc_ab.sorcery_speed = true;
	sorc_ab.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::white}};
	excluded_rock.activated_abilities = {once_ab, costed_ab, sorc_ab};
	catalog.add(excluded_rock);

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	m.players[0].mana_pool.add(ManaColor::blue, 1);

	add_perm(m, 0, "forest");			// +1 land (G)
	add_perm(m, 0, "mana_dork", true);	// summoning-sick -> excluded
	add_perm(m, 0, "hasty_dork", true); // haste -> +1 non-land (G)
	const int tapped_dork = add_perm(m, 0, "mana_dork", false);
	find_permanent(m, tapped_dork)->tapped = true; // tapped -> excluded
	const int rock_id =
		add_perm(m, 0, "mana_rock", true); // artifact ignores sickness -> +2 colorless
	const int tr_id =
		add_perm(m, 0, "treasure_tok", true); // merged mutually exclusive -> +1 (R/W, sac)
	const int excl_id = add_perm(m, 0, "excl_rock", false);
	find_permanent(m, excl_id)->activated_mask_this_turn =
		1u; // once_ab spent; costed_ab excluded; sorc_ab active in main_1

	const OpenManaSummary sum = compute_open_mana(m, catalog, 0);
	CHECK(sum.pool_mana == 1);
	CHECK(sum.land_mana == 1);
	CHECK(sum.non_land_mana == 5); // hasty_dork(1) + rock(2) + treasure(1) + sorc_ab(1)
	CHECK(sum.total_mana == 7);
	CHECK(sum.colored_sources[color_index(ManaColor::green)] == 2); // forest + hasty_dork
	CHECK(sum.colored_sources[color_index(ManaColor::red)] == 1);	// treasure (not double-counted)
	CHECK(sum.colored_sources[color_index(ManaColor::white)] == 2); // treasure + sorc_ab
	CHECK(sum.colored_sources[color_index(ManaColor::blue)] ==
		  0); // once_ab spent; pool mana is not a battlefield source
	CHECK(sum.colored_sources[color_index(ManaColor::black)] == 0); // costed_ab excluded
	CHECK(sum.colorless_sources == 2);

	bool found_rock = false;
	bool found_treasure = false;
	for (const OpenManaProducer& prod : sum.producers)
	{
		if (prod.permanent_id == rock_id)
		{
			found_rock = true;
			CHECK_FALSE(prod.is_land);
			CHECK(prod.is_ability);
			CHECK_FALSE(prod.requires_sacrifice);
			CHECK(prod.amount == 2);
			CHECK(prod.colorless_amount == 2);
		}
		if (prod.permanent_id == tr_id)
		{
			CHECK_FALSE(found_treasure); // exactly one merged producer entry
			found_treasure = true;
			CHECK_FALSE(prod.is_land);
			CHECK(prod.is_ability);
			CHECK(prod.requires_sacrifice);
			CHECK(prod.amount == 1);
			CHECK(prod.colors.size() == 2);
		}
	}
	CHECK(found_rock);
	CHECK(found_treasure);

	// Outside main empty-stack window, sorcery-speed mana ability is excluded.
	m.phase = Phase::combat_attackers;
	const OpenManaSummary combat_sum = compute_open_mana(m, catalog, 0);
	CHECK(combat_sum.non_land_mana == 4);
	CHECK(combat_sum.colored_sources[color_index(ManaColor::white)] == 1);

	// Invalid player returns empty summary.
	const OpenManaSummary invalid_sum = compute_open_mana(m, catalog, 2);
	CHECK(invalid_sum.total_mana == 0);
	CHECK(invalid_sum.producers.empty());

	// plan_auto_tap remains land-only (does not auto-tap dorks/rocks or sacrifice Treasures).
	m.phase = Phase::main_1;
	m.players[0].mana_pool = {};
	CHECK_FALSE(plan_auto_tap(m, catalog, 0, parse_mana_cost("1G")).has_value());
	CHECK_FALSE(compute_mana_shortfall(m, catalog, 0, parse_mana_cost("1G")).affordable);
}

TEST_CASE("wave1b: check_match_invariants extensions and apply_command false returns")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("check_match_invariants catches unknown catalog card IDs across zones")
	{
		std::string err;

		MatchState bad_lib;
		bad_lib.players[0].library = {"missing_card"};
		CHECK_FALSE(check_match_invariants(bad_lib, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_hand;
		bad_hand.players[0].hand = {"missing_card"};
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_hand, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_gy;
		bad_gy.players[0].graveyard = {"missing_card"};
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_gy, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_exile;
		bad_exile.players[0].exile = {"missing_card"};
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_exile, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_bf;
		add_perm(bad_bf, 0, "missing_card");
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_bf, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_stack;
		StackItem si;
		si.stack_id = bad_stack.next_stack_id++;
		si.card_id = "missing_card";
		bad_stack.stack.push_back(si);
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_stack, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_stack_tgt;
		StackItem si2;
		si2.stack_id = bad_stack_tgt.next_stack_id++;
		si2.card_id = "bolt";
		si2.target_card_id = "missing_card";
		bad_stack_tgt.stack.push_back(si2);
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_stack_tgt, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_trig;
		PendingTrigger pt;
		pt.controller = 0;
		pt.source_card_id = "missing_card";
		bad_trig.pending_triggers.push_back(pt);
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_trig, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_scry;
		bad_scry.set_pending_choice(PendingScry{0, {"missing_card"}, {}, {}, {}, 0, "", ""});
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_scry, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_scry_after;
		bad_scry_after.set_pending_choice(
			PendingScry{0, {"plains"}, {}, {}, {}, 0, "", "missing_card"});
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_scry_after, catalog, &err));
		CHECK_FALSE(err.empty());
	}

	SUBCASE("check_match_invariants catches slot cap violations and bad equipment controller")
	{
		std::string err;

		MatchState over_creatures;
		over_creatures.config.max_creature_slots = 1;
		add_perm(over_creatures, 0, "bear");
		add_perm(over_creatures, 0, "bear");
		CHECK_FALSE(check_match_invariants(over_creatures, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState over_supports;
		over_supports.config.max_support_slots = 1;
		add_perm(over_supports, 0, "totem");
		add_perm(over_supports, 0, "banner");
		err.clear();
		CHECK_FALSE(check_match_invariants(over_supports, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_equip_ctrl;
		const int blade_id = add_perm(bad_equip_ctrl, 0, "blade");
		const int opp_bear = add_perm(bad_equip_ctrl, 1, "bear");
		find_permanent(bad_equip_ctrl, blade_id)->attached_to = opp_bear;
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_equip_ctrl, catalog, &err));
		CHECK_FALSE(err.empty());

		// Same equipment attached to friendly creature passes invariants.
		const int own_bear = add_perm(bad_equip_ctrl, 0, "bear");
		find_permanent(bad_equip_ctrl, blade_id)->attached_to = own_bear;
		CHECK(check_match_invariants(bad_equip_ctrl, catalog, &err));
	}

	SUBCASE("check_match_invariants validates undo_stack entries")
	{
		MatchState valid;
		valid.phase = Phase::main_1;
		valid.active_player = 0;
		valid.priority_player = 0;
		valid.players[0].hand = {"forest"};
		REQUIRE(play_land(valid, catalog, 0, 0, catalog.require("forest")));
		std::string err;
		REQUIRE(check_match_invariants(valid, catalog, &err));

		// Invalid kind
		MatchState bad_kind = valid;
		bad_kind.player_controls[0].undo_stack[0].kind = static_cast<UndoActionKind>(99);
		CHECK_FALSE(check_match_invariants(bad_kind, catalog, &err));

		// Out-of-bounds permanent_id
		MatchState bad_pid = valid;
		bad_pid.player_controls[0].undo_stack[0].permanent_id = 0;
		CHECK_FALSE(check_match_invariants(bad_pid, catalog, &err));

		// Invalid turn_number / consecutive passes
		MatchState bad_turn = valid;
		bad_turn.player_controls[0].undo_stack[0].turn_number = 0;
		CHECK_FALSE(check_match_invariants(bad_turn, catalog, &err));

		MatchState bad_passes = valid;
		bad_passes.player_controls[0].undo_stack[0].prev_consecutive_passes = 3;
		CHECK_FALSE(check_match_invariants(bad_passes, catalog, &err));

		// Negative mana fields
		MatchState bad_pool = valid;
		bad_pool.player_controls[0].undo_stack[0].prev_mana_pool.colorless = -1;
		CHECK_FALSE(check_match_invariants(bad_pool, catalog, &err));

		// Unknown card_id in undo entry
		MatchState bad_card = valid;
		bad_card.player_controls[0].undo_stack[0].card_id = "missing_card";
		CHECK_FALSE(check_match_invariants(bad_card, catalog, &err));

		// Invalid play_land fields
		MatchState bad_play_land = valid;
		bad_play_land.player_controls[0].undo_stack[0].ability_index = 0;
		CHECK_FALSE(check_match_invariants(bad_play_land, catalog, &err));

		// Invalid tap_land fields
		MatchState bad_tap = valid;
		bad_tap.player_controls[0].undo_stack[0].kind = UndoActionKind::tap_land;
		bad_tap.player_controls[0].undo_stack[0].colors_added.clear();
		CHECK_FALSE(check_match_invariants(bad_tap, catalog, &err));

		// Invalid mana_ability fields
		MatchState bad_mana_ab = valid;
		bad_mana_ab.player_controls[0].undo_stack[0].kind = UndoActionKind::mana_ability;
		bad_mana_ab.player_controls[0].undo_stack[0].ability_index = -1;
		CHECK_FALSE(check_match_invariants(bad_mana_ab, catalog, &err));

		MatchState bad_mana_ab_tap = valid;
		bad_mana_ab_tap.player_controls[0].undo_stack[0].kind = UndoActionKind::mana_ability;
		bad_mana_ab_tap.player_controls[0].undo_stack[0].ability_index = 0;
		bad_mana_ab_tap.player_controls[0].undo_stack[0].auto_tapped_perm_ids = {9999};
		CHECK_FALSE(check_match_invariants(bad_mana_ab_tap, catalog, &err));
	}

	SUBCASE("apply_command returns false cleanly for invalid undo_all_manual_land_taps, "
			"set_phase_stop, and set_auto_pass_mode")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int f1 = add_perm(m, 0, "forest");

		// undo_all_manual_land_taps with nothing tapped returns false.
		MatchCommand undo_cmd;
		undo_cmd.kind = CommandKind::undo_all_manual_land_taps;
		undo_cmd.player = 0;
		CHECK_FALSE(apply_command(m, catalog, undo_cmd));

		// After a manual tap, undo_all_manual_land_taps returns true and untaps.
		REQUIRE(tap_land_for_mana(m, catalog, 0, f1));
		CHECK(apply_command(m, catalog, undo_cmd));
		CHECK_FALSE(find_permanent(m, f1)->tapped);

		// Second call returns false again.
		CHECK_FALSE(apply_command(m, catalog, undo_cmd));

		// set_phase_stop validation.
		MatchCommand stop_cmd;
		stop_cmd.kind = CommandKind::set_phase_stop;
		stop_cmd.player = 0;
		stop_cmd.target_phase = Phase::combat_attackers;
		stop_cmd.own_turn = true;
		stop_cmd.flag = true;
		CHECK(apply_command(m, catalog, stop_cmd));

		stop_cmd.player = 2;
		CHECK_FALSE(apply_command(m, catalog, stop_cmd));

		stop_cmd.player = 0;
		stop_cmd.target_phase = static_cast<Phase>(99);
		CHECK_FALSE(apply_command(m, catalog, stop_cmd));

		// set_auto_pass_mode validation.
		MatchCommand ap_cmd;
		ap_cmd.kind = CommandKind::set_auto_pass_mode;
		ap_cmd.player = 0;
		ap_cmd.auto_pass_mode = AutoPassMode::hold_priority_once;
		CHECK(apply_command(m, catalog, ap_cmd));

		ap_cmd.player = -1;
		CHECK_FALSE(apply_command(m, catalog, ap_cmd));

		ap_cmd.player = 0;
		ap_cmd.auto_pass_mode = static_cast<AutoPassMode>(99);
		CHECK_FALSE(apply_command(m, catalog, ap_cmd));

		// Both return false once the match is over.
		m.winner = 0;
		stop_cmd.target_phase = Phase::combat_attackers;
		ap_cmd.auto_pass_mode = AutoPassMode::smart_auto;
		CHECK_FALSE(apply_command(m, catalog, stop_cmd));
		CHECK_FALSE(apply_command(m, catalog, ap_cmd));
	}
}

TEST_CASE("wave1c: SandboxConfig and create_sandbox_match with Goldfish AI")
{
	CardCatalog catalog = make_test_catalog();
	CardDef nonbasic = make_land("guild_hall", "Guild Hall", ManaColor::white);
	nonbasic.produces_colors = {ManaColor::white, ManaColor::blue};
	catalog.add(nonbasic);

	const std::vector<std::string> deck0 = {
		"mountain", "mountain",	  "mountain",	"mountain", "mountain", "runner", "runner",
		"runner",	"bear",		  "bear",		"bolt",		"bolt",		"bolt",	  "bolt",
		"bolt",		"guild_hall", "guild_hall", "forest",	"forest",	"forest",
	};
	const std::vector<std::string> deck1 = {
		"plains", "plains",	  "mountain", "mountain", "forest",	  "bear",	"bear",
		"giant",  "giant",	  "bolt",	  "bolt",	  "bolt",	  "runner", "runner",
		"plains", "mountain", "forest",	  "plains",	  "mountain", "forest",
	};

	SUBCASE("custom life, hand size, starting lands, starting player, and validation")
	{
		SandboxConfig cfg;
		cfg.deck_0 = {"guild_hall", "guild_hall", "plains", "bear", "bear", "bear", "bear", "bear"};
		cfg.deck_1 = deck1;
		cfg.seed = 42ULL;
		cfg.starting_life = 30;
		cfg.opening_hand_size = 4;
		cfg.starting_lands_0 = 2; // pulls basic plains first, then nonbasic guild_hall
		cfg.starting_lands_1 = 3;
		cfg.skip_mulligan = false;
		cfg.starting_player = 1;
		cfg.overrides.sides[1].starting_life = 14;

		MatchState m = create_sandbox_match(cfg, catalog);
		CHECK(m.phase == Phase::mulligan);
		CHECK(m.starting_player == 1);
		CHECK(m.active_player == 1);
		CHECK(m.priority_player == 1);
		CHECK(m.players[0].life == 30);
		CHECK(m.players[1].life == 14);
		CHECK(m.players[0].hand.size() == 4);
		CHECK(m.players[1].hand.size() == 4);
		int p0_lands = 0, p1_lands = 0, p0_plains = 0;
		for (const Permanent& p : m.battlefield)
		{
			if (p.controller == 0)
			{
				++p0_lands;
				if (p.card_id == "plains")
					++p0_plains;
			}
			if (p.controller == 1)
			{
				++p1_lands;
			}
		}
		CHECK(p0_lands == 2);
		CHECK(p0_plains == 1);
		CHECK(p1_lands == 3);
		CHECK(total_cards_in_match(m) == cfg.deck_0.size() + cfg.deck_1.size());
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		SandboxConfig bad = cfg;
		bad.starting_life = 0;
		CHECK_THROWS_AS(create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = cfg;
		bad.opening_hand_size = 8;
		CHECK_THROWS_AS(create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = cfg;
		bad.starting_lands_0 = -1;
		CHECK_THROWS_AS(create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = cfg;
		bad.starting_player = 2;
		CHECK_THROWS_AS(create_sandbox_match(bad, catalog), std::out_of_range);
	}

	SUBCASE("goldfish_ai keeps mulligans, casts nothing, declares 0 attackers/blockers, and passes "
			"cleanly")
	{
		SandboxConfig cfg;
		cfg.deck_0 = deck0;
		cfg.deck_1 = deck1;
		cfg.seed = 123ULL;
		cfg.starting_life = 10;
		cfg.opening_hand_size = 5;
		cfg.starting_lands_0 = 3;
		cfg.starting_lands_1 = 3;
		cfg.skip_mulligan = false;
		cfg.goldfish_ai = true;

		MatchState m = create_sandbox_match(cfg, catalog);
		REQUIRE(m.config.goldfish_mode);
		// Give player 1 a starting creature so combat_attackers and combat_blockers are exercised.
		(void)add_perm(m, 1, "bear");
		REQUIRE(step_ai(m, catalog, 0, nullptr, AiDifficulty::veteran));
		REQUIRE(step_ai(m, catalog, 1, nullptr, AiDifficulty::veteran));
		CHECK(m.players[1].mulligan_kept);
		CHECK(m.players[1].mulligans_taken == 0);

		bool saw_goldfish_attack_phase = false;
		bool saw_goldfish_block_phase = false;
		int steps = 0;
		while (!match_over(m) && steps < 300)
		{
			std::string err;
			REQUIRE_MESSAGE(check_match_invariants(m, catalog, &err), err);
			int actor = m.priority_player;
			if (m.phase == Phase::mulligan)
			{
				actor =
					(!m.players[0].mulligan_kept || m.players[0].bottom_cards_needed > 0) ? 0 : 1;
			}
			else if (const std::optional<int> cp = m.pending_choice_player(); cp.has_value())
			{
				actor = *cp;
			}
			else if (needs_attacker_declaration(m) || needs_blocker_order(m) ||
					 needs_cleanup_discard(m))
			{
				actor = m.active_player;
			}
			else if (needs_blocker_declaration(m))
			{
				actor = 1 - m.active_player;
			}
			const bool was_atk = (m.active_player == 1 && needs_attacker_declaration(m));
			const bool was_blk = (m.active_player == 0 && needs_blocker_declaration(m));
			REQUIRE(step_ai(m, catalog, actor, nullptr, AiDifficulty::veteran));
			if (was_atk)
			{
				saw_goldfish_attack_phase = true;
				// Declaring 0 attackers clears combat and advances straight to main_2.
				CHECK(m.phase == Phase::main_2);
				CHECK_FALSE(needs_attacker_declaration(m));
				CHECK(m.combat.attackers.empty());
				REQUIRE_FALSE(m.command_log.empty());
				CHECK(m.command_log.back().kind == CommandKind::declare_attackers);
				CHECK(m.command_log.back().player == 1);
				CHECK(m.command_log.back().attacker_ids.empty());
			}
			if (was_blk)
			{
				saw_goldfish_block_phase = true;
				CHECK(m.combat.blockers_declared);
				CHECK(m.combat.blocks.empty());
			}
			++steps;
		}
		CHECK(m.stats.total_spells_cast[1] == 0);
		CHECK(m.stats.total_damage_dealt[1] == 0);
		CHECK(match_over(m));
		CHECK(m.winner == 0);

		// Deterministic direct check ensuring Goldfish explicitly declares 0 attackers and 0
		// blockers even if P0 bolted the bear early.
		if (!saw_goldfish_attack_phase)
		{
			MatchState ga;
			ga.config.goldfish_mode = true;
			ga.phase = Phase::combat_attackers;
			ga.active_player = 1;
			ga.priority_player = 1;
			(void)add_perm(ga, 1, "bear");
			REQUIRE(needs_attacker_declaration(ga));
			REQUIRE(step_ai(ga, catalog, 1, nullptr, AiDifficulty::veteran));
			// Declaring 0 attackers clears combat and advances straight to main_2.
			CHECK(ga.phase == Phase::main_2);
			CHECK_FALSE(needs_attacker_declaration(ga));
			CHECK(ga.combat.attackers.empty());
			REQUIRE_FALSE(ga.command_log.empty());
			CHECK(ga.command_log.back().kind == CommandKind::declare_attackers);
			CHECK(ga.command_log.back().player == 1);
			CHECK(ga.command_log.back().attacker_ids.empty());
			saw_goldfish_attack_phase = true;
		}
		if (!saw_goldfish_block_phase)
		{
			MatchState gb;
			gb.config.goldfish_mode = true;
			gb.phase = Phase::combat_attackers;
			gb.active_player = 0;
			gb.priority_player = 0;
			const int p0_atk = add_perm(gb, 0, "bear");
			(void)add_perm(gb, 1, "bear");
			REQUIRE(declare_attackers(gb, catalog, 0, std::array<int, 1>{p0_atk}));
			pass_both(gb, catalog);
			REQUIRE(needs_blocker_declaration(gb));
			REQUIRE(step_ai(gb, catalog, 1, nullptr, AiDifficulty::veteran));
			CHECK(gb.combat.blockers_declared);
			CHECK(gb.combat.blocks.empty());
			saw_goldfish_block_phase = true;
		}
		CHECK(saw_goldfish_attack_phase);
		CHECK(saw_goldfish_block_phase);
	}
}

TEST_CASE("wave1c: PuzzleSpec v4.0 setup (survive, starting_active_player, counters, exile, "
		  "starting_stack)")
{
	CHECK(parse_puzzle_goal(to_string(PuzzleGoal::lethal)) == PuzzleGoal::lethal);
	CHECK(parse_puzzle_goal(to_string(PuzzleGoal::survive)) == PuzzleGoal::survive);
	CHECK_THROWS_AS(parse_puzzle_goal("unknown_goal"), std::invalid_argument);

	CardCatalog catalog = make_test_catalog();
	CardDef warded = make_creature("puz_warded", "Warded Guard", "1W", 2, 2);
	warded.replacements.push_back(
		ReplacementDef{ReplacementKind::prevent_next_damage, 2, true, true});
	catalog.add(warded);

	CardDef saga =
		make_spell("puz_saga", "Chronicle", "1W", CardType::enchantment, EffectKind::none);
	saga.saga_chapters.push_back(SagaChapterDef{1, "I", {SpellEffect{EffectKind::gain_life, 1}}});
	saga.saga_chapters.push_back(SagaChapterDef{2, "II", {SpellEffect{EffectKind::draw_cards, 1}}});
	catalog.add(saga);

	PuzzleSpec spec;
	spec.goal = PuzzleGoal::survive;
	spec.active_player = 0;
	spec.starting_active_player = 1;
	spec.starting_phase = Phase::main_1;
	spec.turn_number = 3;
	spec.modifiers.add(ModifierFlag::emblem_power);
	spec.overrides.sides[0].starting_life = 15;
	spec.player.life = 4;
	spec.player.exile = {"bolt"};
	spec.player.library = {"plains", "plains"};
	PuzzlePermanentSpec pperm;
	pperm.card_id = "puz_warded";
	pperm.plus_one_counters = 2;
	pperm.minus_one_counters = 1;
	pperm.shield_counters = 1;
	pperm.keyword_counters.add(Keyword::lifelink);
	pperm.stun_counters = 1;
	pperm.charge_counters = 3;
	spec.player.battlefield.push_back(pperm);
	PuzzlePermanentSpec psaga;
	psaga.card_id = "puz_saga";
	psaga.saga_lore_counters = 2;
	spec.player.battlefield.push_back(psaga);

	spec.opponent.life = 10;
	spec.opponent.exile = {"bear"};
	spec.opponent.library = {"forest", "forest"};
	spec.starting_stack.push_back(
		PuzzleStackItemSpec{"bolt", 1, Target{TargetKind::player, 0}, {}, 0, -1, true});

	// 1-arg overload leaves perm.replacements empty; 2-arg populates from catalog.
	const MatchState no_cat = create_puzzle_match(spec);
	REQUIRE(no_cat.battlefield.size() == 2);
	CHECK(no_cat.battlefield[0].replacements.empty());

	MatchState m = create_puzzle_match(spec, catalog);
	CHECK(m.active_player == 1);
	CHECK(m.priority_player == 1);
	CHECK(m.turn_number == 3);
	CHECK(m.config.has_modifier(ModifierFlag::emblem_power));
	CHECK(m.config.overrides.sides[0].starting_life == 15);
	CHECK(m.players[0].life == 4);
	CHECK(m.players[0].exile == std::vector<std::string>{"bolt"});
	CHECK(m.players[1].exile == std::vector<std::string>{"bear"});
	REQUIRE(m.battlefield.size() == 2);
	const Permanent& g = m.battlefield[0];
	CHECK(g.plus_one_counters == 2);
	CHECK(g.minus_one_counters == 1);
	CHECK(g.shield_counters == 1);
	CHECK(g.keyword_counters.has(Keyword::lifelink));
	CHECK(g.stun_counters == 1);
	CHECK(g.charge_counters == 3);
	REQUIRE(g.replacements.size() == 1);
	CHECK(g.replacements[0].kind == ReplacementKind::prevent_next_damage);
	CHECK(m.battlefield[1].saga_lore_counters == 2);
	REQUIRE(m.stack.size() == 1);
	CHECK(m.stack[0].card_id == "bolt");
	CHECK(m.stack[0].controller == 1);
	CHECK(m.stack[0].from_flashback);

	std::string err;
	CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

	// Resolving starting_stack deals 2 to player 0, and SBAs annihilate 2/+1 with 1/-1 -> 1/+1.
	pass_both(m, catalog);
	CHECK(m.players[0].life == 2);
	CHECK(m.battlefield[0].plus_one_counters == 1);
	CHECK(m.battlefield[0].minus_one_counters == 0);
	err.clear();
	CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
}

TEST_CASE("wave11b: colorless add_mana works in pure mana abilities and execute_effect (F012)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef pure_rock;
	pure_rock.id = "c_pure_rock";
	pure_rock.name = "Colorless Stone";
	pure_rock.cost = parse_mana_cost("2");
	pure_rock.type = CardType::artifact;
	ActivatedAbilityDef pure_ab;
	pure_ab.label = "Add 2 colorless";
	pure_ab.tap = true;
	if (pure_ab.effects.empty())
		pure_ab.effects.emplace_back();
	pure_ab.effects[0].kind = EffectKind::add_mana;
	pure_ab.effects[0].amount = 2;
	pure_rock.activated_abilities.push_back(pure_ab);
	catalog.add(pure_rock);

	CardDef mixed_rock;
	mixed_rock.id = "c_mixed_rock";
	mixed_rock.name = "Mending Cairn";
	mixed_rock.cost = parse_mana_cost("2");
	mixed_rock.type = CardType::artifact;
	ActivatedAbilityDef mixed_ab;
	mixed_ab.label = "Add 2 colorless and gain 1 life";
	mixed_ab.tap = true;
	SpellEffect add_two;
	add_two.kind = EffectKind::add_mana;
	add_two.amount = 2;
	SpellEffect heal_one;
	heal_one.kind = EffectKind::gain_life;
	heal_one.amount = 1;
	mixed_ab.effects = {add_two, heal_one};
	mixed_rock.activated_abilities.push_back(mixed_ab);
	catalog.add(mixed_rock);

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	const int pure_id = add_perm(m, 0, "c_pure_rock");
	const int mixed_id = add_perm(m, 0, "c_mixed_rock");

	REQUIRE(activate_ability(m, catalog, 0, pure_id, 0));
	CHECK(m.players[0].mana_pool.colorless == 2);
	REQUIRE(m.player_controls[0].manual_mana_taps.size() == 1);
	CHECK(m.player_controls[0].manual_mana_taps[0].colorless_added == 2);
	REQUIRE(m.player_controls[0].undo_stack.size() == 1);
	CHECK(m.player_controls[0].undo_stack[0].colorless_added == 2);
	REQUIRE(undo_last_land_tap(m, catalog, 0));
	CHECK(m.players[0].mana_pool.colorless == 0);
	CHECK_FALSE(find_permanent(m, pure_id)->tapped);

	REQUIRE(activate_ability(m, catalog, 0, mixed_id, 0));
	REQUIRE(m.stack.size() == 1);
	pass_both(m, catalog);
	CHECK(m.players[0].mana_pool.colorless == 2);
	CHECK(m.players[0].life == 21);
	CHECK(find_permanent(m, mixed_id)->tapped);
}

TEST_CASE("wave11b: survive puzzle skips turn_limit+1 draw and saga steps (F015)")
{
	CardCatalog catalog = make_test_catalog();
	CardDef saga =
		make_spell("surv_saga", "Watchful Saga", "1W", CardType::enchantment, EffectKind::none);
	saga.saga_chapters.push_back(SagaChapterDef{1, "I", {SpellEffect{EffectKind::gain_life, 1}}});
	saga.saga_chapters.push_back(SagaChapterDef{2, "II", {SpellEffect{EffectKind::draw_cards, 1}}});
	catalog.add(saga);

	PuzzleSpec spec;
	spec.goal = PuzzleGoal::survive;
	spec.turn_limit = 1;
	spec.starting_active_player = 1;
	spec.starting_phase = Phase::main_1;
	spec.player.life = 5;
	spec.opponent.life = 10;
	spec.player.library = {};
	PuzzlePermanentSpec psaga;
	psaga.card_id = "surv_saga";
	psaga.saga_lore_counters = 1;
	spec.player.battlefield.push_back(psaga);

	MatchState m = create_puzzle_match(spec, catalog);
	CHECK(m.config.survive_turn_limit == 1);
	for (int step = 0; step < 32 && !match_over(m) && m.turn_number <= spec.turn_limit; ++step)
	{
		REQUIRE(pass_priority(m, catalog, m.priority_player));
	}
	CHECK(m.turn_number == 2);
	CHECK_FALSE(match_over(m));
	CHECK_FALSE(m.winner.has_value());
	CHECK_FALSE(m.players[0].lost_by_empty_draw);
	CHECK(m.players[0].life == 5);
	REQUIRE(m.battlefield.size() == 1);
	CHECK(m.battlefield[0].saga_lore_counters == 1);

	// Drawing from an empty library INSIDE turn_limit still loses as normal.
	spec.turn_limit = 2;
	MatchState m2 = create_puzzle_match(spec, catalog);
	CHECK(m2.config.survive_turn_limit == 2);
	for (int step = 0; step < 32 && !match_over(m2) && m2.turn_number <= spec.turn_limit; ++step)
	{
		REQUIRE(pass_priority(m2, catalog, m2.priority_player));
	}
	CHECK(match_over(m2));
	CHECK(m2.winner == 1);
	CHECK(m2.players[0].lost_by_empty_draw);
}

TEST_CASE("wave11b: survive_turn_limit guards opponent empty library and stays 0 for lethal "
		  "puzzles (F567)")
{
	CardCatalog catalog = make_test_catalog();

	PuzzleSpec opp_empty_spec;
	opp_empty_spec.goal = PuzzleGoal::survive;
	opp_empty_spec.turn_limit = 1;
	opp_empty_spec.starting_active_player = 0;
	opp_empty_spec.starting_phase = Phase::main_1;
	opp_empty_spec.player.life = 5;
	opp_empty_spec.opponent.life = 10;
	opp_empty_spec.opponent.library = {};

	MatchState opp_empty = create_puzzle_match(opp_empty_spec, catalog);
	CHECK(opp_empty.config.survive_turn_limit == 1);
	for (int step = 0;
		 step < 32 && !match_over(opp_empty) && opp_empty.turn_number <= opp_empty_spec.turn_limit;
		 ++step)
	{
		REQUIRE(pass_priority(opp_empty, catalog, opp_empty.priority_player));
	}
	CHECK(opp_empty.turn_number == 2);
	CHECK_FALSE(match_over(opp_empty));
	CHECK_FALSE(opp_empty.winner.has_value());
	CHECK_FALSE(opp_empty.players[1].lost_by_empty_draw);
	CHECK(opp_empty.players[0].life == 5);

	PuzzleSpec lethal_spec = opp_empty_spec;
	lethal_spec.goal = PuzzleGoal::lethal;
	MatchState lethal_match = create_puzzle_match(lethal_spec, catalog);
	CHECK(lethal_match.config.survive_turn_limit == 0);
	for (int step = 0; step < 32 && !match_over(lethal_match) &&
					   lethal_match.turn_number <= lethal_spec.turn_limit;
		 ++step)
	{
		REQUIRE(pass_priority(lethal_match, catalog, lethal_match.priority_player));
	}
	CHECK(match_over(lethal_match));
	CHECK(lethal_match.winner == 0);
	CHECK(lethal_match.players[1].lost_by_empty_draw);
}

TEST_CASE("w6a: orphaned PendingSacrifice is rejected by invariants and cleared with after_effects "
		  "(F0004)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef toughness_lord = make_creature("f0004_lord", "Bastion Warden", "1W", 2, 2);
	toughness_lord.static_buffs.push_back(
		StaticBuffDef{StaticBuffScope::other_friendly_creatures, "", 0, 1});
	catalog.add(toughness_lord);

	CardDef edict_heal =
		make_spell("f0004_edict_heal", "Cull and Mend", "1B", CardType::sorcery, EffectKind::none);
	edict_heal.effects = {
		SpellEffect{EffectKind::opponent_sacrifices, 2},
		SpellEffect{EffectKind::gain_life, 3},
	};
	catalog.add(edict_heal);

	// Part 1: crafted unsatisfiable PendingSacrifice (only non-creature land) is rejected.
	MatchState orphaned;
	orphaned.phase = Phase::main_1;
	orphaned.active_player = 0;
	orphaned.priority_player = 0;
	const int opp_land_id = add_perm(orphaned, 1, "plains");
	orphaned.set_pending_choice(PendingSacrifice{1, 1});
	CHECK_FALSE(needs_forced_sacrifice(orphaned, catalog));
	CHECK_FALSE(resolve_forced_sacrifice(orphaned, catalog, 1, opp_land_id));
	std::string inv_err;
	CHECK_FALSE(check_match_invariants(orphaned, catalog, &inv_err));
	CHECK(inv_err.find("unsatisfiable") != std::string::npos);

	// Part 2: sacrificing a toughness lord kills the remaining damaged creatures via SBA;
	// PendingSacrifice must clear and resume attached after_effects without softlocking.
	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	add_perm(m, 0, "swamp");
	add_perm(m, 0, "swamp");
	add_perm(m, 1, "plains");
	const int lord_id = add_perm(m, 1, "f0004_lord");
	const int sol_a_id = add_perm(m, 1, "tok_soldier");
	const int sol_b_id = add_perm(m, 1, "tok_soldier");
	find_permanent(m, sol_a_id)->damage = 1;
	find_permanent(m, sol_b_id)->damage = 1;
	m.players[0].hand = {"f0004_edict_heal"};

	REQUIRE(cast_spell(m, catalog, 0, 0));
	pass_both(m, catalog);
	REQUIRE(needs_forced_sacrifice(m, catalog));

	REQUIRE(resolve_forced_sacrifice(m, catalog, 1, lord_id));
	CHECK_FALSE(m.has_pending_choice());
	CHECK_FALSE(needs_forced_sacrifice(m, catalog));
	CHECK(find_permanent(m, sol_a_id) == nullptr);
	CHECK(find_permanent(m, sol_b_id) == nullptr);
	CHECK(m.players[0].life == 23);
	CHECK_FALSE(match_over(m));
	CHECK(m.phase == Phase::main_1);
	CHECK(m.priority_player == m.active_player);
	inv_err.clear();
	CHECK_MESSAGE(check_match_invariants(m, catalog, &inv_err), inv_err);
}

TEST_CASE("w6a: resolve_top_stack_item defers SBAs during mid-resolution PendingChoice (F0040)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef blast_scry =
		make_spell("f0040_blast_scry", "Pyre Peek", "R", CardType::instant, EffectKind::none);
	blast_scry.effects = {
		SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any},
		SpellEffect{EffectKind::scry, 1},
	};
	catalog.add(blast_scry);

	CardDef sweep_edict =
		make_spell("f0040_sweep_edict", "Scorch Edict", "2RB", CardType::sorcery, EffectKind::none);
	sweep_edict.effects = {
		SpellEffect{EffectKind::deal_damage_all, 2},
		SpellEffect{EffectKind::opponent_sacrifices, 1},
	};
	catalog.add(sweep_edict);

	CardDef ab_relic;
	ab_relic.id = "f0040_ab_relic";
	ab_relic.name = "Scry Wand";
	ab_relic.cost = parse_mana_cost("1");
	ab_relic.type = CardType::artifact;
	ActivatedAbilityDef ab;
	ab.label = "Bolt and Scry";
	ab.tap = true;
	ab.effects = {
		SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any},
		SpellEffect{EffectKind::scry, 1},
	};
	ab_relic.activated_abilities.push_back(ab);
	catalog.add(ab_relic);

	CardDef trig_mage = make_creature("f0040_trig_mage", "Ember Seer", "1R", 1, 1);
	TriggerDef trig;
	trig.event = TriggerEvent::when_enters;
	trig.effects = {
		SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any},
		SpellEffect{EffectKind::scry, 1},
	};
	trig_mage.triggers.push_back(trig);
	catalog.add(trig_mage);

	// 1) Spell path: [deal_damage(2), scry(1)] defers lethal SBA & death trigger until scry
	// resolves.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains", "island"};
		m.players[1].library = {"mountain"};
		add_perm(m, 0, "mountain");
		const int victim_id = add_perm(m, 1, "death_draw");
		m.players[0].hand = {"f0040_blast_scry"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, victim_id}));
		pass_both(m, catalog);
		REQUIRE(needs_scry_choice(m));
		REQUIRE(find_permanent(m, victim_id) != nullptr);
		CHECK(find_permanent(m, victim_id)->damage == 2);
		CHECK(m.stack.empty());
		CHECK(m.pending_triggers.empty());

		REQUIRE(resolve_scry_choice(m, catalog, 0, true));
		CHECK(find_permanent(m, victim_id) == nullptr);
		CHECK_FALSE(m.stack.empty());
		pass_both(m, catalog);
		CHECK(m.players[1].hand.size() == 1);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}

	// 2) Spell path: [deal_damage_all(2), opponent_sacrifices(1)] does not softlock.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 1, "plains");
		const int bear_a = add_perm(m, 1, "bear");
		const int bear_b = add_perm(m, 1, "bear");
		m.players[0].hand = {"f0040_sweep_edict"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		REQUIRE(needs_forced_sacrifice(m, catalog));
		REQUIRE(find_permanent(m, bear_a) != nullptr);
		REQUIRE(find_permanent(m, bear_b) != nullptr);
		CHECK(find_permanent(m, bear_a)->damage == 2);
		CHECK(find_permanent(m, bear_b)->damage == 2);

		REQUIRE(resolve_forced_sacrifice(m, catalog, 1, bear_a));
		CHECK_FALSE(m.has_pending_choice());
		CHECK(find_permanent(m, bear_a) == nullptr);
		CHECK(find_permanent(m, bear_b) == nullptr);
		CHECK_FALSE(match_over(m));
		CHECK(m.phase == Phase::main_1);
		CHECK(m.priority_player == m.active_player);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}

	// 3) Activated ability path defers SBA until scry completes.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains", "island"};
		const int wand_id = add_perm(m, 0, "f0040_ab_relic");
		const int victim_id = add_perm(m, 1, "bear");

		REQUIRE(
			activate_ability(m, catalog, 0, wand_id, 0, Target{TargetKind::permanent, victim_id}));
		pass_both(m, catalog);
		REQUIRE(needs_scry_choice(m));
		REQUIRE(find_permanent(m, victim_id) != nullptr);
		CHECK(find_permanent(m, victim_id)->damage == 2);

		REQUIRE(resolve_scry_choice(m, catalog, 0, false));
		CHECK(find_permanent(m, victim_id) == nullptr);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}

	// 4) Triggered ability path defers SBA until scry completes.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains", "island"};
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		const int victim_id = add_perm(m, 1, "bear");
		m.players[0].hand = {"f0040_trig_mage"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		REQUIRE(needs_trigger_target(m));
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{TargetKind::permanent, victim_id}));
		pass_both(m, catalog);
		REQUIRE(needs_scry_choice(m));
		REQUIRE(find_permanent(m, victim_id) != nullptr);
		CHECK(find_permanent(m, victim_id)->damage == 2);

		REQUIRE(resolve_scry_choice(m, catalog, 0, false));
		CHECK(find_permanent(m, victim_id) == nullptr);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}
}

TEST_CASE("w6a: compute_open_mana preserves per-color ability indices and order-independent "
		  "colorless (F0128)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef prism;
	prism.id = "f0128_prism";
	prism.name = "Five-Color Prism";
	prism.cost = parse_mana_cost("1");
	prism.type = CardType::artifact;
	const std::array<ManaColor, mana_color_count> all_colors = {
		ManaColor::white, ManaColor::blue, ManaColor::black, ManaColor::red, ManaColor::green};
	for (const ManaColor mc : all_colors)
	{
		ActivatedAbilityDef ab;
		ab.label = "Add 1";
		ab.tap = true;
		ab.sacrifice_self = true;
		ab.effects = {SpellEffect{EffectKind::add_mana, 1}};
		ab.effects[0].mana_color = mc;
		prism.activated_abilities.push_back(ab);
	}
	catalog.add(prism);

	auto make_dual_cl = [](const char* id, bool colored_first)
	{
		CardDef rock;
		rock.id = id;
		rock.name = id;
		rock.cost = parse_mana_cost("2");
		rock.type = CardType::artifact;
		ActivatedAbilityDef blue_ab;
		blue_ab.label = "Add U";
		blue_ab.tap = true;
		blue_ab.effects = {SpellEffect{EffectKind::add_mana, 1}};
		blue_ab.effects[0].mana_color = ManaColor::blue;
		ActivatedAbilityDef cl_ab;
		cl_ab.label = "Add 1";
		cl_ab.tap = true;
		cl_ab.effects = {SpellEffect{EffectKind::add_mana, 1}};
		if (colored_first)
		{
			rock.activated_abilities = {blue_ab, cl_ab};
		}
		else
		{
			rock.activated_abilities = {cl_ab, blue_ab};
		}
		return rock;
	};
	catalog.add(make_dual_cl("f0128_cu", true));
	catalog.add(make_dual_cl("f0128_uc", false));

	// Per-color ability indices on a 5-color mutually exclusive producer.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int prism_id = add_perm(m, 0, "f0128_prism");

		const OpenManaSummary open = compute_open_mana(m, catalog, 0);
		CHECK(open.non_land_mana == 1);
		REQUIRE(open.producers.size() == 1);
		const OpenManaProducer& prod = open.producers[0];
		CHECK(prod.permanent_id == prism_id);
		CHECK(prod.amount == 1);
		CHECK(prod.colors.size() == mana_color_count);
		for (std::size_t i = 0; i < all_colors.size(); ++i)
		{
			const std::size_t ci = color_index(all_colors[i]);
			REQUIRE(prod.color_ability_indices[ci].has_value());
			CHECK(*prod.color_ability_indices[ci] == i);
		}
		const std::size_t green_ab = *prod.color_ability_indices[color_index(ManaColor::green)];
		REQUIRE(activate_ability(m, catalog, 0, prism_id, green_ab));
		CHECK(m.players[0].mana_pool.colored[color_index(ManaColor::green)] == 1);
		CHECK(m.players[0].mana_pool.colored[color_index(ManaColor::white)] == 0);
	}

	// Order-independent colorless yield and indices.
	for (const bool colored_first : {true, false})
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, colored_first ? "f0128_cu" : "f0128_uc");

		const OpenManaSummary open = compute_open_mana(m, catalog, 0);
		CHECK(open.non_land_mana == 1);
		CHECK(open.colorless_sources == 1);
		CHECK(open.colored_sources[color_index(ManaColor::blue)] == 1);
		REQUIRE(open.producers.size() == 1);
		const OpenManaProducer& prod = open.producers[0];
		CHECK(prod.colorless_amount == 1);
		REQUIRE(prod.color_ability_indices[color_index(ManaColor::blue)].has_value());
		REQUIRE(prod.colorless_ability_index.has_value());
		CHECK(*prod.color_ability_indices[color_index(ManaColor::blue)] ==
			  (colored_first ? std::size_t{0} : std::size_t{1}));
		CHECK(*prod.colorless_ability_index == (colored_first ? std::size_t{1} : std::size_t{0}));
	}
}

TEST_CASE("w6a: has_any_legal_priority_action accounts for non-land mana producers (F0022)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef dork = make_creature("f0022_dork", "Petal Dork", "G", 0, 1);
	ActivatedAbilityDef tap_r;
	tap_r.label = "Add R";
	tap_r.tap = true;
	tap_r.effects = {SpellEffect{EffectKind::add_mana, 1}};
	tap_r.effects[0].mana_color = ManaColor::red;
	dork.activated_abilities.push_back(tap_r);
	catalog.add(dork);

	CardDef prism;
	prism.id = "f0022_prism";
	prism.name = "Mana Bauble";
	prism.cost = parse_mana_cost("1");
	prism.type = CardType::artifact;
	for (const ManaColor mc : {ManaColor::white, ManaColor::red})
	{
		ActivatedAbilityDef ab;
		ab.label = "Add 1";
		ab.tap = true;
		ab.sacrifice_self = true;
		ab.effects = {SpellEffect{EffectKind::add_mana, 1}};
		ab.effects[0].mana_color = mc;
		prism.activated_abilities.push_back(ab);
	}
	catalog.add(prism);

	// Ready mana dork unlocks 1-mana instant bolt -> do not auto-pass.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "f0022_dork", false);
		m.players[0].hand = {"bolt"};
		CHECK(has_any_legal_priority_action(m, catalog, 0));
		CHECK_FALSE(should_auto_pass(m, catalog, 0, false));
	}

	// Summoning-sick mana dork (no haste) cannot unlock bolt -> auto-pass.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "f0022_dork", true);
		m.players[0].hand = {"bolt"};
		CHECK_FALSE(has_any_legal_priority_action(m, catalog, 0));
		CHECK(should_auto_pass(m, catalog, 0, false));
	}

	// Mutually exclusive 2-choice tap+sac relic gives 1 mana, not 2.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "f0022_prism");
		m.players[0].hand = {"knight"}; // cost 1R
		CHECK_FALSE(has_any_legal_priority_action(m, catalog, 0));
		m.players[0].hand = {"bolt"}; // cost R
		CHECK(has_any_legal_priority_action(m, catalog, 0));
		CHECK_FALSE(should_auto_pass(m, catalog, 0, false));
	}
}

TEST_CASE("d4a: multi-effect draw before lethal damage yields simultaneous-loss draw (F0010)")
{
	CardCatalog catalog = make_test_catalog();
	CardDef gamble;
	gamble.id = "f0010_gamble";
	gamble.name = "Final Spark";
	gamble.cost = parse_mana_cost("R");
	gamble.type = CardType::sorcery;
	gamble.effects = {
		SpellEffect{EffectKind::draw_cards, 1},
		SpellEffect{EffectKind::deal_damage, 3, 0, 0, EffectTarget::any},
	};
	catalog.add(gamble);

	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[0].library.clear();
		m.players[0].hand = {"f0010_gamble"};
		m.players[1].life = 3;
		add_perm(m, 0, "mountain");

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::player, 1}));
		pass_both(m, catalog);

		CHECK(match_over(m));
		CHECK(m.is_draw);
		CHECK_FALSE(m.winner.has_value());
		CHECK(m.players[0].lost_by_empty_draw);
		CHECK(m.players[1].life == 0);
	}

	// Control: direct draw_card() on empty library still runs SBAs immediately.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[0].library.clear();
		m.players[1].life = 3;

		CHECK_FALSE(draw_card(m, 0));
		CHECK(match_over(m));
		CHECK_FALSE(m.is_draw);
		REQUIRE(m.winner.has_value());
		CHECK(*m.winner == 1);
		CHECK(m.players[0].lost_by_empty_draw);
	}
}

TEST_CASE("d4a: undo_stack 32-entry eviction keeps legacy manual tap vectors synchronized (F0124)")
{
	CardCatalog catalog = make_test_catalog();
	CardDef rock;
	rock.id = "f0124_rock";
	rock.name = "Tin Dynamo";
	rock.cost = parse_mana_cost("0");
	rock.type = CardType::artifact;
	ActivatedAbilityDef tap_mana;
	tap_mana.label = "Add C";
	tap_mana.tap = true;
	tap_mana.effects = {SpellEffect{EffectKind::add_mana, 1}};
	rock.activated_abilities.push_back(tap_mana);
	catalog.add(rock);

	SUBCASE("35 land taps stay bounded and draining undo_stack empties legacy vectors")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		std::vector<int> land_ids;
		for (int i = 0; i < 35; ++i)
		{
			land_ids.push_back(add_perm(m, 0, (i % 2 == 0) ? "plains" : "island"));
		}
		for (const int id : land_ids)
		{
			REQUIRE(tap_land_for_mana(m, catalog, 0, id));
		}

		const PlayerControlState& p0 = m.player_controls[0];
		CHECK(p0.undo_stack.size() == max_undo_stack_entries);
		CHECK(p0.manual_tapped_lands.size() == max_undo_stack_entries);
		CHECK(p0.manual_tapped_colors.size() == max_undo_stack_entries);
		CHECK(p0.manual_mana_taps.size() == max_undo_stack_entries);

		for (std::size_t i = 0; i < max_undo_stack_entries; ++i)
		{
			REQUIRE(undo_last_land_tap(m, catalog, 0));
		}
		CHECK(p0.undo_stack.empty());
		CHECK(p0.manual_tapped_lands.empty());
		CHECK(p0.manual_tapped_colors.empty());
		CHECK(p0.manual_mana_taps.empty());
		CHECK_FALSE(can_undo_safely(m, 0));
		CHECK_FALSE(undo_last_land_tap(m, catalog, 0));
		for (int i = 0; i < 3; ++i)
		{
			CHECK(find_permanent(m, land_ids[static_cast<std::size_t>(i)])->tapped);
		}
	}

	SUBCASE("mixed tap_land and mana_ability evictions stay in lockstep")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int first_land = add_perm(m, 0, "plains");
		const int rock_id = add_perm(m, 0, "f0124_rock");
		REQUIRE(tap_land_for_mana(m, catalog, 0, first_land));
		REQUIRE(activate_ability(m, catalog, 0, rock_id, 0));
		for (std::size_t i = 0; i < max_undo_stack_entries; ++i)
		{
			const int lid = add_perm(m, 0, "forest");
			REQUIRE(tap_land_for_mana(m, catalog, 0, lid));
		}

		const PlayerControlState& p0 = m.player_controls[0];
		CHECK(p0.undo_stack.size() == max_undo_stack_entries);
		CHECK(p0.manual_mana_taps.size() == max_undo_stack_entries);
		for (std::size_t i = 0; i < max_undo_stack_entries; ++i)
		{
			REQUIRE(undo_last_land_tap(m, catalog, 0));
		}
		CHECK(p0.undo_stack.empty());
		CHECK(p0.manual_tapped_lands.empty());
		CHECK(p0.manual_tapped_colors.empty());
		CHECK(p0.manual_mana_taps.empty());
		CHECK_FALSE(undo_last_land_tap(m, catalog, 0));
		CHECK(find_permanent(m, first_land)->tapped);
		CHECK(find_permanent(m, rock_id)->tapped);
	}
}

TEST_CASE("d4a: emblem triggers do not bind colliding card_id as source_def or label (F0125)")
{
	CardCatalog catalog = make_test_catalog();
	CardDef clash = make_creature("f0125_clash", "Crimson Clasher", "2R", 2, 2,
								  {Keyword::deathtouch, Keyword::lifelink});
	clash.color = ManaColor::red;
	clash.triggers.push_back(
		TriggerDef{TriggerEvent::at_upkeep,
				   {SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any}}});
	catalog.add(clash);

	CardDef pro_red = make_creature("f0125_prored", "Ruby Warder", "2W", 0, 4);
	pro_red.protection_colors.add(ManaColor::red);
	catalog.add(pro_red);

	SUBCASE("emblem with colliding card ID remains colorless, keyword-free, and uses emblem label")
	{
		MatchState m;
		m.phase = Phase::upkeep;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		m.players[0].library = {"plains"};
		m.players[1].library = {"plains"};
		EmblemDef emb;
		emb.id = "f0125_clash";
		emb.label = "Solar Crest";
		emb.triggers.push_back(
			TriggerDef{TriggerEvent::at_upkeep,
					   {SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any}}});
		m.config.overrides.sides[0].emblems.push_back(emb);
		const int pro_red_id = add_perm(m, 1, "f0125_prored");

		// Trigger upkeep by passing from P1's end step into P0's turn 2.
		m.phase = Phase::end;
		m.active_player = 1;
		m.priority_player = 1;
		pass_both(m, catalog);

		REQUIRE(needs_trigger_target(m));
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{TargetKind::permanent, pro_red_id}));
		REQUIRE(m.stack.size() == 1);
		CHECK(m.stack[0].is_emblem_source);
		CHECK(m.stack[0].source_label == "Solar Crest");
		pass_both(m, catalog);

		REQUIRE(find_permanent(m, pro_red_id) != nullptr);
		CHECK(find_permanent(m, pro_red_id)->damage == 2);
		CHECK(m.players[0].life == 10);
		bool saw_solar = false;
		bool saw_clash_trigger = false;
		for (const std::string& line : m.action_log)
		{
			if (line.find("Solar Crest trigger") != std::string::npos)
			{
				saw_solar = true;
			}
			if (line.find("Crimson Clasher trigger") != std::string::npos)
			{
				saw_clash_trigger = true;
			}
		}
		CHECK(saw_solar);
		CHECK_FALSE(saw_clash_trigger);
	}

	SUBCASE("real permanent with same card ID retains card colors, keywords, and card name")
	{
		MatchState m;
		m.phase = Phase::end;
		m.active_player = 1;
		m.priority_player = 1;
		m.players[0].life = 10;
		m.players[0].library = {"plains"};
		m.players[1].library = {"plains"};
		EmblemDef emb;
		emb.id = "f0125_clash";
		emb.label = "Solar Crest";
		m.config.overrides.sides[0].emblems.push_back(emb);
		add_perm(m, 0, "f0125_clash");
		const int plain_id = add_perm(m, 1, "f0125_prored");

		// Remove pro-red check? Use a plain 0/4 so permanent hits with deathtouch+lifelink.
		(void)plain_id;
		m.battlefield.pop_back();
		catalog.add(make_creature("f0125_wall", "Plain Wall", "2", 0, 4));
		const int wall_id = add_perm(m, 1, "f0125_wall");

		pass_both(m, catalog);
		REQUIRE(needs_trigger_target(m));
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{TargetKind::permanent, wall_id}));
		REQUIRE(m.stack.size() == 1);
		CHECK_FALSE(m.stack[0].is_emblem_source);
		pass_both(m, catalog);

		CHECK(find_permanent(m, wall_id) == nullptr);
		CHECK(m.players[0].life == 12);
		bool saw_clash_trigger = false;
		for (const std::string& line : m.action_log)
		{
			if (line.find("Crimson Clasher trigger") != std::string::npos)
			{
				saw_clash_trigger = true;
			}
		}
		CHECK(saw_clash_trigger);
	}
}

TEST_CASE("d4a: compute_cast_mana_shortfall matches diagnose_cast_block under cost modifiers, "
		  "Ward, modal, and flashback (F0131)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef lectern;
	lectern.id = "f0131_lectern";
	lectern.name = "Archivist Lectern";
	lectern.cost = parse_mana_cost("2");
	lectern.type = CardType::artifact;
	CostModifierDef cm;
	cm.scope = CostModifierScope::controller_spells;
	cm.generic_delta = -1;
	cm.noncreature_only = true;
	lectern.cost_modifiers.push_back(cm);
	catalog.add(lectern);

	catalog.add(make_spell("f0131_study", "Quick Study", "1U", CardType::sorcery,
						   EffectKind::draw_cards, 1));
	catalog.add(
		make_spell("f0131_burn", "Spark", "R", CardType::instant, EffectKind::deal_damage, 2));

	CardDef burn_c;
	burn_c.id = "f0131_burn_c";
	burn_c.name = "Creature Spark";
	burn_c.cost = parse_mana_cost("R");
	burn_c.type = CardType::instant;
	burn_c.effects = {SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature}};
	catalog.add(burn_c);

	CardDef ward2 = make_creature("f0131_ward2", "Slag Warden", "2G", 3, 3);
	ward2.ward_cost = 2;
	catalog.add(ward2);
	catalog.add(make_creature("f0131_bear", "Plain Bear", "1G", 2, 2));

	CardDef modal;
	modal.id = "f0131_modal";
	modal.name = "Dual Choice";
	modal.cost = parse_mana_cost("R");
	modal.type = CardType::instant;
	ModalOption m0;
	m0.label = "Hit creature";
	m0.effects = {SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature}};
	ModalOption m1;
	m1.label = "Draw";
	m1.effects = {SpellEffect{EffectKind::draw_cards, 1}};
	modal.modal_options = {m0, m1};
	catalog.add(modal);

	CardDef fb = make_spell("f0131_fb", "Recall", "4B", CardType::sorcery,
							EffectKind::return_from_graveyard, 1);
	fb.flashback_cost = parse_mana_cost("1B");
	catalog.add(fb);

	SUBCASE("cost reduction removes generic shortfall")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "f0131_lectern");
		m.players[0].hand = {"f0131_study"};

		CHECK(diagnose_cast_block(m, catalog, 0, 0) == CastBlockReason::insufficient_mana);
		const ManaShortfall sf = compute_cast_mana_shortfall(m, catalog, 0, 0);
		CHECK_FALSE(sf.affordable);
		CHECK(sf.generic_short == 0);
		CHECK(sf.colored_short[color_index(ManaColor::blue)] == 1);
		CHECK(sf.total_short == 1);
	}

	SUBCASE("opponent Ward increases shortfall until an unwarded target exists")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 1, "f0131_ward2");
		m.players[0].hand = {"f0131_burn_c"};

		CHECK(diagnose_cast_block(m, catalog, 0, 0) == CastBlockReason::insufficient_mana);
		const ManaShortfall sf1 = compute_cast_mana_shortfall(m, catalog, 0, 0);
		CHECK_FALSE(sf1.affordable);
		CHECK(sf1.generic_short == 2);
		CHECK(sf1.total_short == 2);

		add_perm(m, 1, "f0131_bear");
		CHECK(diagnose_cast_block(m, catalog, 0, 0) == CastBlockReason::none);
		const ManaShortfall sf2 = compute_cast_mana_shortfall(m, catalog, 0, 0);
		CHECK(sf2.affordable);
		CHECK(sf2.total_short == 0);
	}

	SUBCASE("modal spell picks cheapest legal mode")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 1, "f0131_ward2");
		m.players[0].hand = {"f0131_modal"};

		CHECK(diagnose_cast_block(m, catalog, 0, 0) == CastBlockReason::none);
		const ManaShortfall sf = compute_cast_mana_shortfall(m, catalog, 0, 0);
		CHECK(sf.affordable);
		CHECK(sf.total_short == 0);
	}

	SUBCASE("flashback uses flashback_cost")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "swamp");
		m.players[0].graveyard = {"plains", "f0131_fb"};

		CHECK(diagnose_cast_block(m, catalog, 0, 1, true) == CastBlockReason::insufficient_mana);
		const ManaShortfall sf = compute_cast_mana_shortfall(m, catalog, 0, 1, true);
		CHECK_FALSE(sf.affordable);
		CHECK(sf.generic_short == 1);
		CHECK(sf.total_short == 1);
	}
}

TEST_CASE("M12.3a CardDefId lookup, at, all, and upsert stability")
{
	CardCatalog cat;
	CHECK(cat.empty());
	CHECK(cat.size() == 0);
	CHECK(cat.all().empty());
	CHECK(cat.find_id("alpha") == invalid_card_def_id);
	CHECK(cat.at(0) == nullptr);
	CHECK(cat.at(invalid_card_def_id) == nullptr);
	CHECK_THROWS_AS(cat.add(CardDef{}), std::invalid_argument);

	cat.add(make_creature("alpha", "Alpha", "W", 1, 1));
	cat.add(make_creature("beta", "Beta", "1R", 2, 2));
	cat.add(make_creature("gamma", "Gamma", "2G", 3, 3));

	const std::string beta_key = "beta";
	const std::string_view gamma_key = "gamma";
	const CardDefId id_alpha = cat.find_id("alpha");
	const CardDefId id_beta = cat.find_id(beta_key);
	const CardDefId id_gamma = cat.find_id(gamma_key);
	CHECK(id_alpha == 0);
	CHECK(id_beta == 1);
	CHECK(id_gamma == 2);
	CHECK(cat.size() == 3);
	CHECK(cat.all().size() == 3);
	REQUIRE(cat.at(id_alpha) != nullptr);
	REQUIRE(cat.at(id_beta) != nullptr);
	REQUIRE(cat.at(id_gamma) != nullptr);
	CHECK(cat.at(id_alpha) == &cat.all()[id_alpha]);
	CHECK(cat.at(id_beta) == &cat.all()[id_beta]);
	CHECK(cat.at(id_gamma) == &cat.all()[id_gamma]);
	CHECK(cat.at(3) == nullptr);
	CHECK(cat.at(invalid_card_def_id) == nullptr);

	// Upserting an existing card id updates in place without changing any CardDefId.
	cat.add(make_creature("beta", "Beta Revised", "2R", 4, 5));
	CHECK(cat.size() == 3);
	CHECK(cat.find_id("alpha") == id_alpha);
	CHECK(cat.find_id("beta") == id_beta);
	CHECK(cat.find_id("gamma") == id_gamma);
	CHECK(cat.at(id_beta)->name == "Beta Revised");
	CHECK(cat.at(id_beta)->power == 4);
	CHECK(cat.require("beta").toughness == 5);
	CHECK(cat.all()[id_beta].name == "Beta Revised");

	// Vector constructor preserves first-seen id order when upserting duplicates.
	const std::vector<CardDef> defs = {
		make_creature("one", "One", "W", 1, 1),
		make_creature("two", "Two", "U", 1, 2),
		make_creature("one", "One V2", "1W", 2, 3),
	};
	const CardCatalog from_vec(defs);
	CHECK(from_vec.size() == 2);
	CHECK(from_vec.find_id("one") == 0);
	CHECK(from_vec.find_id("two") == 1);
	CHECK(from_vec.at(0)->name == "One V2");
	CHECK(from_vec.at(0)->power == 2);
}

TEST_CASE("M12.3a Aura::aura_target preserved after collapsing effects")
{
	CardCatalog catalog = make_test_catalog();

	CardDef friendly_aura;
	friendly_aura.id = "m12_friendly_aura";
	friendly_aura.name = "M12 Ward Boon";
	friendly_aura.cost = parse_mana_cost("W");
	friendly_aura.type = CardType::enchantment;
	friendly_aura.is_aura = true;
	friendly_aura.aura_target = EffectTarget::friendly_creature;
	friendly_aura.grants_power = 2;
	friendly_aura.grants_toughness = 2;
	catalog.add(friendly_aura);

	CardDef any_aura;
	any_aura.id = "m12_any_aura";
	any_aura.name = "M12 Shackles";
	any_aura.cost = parse_mana_cost("B");
	any_aura.type = CardType::enchantment;
	any_aura.is_aura = true;
	any_aura.grants_power = -1;
	any_aura.grants_toughness = -2;
	catalog.add(any_aura);

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	const int my_bear = add_perm(m, 0, "bear");
	const int opp_bear = add_perm(m, 1, "bear");
	add_perm(m, 0, "plains");
	add_perm(m, 0, "swamp");
	m.players[0].hand = {"m12_friendly_aura"};

	const CardDef& fdef = catalog.require("m12_friendly_aura");
	const CardDef& adef = catalog.require("m12_any_aura");
	CHECK(adef.aura_target == EffectTarget::creature);
	CHECK(fdef.aura_target == EffectTarget::friendly_creature);
	CHECK(fdef.effects.empty());

	CHECK(is_valid_target(m, catalog, 0, fdef, Target{TargetKind::permanent, my_bear}));
	CHECK_FALSE(is_valid_target(m, catalog, 0, fdef, Target{TargetKind::permanent, opp_bear}));
	CHECK(is_valid_target(m, catalog, 0, adef, Target{TargetKind::permanent, my_bear}));
	CHECK(is_valid_target(m, catalog, 0, adef, Target{TargetKind::permanent, opp_bear}));

	const std::vector<Target> f_targets = legal_targets_for_card(m, catalog, 0, fdef);
	REQUIRE(f_targets.size() == 1);
	CHECK(f_targets[0] == Target{TargetKind::permanent, my_bear});
	CHECK(legal_targets_for_card(m, catalog, 0, adef).size() == 2);

	const AiDecision ai_pick = choose_ai_action(m, catalog, 0, AiDifficulty::veteran);
	if (ai_pick.kind == AiActionKind::cast_spell)
	{
		CHECK(ai_pick.target == Target{TargetKind::permanent, my_bear});
	}

	CHECK_FALSE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, opp_bear}));
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, my_bear}));
	pass_both(m, catalog);

	const Permanent* attached_bear = find_permanent(m, my_bear);
	REQUIRE(attached_bear != nullptr);
	CHECK(effective_power(m, *attached_bear, catalog) == 4);
	CHECK(effective_toughness(m, *attached_bear, catalog) == 4);
}

TEST_CASE("M12.3a PlayerControlState is not cloned by copy_for_sim")
{
	MatchState src;
	src.turn_number = 3;
	src.players[0].life = 17;
	src.players[1].life = 14;
	src.record_log = true;
	src.action_log.push_back("entry");
	src.record_commands = true;
	src.command_log.push_back(MatchCommand{});
	src.record_events = true;
	src.events.push_back(MatchEvent{});

	for (std::size_t p = 0; p < 2; ++p)
	{
		PlayerControlState& ctrl = src.player_controls[p];
		ctrl.manual_tapped_lands = {static_cast<int>(10 + p)};
		ctrl.manual_tapped_colors = {ManaColor::red};
		ctrl.manual_mana_taps.push_back(
			ManualManaTap{static_cast<int>(10 + p), {ManaColor::red}, 0, true, -1});
		ctrl.undo_stack.push_back(UndoAction{});
		ctrl.phase_stops.set_stop(Phase::upkeep, p == 0, true);
		ctrl.auto_pass_mode =
			(p == 0) ? AutoPassMode::hold_priority_once : AutoPassMode::pass_to_end;
	}

	MatchState dst;
	dst.player_controls[0].manual_tapped_lands = {99};
	dst.player_controls[0].undo_stack.push_back(UndoAction{});
	dst.player_controls[0].phase_stops.set_stop(Phase::end, true, true);
	dst.player_controls[0].auto_pass_mode = AutoPassMode::pass_to_end;
	dst.player_controls[1].manual_tapped_colors = {ManaColor::blue};

	copy_for_sim(src, dst);
	CHECK(dst.turn_number == 3);
	CHECK(dst.players[0].life == 17);
	CHECK(dst.players[1].life == 14);
	CHECK_FALSE(dst.record_log);
	CHECK(dst.action_log.empty());
	CHECK_FALSE(dst.record_commands);
	CHECK(dst.command_log.empty());
	CHECK_FALSE(dst.record_events);
	CHECK(dst.events.empty());

	for (std::size_t p = 0; p < 2; ++p)
	{
		const PlayerControlState& ctrl = dst.player_controls[p];
		CHECK(ctrl.manual_tapped_lands.empty());
		CHECK(ctrl.manual_tapped_colors.empty());
		CHECK(ctrl.manual_mana_taps.empty());
		CHECK(ctrl.undo_stack.empty());
		CHECK(ctrl.phase_stops == PhaseStopMask{});
		CHECK(ctrl.auto_pass_mode == AutoPassMode::smart_auto);
	}

	// Self-copy also clears PlayerControlState and disables event/log/command recording.
	copy_for_sim(src, src);
	CHECK_FALSE(src.record_log);
	CHECK(src.action_log.empty());
	CHECK_FALSE(src.record_commands);
	CHECK(src.command_log.empty());
	CHECK_FALSE(src.record_events);
	CHECK(src.events.empty());
	for (const PlayerControlState& ctrl : src.player_controls)
	{
		CHECK(ctrl.manual_tapped_lands.empty());
		CHECK(ctrl.manual_tapped_colors.empty());
		CHECK(ctrl.manual_mana_taps.empty());
		CHECK(ctrl.undo_stack.empty());
		CHECK(ctrl.phase_stops == PhaseStopMask{});
		CHECK(ctrl.auto_pass_mode == AutoPassMode::smart_auto);
	}
}

TEST_CASE("M12.3a MatchEvent emission and copy_for_sim disables event recording")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(
		make_spell("m12_bounce", "Snap Back", "U", CardType::instant, EffectKind::bounce_creature));

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	m.record_events = true;
	m.events.clear();

	// 1. Trigger queued + zone change (cast) + damage dealt
	const int spark = add_perm(m, 0, "spark_etb");
	(void)spark;
	add_perm(m, 0, "mountain");
	add_perm(m, 0, "mountain");
	add_perm(m, 0, "island");
	add_perm(m, 0, "island");
	add_perm(m, 1, "island");
	add_perm(m, 1, "island");
	m.players[0].hand = {"spark_etb", "bolt", "m12_bounce"};
	m.players[1].hand = {"negate"};
	const int opp_bear = add_perm(m, 1, "bear");
	const int my_paladin = add_perm(m, 0, "paladin");

	// Cast spark_etb (zone_changed cast) -> resolves -> trigger_queued (when_enters)
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{}));
	pass_both(m, catalog);
	REQUIRE(choose_trigger_target(m, catalog, 0, Target{TargetKind::player, 1}));
	pass_both(m, catalog);

	// Cast bolt, opponent counters it with negate
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::player, 1}));
	const int bolt_stack_id = m.stack.back().stack_id;
	REQUIRE(pass_priority(m, catalog, 0));
	REQUIRE(cast_spell(m, catalog, 1, 0, Target{TargetKind::stack_item, bolt_stack_id}));
	const int negate_stack_id = m.stack.back().stack_id;
	pass_both(m, catalog); // negate resolves, counters bolt

	// Bounce opponent's bear
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, opp_bear}));
	pass_both(m, catalog);

	// Combat with lifelink paladin + lethal match end
	m.players[1].life = 3;
	m.phase = Phase::combat_attackers;
	m.active_player = 0;
	m.priority_player = 0;
	m.consecutive_passes = 0;
	const std::array<int, 1> atks = {my_paladin};
	REQUIRE(declare_attackers(m, catalog, 0, atks));
	pass_both(m, catalog);
	if (needs_blocker_declaration(m))
	{
		REQUIRE(declare_blockers(m, catalog, 1, {}));
		pass_both(m, catalog);
	}

	bool saw_lifelink = false;
	bool saw_countered = false;
	bool saw_bounce = false;
	bool saw_trigger_queued = false;
	bool saw_damage = false;
	bool saw_zone_cast = false;
	bool saw_match_ended = false;
	std::uint64_t prev_seq = 0;

	for (const MatchEvent& ev : m.events)
	{
		CHECK(ev.seq > prev_seq);
		prev_seq = ev.seq;
		if (ev.kind == MatchEventKind::life_changed && ev.life_cause == LifeChangeCause::lifelink &&
			ev.player == 0 && ev.delta == 3 && ev.source_permanent_id == my_paladin)
		{
			saw_lifelink = true;
		}
		if (ev.kind == MatchEventKind::stack_resolved && ev.stack_id == bolt_stack_id &&
			ev.countered_by_stack_id == negate_stack_id && !ev.fizzled && ev.card_id == "bolt")
		{
			saw_countered = true;
		}
		if (ev.kind == MatchEventKind::zone_changed && ev.zone_reason == ZoneChangeReason::bounce &&
			ev.from_zone == MatchZone::battlefield && ev.to_zone == MatchZone::hand &&
			ev.card_id == "bear")
		{
			saw_bounce = true;
		}
		if (ev.kind == MatchEventKind::trigger_queued &&
			ev.trigger_event == TriggerEvent::when_enters && ev.source_card_id == "spark_etb")
		{
			saw_trigger_queued = true;
		}
		if (ev.kind == MatchEventKind::damage_dealt && ev.amount > 0)
		{
			saw_damage = true;
		}
		if (ev.kind == MatchEventKind::zone_changed && ev.zone_reason == ZoneChangeReason::cast &&
			ev.to_zone == MatchZone::stack)
		{
			saw_zone_cast = true;
		}
		if (ev.kind == MatchEventKind::match_ended && ev.winner == 0 && !ev.is_draw)
		{
			saw_match_ended = true;
		}
	}

	CHECK(saw_lifelink);
	CHECK(saw_countered);
	CHECK(saw_bounce);
	CHECK(saw_trigger_queued);
	CHECK(saw_damage);
	CHECK(saw_zone_cast);
	CHECK(saw_match_ended);

	// copy_for_sim sets record_events = false, clears events, and records zero events on mutation.
	MatchState sim;
	copy_for_sim(m, sim);
	CHECK_FALSE(sim.record_events);
	CHECK(sim.events.empty());
	sim.winner.reset();
	sim.players[1].life = 0;
	check_state_based_actions(sim);
	CHECK(sim.events.empty());
}
