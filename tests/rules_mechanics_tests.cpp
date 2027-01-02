#include "rules/compact_sort.h"
#include "rules/view.h"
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

TEST_CASE("v1.2 artifacts, equipment equip/move/detach, grants, and support slot cap")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	const int b1 = add_perm(match, 0, "bear");
	const int b2 = add_perm(match, 0, "guard");
	match.players[0].hand = {"blade"};

	REQUIRE(cast_spell(match, catalog, 0, 0));
	pass_both(match, catalog);
	CHECK(occupied_support_slots(match, catalog, 0) == 1);

	int blade_id = -1;
	for (const Permanent& p : match.battlefield)
	{
		if (p.card_id == "blade")
		{
			blade_id = p.instance_id;
			break;
		}
	}
	REQUIRE(blade_id > 0);
	CHECK(find_permanent(match, blade_id)->attached_to == 0);

	// Equip onto b1 (uses activated_ability on stack).
	REQUIRE(can_activate_equip(match, catalog, 0, blade_id, b1));
	CHECK_FALSE(can_activate_equip(match, catalog, 1, blade_id, b1));
	REQUIRE(activate_equip(match, catalog, 0, blade_id, b1));
	REQUIRE(match.stack.size() == 1);
	CHECK(match.stack.back().kind == StackItemKind::activated_ability);
	pass_both(match, catalog);

	CHECK(find_permanent(match, blade_id)->attached_to == b1);
	CHECK(occupied_support_slots(match, catalog, 0) == 0); // Attached equipment frees support slot!
	CHECK(effective_power(match, *find_permanent(match, b1), catalog) == 4);
	CHECK(effective_toughness(match, *find_permanent(match, b1), catalog) == 3);
	CHECK(effective_keywords(match, *find_permanent(match, b1), catalog).has(Keyword::trample));
	CHECK(effective_keywords(match, *find_permanent(match, b1), catalog).has(Keyword::lifelink));

	// Re-equip to b2 (move attachment).
	untap_step(match, 0);
	REQUIRE(activate_equip(match, catalog, 0, blade_id, b2));
	pass_both(match, catalog);
	CHECK(find_permanent(match, blade_id)->attached_to == b2);
	CHECK(effective_power(match, *find_permanent(match, b1), catalog) == 2);
	CHECK(effective_power(match, *find_permanent(match, b2), catalog) == 4);

	// Equip fizzles if target dies while equip is on stack.
	untap_step(match, 0);
	add_perm(match, 1, "mountain");
	match.players[1].hand = {"bolt"};
	REQUIRE(activate_equip(match, catalog, 0, blade_id, b1));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(cast_spell(match, catalog, 1, 0, Target{TargetKind::permanent, b1}));
	pass_both(match, catalog); // bolt deals 2 -> b1 dies
	CHECK(find_permanent(match, b1) == nullptr);
	pass_both(match, catalog); // equip fizzles cleanly, stays on b2
	REQUIRE(find_permanent(match, blade_id) != nullptr);
	CHECK(find_permanent(match, blade_id)->attached_to == b2);

	// SBA: when equipped host dies, Equipment detaches and stays on battlefield!
	find_permanent(match, b2)->damage = 4;
	check_state_based_actions(match, catalog);
	CHECK(find_permanent(match, b2) == nullptr);
	REQUIRE(find_permanent(match, blade_id) != nullptr);
	CHECK(find_permanent(match, blade_id)->attached_to == 0);
	CHECK(occupied_support_slots(match, catalog, 0) == 1);

	// Support slot cap (4 max) blocks non-Aura Enchantments & Artifacts.
	add_perm(match, 0, "totem");
	add_perm(match, 0, "totem");
	add_perm(match, 0, "banner");
	CHECK(occupied_support_slots(match, catalog, 0) == 4);
	CHECK_FALSE(has_slot_for_support(match, catalog, 0));
	untap_step(match, 0);
	match.players[0].hand = {"totem", "banner"};
	CHECK_FALSE(can_cast_card(match, catalog, 0, 0));
	CHECK_FALSE(can_cast_card(match, catalog, 0, 1));
}

TEST_CASE("v1.3 enchantments, auras, exile skipping when_dies, and counterspells")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("aura attaches, bypasses support slot cap, grants stats/keywords, and dies to "
			"graveyard on SBA")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "island");
		add_perm(match, 0, "island");
		add_perm(match, 0, "swamp");
		add_perm(match, 0, "totem");
		add_perm(match, 0, "totem");
		add_perm(match, 0, "totem");
		add_perm(match, 0, "totem");
		CHECK(occupied_support_slots(match, catalog, 0) == 4);

		const int bear = add_perm(match, 0, "bear");
		const int opp_runner = add_perm(match, 1, "runner");
		match.players[0].hand = {"wings", "curse"};

		// Aura bypasses support slot cap because it attaches!
		REQUIRE(can_cast_card(match, catalog, 0, 0));
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, bear}));
		pass_both(match, catalog);
		CHECK(occupied_support_slots(match, catalog, 0) == 4);
		CHECK(effective_power(match, *find_permanent(match, bear), catalog) == 3);
		CHECK(effective_toughness(match, *find_permanent(match, bear), catalog) == 4);
		CHECK(
			effective_keywords(match, *find_permanent(match, bear), catalog).has(Keyword::flying));

		// Curse gives -1/-2 and kills 1/1 runner via SBA, then curse goes to owner's graveyard!
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, opp_runner}));
		pass_both(match, catalog);
		CHECK(find_permanent(match, opp_runner) == nullptr);
		CHECK(match.players[1].graveyard.size() == 1);
		CHECK(match.players[0].graveyard.size() == 1);
		CHECK(match.players[0].graveyard.back() == "curse");
		CHECK(match.players[0].exile.empty());

		// Killing bear sends wings to owner's graveyard (never exile).
		find_permanent(match, bear)->damage = 4;
		check_state_based_actions(match, catalog);
		CHECK(find_permanent(match, bear) == nullptr);
		CHECK(match.players[0].graveyard.size() == 3); // curse + bear + wings
		CHECK(match.players[0].exile.empty());
	}

	SUBCASE("exile_creature moves non-token to exile without queueing when_dies; tokens vanish")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		const int dp = add_perm(match, 1, "death_ping");
		match.players[0].hand = {"banish"};

		REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, dp}));
		pass_both(match, catalog);
		CHECK(find_permanent(match, dp) == nullptr);
		CHECK(match.players[1].graveyard.empty());
		REQUIRE(match.players[1].exile.size() == 1);
		CHECK(match.players[1].exile.front() == "death_ping");
		CHECK_FALSE(needs_trigger_target(match)); // when_dies did NOT fire!
		CHECK(match.pending_triggers.empty());

		// Exile a token: vanishes cleanly, not in exile or graveyard.
		untap_step(match, 0);
		Permanent tok;
		tok.instance_id = match.next_instance_id++;
		tok.card_id = "tok_ping";
		tok.controller = 1;
		tok.is_token = true;
		match.battlefield.push_back(tok);
		match.players[0].hand = {"banish"};
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, tok.instance_id}));
		pass_both(match, catalog);
		CHECK(find_permanent(match, tok.instance_id) == nullptr);
		CHECK(match.players[1].exile.size() == 1);
		CHECK(match.players[1].graveyard.empty());
		CHECK_FALSE(needs_trigger_target(match));
	}

	SUBCASE("counter_spell only castable with spell on stack and removes target spell to graveyard")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		add_perm(match, 1, "island");
		add_perm(match, 1, "island");
		match.players[0].hand = {"bear"};
		match.players[1].hand = {"negate"};

		// Empty stack: P1 cannot cast counterspell.
		REQUIRE(pass_priority(match, catalog, 0));
		CHECK_FALSE(can_cast_card(match, catalog, 1, 0));
		CHECK(pass_priority(match, catalog, 1));
		// Back in P0's turn main_2 (no attackers).
		REQUIRE(match.phase == Phase::main_2);
		REQUIRE(cast_spell(match, catalog, 0, 0)); // bear on stack
		const int bear_stack_id = match.stack.back().stack_id;
		REQUIRE(pass_priority(match, catalog, 0));
		REQUIRE(can_cast_card(match, catalog, 1, 0));
		REQUIRE(cast_spell(match, catalog, 1, 0, Target{TargetKind::stack_item, bear_stack_id}));
		CHECK(match.stack.size() == 2);

		pass_both(match, catalog); // negate resolves, counters bear
		CHECK(match.stack.empty());
		CHECK(match.battlefield.size() == 4); // only lands
		REQUIRE(match.players[0].graveyard.size() == 1);
		CHECK(match.players[0].graveyard.front() == "bear");
		REQUIRE(match.players[1].graveyard.size() == 1);
		CHECK(match.players[1].graveyard.front() == "negate");
	}
}

TEST_CASE("v2.0 static buffs, activated abilities, scry, mill, discard, bounce, reanimate")
{
	CardCatalog catalog;
	catalog.add(make_land("plains", "Plains", ManaColor::white));
	catalog.add(make_land("swamp", "Swamp", ManaColor::black));

	CardDef soldier;
	soldier.id = "soldier";
	soldier.name = "Recruit";
	soldier.type = CardType::creature;
	soldier.subtypes = {"soldier"};
	soldier.power = 1;
	soldier.toughness = 1;
	catalog.add(soldier);

	CardDef lord;
	lord.id = "lord";
	lord.name = "Captain";
	lord.type = CardType::creature;
	lord.subtypes = {"soldier"};
	lord.power = 2;
	lord.toughness = 2;
	StaticBuffDef buff;
	buff.scope = StaticBuffScope::other_friendly_creatures;
	buff.subtype = "soldier";
	buff.power_delta = 1;
	buff.toughness_delta = 1;
	buff.keywords.add(Keyword::vigilance);
	lord.static_buffs.push_back(buff);
	catalog.add(lord);

	CardDef dork;
	dork.id = "dork";
	dork.name = "Mana Sprite";
	dork.type = CardType::creature;
	dork.power = 0;
	dork.toughness = 1;
	ActivatedAbilityDef mana_ab;
	mana_ab.label = "+W";
	mana_ab.tap = true;
	if (mana_ab.effects.empty())
		mana_ab.effects.emplace_back();
	mana_ab.effects[0].kind = EffectKind::add_mana;
	mana_ab.effects[0].amount = 1;
	mana_ab.effects[0].mana_color = ManaColor::white;
	dork.activated_abilities.push_back(mana_ab);
	catalog.add(dork);

	CardDef pinger;
	pinger.id = "pinger";
	pinger.name = "Spark Mage";
	pinger.type = CardType::creature;
	pinger.power = 1;
	pinger.toughness = 1;
	ActivatedAbilityDef ping_ab;
	ping_ab.label = "Ping 1";
	ping_ab.tap = true;
	ping_ab.mana_cost = parse_mana_cost("W");
	if (ping_ab.effects.empty())
		ping_ab.effects.emplace_back();
	ping_ab.effects[0].kind = EffectKind::deal_damage;
	ping_ab.effects[0].amount = 1;
	ping_ab.effects[0].target = EffectTarget::any;
	pinger.activated_abilities.push_back(ping_ab);
	catalog.add(pinger);

	CardDef scry_spell;
	scry_spell.id = "opt";
	scry_spell.name = "Opt";
	scry_spell.type = CardType::sorcery;
	SpellEffect e1;
	e1.kind = EffectKind::scry;
	e1.amount = 2;
	SpellEffect e2;
	e2.kind = EffectKind::draw_cards;
	e2.amount = 1;
	scry_spell.effects = {e1, e2};
	catalog.add(scry_spell);

	CardDef reanim;
	reanim.id = "reanim";
	reanim.name = "Raise";
	reanim.type = CardType::sorcery;
	if (reanim.effects.empty())
		reanim.effects.emplace_back();
	reanim.effects[0].kind = EffectKind::reanimate_creature;
	catalog.add(reanim);

	CardDef bounce;
	bounce.id = "bounce";
	bounce.name = "Unsummon";
	bounce.type = CardType::instant;
	if (bounce.effects.empty())
		bounce.effects.emplace_back();
	bounce.effects[0].kind = EffectKind::bounce_creature;
	bounce.effects[0].target = EffectTarget::creature;
	catalog.add(bounce);

	CardDef mill_sp;
	mill_sp.id = "mill";
	mill_sp.name = "Tome Mill";
	mill_sp.type = CardType::sorcery;
	if (mill_sp.effects.empty())
		mill_sp.effects.emplace_back();
	mill_sp.effects[0].kind = EffectKind::mill;
	mill_sp.effects[0].amount = 2;
	catalog.add(mill_sp);

	CardDef disc;
	disc.id = "disc";
	disc.name = "Mind Twist";
	disc.type = CardType::sorcery;
	if (disc.effects.empty())
		disc.effects.emplace_back();
	disc.effects[0].kind = EffectKind::discard_opponent;
	disc.effects[0].amount = 1;
	catalog.add(disc);

	const std::vector<std::string> filler(10, "plains");
	MatchState match = create_match(filler, filler, 7);
	match.battlefield = {
		Permanent{1, "soldier", 0, false, false},
		Permanent{2, "lord", 0, false, false},
		Permanent{3, "dork", 0, false, false},
		Permanent{4, "pinger", 0, false, false},
	};
	match.next_instance_id = 10;

	CHECK(effective_power(match, *find_permanent(match, 1), catalog) == 2);
	CHECK(effective_toughness(match, *find_permanent(match, 1), catalog) == 2);
	CHECK(effective_keywords(match, *find_permanent(match, 1), catalog).has(Keyword::vigilance));
	CHECK(effective_power(match, *find_permanent(match, 2), catalog) == 2);

	REQUIRE(activate_ability(match, catalog, 0, 3, 0));
	CHECK(match.stack.empty());
	CHECK(match.players[0].mana_pool.colored[color_index(ManaColor::white)] == 1);
	REQUIRE(activate_ability(match, catalog, 0, 4, 0, Target{TargetKind::player, 1}));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(match.players[1].life == 19);
	CHECK(match.stats.total_damage_dealt[0] == 1);

	match.players[0].library = {"plains", "swamp", "lord", "soldier"};
	match.players[0].hand = {"opt"};
	REQUIRE(cast_spell(match, catalog, 0, 0));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	REQUIRE(needs_scry_choice(match));
	CHECK(match.pending_scry()->cards.size() == 2);
	CHECK(match.pending_scry()->cards.front() == "soldier");
	// Draw must NOT happen yet!
	CHECK(match.players[0].hand.empty());
	REQUIRE(resolve_scry_choice(match, catalog, 0, true));
	REQUIRE(resolve_scry_choice(match, catalog, 0, false));
	CHECK_FALSE(needs_scry_choice(match));
	CHECK(match.players[0].library.front() == "soldier");
	// Trailing draw 1 runs AFTER scry finishes and draws "lord" into hand.
	REQUIRE(match.players[0].hand.size() == 1);
	CHECK(match.players[0].hand.front() == "lord");

	match.players[1].library = {"plains"};
	match.players[0].hand = {"mill"};
	REQUIRE(cast_spell(match, catalog, 0, 0));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(match.players[1].library.empty());
	CHECK_FALSE(match_over(match));

	match.players[1].hand = {"plains", "swamp"};
	match.players[0].hand = {"disc"};
	REQUIRE(cast_spell(match, catalog, 0, 0));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	REQUIRE(needs_forced_discard(match));
	REQUIRE(resolve_forced_discard(match, catalog, 1, 0));
	CHECK_FALSE(needs_forced_discard(match));
	CHECK(match.players[1].hand.size() == 1);

	match.players[0].hand = {"bounce"};
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, 2}));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(effective_power(match, *find_permanent(match, 1), catalog) == 1);
	CHECK_FALSE(
		effective_keywords(match, *find_permanent(match, 1), catalog).has(Keyword::vigilance));

	match.players[0].graveyard = {"lord"};
	match.players[0].hand = {"reanim"};
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::graveyard_card, 0}));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(effective_power(match, *find_permanent(match, 1), catalog) == 2);
}

TEST_CASE("v2.5 prowess and when_cast_noncreature fire on noncreature spells only")
{
	CardCatalog catalog = make_test_catalog();
	CardDef mage = make_creature("mage", "Prowess Mage", "1U", 1, 2, {Keyword::prowess});
	mage.triggers.push_back(
		TriggerDef{TriggerEvent::when_cast_noncreature,
				   {SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
	catalog.add(mage);

	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	match.players[0].life = 10;
	add_perm(match, 0, "mountain");
	add_perm(match, 0, "mountain");
	add_perm(match, 0, "forest");
	add_perm(match, 0, "forest");
	const int m = add_perm(match, 0, "mage");
	match.players[0].hand = {"bolt", "bear"};

	// Casting noncreature bolt triggers prowess + when_cast_noncreature.
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::player, 1}));
	CHECK(match.stack.size() == 3); // bolt + prowess + gain_life
	pass_both(match, catalog);		// gain_life resolves
	pass_both(match, catalog);		// prowess resolves
	pass_both(match, catalog);		// bolt resolves
	CHECK(match.players[0].life == 11);
	CHECK(match.players[1].life == 18);
	CHECK(effective_power(match, *find_permanent(match, m), catalog) == 2);
	CHECK(effective_toughness(match, *find_permanent(match, m), catalog) == 3);

	// Casting creature bear does NOT trigger prowess or when_cast_noncreature.
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{}));
	CHECK(match.stack.size() == 1);
	pass_both(match, catalog);
	CHECK(match.players[0].life == 11);
	CHECK(effective_power(match, *find_permanent(match, m), catalog) == 2);
}

TEST_CASE("v2.5 upkeep and end step triggers with smart empty-upkeep skip")
{
	CardCatalog catalog = make_test_catalog();
	CardDef relic;
	relic.id = "relic";
	relic.name = "Dawn Relic";
	relic.cost = parse_mana_cost("2");
	relic.type = CardType::artifact;
	relic.triggers.push_back(
		TriggerDef{TriggerEvent::at_upkeep,
				   {SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}});
	relic.triggers.push_back(
		TriggerDef{TriggerEvent::at_end_step,
				   {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}}});
	catalog.add(relic);

	SUBCASE("empty upkeep skips directly to main_1")
	{
		MatchState match;
		match.phase = Phase::end;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[1].library = {"plains", "plains"};
		pass_both(match, catalog);
		CHECK(match.turn_number == 2);
		CHECK(match.active_player == 1);
		CHECK(match.phase == Phase::main_1);
	}

	SUBCASE("at_end_step and at_upkeep trigger cleanly")
	{
		MatchState match;
		match.phase = Phase::main_2;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].life = 15;
		match.players[0].library = {"plains", "plains"};
		match.players[1].library = {"plains", "plains"};
		add_perm(match, 0, "relic");
		add_perm(match, 1, "relic");

		// Main 2 -> End triggers P0's at_end_step (targeted damage 1).
		pass_both(match, catalog);
		CHECK(match.phase == Phase::end);
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{TargetKind::player, 1}));
		pass_both(match, catalog);
		CHECK(match.players[1].life == 19);

		// End -> Cleanup -> P1 Turn 2 pauses at Phase::upkeep with at_upkeep trigger on stack.
		pass_both(match, catalog);
		CHECK(match.turn_number == 2);
		CHECK(match.active_player == 1);
		CHECK(match.phase == Phase::upkeep);
		REQUIRE(match.stack.size() == 1);
		pass_both(match, catalog); // resolve gain_life 2
		CHECK(match.players[1].life == 21);
		pass_both(match, catalog); // leave upkeep -> draw -> main_1
		CHECK(match.phase == Phase::main_1);
		CHECK(match.players[1].hand.size() == 1);
	}
}

TEST_CASE("v2.5 when_gains_life and when_any_creature_dies triggers")
{
	CardCatalog catalog = make_test_catalog();
	CardDef pridemate = make_creature("pridemate", "Pridemate", "1W", 2, 2);
	pridemate.triggers.push_back(
		TriggerDef{TriggerEvent::when_gains_life,
				   {SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self}}});
	catalog.add(pridemate);

	CardDef reaper = make_creature("reaper", "Reaper", "2B", 2, 3);
	reaper.triggers.push_back(
		TriggerDef{TriggerEvent::when_any_creature_dies,
				   {SpellEffect{EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target}}});
	catalog.add(reaper);

	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	match.players[0].life = 15;
	match.players[1].life = 15;
	add_perm(match, 0, "swamp");
	add_perm(match, 0, "swamp");
	add_perm(match, 0, "swamp");
	const int pm = add_perm(match, 0, "pridemate");
	add_perm(match, 0, "reaper");
	const int victim = add_perm(match, 1, "bear");
	match.players[0].hand = {"destroy"};

	REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, victim}));
	pass_both(match, catalog); // destroy resolves -> triggers reaper drain_life
	REQUIRE(match.stack.size() == 1);
	pass_both(match,
			  catalog); // drain_life resolves -> P1 loses 1, P0 gains 1 -> triggers pridemate
	CHECK(match.players[1].life == 14);
	CHECK(match.players[0].life == 16);
	REQUIRE(match.stack.size() == 1);
	pass_both(match, catalog); // pridemate +1/+1 counter resolves
	CHECK(effective_power(match, *find_permanent(match, pm), catalog) == 3);
	CHECK(effective_toughness(match, *find_permanent(match, pm), catalog) == 3);
}

TEST_CASE("v2.5 Ward enforces generic surcharge only on opponent permanents")
{
	CardCatalog catalog = make_test_catalog();
	CardDef warded = make_creature("warded", "Ward Knight", "2W", 2, 2);
	warded.ward_cost = 2;
	catalog.add(warded);
	CardDef warded_fight = make_creature("warded_ally", "Ward Ally", "1G", 3, 3);
	warded_fight.ward_cost = 3;
	catalog.add(warded_fight);
	catalog.add(make_spell("clash", "Clash", "G", CardType::sorcery, EffectKind::fight));

	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	const int m1 = add_perm(match, 0, "mountain");
	const int enemy_w = add_perm(match, 1, "warded");
	const int own_w = add_perm(match, 0, "warded_ally");
	match.players[0].hand = {"bolt", "buff"};

	// Self-targeting buff ignores own Ward cost (costs only W).
	const int p1 = add_perm(match, 0, "plains");
	CHECK(effective_cast_cost(match, catalog, 0, catalog.require("buff"),
							  Target{TargetKind::permanent, own_w})
			  .total() == 1);
	REQUIRE(cast_spell(match, catalog, 0, 1, Target{TargetKind::permanent, own_w}));
	pass_both(match, catalog);
	CHECK(effective_power(match, *find_permanent(match, own_w), catalog) == 4);

	// Bolt (R) targeting opponent's Ward 2 creature costs 2R (only 1 untapped mountain available).
	const ManaCost bolt_ward = effective_cast_cost(match, catalog, 0, catalog.require("bolt"),
												   Target{TargetKind::permanent, enemy_w});
	CHECK(bolt_ward.generic == 2);
	CHECK(bolt_ward.colored[color_index(ManaColor::red)] == 1);
	CHECK_FALSE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, enemy_w}));

	// Untap plains + add 1 more land -> now 3 mana available, bolt hits warded creature!
	find_permanent(match, p1)->tapped = false;
	add_perm(match, 0, "mountain");
	CHECK(effective_ward_cost(match, *find_permanent(match, enemy_w), catalog) == 2);
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, enemy_w}));
	CHECK(find_permanent(match, m1)->tapped);
	pass_both(match, catalog);
	CHECK(find_permanent(match, enemy_w) == nullptr);
}

TEST_CASE("v2.5 2-target spell fight and 1-target trigger fight")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_spell("clash", "Clash", "1G", CardType::sorcery, EffectKind::fight));
	CardDef brawler = make_creature("brawler", "Brawler", "2G", 3, 4, {Keyword::lifelink});
	brawler.triggers.push_back(
		TriggerDef{TriggerEvent::when_enters,
				   {SpellEffect{EffectKind::fight, 0, 0, 0, EffectTarget::creature}}});
	catalog.add(brawler);

	SUBCASE("2-target fight spell honors deathtouch, indestructible, and own-creature zero ward")
	{
		CardDef ward_ally =
			make_creature("ward_ally", "Ward Ally", "1G", 2, 3, {Keyword::deathtouch});
		ward_ally.ward_cost = 3;
		catalog.add(ward_ally);
		catalog.add(make_creature("ind_foe", "Ind Foe", "2W", 1, 1, {Keyword::indestructible}));

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		const int ally = add_perm(match, 0, "ward_ally");
		const int foe = add_perm(match, 1, "giant");
		const int ind = add_perm(match, 1, "ind_foe");
		match.players[0].hand = {"clash"};

		CHECK(spell_requires_secondary_target(catalog.require("clash")));
		// Only 2 mana available, and own ward_ally's Ward 3 must NOT apply!
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, ally},
						   Target{TargetKind::permanent, foe}));
		pass_both(match, catalog);
		CHECK(find_permanent(match, foe) == nullptr);  // killed by deathtouch
		CHECK(find_permanent(match, ally) == nullptr); // 3 damage kills 2/3 ally

		// Fight against indestructible leaves indestructible alive.
		const int ally2 = add_perm(match, 0, "giant");
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = {"clash"};
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, ally2},
						   Target{TargetKind::permanent, ind}));
		pass_both(match, catalog);
		REQUIRE(find_permanent(match, ind) != nullptr);
		REQUIRE(find_permanent(match, ally2) != nullptr);
	}

	SUBCASE("1-target ETB fight trigger deals simultaneous damage and lifelink")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].life = 10;
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		const int bear = add_perm(match, 1, "bear");
		match.players[0].hand = {"brawler"};

		REQUIRE(cast_spell(match, catalog, 0, 0, Target{}));
		pass_both(match, catalog); // resolves brawler ETB -> trigger waits for target
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{TargetKind::permanent, bear}));
		pass_both(match, catalog);
		CHECK(find_permanent(match, bear) == nullptr);
		CHECK(match.players[0].life == 13);
	}
}

TEST_CASE(
	"v2.5 opponent_sacrifices handles 0, 1, and 2+ creatures and bypasses hexproof/indestructible")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(
		make_spell("edict", "Edict", "1B", CardType::sorcery, EffectKind::opponent_sacrifices, 1));
	catalog.add(
		make_creature("hex_ind", "Apex", "4G", 5, 5, {Keyword::hexproof, Keyword::indestructible}));

	SUBCASE("0 creatures is a no-op")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "swamp");
		add_perm(match, 0, "swamp");
		match.players[0].hand = {"edict"};
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{}));
		pass_both(match, catalog);
		CHECK_FALSE(needs_forced_sacrifice(match));
	}

	SUBCASE("1 creature is sacrificed immediately bypassing hexproof and indestructible")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "swamp");
		add_perm(match, 0, "swamp");
		const int apex = add_perm(match, 1, "hex_ind");
		match.players[0].hand = {"edict"};
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{}));
		pass_both(match, catalog);
		CHECK_FALSE(needs_forced_sacrifice(match));
		CHECK(find_permanent(match, apex) == nullptr);
		CHECK(match.players[1].graveyard.size() == 1);
	}

	SUBCASE("2+ creatures prompts defending player via PendingSacrifice")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "swamp");
		add_perm(match, 0, "swamp");
		const int bear = add_perm(match, 1, "bear");
		const int apex = add_perm(match, 1, "hex_ind");
		match.players[0].hand = {"edict"};
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{}));
		pass_both(match, catalog);
		REQUIRE(needs_forced_sacrifice(match));
		CHECK(match.pending_sacrifice()->player == 1);
		CHECK_FALSE(resolve_forced_sacrifice(match, catalog, 0, bear));
		REQUIRE(resolve_forced_sacrifice(match, catalog, 1, bear));
		CHECK_FALSE(needs_forced_sacrifice(match));
		CHECK(find_permanent(match, bear) == nullptr);
		CHECK(find_permanent(match, apex) != nullptr);
	}
}

TEST_CASE("v2.5 fetch_basic_land handles 0, 1, and 2+ distinct basic colors")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_spell("ramp", "Ramp", "1G", CardType::sorcery, EffectKind::fetch_basic_land));

	SUBCASE("0 basic lands simply shuffles")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.rng_state = 77;
		match.players[0].library = {"bear", "giant", "dual_wu"};
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = {"ramp"};
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{}));
		pass_both(match, catalog);
		CHECK_FALSE(needs_land_fetch(match));
		CHECK(match.players[0].library.size() == 3);
	}

	SUBCASE("1 basic color auto-fetches tapped")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"bear", "island", "dual_wu"};
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = {"ramp"};
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{}));
		pass_both(match, catalog);
		CHECK_FALSE(needs_land_fetch(match));
		CHECK(match.players[0].library.size() == 2);
		bool found_tapped_island = false;
		for (const Permanent& p : match.battlefield)
		{
			if (p.controller == 0 && p.card_id == "island" && p.tapped)
			{
				found_tapped_island = true;
			}
		}
		CHECK(found_tapped_island);
	}

	SUBCASE("2+ basic colors prompts PendingLandFetch color picker")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"plains", "mountain", "bear"};
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = {"ramp"};
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{}));
		pass_both(match, catalog);
		REQUIRE(needs_land_fetch(match));
		CHECK(match.pending_land_fetch()->available_colors.size() == 2);
		CHECK_FALSE(resolve_land_fetch(match, catalog, 0, ManaColor::blue));
		REQUIRE(resolve_land_fetch(match, catalog, 0, ManaColor::red));
		CHECK_FALSE(needs_land_fetch(match));
		bool found_tapped_mtn = false;
		for (const Permanent& p : match.battlefield)
		{
			if (p.controller == 0 && p.card_id == "mountain" && p.tapped)
			{
				found_tapped_mtn = true;
			}
		}
		CHECK(found_tapped_mtn);
	}
}

TEST_CASE("v3.0 Modal (Choose One) spells validate modes and resolve chosen mode")
{
	CardCatalog catalog = make_test_catalog();
	CardDef charm;
	charm.id = "charm";
	charm.name = "Club Charm";
	charm.cost = parse_mana_cost("1R");
	charm.type = CardType::instant;
	ModalOption m0;
	m0.label = "Deal 3";
	m0.effects = {SpellEffect{EffectKind::deal_damage, 3, 0, 0, EffectTarget::any}};
	ModalOption m1;
	m1.label = "Draw 2";
	m1.effects = {SpellEffect{EffectKind::draw_cards, 2, 0, 0, EffectTarget::default_target}};
	ModalOption m2;
	m2.label = "Destroy Creature";
	m2.effects = {SpellEffect{EffectKind::destroy_creature, 0, 0, 0, EffectTarget::creature}};
	charm.modal_options = {m0, m1, m2};
	catalog.add(charm);

	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	add_perm(match, 0, "mountain");
	add_perm(match, 0, "mountain");
	const int opp_bear = add_perm(match, 1, "bear");
	match.players[0].hand = {"charm"};
	match.players[0].library = {"plains", "plains", "plains"};

	// Mode 2 has legal creature targets; mode 1 has no targets.
	CHECK(legal_targets_for_mode(match, catalog, 0, charm, 1).empty());
	CHECK(legal_targets_for_mode(match, catalog, 0, charm, 2).size() == 1);
	CHECK(can_cast_card(match, catalog, 0, 0));

	// Missing / out-of-range mode fails cleanly without mutating state.
	CHECK_FALSE(cast_spell(match, catalog, 0, 0, CastOptions{{}, {}, 0, -1}));
	CHECK_FALSE(cast_spell(match, catalog, 0, 0, CastOptions{{}, {}, 0, 5}));
	CHECK(match.players[0].hand.size() == 1);

	// Mode 1 (Draw 2) with target fails cleanly.
	CHECK_FALSE(
		cast_spell(match, catalog, 0, 0, CastOptions{Target{TargetKind::player, 1}, {}, 0, 1}));
	CHECK(match.players[0].hand.size() == 1);

	// Cast mode 2 destroying opp_bear.
	CastOptions opts;
	opts.chosen_mode = 2;
	opts.target = Target{TargetKind::permanent, opp_bear};
	REQUIRE(cast_spell(match, catalog, 0, 0, opts));
	CHECK(match.stack.back().chosen_mode == 2);
	pass_both(match, catalog);
	CHECK(find_permanent(match, opp_bear) == nullptr);
	CHECK(match.players[1].graveyard.size() == 1);
	CHECK(match.players[0].graveyard.size() == 1);

	// AI picks lethal mode 0 (Deal 3 to opp at 3 life) over draw/destroy.
	MatchState ai_match;
	ai_match.phase = Phase::main_1;
	ai_match.active_player = 0;
	ai_match.priority_player = 0;
	ai_match.players[1].life = 3;
	add_perm(ai_match, 0, "mountain");
	add_perm(ai_match, 0, "mountain");
	ai_match.players[0].hand = {"charm"};
	ai_match.players[0].library = {"plains", "plains"};
	const AiDecision d = choose_ai_action(ai_match, catalog, 0, AiDifficulty::master);
	CHECK(d.kind == AiActionKind::cast_spell);
	CHECK(d.chosen_mode == 0);
	CHECK(d.target == Target{TargetKind::player, 1});
}

TEST_CASE("v3.0 Cycling works at instant speed and increments telemetry")
{
	CardCatalog catalog = make_test_catalog();
	CardDef cycler = make_creature("cycler", "Storm Drake", "4U", 4, 4, {Keyword::flying});
	cycler.cycling_cost = parse_mana_cost("1U");
	catalog.add(cycler);

	MatchState match;
	match.phase = Phase::combat_attackers; // Not main phase! Cycling is instant speed.
	match.combat.attackers_declared = true;
	match.active_player = 1;
	match.priority_player = 0;
	add_perm(match, 0, "island");
	add_perm(match, 0, "plains");
	match.players[0].hand = {"cycler"};
	match.players[0].library = {"bear"};

	CHECK(can_cycle_card(match, catalog, 0, 0));
	CHECK(has_any_legal_priority_action(match, catalog, 0));
	REQUIRE(cycle_card(match, catalog, 0, 0));
	CHECK(match.players[0].hand == std::vector<std::string>{"bear"});
	CHECK(match.players[0].graveyard == std::vector<std::string>{"cycler"});
	CHECK(match.stats.total_cyclings[0] == 1);
	CHECK(match.players[0].mana_pool.total() == 0);
}

TEST_CASE("v3.0 Flashback exiles on resolve, counter, AND fizzle")
{
	CardCatalog catalog = make_test_catalog();
	CardDef fb_bolt =
		make_spell("fb_bolt", "Recall Bolt", "R", CardType::instant, EffectKind::deal_damage, 2);
	fb_bolt.flashback_cost = parse_mana_cost("2R");
	catalog.add(fb_bolt);

	CardDef counter_s =
		make_spell("negate", "Negate", "1U", CardType::instant, EffectKind::counter_spell);
	catalog.add(counter_s);

	// 1. Resolve -> Exile (never back to graveyard!)
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		m.players[0].graveyard = {"fb_bolt"};
		CHECK(can_cast_flashback(m, catalog, 0, 0));
		CHECK(has_any_legal_priority_action(m, catalog, 0));
		CastOptions opts;
		opts.target = Target{TargetKind::player, 1};
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(m.stack.back().from_flashback);
		CHECK(m.stats.total_flashbacks[0] == 1);
		CHECK(m.players[0].graveyard.empty());
		pass_both(m, catalog);
		CHECK(m.players[1].life == 18);
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile == std::vector<std::string>{"fb_bolt"});
	}

	// 2. Countered -> Exile
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 1, "island");
		add_perm(m, 1, "island");
		m.players[0].graveyard = {"fb_bolt"};
		m.players[1].hand = {"negate"};
		CastOptions opts;
		opts.target = Target{TargetKind::player, 1};
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		const int fb_stack_id = m.stack.back().stack_id;
		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0, Target{TargetKind::stack_item, fb_stack_id}));
		pass_both(m, catalog); // counter resolves
		CHECK(m.stack.empty());
		CHECK(m.players[1].life == 20);
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile == std::vector<std::string>{"fb_bolt"});
	}

	// 3. Fizzled (target leaves battlefield before resolution) -> Exile
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		const int opp_bear = add_perm(m, 1, "bear");
		m.players[0].graveyard = {"fb_bolt"};
		CastOptions opts;
		opts.target = Target{TargetKind::permanent, opp_bear};
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		// Remove target from battlefield before fb_bolt resolves.
		m.battlefield.erase(std::remove_if(m.battlefield.begin(), m.battlefield.end(),
										   [opp_bear](const Permanent& p)
										   { return p.instance_id == opp_bear; }),
							m.battlefield.end());
		pass_both(m, catalog);
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile == std::vector<std::string>{"fb_bolt"});
	}
}

TEST_CASE("v3.0 Sagas advance I -> II -> III and sacrifice AFTER final chapter leaves stack")
{
	CardCatalog catalog = make_test_catalog();
	CardDef saga;
	saga.id = "saga_tale";
	saga.name = "Tale of Sparks";
	saga.cost = parse_mana_cost("1R");
	saga.type = CardType::enchantment;
	saga.saga_chapters.push_back(SagaChapterDef{
		1, "Draw 1", {SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}}});
	saga.saga_chapters.push_back(SagaChapterDef{
		2, "Gain 3", {SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target}}});
	saga.saga_chapters.push_back(SagaChapterDef{
		3, "Deal 4", {SpellEffect{EffectKind::deal_damage, 4, 0, 0, EffectTarget::any}}});
	catalog.add(saga);
	CHECK(is_saga(saga));

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	add_perm(m, 0, "mountain");
	add_perm(m, 0, "mountain");
	m.players[0].hand = {"saga_tale"};
	m.players[0].library = {"plains", "plains", "plains", "plains", "plains"};
	m.players[1].library = {"plains", "plains", "plains", "plains", "plains"};
	m.players[0].life = 15;

	REQUIRE(cast_spell(m, catalog, 0, 0));
	pass_both(m, catalog); // Saga resolves -> enters with lore 1, Ch.1 queued on stack!
	REQUIRE(m.battlefield.size() == 3);
	int saga_id = -1;
	for (const Permanent& p : m.battlefield)
	{
		if (p.card_id == "saga_tale")
			saga_id = p.instance_id;
	}
	REQUIRE(saga_id > 0);
	CHECK(find_permanent(m, saga_id)->saga_lore_counters == 1);
	CHECK(m.stack.size() == 1);
	CHECK(m.stack.back().saga_chapter == 1);
	pass_both(m, catalog); // Ch.1 resolves (Draw 1)
	CHECK(m.players[0].hand.size() == 1);
	CHECK(m.stats.total_saga_chapters[0] == 1);
	CHECK(find_permanent(m, saga_id) != nullptr);

	// Advance through opponent's turn to P0's next turn -> Ch.2 triggers pre-Main 1.
	while (m.turn_number < 3)
	{
		pass_both(m, catalog);
	}
	CHECK(m.active_player == 0);
	CHECK(m.phase == Phase::main_1);
	REQUIRE(find_permanent(m, saga_id) != nullptr);
	CHECK(find_permanent(m, saga_id)->saga_lore_counters == 2);
	REQUIRE(m.stack.size() == 1);
	CHECK(m.stack.back().saga_chapter == 2);
	pass_both(m, catalog); // Ch.2 resolves (Gain 3)
	CHECK(m.players[0].life == 18);
	CHECK(m.stats.total_saga_chapters[0] == 2);
	CHECK(find_permanent(m, saga_id) != nullptr);

	// Advance to P0's next turn -> Ch.3 triggers (targeted!). Saga must NOT be sacrificed yet!
	while (m.turn_number < 5)
	{
		pass_both(m, catalog);
	}
	REQUIRE(find_permanent(m, saga_id) != nullptr);
	CHECK(find_permanent(m, saga_id)->saga_lore_counters == 3);
	CHECK(needs_trigger_target(m));
	CHECK(find_permanent(m, saga_id) != nullptr); // Still on board while waiting for target!
	REQUIRE(choose_trigger_target(m, catalog, 0, Target{TargetKind::player, 1}));
	REQUIRE(m.stack.size() == 1);
	CHECK(m.stack.back().saga_chapter == 3);
	CHECK(find_permanent(m, saga_id) != nullptr); // Still on board while Ch.3 is on stack!

	pass_both(m, catalog); // Ch.3 resolves -> deals 4, THEN Saga sacrifices to graveyard!
	CHECK(m.players[1].life == 16);
	CHECK(m.stats.total_saga_chapters[0] == 3);
	CHECK(find_permanent(m, saga_id) == nullptr);
	CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(), "saga_tale") !=
		  m.players[0].graveyard.end());
}

TEST_CASE("v3.0 X-cost spells support X=0, X=max, and scale effects")
{
	CardCatalog catalog = make_test_catalog();
	CardDef x_burn;
	x_burn.id = "x_burn";
	x_burn.name = "Blaze X";
	x_burn.cost = parse_mana_cost("R");
	x_burn.type = CardType::sorcery;
	x_burn.has_x_cost = true;
	x_burn.effects = {
		SpellEffect{EffectKind::deal_damage, 0, 0, 0, EffectTarget::any, {}, std::nullopt, true}};
	catalog.add(x_burn);

	CardDef x_draw;
	x_draw.id = "x_draw";
	x_draw.name = "Mind X";
	x_draw.cost = parse_mana_cost("U");
	x_draw.type = CardType::sorcery;
	x_draw.has_x_cost = true;
	x_draw.effects = {SpellEffect{
		EffectKind::draw_cards, 0, 0, 0, EffectTarget::default_target, {}, std::nullopt, true}};
	catalog.add(x_draw);

	// X=0 does 0 damage.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"x_burn"};
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{TargetKind::player, 1}) == 0);
		CastOptions opts;
		opts.target = Target{TargetKind::player, 1};
		opts.chosen_x = 0;
		REQUIRE(cast_spell(m, catalog, 0, 0, opts));
		pass_both(m, catalog);
		CHECK(m.players[1].life == 20);
	}

	// X=max with 4 lands deals 3 damage (1 base R + 3 generic X).
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		m.players[0].hand = {"x_burn"};
		const int max_x = max_affordable_x(m, catalog, 0, 0, Target{TargetKind::player, 1});
		CHECK(max_x == 3);
		// Overpaying X=4 fails safely.
		CHECK_FALSE(
			cast_spell(m, catalog, 0, 0, CastOptions{Target{TargetKind::player, 1}, {}, 4}));
		CHECK(m.players[0].hand.size() == 1);
		CastOptions opts;
		opts.target = Target{TargetKind::player, 1};
		opts.chosen_x = max_x;
		REQUIRE(cast_spell(m, catalog, 0, 0, opts));
		pass_both(m, catalog);
		CHECK(m.players[1].life == 17);
	}

	// X=2 draw draws 2 cards.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		m.players[0].hand = {"x_draw"};
		m.players[0].library = {"plains", "plains", "plains"};
		CastOptions opts;
		opts.chosen_x = 2;
		REQUIRE(cast_spell(m, catalog, 0, 0, opts));
		pass_both(m, catalog);
		CHECK(m.players[0].hand.size() == 2);
	}
}

TEST_CASE("v3.0 Additional costs (sacrifice creature / discard card) are atomic on failure")
{
	CardCatalog catalog = make_test_catalog();
	CardDef sac_draw =
		make_spell("sac_draw", "Dark Bargain", "1B", CardType::sorcery, EffectKind::draw_cards, 2);
	sac_draw.additional_cost = AdditionalCostDef{AdditionalCostKind::sacrifice_creature, 1};
	catalog.add(sac_draw);

	CardDef disc_bolt =
		make_spell("disc_bolt", "Discard Bolt", "R", CardType::instant, EffectKind::deal_damage, 4);
	disc_bolt.additional_cost = AdditionalCostDef{AdditionalCostKind::discard_card, 1};
	catalog.add(disc_bolt);

	// Sacrifice creature cost: fails if no creature, fails if missing perm_id, leaves state
	// untouched.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		m.players[0].hand = {"sac_draw"};
		m.players[0].library = {"plains", "plains", "plains"};
		CHECK_FALSE(can_cast_card(m, catalog, 0, 0));

		const int bear_id = add_perm(m, 0, "bear");
		CHECK(can_cast_card(m, catalog, 0, 0));
		// Missing additional_cost_perm_id fails cleanly without tapping lands.
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, CastOptions{}));
		CHECK_FALSE(m.battlefield[0].tapped);
		CHECK_FALSE(m.battlefield[1].tapped);
		CHECK(find_permanent(m, bear_id) != nullptr);
		CHECK(m.players[0].hand.size() == 1);

		// Valid sacrifice succeeds and draws 2.
		CastOptions opts;
		opts.additional_cost_perm_id = bear_id;
		REQUIRE(cast_spell(m, catalog, 0, 0, opts));
		CHECK(find_permanent(m, bear_id) == nullptr);
		pass_both(m, catalog);
		CHECK(m.players[0].hand.size() == 2);
	}

	// Discard card cost: cannot discard self; handles disc_idx < hand_index properly.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"disc_bolt"};
		CHECK_FALSE(can_cast_card(m, catalog, 0, 0)); // Need another card to discard!

		m.players[0].hand = {"plains", "disc_bolt"};
		CHECK(can_cast_card(m, catalog, 0, 1));
		// Attempting to discard the spell itself fails without mutation.
		CastOptions bad;
		bad.target = Target{TargetKind::player, 1};
		bad.additional_cost_hand_index = std::size_t{1};
		CHECK_FALSE(cast_spell(m, catalog, 0, 1, bad));
		CHECK_FALSE(m.battlefield[0].tapped);
		CHECK(m.players[0].hand.size() == 2);

		// Discard index 0 while casting index 1 works cleanly.
		CastOptions ok;
		ok.target = Target{TargetKind::player, 1};
		ok.additional_cost_hand_index = std::size_t{0};
		REQUIRE(cast_spell(m, catalog, 0, 1, ok));
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].graveyard == std::vector<std::string>{"plains"});
		pass_both(m, catalog);
		CHECK(m.players[1].life == 16);
	}
}

TEST_CASE("v3.0 DuelModifiers: turbo_mana, fast_start, emblem_power, emblem_draw")
{
	CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> deck(40, "plains");

	// fast_start: both players start at 15 life.
	{
		MatchState m = create_match(deck, deck, 42, 4, 4, DuelModifier::fast_start);
		CHECK(m.config.modifier == DuelModifier::fast_start);
		CHECK(m.players[0].life == 15);
		CHECK(m.players[1].life == 15);
	}

	// turbo_mana: can play 2 lands per turn, blocked on 3rd.
	{
		MatchState m = create_match(deck, deck, 42, 4, 4, DuelModifier::turbo_mana);
		const CardDef* plains = catalog.find("plains");
		REQUIRE(plains != nullptr);
		CHECK(can_play_land(m, catalog, 0, 0));
		REQUIRE(play_land(m, 0, 0, *plains));
		CHECK(can_play_land(m, catalog, 0, 0));
		REQUIRE(play_land(m, 0, 0, *plains));
		CHECK_FALSE(can_play_land(m, catalog, 0, 0));
		CHECK_FALSE(play_land(m, 0, 0, *plains));
	}

	// emblem_power: all creatures get +1/+1 in effective stats and combat preview.
	{
		MatchState m;
		m.config.modifier = DuelModifier::emblem_power;
		m.phase = Phase::combat_blockers;
		m.active_player = 0;
		m.priority_player = 1;
		const int bear_id = add_perm(m, 0, "bear"); // base 2/2 -> 3/3
		const Permanent* bear = find_permanent(m, bear_id);
		REQUIRE(bear != nullptr);
		CHECK(effective_power(m, *bear, catalog) == 3);
		CHECK(effective_toughness(m, *bear, catalog) == 3);
		const std::array<int, 1> atks = {bear_id};
		const auto previews = preview_combat_outcomes(m, catalog, atks, {});
		REQUIRE(previews.size() == 1);
		CHECK(previews[0].unblocked_damage_to_player == 3);
	}

	// emblem_draw: draw 2 cards on draw step.
	{
		MatchState m = create_match(deck, deck, 42, 4, 4, DuelModifier::emblem_draw);
		const std::size_t p1_before = m.players[1].hand.size();
		while (m.turn_number < 2)
		{
			pass_both(m, catalog);
		}
		CHECK(m.active_player == 1);
		CHECK(m.players[1].hand.size() == p1_before + 2);
	}
}

TEST_CASE("wave1c trigger loops cap cleanly at max_triggers_per_turn and reset next turn")
{
	SUBCASE("when_gains_life -> gain_life loop caps at 64 and resets next turn")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef life_loop;
		life_loop.id = "life_loop";
		life_loop.name = "Vitality Mirror";
		life_loop.cost = parse_mana_cost("1W");
		life_loop.type = CardType::enchantment;
		life_loop.triggers.push_back(TriggerDef{
			TriggerEvent::when_gains_life,
			{SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
		catalog.add(life_loop);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].life = 20;
		match.players[0].library = {"plains", "plains", "plains"};
		match.players[1].library = {"plains", "plains", "plains"};
		add_perm(match, 0, "life_loop");
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		match.players[0].hand = {"heal"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		drain_stack_and_pending(match, catalog);
		CHECK(match.triggers_queued_this_turn == max_triggers_per_turn);
		CHECK(match.players[0].life == 20 + 4 + max_triggers_per_turn);
		CHECK_FALSE(match_over(match));

		advance_to_next_turn_of(match, catalog, 0);
		CHECK(match.triggers_queued_this_turn == 0);
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		match.players[0].hand.push_back("heal");
		const int life_before = match.players[0].life;
		REQUIRE(cast_spell(match, catalog, 0, match.players[0].hand.size() - 1));
		drain_stack_and_pending(match, catalog);
		CHECK(match.triggers_queued_this_turn == max_triggers_per_turn);
		CHECK(match.players[0].life == life_before + 4 + max_triggers_per_turn);
	}

	SUBCASE("when_gains_life -> drain_life loop caps at 64 without overflow or hang")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef drain_loop;
		drain_loop.id = "drain_loop";
		drain_loop.name = "Siphon Loop";
		drain_loop.cost = parse_mana_cost("1B");
		drain_loop.type = CardType::enchantment;
		drain_loop.triggers.push_back(TriggerDef{
			TriggerEvent::when_gains_life,
			{SpellEffect{EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target}}});
		catalog.add(drain_loop);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].life = 20;
		match.players[1].life = 200;
		match.players[0].library = {"plains", "plains", "plains"};
		match.players[1].library = {"plains", "plains", "plains"};
		add_perm(match, 0, "drain_loop");
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		match.players[0].hand = {"heal"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		drain_stack_and_pending(match, catalog);
		CHECK(match.triggers_queued_this_turn == max_triggers_per_turn);
		CHECK(match.players[0].life == 20 + 4 + max_triggers_per_turn);
		CHECK(match.players[1].life == 200 - max_triggers_per_turn);
		CHECK_FALSE(match_over(match));

		advance_to_next_turn_of(match, catalog, 0);
		CHECK(match.triggers_queued_this_turn == 0);
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		match.players[0].hand.push_back("heal");
		REQUIRE(cast_spell(match, catalog, 0, match.players[0].hand.size() - 1));
		drain_stack_and_pending(match, catalog);
		CHECK(match.triggers_queued_this_turn == max_triggers_per_turn);
		CHECK(match.players[1].life == 200 - (2 * max_triggers_per_turn));
	}

	SUBCASE("when_enters -> create_tokens infinite loop caps at 64 and resets next turn")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef tok_loop = make_creature("tok_loop", "Echo Token", "", 1, 1);
		tok_loop.is_token = true;
		tok_loop.color = ManaColor::white;
		tok_loop.triggers.push_back(
			TriggerDef{TriggerEvent::when_enters,
					   {SpellEffect{EffectKind::create_tokens, 1, 0, 0,
									EffectTarget::default_target, "tok_loop"}}});
		catalog.add(tok_loop);

		CardDef seed_tok = make_spell("seed_tok", "Seed Echo", "W", CardType::sorcery,
									  EffectKind::create_tokens, 1);
		if (seed_tok.effects.empty())
			seed_tok.effects.emplace_back();
		seed_tok.effects[0].token_card_id = "tok_loop";
		catalog.add(seed_tok);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"plains", "plains", "plains"};
		match.players[1].library = {"plains", "plains", "plains"};
		add_perm(match, 0, "plains");
		match.players[0].hand = {"seed_tok"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		drain_stack_and_pending(match, catalog);
		CHECK(match.triggers_queued_this_turn == max_triggers_per_turn);
		// 1 initial token + 64 triggered spawns (all stacking in 1 creature slot).
		CHECK(count_permanents_by_id(match, "tok_loop", 0) == 1 + max_triggers_per_turn);
		CHECK(occupied_creature_slots(match, catalog, 0) == 1);
		CHECK(static_cast<int>(match.battlefield.size()) <= max_battlefield_permanents);

		advance_to_next_turn_of(match, catalog, 0);
		CHECK(match.triggers_queued_this_turn == 0);
		add_perm(match, 0, "plains");
		match.players[0].hand.push_back("seed_tok");
		REQUIRE(cast_spell(match, catalog, 0, match.players[0].hand.size() - 1));
		drain_stack_and_pending(match, catalog);
		// Trigger cap reset allows spawning again until the 128-permanent cap is hit (61 triggers).
		CHECK(match.triggers_queued_this_turn > 0);
		CHECK(match.triggers_queued_this_turn <= max_triggers_per_turn);
		CHECK(static_cast<int>(match.battlefield.size()) == max_battlefield_permanents);
	}

	SUBCASE("casting a Saga at trigger cap rolls back lore counters and defers Ch.1")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef saga_cap;
		saga_cap.id = "saga_cap";
		saga_cap.name = "Capped Saga";
		saga_cap.cost = parse_mana_cost("1W");
		saga_cap.type = CardType::enchantment;
		saga_cap.saga_chapters.push_back(SagaChapterDef{
			1,
			"Gain 2",
			{SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}});
		saga_cap.saga_chapters.push_back(SagaChapterDef{
			2,
			"Draw 1",
			{SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}}});
		catalog.add(saga_cap);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"plains", "plains", "plains", "plains"};
		match.players[1].library = {"plains", "plains", "plains", "plains"};
		match.triggers_queued_this_turn = max_triggers_per_turn;
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		match.players[0].hand = {"saga_cap"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		const int saga_id = find_perm_id_by_card(match, "saga_cap", 0);
		REQUIRE(saga_id > 0);
		CHECK(find_permanent(match, saga_id)->saga_lore_counters == 0);
		CHECK_FALSE(find_permanent(match, saga_id)->saga_final_chapter_queued);
		CHECK(match.stack.empty());
		CHECK(match.pending_triggers.empty());
		CHECK(match.stats.total_saga_chapters[0] == 0);

		advance_to_next_turn_of(match, catalog, 0);
		REQUIRE(find_permanent(match, saga_id) != nullptr);
		CHECK(find_permanent(match, saga_id)->saga_lore_counters == 1);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.back().saga_chapter == 1);
		CHECK(match.stats.total_saga_chapters[0] == 1);
		pass_both(match, catalog);
		CHECK(match.players[0].life == 22);
	}

	SUBCASE("advancing an existing Saga when upkeep triggers hit cap defers advance")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef saga_adv;
		saga_adv.id = "saga_adv";
		saga_adv.name = "Patient Saga";
		saga_adv.cost = parse_mana_cost("1W");
		saga_adv.type = CardType::enchantment;
		saga_adv.saga_chapters.push_back(SagaChapterDef{
			1,
			"Gain 1",
			{SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
		saga_adv.saga_chapters.push_back(SagaChapterDef{
			2,
			"Gain 5",
			{SpellEffect{EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target}}});
		catalog.add(saga_adv);

		CardDef upkeep_spark;
		upkeep_spark.id = "upkeep_spark";
		upkeep_spark.name = "Dawn Fountain";
		upkeep_spark.cost = parse_mana_cost("1W");
		upkeep_spark.type = CardType::enchantment;
		upkeep_spark.triggers.push_back(TriggerDef{
			TriggerEvent::at_upkeep,
			{SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
		catalog.add(upkeep_spark);

		CardDef life_loop;
		life_loop.id = "life_loop";
		life_loop.name = "Vitality Mirror";
		life_loop.cost = parse_mana_cost("1W");
		life_loop.type = CardType::enchantment;
		life_loop.triggers.push_back(TriggerDef{
			TriggerEvent::when_gains_life,
			{SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
		catalog.add(life_loop);

		catalog.add(make_spell("disenchant", "Disenchant", "W", CardType::instant,
							   EffectKind::destroy_support));

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"plains", "plains", "plains", "plains", "plains", "plains"};
		match.players[1].library = {"plains", "plains", "plains", "plains", "plains", "plains"};
		const int saga_id = add_perm(match, 0, "saga_adv");
		find_permanent(match, saga_id)->saga_lore_counters = 1;
		add_perm(match, 0, "upkeep_spark");
		const int mirror_id = add_perm(match, 0, "life_loop");
		add_perm(match, 0, "plains");

		// Advance through opponent's turn to P0's turn: upkeep loop hits cap 64,
		// so main_1 saga advance must be deferred with lore counter still 1.
		advance_to_next_turn_of(match, catalog, 0);
		REQUIRE(find_permanent(match, saga_id) != nullptr);
		CHECK(match.triggers_queued_this_turn == max_triggers_per_turn);
		CHECK(find_permanent(match, saga_id)->saga_lore_counters == 1);
		CHECK_FALSE(find_permanent(match, saga_id)->saga_final_chapter_queued);
		CHECK(match.stack.empty());

		// Remove the loop source, then next turn the deferred Ch.2 advances cleanly.
		match.players[0].hand.push_back("disenchant");
		REQUIRE(cast_spell(match, catalog, 0, match.players[0].hand.size() - 1,
						   Target{TargetKind::permanent, mirror_id}));
		pass_both(match, catalog);
		CHECK(find_permanent(match, mirror_id) == nullptr);

		advance_to_next_turn_of(match, catalog, 0);
		REQUIRE(find_permanent(match, saga_id) != nullptr);
		CHECK(find_permanent(match, saga_id)->saga_lore_counters == 2);
		CHECK(find_permanent(match, saga_id)->saga_final_chapter_queued);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.back().saga_chapter == 2);
		pass_both(match, catalog);
		CHECK(find_permanent(match, saga_id) == nullptr);
	}
}

TEST_CASE("wave1c Saga removal, final-chapter continuations, recast reset, and 4/4 support fizzle")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_spell("naturalize", "Naturalize", "G", CardType::instant,
						   EffectKind::destroy_support));
	catalog.add(make_spell("reclaim", "Reclaim", "1G", CardType::sorcery,
						   EffectKind::return_from_graveyard));

	CardDef saga_tgt;
	saga_tgt.id = "saga_tgt";
	saga_tgt.name = "Targeted Tale";
	saga_tgt.cost = parse_mana_cost("1R");
	saga_tgt.type = CardType::enchantment;
	saga_tgt.saga_chapters.push_back(SagaChapterDef{
		1, "Ping 2", {SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any}}});
	saga_tgt.saga_chapters.push_back(SagaChapterDef{
		2, "Gain 2", {SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}});
	saga_tgt.saga_chapters.push_back(SagaChapterDef{
		3, "Bolt 4", {SpellEffect{EffectKind::deal_damage, 4, 0, 0, EffectTarget::any}}});
	catalog.add(saga_tgt);

	SUBCASE("instant destroy_support while Ch.1 is on stack leaves exactly one graveyard copy")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "mountain");
		add_perm(match, 0, "mountain");
		add_perm(match, 1, "forest");
		match.players[0].hand = {"saga_tgt"};
		match.players[1].hand = {"naturalize"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		const int saga_id = find_perm_id_by_card(match, "saga_tgt", 0);
		REQUIRE(saga_id > 0);
		REQUIRE(needs_trigger_target(match));
		// Priority spells cannot be cast while a pending trigger awaits its target.
		CHECK_FALSE(cast_spell(match, catalog, 1, 0, Target{TargetKind::permanent, saga_id}));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{TargetKind::player, 1}));
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.back().saga_chapter == 1);

		REQUIRE(pass_priority(match, catalog, 0));
		REQUIRE(cast_spell(match, catalog, 1, 0, Target{TargetKind::permanent, saga_id}));
		pass_both(match, catalog); // naturalize destroys Saga
		CHECK(find_permanent(match, saga_id) == nullptr);
		CHECK(count_cards_in_zone(match.players[0].graveyard, "saga_tgt") == 1);

		pass_both(match, catalog); // Ch.1 still resolves without duplicating graveyard copy
		CHECK(match.players[1].life == 18);
		CHECK(count_cards_in_zone(match.players[0].graveyard, "saga_tgt") == 1);
	}

	SUBCASE("Ch.3 in pending_triggers retains Saga; destroy_support on stack leaves no duplicate")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"plains", "plains", "plains"};
		match.players[1].library = {"plains", "plains", "plains"};
		const int saga_id = add_perm(match, 0, "saga_tgt");
		find_permanent(match, saga_id)->saga_lore_counters = 2;
		add_perm(match, 1, "forest");
		match.players[1].hand = {"naturalize"};

		advance_to_next_turn_of(match, catalog, 0);
		REQUIRE(find_permanent(match, saga_id) != nullptr);
		CHECK(find_permanent(match, saga_id)->saga_lore_counters == 3);
		CHECK(find_permanent(match, saga_id)->saga_final_chapter_queued);
		REQUIRE(needs_trigger_target(match));
		check_state_based_actions(match, catalog);
		CHECK(find_permanent(match, saga_id) != nullptr);
		CHECK_FALSE(cast_spell(match, catalog, 1, 0, Target{TargetKind::permanent, saga_id}));

		REQUIRE(choose_trigger_target(match, catalog, 0, Target{TargetKind::player, 1}));
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.back().saga_chapter == 3);
		CHECK(find_permanent(match, saga_id) != nullptr);

		REQUIRE(pass_priority(match, catalog, 0));
		REQUIRE(cast_spell(match, catalog, 1, 0, Target{TargetKind::permanent, saga_id}));
		pass_both(match, catalog); // naturalize destroys Saga
		CHECK(find_permanent(match, saga_id) == nullptr);
		CHECK(count_cards_in_zone(match.players[0].graveyard, "saga_tgt") == 1);

		pass_both(match, catalog); // Ch.3 resolves; SBA must not duplicate graveyard entry
		CHECK(match.players[1].life == 16);
		CHECK(count_cards_in_zone(match.players[0].graveyard, "saga_tgt") == 1);
	}

	SUBCASE("final chapter deferred while PendingScry holds after_effects")
	{
		CardDef saga_scry;
		saga_scry.id = "saga_scry";
		saga_scry.name = "Oracle Saga";
		saga_scry.cost = parse_mana_cost("1U");
		saga_scry.type = CardType::enchantment;
		saga_scry.saga_chapters.push_back(SagaChapterDef{
			1,
			"Scry 1, Draw 1",
			{
				SpellEffect{EffectKind::scry, 1, 0, 0, EffectTarget::default_target},
				SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target},
			}});
		catalog.add(saga_scry);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"plains", "island"}; // island on top
		add_perm(match, 0, "island");
		add_perm(match, 0, "island");
		match.players[0].hand = {"saga_scry"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog); // Saga enters, Ch.1 on stack
		const int saga_id = find_perm_id_by_card(match, "saga_scry", 0);
		REQUIRE(saga_id > 0);
		CHECK(find_permanent(match, saga_id)->saga_final_chapter_queued);

		pass_both(match, catalog); // Ch.1 starts resolving -> PendingScry with after_effects
		REQUIRE(needs_scry_choice(match));
		CHECK(match.pending_scry()->after_source_permanent_id == saga_id);
		REQUIRE(match.pending_scry()->after_effects.size() == 1);
		// Saga must remain alive until scry continuation completes.
		check_state_based_actions(match, catalog);
		CHECK(find_permanent(match, saga_id) != nullptr);

		REQUIRE(resolve_scry_choice(match, catalog, 0, false));
		CHECK_FALSE(needs_scry_choice(match));
		CHECK(match.players[0].hand == std::vector<std::string>{"island"});
		CHECK(find_permanent(match, saga_id) == nullptr);
		CHECK(count_cards_in_zone(match.players[0].graveyard, "saga_scry") == 1);
	}

	SUBCASE("final chapter deferred while PendingLandFetch holds after_effects")
	{
		CardDef saga_ramp;
		saga_ramp.id = "saga_ramp";
		saga_ramp.name = "Frontier Saga";
		saga_ramp.cost = parse_mana_cost("1G");
		saga_ramp.type = CardType::enchantment;
		saga_ramp.saga_chapters.push_back(SagaChapterDef{
			1,
			"Fetch, Gain 3",
			{
				SpellEffect{EffectKind::fetch_basic_land, 1, 0, 0, EffectTarget::default_target},
				SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target},
			}});
		catalog.add(saga_ramp);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"plains", "mountain"};
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = {"saga_ramp"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		const int saga_id = find_perm_id_by_card(match, "saga_ramp", 0);
		REQUIRE(saga_id > 0);

		pass_both(match, catalog);
		REQUIRE(needs_land_fetch(match));
		CHECK(match.pending_land_fetch()->after_source_permanent_id == saga_id);
		REQUIRE(match.pending_land_fetch()->after_effects.size() == 1);
		check_state_based_actions(match, catalog);
		CHECK(find_permanent(match, saga_id) != nullptr);

		REQUIRE(resolve_land_fetch(match, catalog, 0, ManaColor::red));
		CHECK_FALSE(needs_land_fetch(match));
		CHECK(match.players[0].life == 23);
		CHECK(find_permanent(match, saga_id) == nullptr);
		CHECK(count_cards_in_zone(match.players[0].graveyard, "saga_ramp") == 1);
	}

	SUBCASE("graveyard return and recast resets Saga lore counters to 1")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		for (int i = 0; i < 4; ++i)
		{
			add_perm(match, 0, (i < 2) ? "forest" : "mountain");
		}
		match.players[0].graveyard = {"saga_tgt"};
		match.players[0].hand = {"reclaim"};

		REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::graveyard_card, 0}));
		pass_both(match, catalog);
		CHECK(match.players[0].graveyard == std::vector<std::string>{"reclaim"});
		CHECK(match.players[0].hand == std::vector<std::string>{"saga_tgt"});

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		const int saga_id = find_perm_id_by_card(match, "saga_tgt", 0);
		REQUIRE(saga_id > 0);
		CHECK(find_permanent(match, saga_id)->saga_lore_counters == 1);
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{TargetKind::player, 1}));
		pass_both(match, catalog);
		CHECK(match.players[1].life == 18);
	}

	SUBCASE("4/4 support-slot stack fizzle sends Saga and artifact to graveyard")
	{
		CardDef flash_totem;
		flash_totem.id = "flash_totem";
		flash_totem.name = "Flash Totem";
		flash_totem.cost = parse_mana_cost("1");
		flash_totem.type = CardType::artifact;
		flash_totem.keywords.add(Keyword::flash);
		catalog.add(flash_totem);

		MatchState m_saga;
		m_saga.phase = Phase::main_1;
		m_saga.active_player = 0;
		m_saga.priority_player = 0;
		add_perm(m_saga, 0, "totem");
		add_perm(m_saga, 0, "totem");
		add_perm(m_saga, 0, "totem");
		add_perm(m_saga, 0, "mountain");
		add_perm(m_saga, 0, "mountain");
		add_perm(m_saga, 0, "plains");
		m_saga.players[0].hand = {"saga_tgt", "flash_totem"};

		REQUIRE(cast_spell(m_saga, catalog, 0, 0)); // saga_tgt on stack (3/4 supports)
		REQUIRE(cast_spell(m_saga, catalog, 0, 0)); // flash_totem on top
		pass_both(m_saga, catalog);					// flash_totem enters -> 4/4 supports
		CHECK(occupied_support_slots(m_saga, catalog, 0) == 4);
		pass_both(m_saga, catalog); // saga_tgt fizzles
		CHECK(find_perm_id_by_card(m_saga, "saga_tgt", 0) < 0);
		CHECK(count_cards_in_zone(m_saga.players[0].graveyard, "saga_tgt") == 1);
		CHECK(m_saga.stats.total_saga_chapters[0] == 0);

		MatchState m_art;
		m_art.phase = Phase::main_1;
		m_art.active_player = 0;
		m_art.priority_player = 0;
		add_perm(m_art, 0, "totem");
		add_perm(m_art, 0, "totem");
		add_perm(m_art, 0, "totem");
		add_perm(m_art, 0, "plains");
		add_perm(m_art, 0, "plains");
		m_art.players[0].hand = {"totem", "flash_totem"};

		REQUIRE(cast_spell(m_art, catalog, 0, 0)); // totem on stack (3/4 supports)
		REQUIRE(cast_spell(m_art, catalog, 0, 0)); // flash_totem on top
		pass_both(m_art, catalog);				   // flash_totem enters -> 4/4
		CHECK(occupied_support_slots(m_art, catalog, 0) == 4);
		pass_both(m_art, catalog); // totem fizzles
		CHECK(count_permanents_by_id(m_art, "totem", 0) == 3);
		CHECK(count_cards_in_zone(m_art.players[0].graveyard, "totem") == 1);
	}
}

TEST_CASE("wave1c Flashback with X, additional costs, counterspell, and modal choices")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("Flashback max_affordable_x works at X=0 and X=max and exiles on resolve")
	{
		CardDef fb_x =
			make_spell("fb_x", "Echo Blaze", "R", CardType::sorcery, EffectKind::deal_damage, 0);
		fb_x.has_x_cost = true;
		if (fb_x.effects.empty())
			fb_x.effects.emplace_back();
		fb_x.effects[0].use_x = true;
		fb_x.flashback_cost = parse_mana_cost("1R");
		catalog.add(fb_x);

		MatchState m0;
		m0.phase = Phase::main_1;
		m0.active_player = 0;
		m0.priority_player = 0;
		add_perm(m0, 0, "mountain");
		add_perm(m0, 0, "plains");
		m0.players[0].graveyard = {"fb_x"};
		CHECK(max_affordable_x(m0, catalog, 0, 0, Target{TargetKind::player, 1}, true) == 0);
		CastOptions opts0;
		opts0.target = Target{TargetKind::player, 1};
		opts0.chosen_x = 0;
		REQUIRE(cast_flashback(m0, catalog, 0, 0, opts0));
		pass_both(m0, catalog);
		CHECK(m0.players[1].life == 20);
		CHECK(m0.players[0].graveyard.empty());
		CHECK(m0.players[0].exile == std::vector<std::string>{"fb_x"});

		MatchState mmax;
		mmax.phase = Phase::main_1;
		mmax.active_player = 0;
		mmax.priority_player = 0;
		add_perm(mmax, 0, "mountain");
		for (int i = 0; i < 4; ++i)
		{
			add_perm(mmax, 0, "plains");
		}
		mmax.players[0].graveyard = {"fb_x"};
		const int max_x =
			max_affordable_x(mmax, catalog, 0, 0, Target{TargetKind::player, 1}, true);
		CHECK(max_x == 3);
		CastOptions too_high;
		too_high.target = Target{TargetKind::player, 1};
		too_high.chosen_x = max_x + 1;
		CHECK_FALSE(cast_flashback(mmax, catalog, 0, 0, too_high));
		CHECK(mmax.players[0].graveyard == std::vector<std::string>{"fb_x"});
		CastOptions ok;
		ok.target = Target{TargetKind::player, 1};
		ok.chosen_x = max_x;
		REQUIRE(cast_flashback(mmax, catalog, 0, 0, ok));
		pass_both(mmax, catalog);
		CHECK(mmax.players[1].life == 17);
		CHECK(mmax.players[0].exile == std::vector<std::string>{"fb_x"});
	}

	SUBCASE("Flashback discard_card accepts 1 card in hand and rejects 0")
	{
		CardDef fb_disc = make_spell("fb_disc", "Recall Discard Bolt", "R", CardType::instant,
									 EffectKind::deal_damage, 3);
		fb_disc.flashback_cost = parse_mana_cost("R");
		fb_disc.additional_cost = AdditionalCostDef{AdditionalCostKind::discard_card, 1};
		catalog.add(fb_disc);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		m.players[0].graveyard = {"fb_disc"};
		CHECK_FALSE(can_cast_flashback(m, catalog, 0, 0));
		CastOptions opts;
		opts.target = Target{TargetKind::player, 1};
		opts.additional_cost_hand_index = std::size_t{0};
		CHECK_FALSE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(m.players[0].graveyard == std::vector<std::string>{"fb_disc"});

		m.players[0].hand = {"plains"};
		CHECK(can_cast_flashback(m, catalog, 0, 0));
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].graveyard == std::vector<std::string>{"plains"});
		pass_both(m, catalog);
		CHECK(m.players[1].life == 17);
		CHECK(m.players[0].exile == std::vector<std::string>{"fb_disc"});
		CHECK(m.players[0].graveyard == std::vector<std::string>{"plains"});
	}

	SUBCASE("Flashback sacrifice_creature countered leaves creature in graveyard and exiles spell")
	{
		CardDef fb_sac =
			make_spell("fb_sac", "Dark Recall", "B", CardType::sorcery, EffectKind::draw_cards, 2);
		fb_sac.flashback_cost = parse_mana_cost("1B");
		fb_sac.additional_cost = AdditionalCostDef{AdditionalCostKind::sacrifice_creature, 1};
		catalog.add(fb_sac);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains", "plains", "plains"};
		const int bear_id = add_perm(m, 0, "bear");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 1, "island");
		add_perm(m, 1, "island");
		m.players[0].graveyard = {"fb_sac"};
		m.players[1].hand = {"negate"};

		CastOptions opts;
		opts.additional_cost_perm_id = bear_id;
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(find_permanent(m, bear_id) == nullptr);
		CHECK(m.players[0].graveyard == std::vector<std::string>{"bear"});
		const int stack_id = m.stack.back().stack_id;

		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0, Target{TargetKind::stack_item, stack_id}));
		pass_both(m, catalog);
		CHECK(m.stack.empty());
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].graveyard == std::vector<std::string>{"bear"});
		CHECK(m.players[0].exile == std::vector<std::string>{"fb_sac"});
	}

	SUBCASE("modal Flashback validates and resolves chosen_mode then exiles")
	{
		CardDef fb_modal;
		fb_modal.id = "fb_modal";
		fb_modal.name = "Echo Charm";
		fb_modal.cost = parse_mana_cost("1R");
		fb_modal.flashback_cost = parse_mana_cost("2R");
		fb_modal.type = CardType::instant;
		fb_modal.modal_options = {
			ModalOption{"Bolt 3",
						{SpellEffect{EffectKind::deal_damage, 3, 0, 0, EffectTarget::any}}},
			ModalOption{
				"Draw 1",
				{SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}}},
		};
		catalog.add(fb_modal);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains", "plains"};
		const int m1 = add_perm(m, 0, "mountain");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		m.players[0].graveyard = {"fb_modal"};

		CHECK_FALSE(cast_flashback(m, catalog, 0, 0, CastOptions{{}, {}, 0, -1}));
		CHECK_FALSE(cast_flashback(m, catalog, 0, 0, CastOptions{{}, {}, 0, 9}));
		CHECK_FALSE(find_permanent(m, m1)->tapped);
		CHECK(m.players[0].graveyard == std::vector<std::string>{"fb_modal"});

		CastOptions opts;
		opts.chosen_mode = 1;
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		pass_both(m, catalog);
		CHECK(m.players[0].hand == std::vector<std::string>{"plains"});
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile == std::vector<std::string>{"fb_modal"});
	}
}

TEST_CASE("wave1c X-cost + Ward + AdditionalCostDef atomicity and secondary_target pricing")
{
	CardCatalog catalog = make_test_catalog();
	CardDef ward_bear = make_creature("ward_bear", "Ward Bear", "1G", 2, 2);
	ward_bear.ward_cost = 2;
	catalog.add(ward_bear);

	CardDef x_ward_sac =
		make_spell("x_ward_sac", "X Sac Bolt", "R", CardType::sorcery, EffectKind::deal_damage, 0);
	x_ward_sac.has_x_cost = true;
	if (x_ward_sac.effects.empty())
		x_ward_sac.effects.emplace_back();
	x_ward_sac.effects[0].use_x = true;
	x_ward_sac.additional_cost = AdditionalCostDef{AdditionalCostKind::sacrifice_creature, 1};
	catalog.add(x_ward_sac);

	CardDef x_ward_disc = make_spell("x_ward_disc", "X Disc Bolt", "R", CardType::instant,
									 EffectKind::deal_damage, 0);
	x_ward_disc.has_x_cost = true;
	if (x_ward_disc.effects.empty())
		x_ward_disc.effects.emplace_back();
	x_ward_disc.effects[0].use_x = true;
	x_ward_disc.additional_cost = AdditionalCostDef{AdditionalCostKind::discard_card, 1};
	catalog.add(x_ward_disc);

	CardDef x_fight =
		make_spell("x_fight", "Dual X Fight", "G", CardType::sorcery, EffectKind::fight, 0);
	x_fight.has_x_cost = true;
	if (x_fight.effects.empty())
		x_fight.effects.emplace_back();
	x_fight.effects[0].use_x = true;
	catalog.add(x_fight);

	SUBCASE("max_affordable_x deducts opponent Ward only and secondary_target Ward")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int own_ward = add_perm(m, 0, "ward_bear");
		const int opp_ward = add_perm(m, 1, "ward_bear");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "forest");
		for (int i = 0; i < 4; ++i)
		{
			add_perm(m, 0, "plains");
		}
		m.players[0].hand = {"x_ward_sac", "x_fight"};

		// 6 total mana, base cost R (1): own Ward and player do not deduct; opp Ward=2 deducts 2.
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{TargetKind::permanent, own_ward}) == 5);
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{TargetKind::player, 1}) == 5);
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{TargetKind::permanent, opp_ward}) == 3);

		// Dual-target X fight: base G (1) + secondary opponent Ward (2) -> max X = 3.
		CHECK(max_affordable_x(m, catalog, 0, 1, Target{TargetKind::permanent, own_ward}, false,
							   Target{TargetKind::permanent, opp_ward}) == 3);
		// Passing the same target twice does not double-charge Ward.
		CHECK(max_affordable_x(m, catalog, 0, 1, Target{TargetKind::permanent, opp_ward}, false,
							   Target{TargetKind::permanent, opp_ward}) == 3);
		CHECK(effective_cast_cost(m, catalog, 0, catalog.require("x_fight"),
								  Target{TargetKind::permanent, own_ward},
								  Target{TargetKind::permanent, opp_ward})
				  .total() == 3);
	}

	SUBCASE(
		"failed X + Ward + AdditionalCost casts leave lands, pool, creatures, and hand untouched")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int own_bear = add_perm(m, 0, "bear");
		const int opp_ward = add_perm(m, 1, "ward_bear");
		const int m1 = add_perm(m, 0, "mountain");
		const int p1 = add_perm(m, 0, "plains");
		const int p2 = add_perm(m, 0, "plains");
		m.players[0].mana_pool.add(ManaColor::red,
								   1); // floating pool must stay untouched on failure
		m.players[0].hand = {"x_ward_sac", "x_ward_disc", "plains"};

		// Floating R (1) + 3 lands (3) = 4 mana; base R (1) + Ward (2) => max X = 1.
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{TargetKind::permanent, opp_ward}) == 1);

		// Failure 1: X too high (X=2) with valid sacrifice cost.
		CastOptions fail_x;
		fail_x.target = Target{TargetKind::permanent, opp_ward};
		fail_x.chosen_x = 2;
		fail_x.additional_cost_perm_id = own_bear;
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, fail_x));

		// Failure 2: missing sacrifice permanent ID with valid X=1.
		CastOptions fail_sac;
		fail_sac.target = Target{TargetKind::permanent, opp_ward};
		fail_sac.chosen_x = 1;
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, fail_sac));

		// Failure 3: discard_card attempting to discard self.
		CastOptions fail_disc;
		fail_disc.target = Target{TargetKind::permanent, opp_ward};
		fail_disc.chosen_x = 1;
		fail_disc.additional_cost_hand_index = std::size_t{1};
		CHECK_FALSE(cast_spell(m, catalog, 0, 1, fail_disc));

		// Verify complete atomicity across all three failures.
		CHECK_FALSE(find_permanent(m, m1)->tapped);
		CHECK_FALSE(find_permanent(m, p1)->tapped);
		CHECK_FALSE(find_permanent(m, p2)->tapped);
		CHECK(m.players[0].mana_pool.colored[color_index(ManaColor::red)] == 1);
		CHECK(m.players[0].mana_pool.total() == 1);
		CHECK(find_permanent(m, own_bear) != nullptr);
		CHECK(m.players[0].hand == std::vector<std::string>{"x_ward_sac", "x_ward_disc", "plains"});
		CHECK(m.stack.empty());

		// Valid X=1 + Ward=2 + sacrifice succeeds.
		CastOptions ok;
		ok.target = Target{TargetKind::permanent, opp_ward};
		ok.chosen_x = 1;
		ok.additional_cost_perm_id = own_bear;
		REQUIRE(cast_spell(m, catalog, 0, 0, ok));
		CHECK(find_permanent(m, own_bear) == nullptr);
		CHECK(m.players[0].mana_pool.total() == 0);
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, opp_ward) != nullptr);
		CHECK(find_permanent(m, opp_ward)->damage == 1);
	}
}

TEST_CASE("wave1c 4-slot full-board edge cases")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("reanimate_creature fizzles at 4/4 creature slots")
	{
		catalog.add(make_spell("reanimate", "Rise", "1B", CardType::sorcery,
							   EffectKind::reanimate_creature));

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		for (int i = 0; i < 4; ++i)
		{
			add_perm(match, 0, "bear");
		}
		add_perm(match, 0, "swamp");
		add_perm(match, 0, "swamp");
		match.players[0].graveyard = {"courier"}; // has when_enters draw
		match.players[0].hand = {"reanimate"};
		match.players[0].library = {"plains"};

		REQUIRE(occupied_creature_slots(match, catalog, 0) == 4);
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::graveyard_card, 0}));
		pass_both(match, catalog);
		CHECK(occupied_creature_slots(match, catalog, 0) == 4);
		CHECK(find_perm_id_by_card(match, "courier", 0) < 0);
		CHECK(match.players[0].graveyard == std::vector<std::string>{"courier", "reanimate"});
		CHECK(match.players[0].hand.empty());
		// ETB draw must NOT have fired.
		CHECK(match.players[0].library == std::vector<std::string>{"plains"});
	}

	SUBCASE("when_enters create_tokens at 4/4 stacks same token and blocks new token")
	{
		CardDef etb_same = make_creature("etb_same", "Recruiter", "1W", 1, 1);
		etb_same.triggers.push_back(
			TriggerDef{TriggerEvent::when_enters,
					   {SpellEffect{EffectKind::create_tokens, 2, 0, 0,
									EffectTarget::default_target, "tok_soldier"}}});
		catalog.add(etb_same);

		CardDef etb_new = make_creature("etb_new", "Medium", "1U", 1, 1);
		etb_new.triggers.push_back(
			TriggerDef{TriggerEvent::when_enters,
					   {SpellEffect{EffectKind::create_tokens, 2, 0, 0,
									EffectTarget::default_target, "tok_spirit"}}});
		catalog.add(etb_new);

		// 3/4 slots occupied (2 bears + 1 tok_soldier); casting etb_same fills 4/4, then ETB
		// stacks!
		MatchState m_same;
		m_same.phase = Phase::main_1;
		m_same.active_player = 0;
		m_same.priority_player = 0;
		add_perm(m_same, 0, "bear");
		add_perm(m_same, 0, "bear");
		const int s_tok = add_perm(m_same, 0, "tok_soldier");
		find_permanent(m_same, s_tok)->is_token = true;
		add_perm(m_same, 0, "plains");
		add_perm(m_same, 0, "plains");
		m_same.players[0].hand = {"etb_same"};
		REQUIRE(cast_spell(m_same, catalog, 0, 0));
		drain_stack_and_pending(m_same, catalog);
		CHECK(occupied_creature_slots(m_same, catalog, 0) == 4);
		CHECK(count_permanents_by_id(m_same, "tok_soldier", 0) == 3);

		// 3/4 slots occupied; casting etb_new fills 4/4, then ETB tok_spirit is blocked!
		MatchState m_new;
		m_new.phase = Phase::main_1;
		m_new.active_player = 0;
		m_new.priority_player = 0;
		add_perm(m_new, 0, "bear");
		add_perm(m_new, 0, "bear");
		const int n_tok = add_perm(m_new, 0, "tok_soldier");
		find_permanent(m_new, n_tok)->is_token = true;
		add_perm(m_new, 0, "island");
		add_perm(m_new, 0, "island");
		m_new.players[0].hand = {"etb_new"};
		REQUIRE(cast_spell(m_new, catalog, 0, 0));
		drain_stack_and_pending(m_new, catalog);
		CHECK(occupied_creature_slots(m_new, catalog, 0) == 4);
		CHECK(count_permanents_by_id(m_new, "tok_spirit", 0) == 0);
	}

	SUBCASE("when_dies create_tokens at 4/4 stacks same token and blocks new token")
	{
		CardDef tok_same = make_creature("tok_same", "Cell", "", 1, 1);
		tok_same.is_token = true;
		tok_same.triggers.push_back(
			TriggerDef{TriggerEvent::when_dies,
					   {SpellEffect{EffectKind::create_tokens, 2, 0, 0,
									EffectTarget::default_target, "tok_same"}}});
		catalog.add(tok_same);

		CardDef tok_diff = make_creature("tok_diff", "Husk", "", 1, 1);
		tok_diff.is_token = true;
		tok_diff.triggers.push_back(
			TriggerDef{TriggerEvent::when_dies,
					   {SpellEffect{EffectKind::create_tokens, 2, 0, 0,
									EffectTarget::default_target, "tok_spirit"}}});
		catalog.add(tok_diff);

		auto setup_stack_kill = [&](const char* tok_id)
		{
			MatchState m;
			m.phase = Phase::main_1;
			m.active_player = 0;
			m.priority_player = 0;
			add_perm(m, 0, "bear");
			add_perm(m, 0, "bear");
			add_perm(m, 0, "bear");
			const int t1 = add_perm(m, 0, tok_id);
			const int t2 = add_perm(m, 0, tok_id);
			find_permanent(m, t1)->is_token = true;
			find_permanent(m, t2)->is_token = true;
			add_perm(m, 0, "mountain");
			m.players[0].hand = {"bolt"};
			REQUIRE(occupied_creature_slots(m, catalog, 0) == 4);
			REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, t1}));
			drain_stack_and_pending(m, catalog);
			return m;
		};

		const MatchState m_same = setup_stack_kill("tok_same");
		CHECK(occupied_creature_slots(m_same, catalog, 0) == 4);
		CHECK(count_permanents_by_id(m_same, "tok_same", 0) == 3); // 2 - 1 + 2

		const MatchState m_diff = setup_stack_kill("tok_diff");
		CHECK(occupied_creature_slots(m_diff, catalog, 0) == 4);
		CHECK(count_permanents_by_id(m_diff, "tok_diff", 0) == 1);
		CHECK(count_permanents_by_id(m_diff, "tok_spirit", 0) == 0);
	}
}

TEST_CASE("wave1c Rule 608.2b fizzle, graveyard identity, mana heuristics, and token caps")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("Rule 608.2b full fizzle skips untargeted trailing effects")
	{
		CardDef bolt_draw;
		bolt_draw.id = "bolt_draw";
		bolt_draw.name = "Searing Cantrip";
		bolt_draw.cost = parse_mana_cost("1R");
		bolt_draw.type = CardType::instant;
		bolt_draw.effects = {
			SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature},
			SpellEffect{EffectKind::draw_cards, 2, 0, 0, EffectTarget::default_target},
			SpellEffect{EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target},
		};
		bolt_draw.flashback_cost = parse_mana_cost("2R");
		catalog.add(bolt_draw);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains", "plains", "plains"};
		const int bear_id = add_perm(m, 1, "bear");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"bolt_draw", "bolt"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bear_id}));
		// Kill target before bolt_draw resolves.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bear_id}));
		pass_both(m, catalog); // bolt kills bear
		CHECK(find_permanent(m, bear_id) == nullptr);
		pass_both(m, catalog); // bolt_draw fizzles completely
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].life == 20);
		CHECK(m.players[0].library.size() == 3);
		CHECK(count_cards_in_zone(m.players[0].graveyard, "bolt_draw") == 1);
	}

	SUBCASE("graveyard target identity check rejects shifted graveyard indices")
	{
		CardDef fb_reanim = make_spell("fb_reanim", "Echo Rise", "1B", CardType::instant,
									   EffectKind::reanimate_creature);
		fb_reanim.flashback_cost = parse_mana_cost("1B");
		catalog.add(fb_reanim);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		// Index 0 is fb_reanim, index 1 is bear, index 2 is giant.
		// Erasing index 0 on flashback shifts giant into index 1.
		m.players[0].graveyard = {"fb_reanim", "bear", "giant"};

		CastOptions opts;
		opts.target = Target{TargetKind::graveyard_card, 1};
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(m.stack.back().target_card_id == "bear");
		pass_both(m, catalog);
		// With unique graveyard object IDs, erasing fb_reanim does NOT break bear's identity
		// and must NOT touch giant.
		CHECK(find_perm_id_by_card(m, "bear", 0) >= 0);
		CHECK(find_perm_id_by_card(m, "giant", 0) < 0);
		CHECK(m.players[0].graveyard == std::vector<std::string>{"giant"});
		CHECK(m.players[0].exile == std::vector<std::string>{"fb_reanim"});
	}

	SUBCASE("ManaPool::pay preserves demanded colors and equalizes surpluses fairly")
	{
		ManaPool p;
		p.add(ManaColor::white, 1);
		p.add(ManaColor::blue, 2);
		p.add(ManaColor::red, 2);
		const std::array<int, mana_color_count> demand1 = {1, 1, 0, 0, 0};
		CHECK(p.pay(parse_mana_cost("1"), demand1));
		CHECK(p.colored[color_index(ManaColor::white)] == 1);
		CHECK(p.colored[color_index(ManaColor::blue)] == 2);
		CHECK(p.colored[color_index(ManaColor::red)] == 1);

		ManaPool eq;
		eq.add(ManaColor::blue, 3);
		eq.add(ManaColor::red, 3);
		const std::array<int, mana_color_count> demand2 = {0, 1, 0, 0, 0};
		// Surpluses: U=2, R=3 -> spend 1 R (U=2, R=2), tie-break U, then R.
		CHECK(eq.pay(parse_mana_cost("3"), demand2));
		CHECK(eq.colored[color_index(ManaColor::blue)] == 2);
		CHECK(eq.colored[color_index(ManaColor::red)] == 1);

		// Insufficient mana fails without mutation.
		const ManaPool before = eq;
		CHECK_FALSE(eq.pay(parse_mana_cost("5"), demand2));
		CHECK(eq.colored == before.colored);
		CHECK(eq.colorless == before.colorless);
	}

	SUBCASE("plan_auto_tap preserves demanded colors and avoids utility lands")
	{
		CardDef dual_wu_untapped;
		dual_wu_untapped.id = "dual_wu_u";
		dual_wu_untapped.name = "Bright Harbor";
		dual_wu_untapped.type = CardType::land;
		dual_wu_untapped.produces_colors = {ManaColor::white, ManaColor::blue};
		catalog.add(dual_wu_untapped);

		CardDef util_forest;
		util_forest.id = "util_forest";
		util_forest.name = "Sage Grove";
		util_forest.type = CardType::land;
		util_forest.produces_colors = {ManaColor::green};
		ActivatedAbilityDef ab;
		ab.label = "Draw";
		ab.tap = true;
		ab.once_per_turn = true;
		ab.effects = {SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}};
		util_forest.activated_abilities.push_back(ab);
		catalog.add(util_forest);

		// Give dual_wu_u a lower instance_id so instance_id tie-break would pick it without demand
		// awareness.
		MatchState m_demand;
		m_demand.phase = Phase::main_1;
		m_demand.active_player = 0;
		m_demand.priority_player = 0;
		const int dual_id = add_perm(m_demand, 0, "dual_wu_u");
		const int plains_id = add_perm(m_demand, 0, "plains");
		m_demand.players[0].hand = {"freeze"}; // demands U=1
		const auto d_plan = plan_auto_tap(m_demand, catalog, 0, parse_mana_cost("1"));
		REQUIRE(d_plan.has_value());
		REQUIRE(d_plan->size() == 1);
		CHECK((*d_plan)[0] == plains_id);
		CHECK((*d_plan)[0] != dual_id);

		// Give util_forest a lower instance_id so tie-break would pick it without utility
		// awareness.
		MatchState m_util;
		m_util.phase = Phase::main_1;
		m_util.active_player = 0;
		m_util.priority_player = 0;
		const int util_id = add_perm(m_util, 0, "util_forest");
		const int forest_id = add_perm(m_util, 0, "forest");
		const auto u_plan = plan_auto_tap(m_util, catalog, 0, parse_mana_cost("G"));
		REQUIRE(u_plan.has_value());
		REQUIRE(u_plan->size() == 1);
		CHECK((*u_plan)[0] == forest_id);
		CHECK((*u_plan)[0] != util_id);
	}

	SUBCASE("create_tokens enforces max_tokens_per_effect and max_battlefield_permanents")
	{
		CardDef flood = make_spell("flood", "Token Flood", "W", CardType::sorcery,
								   EffectKind::create_tokens, 50);
		if (flood.effects.empty())
			flood.effects.emplace_back();
		flood.effects[0].token_card_id = "tok_soldier";
		catalog.add(flood);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		m.players[0].hand = {"flood"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(count_permanents_by_id(m, "tok_soldier", 0) == max_tokens_per_effect);

		// Fill battlefield to max_battlefield_permanents - 5 (123 total), then cast flood again.
		while (static_cast<int>(m.battlefield.size()) < max_battlefield_permanents - 5)
		{
			const int extra_id = add_perm(m, 0, "tok_soldier");
			find_permanent(m, extra_id)->is_token = true;
		}
		m.battlefield[0].tapped = false;
		m.players[0].hand = {"flood"};
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(static_cast<int>(m.battlefield.size()) == max_battlefield_permanents);

		// Another flood at the global cap creates 0 additional tokens.
		m.battlefield[0].tapped = false;
		m.players[0].hand = {"flood"};
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(static_cast<int>(m.battlefield.size()) == max_battlefield_permanents);
	}
}

TEST_CASE("wave1c supplementary P0 gaps: dual opponent Ward, Flashback X+Ward, Flashback 608.2b "
		  "fizzle, and demand/utility mana")
{
	CardCatalog catalog = make_test_catalog();
	CardDef ward_bear = make_creature("ward_bear", "Ward Bear", "1G", 2, 2);
	ward_bear.ward_cost = 2;
	catalog.add(ward_bear);

	CardDef x_fight =
		make_spell("x_fight", "Dual X Fight", "G", CardType::sorcery, EffectKind::fight, 0);
	x_fight.has_x_cost = true;
	if (x_fight.effects.empty())
		x_fight.effects.emplace_back();
	x_fight.effects[0].use_x = true;
	catalog.add(x_fight);

	CardDef fb_x =
		make_spell("fb_x", "Echo Blaze", "R", CardType::sorcery, EffectKind::deal_damage, 0);
	fb_x.has_x_cost = true;
	if (fb_x.effects.empty())
		fb_x.effects.emplace_back();
	fb_x.effects[0].use_x = true;
	fb_x.flashback_cost = parse_mana_cost("1R");
	catalog.add(fb_x);

	SUBCASE("dual opponent Ward pricing, legal fight cast_spell enforcement, and Ward-before-X "
			"discount")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int own_c = add_perm(m, 0, "bear");
		const int opp_w1 = add_perm(m, 1, "ward_bear");
		const int opp_w2 = add_perm(m, 1, "ward_bear");
		const int f_land = add_perm(m, 0, "forest");
		std::vector<int> p_lands;
		for (int i = 0; i < 5; ++i)
		{
			p_lands.push_back(add_perm(m, 0, "plains"));
		}
		m.players[0].hand = {"x_fight"};

		// spell_ward_total stacks two distinct opponent Ward targets: G (1) + Ward(2) + Ward(2) = 5
		// -> max X = 1.
		const Target t_own{TargetKind::permanent, own_c};
		const Target t1{TargetKind::permanent, opp_w1};
		const Target t2{TargetKind::permanent, opp_w2};
		CHECK(effective_cast_cost(m, catalog, 0, catalog.require("x_fight"), t1, t2).total() == 5);
		CHECK(max_affordable_x(m, catalog, 0, 0, t1, false, t2) == 1);

		// Fight requires (friendly, opponent), so two opponent targets are rejected atomically.
		CastOptions illegal_pair;
		illegal_pair.target = t1;
		illegal_pair.secondary_target = t2;
		illegal_pair.chosen_x = 1;
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, illegal_pair));
		CHECK_FALSE(find_permanent(m, f_land)->tapped);
		CHECK(m.stack.empty());
		CHECK(m.players[0].hand == std::vector<std::string>{"x_fight"});

		// Legal dual-target fight (own_c, opp_w1): base G (1) + Ward(2) = 3 -> max X = 3 with 6
		// mana.
		CHECK(effective_cast_cost(m, catalog, 0, catalog.require("x_fight"), t_own, t1).total() ==
			  3);
		CHECK(max_affordable_x(m, catalog, 0, 0, t_own, false, t1) == 3);

		CastOptions over_x;
		over_x.target = t_own;
		over_x.secondary_target = t1;
		over_x.chosen_x = 4;
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, over_x));
		CHECK_FALSE(find_permanent(m, f_land)->tapped);
		for (const int pl_id : p_lands)
		{
			CHECK_FALSE(find_permanent(m, pl_id)->tapped);
		}
		CHECK(m.stack.empty());
		CHECK(m.players[0].hand == std::vector<std::string>{"x_fight"});

		CastOptions valid_x;
		valid_x.target = t_own;
		valid_x.secondary_target = t1;
		valid_x.chosen_x = 3;
		REQUIRE(cast_spell(m, catalog, 0, 0, valid_x));
		CHECK(find_permanent(m, f_land)->tapped);
		for (const int pl_id : p_lands)
		{
			CHECK(find_permanent(m, pl_id)->tapped);
		}
		CHECK(m.players[0].mana_pool.total() == 0);
		REQUIRE(m.stack.size() == 1);
		CHECK(m.stack[0].chosen_x == 3);
		pass_both(m, catalog);
		CHECK(find_permanent(m, own_c) == nullptr);
		CHECK(find_permanent(m, opp_w1) == nullptr);

		// Ward-before-X: generic discount (-2) reduces X before Ward(2) is added, never reducing
		// Ward.
		CardDef spell_disc;
		spell_disc.id = "ward_x_disc";
		spell_disc.name = "Spell Discount";
		spell_disc.cost = parse_mana_cost("1W");
		spell_disc.type = CardType::enchantment;
		CostModifierDef s_mod;
		s_mod.scope = CostModifierScope::controller_spells;
		s_mod.generic_delta = -2;
		spell_disc.cost_modifiers.push_back(s_mod);
		catalog.add(spell_disc);

		MatchState mw;
		mw.phase = Phase::main_1;
		mw.active_player = 0;
		mw.priority_player = 0;
		add_perm(mw, 0, "ward_x_disc");
		const int mw_own = add_perm(mw, 0, "bear");
		const int mw_opp = add_perm(mw, 1, "ward_bear");
		const Target mt_own{TargetKind::permanent, mw_own};
		const Target mt_opp{TargetKind::permanent, mw_opp};
		const int mw_forest = add_perm(mw, 0, "forest");
		add_perm(mw, 0, "plains");
		mw.players[0].hand = {"x_fight"};

		// Only G + 1 mana (2 total): -2 discount cannot cover Ward(2), so cost stays 2G (total 3).
		CHECK(effective_cast_cost(mw, catalog, 0, catalog.require("x_fight"), mt_own, mt_opp)
				  .total() == 3);
		CHECK(max_affordable_x(mw, catalog, 0, 0, mt_own, false, mt_opp) == 0);
		CastOptions mw_short;
		mw_short.target = mt_own;
		mw_short.secondary_target = mt_opp;
		mw_short.chosen_x = 0;
		CHECK_FALSE(cast_spell(mw, catalog, 0, 0, mw_short));
		CHECK_FALSE(find_permanent(mw, mw_forest)->tapped);

		// Add 3rd mana (G + 2 total): max(0, X - 2) + Ward(2) <= 2 -> max X = 2; X = 3 fails.
		add_perm(mw, 0, "plains");
		CHECK(max_affordable_x(mw, catalog, 0, 0, mt_own, false, mt_opp) == 2);
		CastOptions mw_over;
		mw_over.target = mt_own;
		mw_over.secondary_target = mt_opp;
		mw_over.chosen_x = 3;
		CHECK_FALSE(cast_spell(mw, catalog, 0, 0, mw_over));
		CastOptions mw_ok;
		mw_ok.target = mt_own;
		mw_ok.secondary_target = mt_opp;
		mw_ok.chosen_x = 2;
		REQUIRE(cast_spell(mw, catalog, 0, 0, mw_ok));
		CHECK(mw.stack.size() == 1);
		CHECK(mw.stack[0].chosen_x == 2);
	}

	SUBCASE("Flashback max_affordable_x deducts opponent Ward and rolls back atomically on failure")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int opp_w = add_perm(m, 1, "ward_bear");
		const int m1 = add_perm(m, 0, "mountain");
		for (int i = 0; i < 4; ++i)
		{
			add_perm(m, 0, "plains");
		}
		m.players[0].mana_pool.add(ManaColor::red, 1);
		m.players[0].graveyard = {"fb_x"};

		// 6 total mana; Flashback base 1R (2) + Ward (2) = 4 -> max X = 2.
		const Target t{TargetKind::permanent, opp_w};
		CHECK(max_affordable_x(m, catalog, 0, 0, t, true) == 2);

		CastOptions fail_opts;
		fail_opts.target = t;
		fail_opts.chosen_x = 3;
		CHECK_FALSE(cast_flashback(m, catalog, 0, 0, fail_opts));
		CHECK_FALSE(find_permanent(m, m1)->tapped);
		CHECK(m.players[0].mana_pool.total() == 1);
		CHECK(m.players[0].graveyard == std::vector<std::string>{"fb_x"});
		CHECK(m.players[0].exile.empty());

		CastOptions ok_opts;
		ok_opts.target = t;
		ok_opts.chosen_x = 2;
		REQUIRE(cast_flashback(m, catalog, 0, 0, ok_opts));
		pass_both(m, catalog);
		CHECK(find_permanent(m, opp_w) == nullptr);
		CHECK(m.players[0].exile == std::vector<std::string>{"fb_x"});
	}

	SUBCASE("Flashback Rule 608.2b full fizzle skips untargeted trailing effects and exiles")
	{
		CardDef fb_cantrip;
		fb_cantrip.id = "fb_cantrip";
		fb_cantrip.name = "Echo Cantrip";
		fb_cantrip.cost = parse_mana_cost("R");
		fb_cantrip.flashback_cost = parse_mana_cost("1R");
		fb_cantrip.type = CardType::instant;
		fb_cantrip.effects = {
			SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature},
			SpellEffect{EffectKind::draw_cards, 2, 0, 0, EffectTarget::default_target},
			SpellEffect{EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target},
		};
		catalog.add(fb_cantrip);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains", "plains"};
		const int bear_id = add_perm(m, 1, "bear");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		m.players[0].graveyard = {"fb_cantrip"};
		m.players[0].hand = {"bolt"};

		CastOptions opts;
		opts.target = Target{TargetKind::permanent, bear_id};
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bear_id}));
		pass_both(m, catalog); // bolt kills bear
		pass_both(m, catalog); // fb_cantrip fizzles
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].library.size() == 2);
		CHECK(m.players[0].life == 20);
		CHECK(m.players[0].graveyard == std::vector<std::string>{"bolt"});
		CHECK(m.players[0].exile == std::vector<std::string>{"fb_cantrip"});
	}

	SUBCASE("plan_auto_tap respects flashback and usable activated-ability future demand")
	{
		CardDef dual_wu_u;
		dual_wu_u.id = "dual_wu_u";
		dual_wu_u.name = "Bright Harbor";
		dual_wu_u.type = CardType::land;
		dual_wu_u.produces_colors = {ManaColor::white, ManaColor::blue};
		catalog.add(dual_wu_u);

		CardDef dual_wr_u;
		dual_wr_u.id = "dual_wr_u";
		dual_wr_u.name = "Sun Forge";
		dual_wr_u.type = CardType::land;
		dual_wr_u.produces_colors = {ManaColor::white, ManaColor::red};
		catalog.add(dual_wr_u);

		CardDef fb_blue =
			make_spell("fb_blue", "Echo Freeze", "U", CardType::instant, EffectKind::tap_creature);
		fb_blue.flashback_cost = parse_mana_cost("1U");
		catalog.add(fb_blue);

		CardDef blue_sink = make_creature("blue_sink", "Blue Mage", "1", 1, 1);
		ActivatedAbilityDef draw_ab;
		draw_ab.label = "Draw";
		draw_ab.mana_cost = parse_mana_cost("U");
		draw_ab.tap = true;
		draw_ab.once_per_turn = true;
		draw_ab.effects = {
			SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}};
		blue_sink.activated_abilities.push_back(draw_ab);
		catalog.add(blue_sink);

		// Graveyard flashback demand preserves U dual land over plain W land.
		MatchState m_fb;
		m_fb.phase = Phase::main_1;
		m_fb.active_player = 0;
		m_fb.priority_player = 0;
		const int dual_fb = add_perm(m_fb, 0, "dual_wu_u");
		const int plains_fb = add_perm(m_fb, 0, "plains");
		m_fb.players[0].graveyard = {"fb_blue"};
		const auto plan_fb = plan_auto_tap(m_fb, catalog, 0, parse_mana_cost("1"));
		REQUIRE(plan_fb.has_value());
		REQUIRE(plan_fb->size() == 1);
		CHECK((*plan_fb)[0] == plains_fb);
		CHECK((*plan_fb)[0] != dual_fb);

		// Use two 2-color lands so zero U demand falls back to lower instance_id (dual_ab).
		MatchState m_ab;
		m_ab.phase = Phase::main_1;
		m_ab.active_player = 0;
		m_ab.priority_player = 0;
		const int dual_ab = add_perm(m_ab, 0, "dual_wu_u");
		const int dual_wr_ab = add_perm(m_ab, 0, "dual_wr_u");
		const int mage_id = add_perm(m_ab, 0, "blue_sink", false);
		const auto plan_ready = plan_auto_tap(m_ab, catalog, 0, parse_mana_cost("W"));
		REQUIRE(plan_ready.has_value());
		REQUIRE(plan_ready->size() == 1);
		CHECK((*plan_ready)[0] == dual_wr_ab);

		find_permanent(m_ab, mage_id)->summoning_sick = true;
		const auto plan_sick = plan_auto_tap(m_ab, catalog, 0, parse_mana_cost("W"));
		REQUIRE(plan_sick.has_value());
		REQUIRE(plan_sick->size() == 1);
		CHECK((*plan_sick)[0] == dual_ab);

		find_permanent(m_ab, mage_id)->summoning_sick = false;
		find_permanent(m_ab, mage_id)->activated_mask_this_turn = 1u;
		const auto plan_used = plan_auto_tap(m_ab, catalog, 0, parse_mana_cost("W"));
		REQUIRE(plan_used.has_value());
		REQUIRE(plan_used->size() == 1);
		CHECK((*plan_used)[0] == dual_ab);
	}

	SUBCASE(
		"declare_attackers and declare_blockers snapshot validation rejects illegal declarations")
	{
		catalog.add(make_creature("menace_33", "Dread Stalker", "2R", 3, 3, {Keyword::menace}));
		catalog.add(make_creature("shy_22", "Shy", "1W", 2, 2, {Keyword::cant_attack}));

		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int vig_id = add_perm(m, 0, "guard");
		const int menace_id = add_perm(m, 0, "menace_33");
		const int shy_id = add_perm(m, 0, "shy_22");
		const int sick_id = add_perm(m, 0, "bear", true);
		const int b1 = add_perm(m, 1, "bear");
		const int b2 = add_perm(m, 1, "bear");

		CHECK_FALSE(declare_attackers(m, catalog, 0, std::array<int, 1>{shy_id}));
		CHECK_FALSE(declare_attackers(m, catalog, 0, std::array<int, 1>{sick_id}));
		CHECK_FALSE(declare_attackers(m, catalog, 0, std::array<int, 2>{vig_id, vig_id}));

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 2>{vig_id, menace_id}));
		CHECK_FALSE(find_permanent(m, vig_id)->tapped);
		CHECK(find_permanent(m, menace_id)->tapped);

		pass_both(m, catalog);
		REQUIRE(needs_blocker_declaration(m));

		CHECK_FALSE(declare_blockers(
			m, catalog, 1, std::array<BlockAssignment, 1>{BlockAssignment{b1, menace_id}}));
		CHECK_FALSE(
			declare_blockers(m, catalog, 1,
							 std::array<BlockAssignment, 2>{BlockAssignment{b1, vig_id},
															BlockAssignment{b1, menace_id}}));
		CHECK_FALSE(declare_blockers(
			m, catalog, 1, std::array<BlockAssignment, 1>{BlockAssignment{shy_id, vig_id}}));
		CHECK_FALSE(declare_blockers(m, catalog, 1,
									 std::array<BlockAssignment, 1>{BlockAssignment{b1, shy_id}}));
		CHECK(declare_blockers(m, catalog, 1,
							   std::array<BlockAssignment, 2>{BlockAssignment{b1, menace_id},
															  BlockAssignment{b2, menace_id}}));
	}
}

TEST_CASE("wave8 audit regressions: draw-SBA, graveyard identity, mana/ward, modal fight, overflow")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("Draw-SBA edge cases: 0-life + empty-library, dual empty draw, multi-card draw")
	{
		// (a) Simultaneous 0 life and empty-library draw loss.
		MatchState m1;
		m1.players[0].life = 0;
		m1.players[1].life = 20;
		m1.players[0].library.clear();
		CHECK_FALSE(draw_card(m1, 0));
		CHECK(m1.players[0].lost_by_empty_draw);
		check_state_based_actions(m1, catalog);
		CHECK(match_over(m1));
		CHECK(m1.winner.has_value());
		CHECK(*m1.winner == 1);
		CHECK_FALSE(m1.is_draw);

		// (b) Both players hit empty-library draw simultaneously -> draw on SBA.
		MatchState m2;
		m2.players[0].library.clear();
		m2.players[1].library.clear();
		m2.players[0].lost_by_empty_draw = true;
		m2.players[1].lost_by_empty_draw = true;
		check_state_based_actions(m2, catalog);
		CHECK(match_over(m2));
		CHECK(m2.is_draw);

		// (c) Multi-card draw hitting empty library mid-resolution.
		catalog.add(make_spell("draw3", "Tome", "U", CardType::sorcery, EffectKind::draw_cards, 3));
		MatchState m3;
		m3.phase = Phase::main_1;
		m3.active_player = 0;
		m3.priority_player = 0;
		add_perm(m3, 0, "island");
		m3.players[0].hand = {"draw3"};
		m3.players[0].library = {"plains", "mountain"};
		REQUIRE(cast_spell(m3, catalog, 0, 0));
		pass_both(m3, catalog);
		CHECK(m3.players[0].library.empty());
		CHECK(m3.players[0].hand.size() == 2u);
		CHECK(m3.players[0].lost_by_empty_draw);
		CHECK(match_over(m3));
		CHECK(m3.winner.has_value());
		CHECK(*m3.winner == 1);
	}

	SUBCASE("graveyard object IDs prevent duplicate-card_id shift and Rule 400.7 re-target")
	{
		CardDef reanim = make_spell("rise_one", "Rise One", "B", CardType::sorcery,
									EffectKind::reanimate_creature);
		catalog.add(reanim);
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "swamp");
		m.players[0].graveyard = {"bear", "bear"};
		m.players[0].graveyard_ids = {101, 102};
		m.next_instance_id = 103;
		m.players[0].hand = {"rise_one"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::graveyard_card, 102}));
		// Simulate first copy leaving graveyard before resolution.
		m.players[0].graveyard.erase(m.players[0].graveyard.begin());
		m.players[0].graveyard_ids.erase(m.players[0].graveyard_ids.begin());
		pass_both(m, catalog);
		CHECK(find_perm_id_by_card(m, "bear", 0) >= 0);

		// Rule 400.7: replacing the card with a new object ID invalidates the old target ID.
		MatchState m400;
		m400.phase = Phase::main_1;
		m400.active_player = 0;
		m400.priority_player = 0;
		add_perm(m400, 0, "swamp");
		m400.players[0].graveyard = {"bear"};
		m400.players[0].graveyard_ids = {201};
		m400.next_instance_id = 202;
		m400.players[0].hand = {"rise_one"};
		REQUIRE(cast_spell(m400, catalog, 0, 0, Target{TargetKind::graveyard_card, 201}));
		m400.players[0].graveyard_ids = {301};
		pass_both(m400, catalog);
		CHECK(find_perm_id_by_card(m400, "bear", 0) < 0);
		CHECK(m400.players[0].graveyard == std::vector<std::string>{"bear", "rise_one"});
	}

	SUBCASE("effective_cast_cost saturates extreme ward values without overflow")
	{
		CardDef ward_king = make_creature("ward_king", "Ward King", "1W", 2, 2);
		ward_king.ward_cost = std::numeric_limits<int>::max();
		catalog.add(ward_king);
		CardDef ping =
			make_spell("ping_1", "Ping", "1R", CardType::instant, EffectKind::deal_damage, 1);
		catalog.add(ping);

		MatchState m;
		const int wk = add_perm(m, 1, "ward_king");
		const ManaCost cost = effective_cast_cost(m, catalog, 0, *catalog.find("ping_1"),
												  Target{TargetKind::permanent, wk});
		CHECK(cost.generic >= 1);
		CHECK(cost.generic == std::numeric_limits<int>::max());
	}

	SUBCASE("modal fight requires secondary target and choose_trigger_target rejects self-fight")
	{
		CardDef modal_fight =
			make_spell("modal_fight", "Modal Clash", "1G", CardType::sorcery, EffectKind::none);
		ModalOption opt1;
		opt1.label = "Draw";
		opt1.effects = {SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::self, {}}};
		ModalOption opt2;
		opt2.label = "Fight";
		opt2.effects = {SpellEffect{EffectKind::fight, 0, 0, 0, EffectTarget::default_target, {}}};
		modal_fight.modal_options = {opt1, opt2};
		catalog.add(modal_fight);

		CHECK_FALSE(spell_requires_secondary_target(modal_fight));
		CHECK_FALSE(mode_requires_secondary_target(modal_fight, 0));
		CHECK(mode_requires_secondary_target(modal_fight, 1));

		MatchState m;
		const int own = add_perm(m, 0, "bear");
		const int foe = add_perm(m, 1, "bear");
		PendingTrigger trig;
		trig.source_permanent_id = own;
		trig.controller = 0;
		trig.effect = SpellEffect{EffectKind::fight, 0, 0, 0, EffectTarget::default_target, {}};
		m.pending_triggers.push_back(trig);
		CHECK_FALSE(choose_trigger_target(m, catalog, 0, Target{TargetKind::permanent, own}));
		CHECK(choose_trigger_target(m, catalog, 0, Target{TargetKind::permanent, foe}));
	}
}

TEST_CASE("wave1d: landfall, other_creature_enters, block triggers, and multi-effect triggers")
{
	CardCatalog catalog = make_test_catalog();

	CardDef landfall_scout = make_creature("landfall_scout", "Landfall Scout", "1G", 1, 2);
	landfall_scout.triggers.push_back(
		TriggerDef{TriggerEvent::when_land_enters,
				   {SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self}}});
	catalog.add(landfall_scout);

	CardDef greet_ally = make_creature("greet_ally", "Ally Greeter", "1W", 1, 2);
	greet_ally.triggers.push_back(
		TriggerDef{TriggerEvent::when_other_creature_enters,
				   {SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}});
	catalog.add(greet_ally);

	CardDef stalwart_blocker = make_creature("stalwart_blk", "Stalwart Blocker", "1W", 1, 4);
	stalwart_blocker.triggers.push_back(
		TriggerDef{TriggerEvent::when_blocks,
				   {SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target}}});
	catalog.add(stalwart_blocker);

	CardDef tricky_attacker = make_creature("tricky_atk", "Tricky Attacker", "2R", 3, 3);
	tricky_attacker.triggers.push_back(
		TriggerDef{TriggerEvent::when_becomes_blocked,
				   {SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self}}});
	catalog.add(tricky_attacker);

	CardDef fetch_spell = make_spell("ramp_fetch", "Ramp Fetch", "1G", CardType::sorcery,
									 EffectKind::fetch_basic_land);
	catalog.add(fetch_spell);

	CardDef multi_trig_creature = make_creature("multi_trig", "Multi Trigger", "2B", 2, 2);
	TriggerDef multi_t;
	multi_t.event = TriggerEvent::when_enters;
	multi_t.effects = {
		SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target},
		SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target},
		SpellEffect{EffectKind::add_plus_counters, 2, 0, 0, EffectTarget::self},
	};
	multi_trig_creature.triggers.push_back(multi_t);
	catalog.add(multi_trig_creature);

	CardDef multi_targeted_trig = make_creature("multi_tgt_trig", "Multi Targeted", "2R", 1, 1);
	TriggerDef multi_tt;
	multi_tt.event = TriggerEvent::when_enters;
	multi_tt.effects = {
		SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any},
		SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target},
	};
	multi_targeted_trig.triggers.push_back(multi_tt);
	catalog.add(multi_targeted_trig);

	SUBCASE("when_land_enters fires on play_land(catalog) and fetch_basic_land")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int scout_id = add_perm(m, 0, "landfall_scout");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		m.players[0].hand = {"forest", "ramp_fetch"};
		m.players[0].library = {"plains"};

		REQUIRE(play_land(m, catalog, 0, 0, catalog.require("forest")));
		REQUIRE(m.stack.size() == 1);
		pass_both(m, catalog);
		CHECK(find_permanent(m, scout_id)->plus_one_counters == 1);

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog); // resolves ramp_fetch -> queues landfall trigger
		REQUIRE(m.stack.size() == 1);
		pass_both(m, catalog);
		CHECK(find_permanent(m, scout_id)->plus_one_counters == 2);
	}

	SUBCASE("when_other_creature_enters skips self and fires for subsequent creatures")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		for (int i = 0; i < 4; ++i)
		{
			add_perm(m, 0, "plains");
		}
		m.players[0].hand = {"greet_ally", "greet_ally"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog); // first Ally Greeter enters: must not trigger itself
		CHECK(m.stack.empty());
		CHECK(m.players[0].life == 20);

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog); // second Ally Greeter enters: first one triggers once
		REQUIRE(m.stack.size() == 1);
		pass_both(m, catalog);
		CHECK(m.players[0].life == 22);
	}

	SUBCASE("when_blocks and when_becomes_blocked fire after single block and wait for multi-block "
			"order")
	{
		MatchState single;
		single.phase = Phase::combat_attackers;
		single.active_player = 0;
		single.priority_player = 0;
		const int atk = add_perm(single, 0, "tricky_atk");
		const int blk = add_perm(single, 1, "stalwart_blk");
		REQUIRE(declare_attackers(single, catalog, 0, std::array<int, 1>{atk}));
		pass_both(single, catalog);
		REQUIRE(declare_blockers(single, catalog, 1,
								 std::array<BlockAssignment, 1>{BlockAssignment{blk, atk}}));
		CHECK_FALSE(needs_blocker_order(single));
		REQUIRE(single.stack.size() == 2);
		pass_both(single, catalog);
		pass_both(single, catalog);
		CHECK(find_permanent(single, atk)->plus_one_counters == 1);
		CHECK(single.players[1].life == 23);

		MatchState multi;
		multi.phase = Phase::combat_attackers;
		multi.active_player = 0;
		multi.priority_player = 0;
		const int matk = add_perm(multi, 0, "tricky_atk");
		const int mblk1 = add_perm(multi, 1, "stalwart_blk");
		const int mblk2 = add_perm(multi, 1, "bear");
		REQUIRE(declare_attackers(multi, catalog, 0, std::array<int, 1>{matk}));
		pass_both(multi, catalog);
		REQUIRE(declare_blockers(multi, catalog, 1,
								 std::array<BlockAssignment, 2>{BlockAssignment{mblk1, matk},
																BlockAssignment{mblk2, matk}}));
		REQUIRE(needs_blocker_order(multi));
		CHECK(multi.stack.empty()); // deferred until attacker declares blocker order
		REQUIRE(order_blockers(multi, catalog, 0, matk, std::array<int, 2>{mblk2, mblk1}));
		CHECK_FALSE(needs_blocker_order(multi));
		REQUIRE(multi.stack.size() == 2);
		pass_both(multi, catalog);
		pass_both(multi, catalog);
		CHECK(find_permanent(multi, matk)->plus_one_counters == 1);
		CHECK(multi.players[1].life == 23);
	}

	SUBCASE("TriggerDef::effects executes every untargeted and targeted effect in sequence")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		for (int i = 0; i < 3; ++i)
		{
			add_perm(m, 0, "swamp");
		}
		m.players[0].library = {"plains", "mountain"};
		m.players[0].hand = {"multi_trig"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog); // creature enters -> multi-effect trigger on stack
		const int mt_id = find_perm_id_by_card(m, "multi_trig", 0);
		REQUIRE(mt_id > 0);
		REQUIRE(m.stack.size() == 1);
		pass_both(m, catalog);
		CHECK(m.players[0].hand == std::vector<std::string>{"mountain"});
		CHECK(m.players[0].life == 23);
		CHECK(find_permanent(m, mt_id)->plus_one_counters == 2);

		MatchState m2;
		m2.phase = Phase::main_1;
		m2.active_player = 0;
		m2.priority_player = 0;
		for (int i = 0; i < 3; ++i)
		{
			add_perm(m2, 0, "mountain");
		}
		m2.players[0].library = {"plains"};
		m2.players[0].hand = {"multi_tgt_trig"};
		REQUIRE(cast_spell(m2, catalog, 0, 0));
		pass_both(m2, catalog);
		REQUIRE(needs_trigger_target(m2));
		REQUIRE(choose_trigger_target(m2, catalog, 0, Target{TargetKind::player, 1}));
		pass_both(m2, catalog);
		CHECK(m2.players[1].life == 18);
		CHECK(m2.players[0].hand == std::vector<std::string>{"plains"});
	}
}

TEST_CASE("wave1d: artifact token stacking in support slots and create_token_copy")
{
	CardCatalog catalog = make_test_catalog();

	CardDef coin_tok;
	coin_tok.id = "tok_coin";
	coin_tok.name = "Coin";
	coin_tok.type = CardType::artifact;
	coin_tok.is_token = true;
	catalog.add(coin_tok);

	CardDef mint = make_spell("mint_coins", "Mint Coins", "1", CardType::sorcery,
							  EffectKind::create_tokens, 2);
	if (mint.effects.empty())
		mint.effects.emplace_back();
	mint.effects[0].token_card_id = "tok_coin";
	catalog.add(mint);

	CardDef clone_spell = make_spell("clone_perm", "Clone Perm", "1U", CardType::sorcery,
									 EffectKind::create_token_copy, 1);
	if (clone_spell.effects.empty())
		clone_spell.effects.emplace_back();
	clone_spell.effects[0].target = EffectTarget::creature;
	clone_spell.effects[0].haste = true;
	clone_spell.effects[0].sacrifice_at_end_step = true;
	catalog.add(clone_spell);

	CardDef clone_art = make_spell("clone_art", "Clone Art", "1U", CardType::sorcery,
								   EffectKind::create_token_copy, 1);
	if (clone_art.effects.empty())
		clone_art.effects.emplace_back();
	clone_art.effects[0].target = EffectTarget::default_target;
	catalog.add(clone_art);

	CardDef landfall_watcher = make_creature("lf_watch", "Land Watcher", "1G", 1, 1);
	landfall_watcher.triggers.push_back(
		TriggerDef{TriggerEvent::when_land_enters,
				   {SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
	catalog.add(landfall_watcher);

	SUBCASE("same non-creature artifact tokens stack into one support slot and ignore attached "
			"supports")
	{
		MatchState m;
		m.config.max_support_slots = 1;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int bear_id = add_perm(m, 0, "bear");
		const int blade_id = add_perm(m, 0, "blade");
		find_permanent(m, blade_id)->attached_to = bear_id;
		CHECK(occupied_support_slots(m, catalog, 0) == 0);
		CHECK(has_slot_for_support(m, catalog, 0));

		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		m.players[0].hand = {"mint_coins", "mint_coins", "totem"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(occupied_support_slots(m, catalog, 0) == 1);
		CHECK_FALSE(has_slot_for_support(m, catalog, 0));
		CHECK(has_slot_for_token(m, catalog, 0, "tok_coin"));
		CHECK(has_token_stack(m, catalog, 0, "tok_coin"));
		CHECK(diagnose_cast_block(m, catalog, 0, 1) == CastBlockReason::no_support_slot);

		// Second mint_coins stacks onto the existing Coin token stack even at max_support_slots
		// == 1.
		REQUIRE(can_cast_card(m, catalog, 0, 0));
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		int coin_count = 0;
		for (const Permanent& p : m.battlefield)
		{
			if (p.controller == 0 && p.card_id == "tok_coin" && p.is_token)
			{
				++coin_count;
			}
		}
		CHECK(coin_count == 4);
		CHECK(occupied_support_slots(m, catalog, 0) == 1);
	}

	SUBCASE("create_token_copy copies creatures with haste/end-step sacrifice, supports, and lands")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int bear_id = add_perm(m, 0, "bear");
		const int tot_id = add_perm(m, 0, "totem");
		add_perm(m, 0, "lf_watch");
		const int isl_id = add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		m.players[0].hand = {"clone_perm"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bear_id}));
		pass_both(m, catalog);
		const Permanent* copy = nullptr;
		for (const Permanent& p : m.battlefield)
		{
			if (p.controller == 0 && p.card_id == "bear" && p.is_token)
			{
				copy = &p;
				break;
			}
		}
		REQUIRE(copy != nullptr);
		CHECK(copy->temp_keywords.has(Keyword::haste));
		CHECK_FALSE(copy->summoning_sick);
		CHECK(copy->sacrifice_at_end_step);
		CHECK(can_attack(m, *copy, catalog));
		const int copy_id = copy->instance_id;

		// Cast clone_art against support and land directly, and reject an aura at cast time.
		const int aura_m = add_perm(m, 0, "wings");
		find_permanent(m, aura_m)->attached_to = bear_id;
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		m.players[0].hand = {"clone_art", "clone_art"};
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, aura_m}));
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, tot_id}));
		pass_both(m, catalog);
		CHECK(has_token_stack(m, catalog, 0, "totem"));

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, isl_id}));
		pass_both(m, catalog);
		REQUIRE(m.stack.size() == 1); // landfall trigger queued
		pass_both(m, catalog);
		CHECK(m.players[0].life == 21);
		CHECK_FALSE(has_token_stack(m, catalog, 0, "island"));
		const bool has_island_token =
			std::any_of(m.battlefield.begin(), m.battlefield.end(), [](const Permanent& p) noexcept
						{ return p.controller == 0 && p.is_token && p.card_id == "island"; });
		CHECK(has_island_token);

		// Advance through end step -> temporary copy is sacrificed.
		pass_both(m, catalog); // main_1 -> combat_attackers
		REQUIRE(declare_attackers(m, catalog, 0, std::span<const int>{})); // -> main_2
		pass_both(m, catalog); // main_2 -> end (sacrifices token copy)
		CHECK(find_permanent(m, copy_id) == nullptr);
		CHECK(find_permanent(m, bear_id) != nullptr);

		// Exercise create_token_copy via activate_ability on a support and land, rejecting aura at
		// activation.
		CardDef copy_any_art = make_creature("copy_any_art", "Artificer", "1U", 1, 1);
		ActivatedAbilityDef copy_ab;
		copy_ab.label = "Copy";
		copy_ab.effects = {
			SpellEffect{EffectKind::create_token_copy, 1, 0, 0, EffectTarget::default_target}};
		copy_any_art.activated_abilities.push_back(copy_ab);
		catalog.add(copy_any_art);

		MatchState m2;
		m2.phase = Phase::main_1;
		m2.active_player = 0;
		m2.priority_player = 0;
		const int src_id = add_perm(m2, 0, "copy_any_art");
		const int totem2 = add_perm(m2, 0, "totem");
		const int land2 = add_perm(m2, 0, "island");
		const int host2 = add_perm(m2, 0, "bear");
		const int aura2 = add_perm(m2, 0, "wings");
		find_permanent(m2, aura2)->attached_to = host2;
		add_perm(m2, 0, "lf_watch");

		CHECK_FALSE(
			activate_ability(m2, catalog, 0, src_id, 0, Target{TargetKind::permanent, aura2}));

		REQUIRE(activate_ability(m2, catalog, 0, src_id, 0, Target{TargetKind::permanent, totem2}));
		pass_both(m2, catalog);
		CHECK(has_token_stack(m2, catalog, 0, "totem"));

		REQUIRE(activate_ability(m2, catalog, 0, src_id, 0, Target{TargetKind::permanent, land2}));
		pass_both(m2, catalog);
		REQUIRE(m2.stack.size() == 1); // landfall trigger queued
		pass_both(m2, catalog);
		CHECK(m2.players[0].life == 21);

		// Resolution-time fallback: even a synthetic StackItem targeting an aura creates no copy.
		const std::size_t before_aura = m2.battlefield.size();
		StackItem si;
		si.stack_id = m2.next_stack_id++;
		si.card_id = "copy_any_art";
		si.controller = 0;
		si.target = Target{TargetKind::permanent, aura2};
		si.kind = StackItemKind::triggered_ability;
		si.source_permanent_id = src_id;
		si.trigger_effect =
			SpellEffect{EffectKind::create_token_copy, 1, 0, 0, EffectTarget::default_target};
		m2.stack.push_back(std::move(si));
		pass_both(m2, catalog);
		CHECK(m2.battlefield.size() == before_aura); // auras cannot be token-copied
	}
}

TEST_CASE("wave1d: CostModifierDef, enters_tapped_scope, prevent_opponent_lifegain, and ward_delta")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("CostModifierDef discounts, taxes, scaling, ability discounts, and zero clamping")
	{
		CardDef disc;
		disc.id = "spell_disc";
		disc.name = "Spell Reducer";
		disc.cost = parse_mana_cost("2");
		disc.type = CardType::artifact;
		CostModifierDef c_disc;
		c_disc.scope = CostModifierScope::controller_spells;
		c_disc.generic_delta = -2;
		c_disc.noncreature_only = true;
		disc.cost_modifiers.push_back(c_disc);
		CostModifierDef ab_disc;
		ab_disc.scope = CostModifierScope::controller_abilities;
		ab_disc.generic_delta = -1;
		disc.cost_modifiers.push_back(ab_disc);
		catalog.add(disc);

		CardDef tax;
		tax.id = "tax_pillar";
		tax.name = "Tax Pillar";
		tax.cost = parse_mana_cost("2");
		tax.type = CardType::artifact;
		CostModifierDef opp_tax;
		opp_tax.scope = CostModifierScope::opponent_spells;
		opp_tax.generic_delta = 1;
		opp_tax.card_type = CardType::instant;
		tax.cost_modifiers.push_back(opp_tax);
		catalog.add(tax);

		CardDef scaler;
		scaler.id = "art_scaler";
		scaler.name = "Artifact Scaler";
		scaler.cost = parse_mana_cost("3");
		scaler.type = CardType::artifact;
		CostModifierDef scale_mod;
		scale_mod.scope = CostModifierScope::all_spells;
		scale_mod.generic_delta = 1;
		scale_mod.scale_per_matching_permanent = true;
		scale_mod.scale_card_type = CardType::artifact;
		scale_mod.scale_controller_only = true;
		scaler.cost_modifiers.push_back(scale_mod);
		catalog.add(scaler);

		CardDef pinger = make_creature("ping_ab", "Pinger", "1R", 1, 1);
		ActivatedAbilityDef ab;
		ab.label = "Ping";
		ab.mana_cost = parse_mana_cost("2R");
		ab.effects = {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}};
		pinger.activated_abilities.push_back(ab);
		catalog.add(pinger);

		MatchState m;
		add_perm(m, 0, "spell_disc");
		add_perm(m, 1, "tax_pillar");
		// draw2 costs 1U: discount -2 clamps generic to 0 -> U.
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 0, catalog.require("draw2"), {})) ==
			  "U");
		// giant costs 2G (creature): noncreature_only skips discount -> 2G.
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 0, catalog.require("giant"), {})) ==
			  "2G");
		// heal costs 1W (instant): -2 discount + 1 opponent tax = 0 generic -> W.
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 0, catalog.require("heal"), {})) ==
			  "W");
		// ability costs 2R: controller_abilities -1 -> 1R.
		CHECK(format_mana_cost(effective_ability_cost(
				  m, catalog, 0, catalog.require("ping_ab").activated_abilities[0], {},
				  &catalog.require("ping_ab"))) == "1R");

		// Scaling adds +1 per artifact controlled by scaler's controller (spell_disc + tax_pillar +
		// art_scaler = 2 owned by P0 if P0 owns scaler? Wait: P1 has tax_pillar).
		add_perm(m, 0, "art_scaler");
		// P0 controls 2 artifacts (spell_disc, art_scaler) -> all_spells gets +2; giant (2G) -> 4G.
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 0, catalog.require("giant"), {})) ==
			  "4G");
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 1, catalog.require("giant"), {})) ==
			  "4G");
	}

	SUBCASE("enters_tapped_scope forces matching entering permanents to enter tapped")
	{
		CardDef gate;
		gate.id = "tap_gate";
		gate.name = "Slowing Gate";
		gate.cost = parse_mana_cost("2");
		gate.type = CardType::artifact;
		StaticRuleDef r;
		r.enters_tapped_scope = PermanentScope::opponent_lands;
		gate.static_rules.push_back(r);
		StaticRuleDef r2;
		r2.enters_tapped_scope = PermanentScope::all_creatures;
		gate.static_rules.push_back(r2);
		catalog.add(gate);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 1, "tap_gate");
		CHECK(permanent_enters_tapped(m, catalog, 0, catalog.require("plains")));
		CHECK_FALSE(permanent_enters_tapped(m, catalog, 1, catalog.require("plains")));
		CHECK(permanent_enters_tapped(m, catalog, 0, catalog.require("bear")));
		CHECK(permanent_enters_tapped(m, catalog, 1, catalog.require("bear")));

		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		m.players[0].hand = {"plains", "bear"};
		REQUIRE(play_land(m, catalog, 0, 0, catalog.require("plains")));
		const int plains_id = find_perm_id_by_card(m, "plains", 0);
		REQUIRE(plains_id > 0);
		CHECK(find_permanent(m, plains_id)->tapped);

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		const int bear_id = find_perm_id_by_card(m, "bear", 0);
		REQUIRE(bear_id > 0);
		CHECK(find_permanent(m, bear_id)->tapped);
	}

	SUBCASE("prevent_opponent_lifegain blocks gain_life, drain_life gain, lifelink, and triggers")
	{
		CardDef anti_life;
		anti_life.id = "anti_life";
		anti_life.name = "Pale Censer";
		anti_life.cost = parse_mana_cost("2");
		anti_life.type = CardType::enchantment;
		StaticRuleDef r;
		r.prevent_opponent_lifegain = true;
		anti_life.static_rules.push_back(r);
		catalog.add(anti_life);

		CardDef watcher = make_creature("life_watch", "Life Watcher", "1W", 1, 1);
		watcher.triggers.push_back(
			TriggerDef{TriggerEvent::when_gains_life,
					   {SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self}}});
		catalog.add(watcher);

		CardDef drain =
			make_spell("drain3", "Drain 3", "2B", CardType::sorcery, EffectKind::drain_life, 3);
		catalog.add(drain);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 1, "anti_life");
		const int lw_id = add_perm(m, 0, "life_watch");
		CHECK(lifegain_prevented(m, catalog, 0));
		CHECK_FALSE(lifegain_prevented(m, catalog, 1));
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		m.players[0].hand = {"heal", "drain3"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(m.players[0].life == 20);
		CHECK(find_permanent(m, lw_id)->plus_one_counters == 0);

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(m.players[1].life == 17); // opponent still loses life
		CHECK(m.players[0].life == 20); // controller gain prevented
		CHECK(find_permanent(m, lw_id)->plus_one_counters == 0);

		// Lifelink combat damage is also prevented.
		m.phase = Phase::combat_attackers;
		const int pal_id = add_perm(m, 0, "paladin");
		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{pal_id}));
		pass_both(m, catalog);
		CHECK(m.players[1].life == 14);
		CHECK(m.players[0].life == 20);
		CHECK(find_permanent(m, lw_id)->plus_one_counters == 0);
	}

	SUBCASE(
		"aggregated static ward_delta and attached grants_ward_cost stack in effective_ward_cost")
	{
		CardDef base_ward = make_creature("base_ward", "Warded Bear", "1G", 2, 2);
		base_ward.ward_cost = 1;
		catalog.add(base_ward);

		CardDef ward_lord = make_creature("ward_lord", "Ward Lord", "2W", 2, 2);
		StaticBuffDef wb;
		wb.scope = StaticBuffScope::other_friendly_creatures;
		wb.ward_delta = 2;
		ward_lord.static_buffs.push_back(wb);
		catalog.add(ward_lord);

		CardDef ward_aura;
		ward_aura.id = "ward_aura";
		ward_aura.name = "Ward Mantle";
		ward_aura.cost = parse_mana_cost("W");
		ward_aura.type = CardType::enchantment;
		ward_aura.is_aura = true;
		ward_aura.grants_ward_cost = 1;
		catalog.add(ward_aura);

		MatchState m;
		const int wb_id = add_perm(m, 1, "base_ward");
		add_perm(m, 1, "ward_lord");
		add_perm(m, 1, "ward_lord");
		const int aura_id = add_perm(m, 1, "ward_aura");
		find_permanent(m, aura_id)->attached_to = wb_id;

		// 1 (base) + 2 + 2 (two lords) + 1 (aura) = 6.
		CHECK(effective_ward_cost(m, *find_permanent(m, wb_id), catalog) == 6);
		const ManaCost bolt_cost = effective_cast_cost(m, catalog, 0, catalog.require("bolt"),
													   Target{TargetKind::permanent, wb_id});
		CHECK(format_mana_cost(bolt_cost) == "6R");
	}
}

TEST_CASE("wave1d: diagnose_cast_block, compute_mana_shortfall, and unblocked CombatOutcomePreview")
{
	CardCatalog catalog = make_test_catalog();

	CardDef sac_spell =
		make_spell("sac_draw", "Sac Draw", "B", CardType::sorcery, EffectKind::draw_cards, 2);
	sac_spell.additional_cost = AdditionalCostDef{AdditionalCostKind::sacrifice_creature, 1};
	catalog.add(sac_spell);

	SUBCASE("diagnose_cast_block reports every blocking reason accurately")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"plains", "bolt",	  "bear",	  "totem",
							 "muster", "destroy", "sac_draw", "nonexistent"};
		m.players[0].graveyard = {"bear"};

		CHECK(diagnose_cast_block(m, catalog, 2, 0) == CastBlockReason::invalid_player);
		CHECK(diagnose_cast_block(m, catalog, 0, 99) == CastBlockReason::invalid_zone_index);
		CHECK(diagnose_cast_block(m, catalog, 0, 0) == CastBlockReason::is_land);
		CHECK(diagnose_cast_block(m, catalog, 0, 7) == CastBlockReason::unknown_card);
		CHECK(diagnose_cast_block(m, catalog, 0, 0, true) == CastBlockReason::no_flashback);
		CHECK(diagnose_cast_block(m, catalog, 0, 6) ==
			  CastBlockReason::insufficient_additional_cost);
		CHECK(diagnose_cast_block(m, catalog, 0, 5) == CastBlockReason::no_legal_target);
		CHECK(diagnose_cast_block(m, catalog, 0, 1) == CastBlockReason::insufficient_mana);

		m.priority_player = 1;
		CHECK(diagnose_cast_block(m, catalog, 0, 1) == CastBlockReason::not_your_priority);
		m.priority_player = 0;

		m.phase = Phase::combat_attackers;
		CHECK(diagnose_cast_block(m, catalog, 0, 2) == CastBlockReason::wrong_timing);
		m.phase = Phase::main_1;

		m.config.max_creature_slots = 1;
		add_perm(m, 0, "bear");
		CHECK(diagnose_cast_block(m, catalog, 0, 2) == CastBlockReason::no_creature_slot);
		CHECK(diagnose_cast_block(m, catalog, 0, 4) == CastBlockReason::no_token_slot);

		m.config.max_support_slots = 1;
		add_perm(m, 0, "totem");
		CHECK(diagnose_cast_block(m, catalog, 0, 3) == CastBlockReason::no_support_slot);

		m.set_pending_choice(PendingScry{0, {"plains"}, {}, {}, {}, 0, "", ""});
		CHECK(diagnose_cast_block(m, catalog, 0, 1) == CastBlockReason::pending_choice);
		m.clear_pending_choice();

		m.winner = 0;
		CHECK(diagnose_cast_block(m, catalog, 0, 1) == CastBlockReason::match_over);

		// CastBlockReason::none and aura targeting/Ward diagnostics.
		CardDef d_ward_bear = make_creature("d_ward_bear", "Diag Ward", "1G", 2, 2);
		d_ward_bear.ward_cost = 2;
		catalog.add(d_ward_bear);

		MatchState ma;
		ma.phase = Phase::main_1;
		ma.active_player = 0;
		ma.priority_player = 0;
		ma.players[0].hand = {"wings", "bolt"};
		CHECK(diagnose_cast_block(ma, catalog, 0, 0) == CastBlockReason::no_legal_target);
		add_perm(ma, 1, "d_ward_bear");
		add_perm(ma, 0, "island");
		add_perm(ma, 0, "plains");
		// Enough for wings base (1U) but not base + Ward(2).
		CHECK(diagnose_cast_block(ma, catalog, 0, 0) == CastBlockReason::insufficient_mana);
		add_perm(ma, 0, "plains");
		add_perm(ma, 0, "plains");
		CHECK(diagnose_cast_block(ma, catalog, 0, 0) == CastBlockReason::none);
		add_perm(ma, 0, "mountain");
		CHECK(diagnose_cast_block(ma, catalog, 0, 1) == CastBlockReason::none);

		// Modal spell diagnostic aggregation: no_token_slot, no_legal_target, insufficient_mana,
		// none.
		CardDef modal_tok_only;
		modal_tok_only.id = "modal_tok_only";
		modal_tok_only.name = "Dual Token Choice";
		modal_tok_only.cost = parse_mana_cost("1W");
		modal_tok_only.type = CardType::sorcery;
		modal_tok_only.modal_options = {
			ModalOption{"Soldier",
						{SpellEffect{EffectKind::create_tokens, 1, 0, 0,
									 EffectTarget::default_target, "tok_soldier"}}},
			ModalOption{"Spirit",
						{SpellEffect{EffectKind::create_tokens, 1, 0, 0,
									 EffectTarget::default_target, "tok_spirit"}}},
		};
		catalog.add(modal_tok_only);

		CardDef modal_mix;
		modal_mix.id = "modal_mix";
		modal_mix.name = "Token Or Counter";
		modal_mix.cost = parse_mana_cost("1U");
		modal_mix.type = CardType::instant;
		modal_mix.modal_options = {
			ModalOption{"Soldier",
						{SpellEffect{EffectKind::create_tokens, 1, 0, 0,
									 EffectTarget::default_target, "tok_soldier"}}},
			ModalOption{
				"Counter",
				{SpellEffect{EffectKind::counter_spell, 0, 0, 0, EffectTarget::default_target}}},
		};
		catalog.add(modal_mix);

		MatchState mm;
		mm.phase = Phase::main_1;
		mm.active_player = 0;
		mm.priority_player = 0;
		mm.config.max_creature_slots = 1;
		add_perm(mm, 0, "bear");
		mm.players[0].hand = {"modal_tok_only", "modal_mix"};
		// Both token modes blocked by full creature slots -> no_token_slot.
		CHECK(diagnose_cast_block(mm, catalog, 0, 0) == CastBlockReason::no_token_slot);
		// Mode 0 is no_token_slot while mode 1 is no_legal_target -> aggregates to no_legal_target.
		CHECK(diagnose_cast_block(mm, catalog, 0, 1) == CastBlockReason::no_legal_target);
		// Opening a creature slot makes mode 0 target-ok but mana-short -> insufficient_mana.
		mm.config.max_creature_slots = 2;
		CHECK(diagnose_cast_block(mm, catalog, 0, 1) == CastBlockReason::insufficient_mana);
		add_perm(mm, 0, "island");
		add_perm(mm, 0, "plains");
		CHECK(diagnose_cast_block(mm, catalog, 0, 1) == CastBlockReason::none);
	}

	SUBCASE("compute_mana_shortfall uses exact bipartite matching for multi-color lands")
	{
		MatchState m;
		add_perm(m, 0, "dual_wu");
		add_perm(m, 0, "dual_wu");

		const ManaShortfall ok = compute_mana_shortfall(m, catalog, 0, parse_mana_cost("WU"));
		CHECK(ok.affordable);
		CHECK(ok.total_short == 0);

		// Cost 1WB with two {WU} lands: one land pays W, B is short 1, second land pays generic 1.
		const ManaShortfall b_short = compute_mana_shortfall(m, catalog, 0, parse_mana_cost("1WB"));
		CHECK_FALSE(b_short.affordable);
		CHECK(b_short.colored_short[color_index(ManaColor::black)] == 1);
		CHECK(b_short.generic_short == 0);
		CHECK(b_short.total_short == 1);

		// Cost 2RR with one Mountain: short R (1) and generic (2) = 3 total.
		MatchState m2;
		add_perm(m2, 0, "mountain");
		const ManaShortfall r_short =
			compute_mana_shortfall(m2, catalog, 0, parse_mana_cost("2RR"));
		CHECK_FALSE(r_short.affordable);
		CHECK(r_short.colored_short[color_index(ManaColor::red)] == 1);
		CHECK(r_short.generic_short == 2);
		CHECK(r_short.total_short == 3);

		// Floating mana reduces shortfall.
		m2.players[0].mana_pool.add(ManaColor::red, 1);
		const ManaShortfall reduced =
			compute_mana_shortfall(m2, catalog, 0, parse_mana_cost("2RR"));
		CHECK(reduced.colored_short[color_index(ManaColor::red)] == 0);
		CHECK(reduced.generic_short == 2);
		CHECK(reduced.total_short == 2);
	}

	SUBCASE("CombatOutcomePreview projects unblocked face, double strike, trample, lifelink, and "
			"lifegain prevention")
	{
		catalog.add(make_creature("ds_life", "Twin Radiant", "2W", 3, 2,
								  {Keyword::double_strike, Keyword::lifelink}));
		catalog.add(make_creature("ds_tramp", "Twin Crusher", "3RG", 4, 4,
								  {Keyword::double_strike, Keyword::trample}));

		CardDef anti_life;
		anti_life.id = "no_lg";
		anti_life.name = "Null Lifegain";
		anti_life.cost = parse_mana_cost("2");
		anti_life.type = CardType::enchantment;
		StaticRuleDef r;
		r.prevent_opponent_lifegain = true;
		anti_life.static_rules.push_back(r);
		catalog.add(anti_life);

		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		const int ds_id = add_perm(m, 0, "ds_life");
		const int dt_id = add_perm(m, 0, "ds_tramp");
		const int blk_id =
			add_perm(m, 1, "bear"); // 2/2 blocker dies on first strike; 2 + 4 trample

		const auto prev =
			preview_combat_outcomes(m, catalog, std::array<int, 2>{ds_id, dt_id},
									std::array<BlockAssignment, 1>{BlockAssignment{blk_id, dt_id}});
		REQUIRE(prev.size() == 2);

		CHECK(prev[0].has_double_strike);
		CHECK(prev[0].strike_count == 2);
		CHECK(prev[0].unblocked_damage_to_player == 6);
		CHECK(prev[0].total_player_damage == 6);
		CHECK(prev[0].attacker_lifelink_gain == 6);

		CHECK(prev[1].has_double_strike);
		CHECK(prev[1].strike_count == 2);
		CHECK(prev[1].trample_damage_to_player == 6);
		CHECK(prev[1].total_player_damage == 6);
		CHECK(prev[1].dead_blocker_ids == std::vector<int>{blk_id});

		// Lifegain prevention zeroes lifelink gain in preview.
		add_perm(m, 1, "no_lg");
		const auto prev_no_lg = preview_combat_outcomes(m, catalog, std::array<int, 1>{ds_id},
														std::span<const BlockAssignment>{});
		REQUIRE(prev_no_lg.size() == 1);
		CHECK(prev_no_lg[0].attacker_lifelink_gain == 0);
		CHECK(prev_no_lg[0].total_player_damage == 6);
	}
}

TEST_CASE("wave1b: activate_ability with sacrifice_self fires when_any_creature_dies")
{
	CardCatalog catalog = make_test_catalog();

	CardDef sac_life_creature = make_creature("sac_life_c", "Martyr", "W", 1, 1);
	sac_life_creature.triggers.push_back(
		TriggerDef{TriggerEvent::when_dies,
				   {SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
	ActivatedAbilityDef sac_life_ab;
	sac_life_ab.label = "Sacrifice for life";
	sac_life_ab.sacrifice_self = true;
	sac_life_ab.effects = {
		SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}};
	sac_life_creature.activated_abilities.push_back(sac_life_ab);
	catalog.add(sac_life_creature);

	CardDef sac_mana_creature = make_creature("sac_mana_c", "Spark Vessel", "R", 1, 1);
	ActivatedAbilityDef sac_mana_ab;
	sac_mana_ab.label = "Sacrifice for red";
	sac_mana_ab.sacrifice_self = true;
	sac_mana_ab.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red}};
	sac_mana_creature.activated_abilities.push_back(sac_mana_ab);
	catalog.add(sac_mana_creature);

	CardDef death_watcher = make_creature("death_watcher", "Mourner", "1B", 1, 2);
	death_watcher.triggers.push_back(
		TriggerDef{TriggerEvent::when_any_creature_dies,
				   {SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target}}});
	catalog.add(death_watcher);

	SUBCASE("non-mana sacrifice_self fires own when_dies and both players' when_any_creature_dies")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int martyr = add_perm(m, 0, "sac_life_c");
		add_perm(m, 0, "death_watcher");
		add_perm(m, 1, "death_watcher");

		REQUIRE(activate_ability(m, catalog, 0, martyr, 0));
		CHECK(find_permanent(m, martyr) == nullptr);
		REQUIRE(m.players[0].graveyard.size() == 1);
		CHECK(m.players[0].graveyard[0] == "sac_life_c");

		while (!m.stack.empty())
		{
			pass_both(m, catalog);
		}
		// Player 0: +2 (ability) +1 (when_dies) +3 (friendly watcher) = 26
		// Player 1: +3 (opponent watcher) = 23
		CHECK(m.players[0].life == 26);
		CHECK(m.players[1].life == 23);
	}

	SUBCASE("pure-mana sacrifice_self adds mana immediately and still fires when_any_creature_dies")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int vessel = add_perm(m, 0, "sac_mana_c");
		add_perm(m, 0, "death_watcher");
		add_perm(m, 1, "death_watcher");

		REQUIRE(activate_ability(m, catalog, 0, vessel, 0));
		CHECK(find_permanent(m, vessel) == nullptr);
		CHECK(m.players[0].mana_pool.colored[color_index(ManaColor::red)] == 1);
		REQUIRE(m.stack.size() == 2);

		while (!m.stack.empty())
		{
			pass_both(m, catalog);
		}
		CHECK(m.players[0].life == 23);
		CHECK(m.players[1].life == 23);
	}

	SUBCASE("pure-mana add_mana with nullopt mana_color produces colorless mana and undoes cleanly")
	{
		CardDef waste_rock;
		waste_rock.id = "waste_rock";
		waste_rock.name = "Waste Prism";
		waste_rock.cost = parse_mana_cost("2");
		waste_rock.type = CardType::artifact;
		ActivatedAbilityDef tap_cc;
		tap_cc.label = "Add 2 colorless";
		tap_cc.tap = true;
		tap_cc.effects = {SpellEffect{
			EffectKind::add_mana, 2, 0, 0, EffectTarget::default_target, {}, std::nullopt}};
		waste_rock.activated_abilities.push_back(tap_cc);
		catalog.add(waste_rock);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int rock = add_perm(m, 0, "waste_rock");
		REQUIRE(activate_ability(m, catalog, 0, rock, 0));
		CHECK(m.stack.empty());
		CHECK(m.players[0].mana_pool.colorless == 2);
		CHECK(m.players[0].mana_pool.total() == 2);
		CHECK(find_permanent(m, rock)->tapped);
		REQUIRE(undo_last_action(m, catalog, 0));
		CHECK(m.players[0].mana_pool.colorless == 0);
		CHECK_FALSE(find_permanent(m, rock)->tapped);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}
}

TEST_CASE("wave1b: land when_enters and when_land_enters parity and enters-tapped static rule")
{
	CardCatalog catalog = make_test_catalog();

	CardDef etb_land = make_land("etb_forest", "Grove Shrine", ManaColor::green);
	etb_land.triggers.push_back(
		TriggerDef{TriggerEvent::when_enters,
				   {SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}});
	catalog.add(etb_land);

	CardDef self_tap_land = make_land("self_tap_land", "Damp Clearing", ManaColor::green);
	StaticRuleDef self_tap_rule;
	self_tap_rule.enters_tapped_scope = PermanentScope::all_lands;
	self_tap_land.static_rules.push_back(self_tap_rule);
	catalog.add(self_tap_land);

	CardDef tap_rule_ench;
	tap_rule_ench.id = "tap_all_lands";
	tap_rule_ench.name = "Root Lock";
	tap_rule_ench.cost = parse_mana_cost("1G");
	tap_rule_ench.type = CardType::enchantment;
	tap_rule_ench.static_rules.push_back(self_tap_rule);
	catalog.add(tap_rule_ench);

	CardDef landfall_bear = make_creature("landfall_bear", "Landfall Bear", "1G", 2, 2);
	landfall_bear.triggers.push_back(
		TriggerDef{TriggerEvent::when_land_enters,
				   {SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self}}});
	catalog.add(landfall_bear);

	catalog.add(make_spell("ramp", "Ramp", "1G", CardType::sorcery, EffectKind::fetch_basic_land));
	catalog.add(make_spell("copy_perm", "Mirror Copy", "1U", CardType::sorcery,
						   EffectKind::create_token_copy, 1));

	SUBCASE("4-arg play_land fires when_enters, rejects empty id, preserves undo for plain lands, "
			"and checks static enters_tapped")
	{
		MatchState m_empty;
		m_empty.phase = Phase::main_1;
		m_empty.active_player = 0;
		m_empty.priority_player = 0;
		m_empty.players[0].hand = {""};
		CardDef unnamed_land = make_land("", "Unnamed", ManaColor::green);
		CHECK_FALSE(play_land(m_empty, 0, 0, unnamed_land));

		MatchState m_plain;
		m_plain.phase = Phase::main_1;
		m_plain.active_player = 0;
		m_plain.priority_player = 0;
		m_plain.players[0].hand = {"forest"};
		REQUIRE(play_land(m_plain, 0, 0, catalog.require("forest")));
		CHECK(m_plain.stack.empty());
		REQUIRE(m_plain.player_controls[0].undo_stack.size() == 1);
		CHECK(m_plain.player_controls[0].undo_stack[0].kind == UndoActionKind::play_land);
		CHECK_FALSE(m_plain.battlefield[0].tapped);

		MatchState m_etb;
		m_etb.phase = Phase::main_1;
		m_etb.active_player = 0;
		m_etb.priority_player = 0;
		m_etb.players[0].hand = {"etb_forest"};
		REQUIRE(play_land(m_etb, 0, 0, etb_land));
		CHECK(m_etb.player_controls[0].undo_stack.empty());
		REQUIRE(m_etb.stack.size() == 1);
		pass_both(m_etb, catalog);
		CHECK(m_etb.players[0].life == 22);

		// A land carrying its own enters_tapped_scope static rule is NOT bypassed by 4-arg
		// play_land.
		MatchState m_self_tap;
		m_self_tap.phase = Phase::main_1;
		m_self_tap.active_player = 0;
		m_self_tap.priority_player = 0;
		add_perm(m_self_tap, 1, "self_tap_land");
		m_self_tap.players[0].hand = {"self_tap_land"};
		REQUIRE(play_land(m_self_tap, 0, 0, self_tap_land));
		CHECK(m_self_tap.battlefield.back().tapped);

		// 5-arg play_land evaluates external battlefield enters_tapped_scope and landfall triggers.
		MatchState m_full;
		m_full.phase = Phase::main_1;
		m_full.active_player = 0;
		m_full.priority_player = 0;
		const int lf = add_perm(m_full, 0, "landfall_bear");
		add_perm(m_full, 1, "tap_all_lands");
		m_full.players[0].hand = {"etb_forest"};
		REQUIRE(play_land(m_full, catalog, 0, 0, etb_land));
		CHECK(m_full.battlefield.back().tapped);
		REQUIRE(m_full.stack.size() == 2);
		while (!m_full.stack.empty())
		{
			pass_both(m_full, catalog);
		}
		CHECK(m_full.players[0].life == 22);
		CHECK(find_permanent(m_full, lf)->plus_one_counters == 1);
	}

	SUBCASE("fetch_basic_land auto-fetch triggers both when_enters and when_land_enters")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int lf = add_perm(m, 0, "landfall_bear");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		m.players[0].hand = {"ramp"};
		m.players[0].library = {"etb_forest"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog); // resolve ramp -> auto-fetch etb_forest -> enqueue 2 triggers
		REQUIRE(m.stack.size() == 2);
		while (!m.stack.empty())
		{
			pass_both(m, catalog);
		}
		CHECK(m.players[0].life == 22);
		CHECK(find_permanent(m, lf)->plus_one_counters == 1);
	}

	SUBCASE("resolve_land_fetch triggers both when_enters and when_land_enters")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int lf = add_perm(m, 0, "landfall_bear");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		m.players[0].hand = {"ramp"};
		m.players[0].library = {"plains", "etb_forest"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		REQUIRE(needs_land_fetch(m));
		REQUIRE(resolve_land_fetch(m, catalog, 0, ManaColor::green));
		REQUIRE(m.stack.size() == 2);
		while (!m.stack.empty())
		{
			pass_both(m, catalog);
		}
		CHECK(m.players[0].life == 22);
		CHECK(find_permanent(m, lf)->plus_one_counters == 1);
	}

	SUBCASE("create_token_copy of a land triggers when_enters once and when_land_enters")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int lf = add_perm(m, 0, "landfall_bear");
		const int shrine = add_perm(m, 0, "etb_forest");
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		m.players[0].hand = {"copy_perm"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, shrine}));
		pass_both(m, catalog);
		REQUIRE(m.stack.size() == 2);
		while (!m.stack.empty())
		{
			pass_both(m, catalog);
		}
		CHECK(m.players[0].life == 22);
		CHECK(find_permanent(m, lf)->plus_one_counters == 1);
	}
}

TEST_CASE("wave1b: armed combat_attackers phase stop with 0 attackers and re-equip priority action")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE(
		"armed combat_attackers stop opens priority with attackers_declared and skips to main_2")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		// No creatures on board at all -> 0 legal attackers.
		set_phase_stop(m, 0, Phase::combat_attackers, true, true);
		REQUIRE(any_phase_stop_armed(m, Phase::combat_attackers));

		pass_both(m, catalog);
		CHECK(m.phase == Phase::combat_attackers);
		CHECK(m.combat.attackers_declared);
		CHECK(m.combat.attackers.empty());
		CHECK(m.priority_player == 0);
		CHECK_FALSE(needs_attacker_declaration(m));

		pass_both(m, catalog);
		CHECK(m.phase == Phase::main_2);
		CHECK(m.priority_player == 0);
	}

	SUBCASE("has_any_legal_priority_action includes re-equipping already-attached equipment only "
			"when another host exists")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int blade_id = add_perm(m, 0, "blade");
		const int host_1 = add_perm(m, 0, "bear");
		find_permanent(m, blade_id)->attached_to = host_1;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		// Tap lands? No, keep them untapped so equip is affordable; player already played a land.
		m.players[0].lands_played_this_turn = 1;

		// Only host_1 exists (already equipped) -> no legal re-equip action.
		CHECK_FALSE(has_any_legal_priority_action(m, catalog, 0));

		// Adding a second friendly creature unlocks re-equipping blade_id -> priority action true.
		add_perm(m, 0, "bear");
		CHECK(has_any_legal_priority_action(m, catalog, 0));
	}
}

TEST_CASE("wave1b: CostModifierDef on equip/cycle/abilities and static ward_delta on triggers and "
		  "non-creatures")
{
	CardCatalog catalog = make_test_catalog();

	CardDef discount_ench;
	discount_ench.id = "ab_discount";
	discount_ench.name = "Forge Discount";
	discount_ench.cost = parse_mana_cost("1W");
	discount_ench.type = CardType::enchantment;
	CostModifierDef ab_mod;
	ab_mod.scope = CostModifierScope::controller_abilities;
	ab_mod.generic_delta = -1;
	discount_ench.cost_modifiers.push_back(ab_mod);
	catalog.add(discount_ench);

	CardDef tax_ench;
	tax_ench.id = "ab_tax";
	tax_ench.name = "Heavy Gears";
	tax_ench.cost = parse_mana_cost("1W");
	tax_ench.type = CardType::enchantment;
	CostModifierDef tax_mod;
	tax_mod.scope = CostModifierScope::controller_abilities;
	tax_mod.generic_delta = 1;
	tax_ench.cost_modifiers.push_back(tax_mod);
	catalog.add(tax_ench);

	CardDef cycler = make_creature("cycler_2", "Scout", "2R", 2, 2);
	cycler.cycling_cost = parse_mana_cost("2");
	catalog.add(cycler);

	CardDef ping_ab_art;
	ping_ab_art.id = "ping_art";
	ping_ab_art.name = "Spark Wand";
	ping_ab_art.cost = parse_mana_cost("1");
	ping_ab_art.type = CardType::artifact;
	ActivatedAbilityDef ping_ab;
	ping_ab.label = "Ping 1";
	ping_ab.mana_cost = parse_mana_cost("2");
	ping_ab.tap = true;
	ping_ab.effects = {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}};
	ping_ab_art.activated_abilities.push_back(ping_ab);
	catalog.add(ping_ab_art);

	CardDef warded_supp;
	warded_supp.id = "warded_totem";
	warded_supp.name = "Ward Relic";
	warded_supp.cost = parse_mana_cost("2");
	warded_supp.type = CardType::artifact;
	warded_supp.ward_cost = 2;
	catalog.add(warded_supp);

	CardDef ward_aura_ench;
	ward_aura_ench.id = "ward_banner";
	ward_aura_ench.name = "Aegis Banner";
	ward_aura_ench.cost = parse_mana_cost("1W");
	ward_aura_ench.type = CardType::enchantment;
	StaticBuffDef ward_buff;
	ward_buff.scope = StaticBuffScope::friendly_creatures;
	ward_buff.ward_delta = 2;
	ward_aura_ench.static_buffs.push_back(ward_buff);
	catalog.add(ward_aura_ench);

	CardDef ward_bear = make_creature("ward_bear", "Warded Bear", "1G", 2, 2);
	ward_bear.ward_cost = 1;
	catalog.add(ward_bear);

	CardDef huge_ward_bear = make_creature("huge_ward", "Infinite Ward", "1G", 2, 2);
	huge_ward_bear.ward_cost = std::numeric_limits<int>::max() - 1;
	catalog.add(huge_ward_bear);

	CardDef huge_ward_aura;
	huge_ward_aura.id = "huge_ward_aura";
	huge_ward_aura.name = "Huge Ward Aura";
	huge_ward_aura.cost = parse_mana_cost("1W");
	huge_ward_aura.type = CardType::enchantment;
	huge_ward_aura.is_aura = true;
	huge_ward_aura.grants_ward_cost = 100;
	catalog.add(huge_ward_aura);

	SUBCASE("CostModifierDef controller_abilities discounts and taxes equip, cycle, and activated "
			"abilities")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int blade_id = add_perm(m, 0, "blade"); // equip_cost = 2
		const int bear_id = add_perm(m, 0, "bear");
		const int wand_id = add_perm(m, 0, "ping_art");
		add_perm(m, 0, "ab_discount");
		add_perm(m, 0, "plains");
		m.players[0].hand = {"cycler_2"};
		m.players[0].library = {"mountain"};

		CHECK(effective_equip_cost(m, catalog, 0, catalog.require("blade")).generic == 1);
		CHECK(effective_cycling_cost(m, catalog, 0, cycler).generic == 1);
		CHECK(effective_ability_cost(m, catalog, 0, ping_ab, {}, &ping_ab_art).generic == 1);

		// With 1 land, discounted cycling succeeds and taps that 1 land.
		CHECK(can_cycle_card(m, catalog, 0, 0));
		REQUIRE(cycle_card(m, catalog, 0, 0));
		CHECK(m.players[0].hand.size() == 1);
		CHECK(m.players[0].hand[0] == "mountain");

		// Untap and verify discounted equip succeeds with 1 land (puts equip ability on stack).
		for (Permanent& p : m.battlefield)
			p.tapped = false;
		CHECK(can_activate_equip(m, catalog, 0, blade_id, bear_id));
		REQUIRE(activate_equip(m, catalog, 0, blade_id, bear_id));
		pass_both(m, catalog);
		CHECK(find_permanent(m, blade_id)->attached_to == bear_id);

		// Add two tax enchantments (net +1) -> equip cost becomes 3, cycling becomes 3.
		add_perm(m, 0, "ab_tax");
		add_perm(m, 0, "ab_tax");
		const int bear_2 = add_perm(m, 0, "bear");
		add_perm(m, 0, "plains"); // 2 lands total
		for (Permanent& p : m.battlefield)
			p.tapped = false;
		m.players[0].hand = {"cycler_2"};
		CHECK(effective_equip_cost(m, catalog, 0, catalog.require("blade")).generic == 3);
		CHECK(effective_cycling_cost(m, catalog, 0, cycler).generic == 3);
		CHECK_FALSE(can_activate_equip(m, catalog, 0, blade_id, bear_2));
		CHECK_FALSE(activate_equip(m, catalog, 0, blade_id, bear_2));
		CHECK_FALSE(can_cycle_card(m, catalog, 0, 0));
		CHECK_FALSE(cycle_card(m, catalog, 0, 0));
		CHECK(effective_ability_cost(m, catalog, 0, ping_ab, {}, &ping_ab_art).generic == 3);
		CHECK_FALSE(can_activate_ability(m, catalog, 0, wand_id, 0));
	}

	SUBCASE("effective_ward_cost clamps INT_MAX overflow and is enforced on triggered abilities "
			"for creatures and non-creatures")
	{
		MatchState m_ovf;
		const int hb = add_perm(m_ovf, 0, "huge_ward");
		const int ha = add_perm(m_ovf, 0, "huge_ward_aura");
		find_permanent(m_ovf, ha)->attached_to = hb;
		add_perm(m_ovf, 0, "ward_banner");
		CHECK(effective_ward_cost(m_ovf, *find_permanent(m_ovf, hb), catalog) ==
			  std::numeric_limits<int>::max());

		// Creature target with base ward 1 + static ward_delta 2 = 3.
		MatchState m_trig;
		m_trig.phase = Phase::main_1;
		m_trig.active_player = 0;
		m_trig.priority_player = 0;
		const int target_c = add_perm(m_trig, 1, "ward_bear");
		add_perm(m_trig, 1, "ward_banner");
		CHECK(effective_ward_cost(m_trig, *find_permanent(m_trig, target_c), catalog) == 3);

		PendingTrigger c_trig;
		c_trig.controller = 0;
		c_trig.source_card_id = "spark_etb";
		c_trig.source_permanent_id = 99;
		c_trig.event = TriggerEvent::when_enters;
		c_trig.effect = SpellEffect{EffectKind::destroy_creature, 0, 0, 0, EffectTarget::creature};
		m_trig.pending_triggers.push_back(c_trig);

		add_perm(m_trig, 0, "plains");
		add_perm(m_trig, 0, "plains");
		CHECK(legal_targets_for_pending_trigger(m_trig, catalog, c_trig).empty());
		CHECK_FALSE(
			choose_trigger_target(m_trig, catalog, 0, Target{TargetKind::permanent, target_c}));

		add_perm(m_trig, 0, "plains"); // 3 open mana
		const std::vector<Target> c_targets =
			legal_targets_for_pending_trigger(m_trig, catalog, c_trig);
		REQUIRE(c_targets.size() == 1);
		CHECK(c_targets[0] == Target{TargetKind::permanent, target_c});
		REQUIRE(choose_trigger_target(m_trig, catalog, 0, Target{TargetKind::permanent, target_c}));
		int tapped_lands = 0;
		for (const Permanent& p : m_trig.battlefield)
		{
			if (p.controller == 0 && p.tapped)
				++tapped_lands;
		}
		CHECK(tapped_lands == 3);

		// Non-creature permanent target with ward 2.
		MatchState m_supp;
		m_supp.phase = Phase::main_1;
		m_supp.active_player = 0;
		m_supp.priority_player = 0;
		const int supp_id = add_perm(m_supp, 1, "warded_totem");
		PendingTrigger s_trig;
		s_trig.controller = 0;
		s_trig.source_card_id = "spark_etb";
		s_trig.source_permanent_id = 99;
		s_trig.event = TriggerEvent::when_enters;
		s_trig.effect =
			SpellEffect{EffectKind::destroy_support, 0, 0, 0, EffectTarget::default_target};
		m_supp.pending_triggers.push_back(s_trig);

		add_perm(m_supp, 0, "plains");
		CHECK(legal_targets_for_pending_trigger(m_supp, catalog, s_trig).empty());
		CHECK_FALSE(
			choose_trigger_target(m_supp, catalog, 0, Target{TargetKind::permanent, supp_id}));

		add_perm(m_supp, 0, "plains");
		const std::vector<Target> s_targets =
			legal_targets_for_pending_trigger(m_supp, catalog, s_trig);
		REQUIRE(s_targets.size() == 1);
		CHECK(s_targets[0] == Target{TargetKind::permanent, supp_id});
		REQUIRE(choose_trigger_target(m_supp, catalog, 0, Target{TargetKind::permanent, supp_id}));
		int supp_tapped = 0;
		for (const Permanent& p : m_supp.battlefield)
		{
			if (p.controller == 0 && p.tapped)
				++supp_tapped;
		}
		CHECK(supp_tapped == 2);
	}
}

TEST_CASE("wave1c: minus-one counters, 704.5q annihilation, keyword counters, stun counters, and "
		  "charge counters")
{
	CardCatalog catalog = make_test_catalog();
	CardDef wither_sp = make_spell("wither_sp", "Blight Mark", "B", CardType::instant,
								   EffectKind::add_minus_counters, 1);
	catalog.add(wither_sp);
	CardDef wither_two = make_spell("wither_two", "Double Blight", "1B", CardType::instant,
									EffectKind::add_minus_counters, 2);
	catalog.add(wither_two);

	CardDef kw_spell = make_spell("kw_spell", "Wing Rune", "U", CardType::instant,
								  EffectKind::add_keyword_counter);
	kw_spell.effects[0].grants_keywords.add(Keyword::flying);
	catalog.add(kw_spell);

	CardDef stun_spell = make_spell("stun_spell", "Frost Lock", "U", CardType::instant,
									EffectKind::add_stun_counters, 2);
	catalog.add(stun_spell);

	CardDef charge_spell = make_spell("charge_spell", "Fuel Cell", "1", CardType::instant,
									  EffectKind::add_charge_counters, 2);
	catalog.add(charge_spell);

	CardDef battery =
		make_spell("battery", "Arc Reactor", "2", CardType::artifact, EffectKind::none);
	ActivatedAbilityDef charge_ab;
	charge_ab.label = "Discharge";
	charge_ab.charge_cost = 2;
	charge_ab.effects = {SpellEffect{EffectKind::deal_damage, 3, 0, 0, EffectTarget::any}};
	battery.activated_abilities.push_back(charge_ab);
	catalog.add(battery);

	SUBCASE("Rule 704.5q cancels +1/+1 and -1/-1 counters before toughness SBA")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int b1 = add_perm(m, 0, "bear");
		find_permanent(m, b1)->plus_one_counters = 3;
		m.players[0].hand = {"wither_sp"};
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, b1}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, b1) != nullptr);
		CHECK(find_permanent(m, b1)->plus_one_counters == 2);
		CHECK(find_permanent(m, b1)->minus_one_counters == 0);
		CHECK(effective_power(m, *find_permanent(m, b1), catalog) == 4);

		// Equal 2/2 annihilate to 0/0.
		m.players[0].hand = {"wither_two"};
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, b1}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, b1) != nullptr);
		CHECK(find_permanent(m, b1)->plus_one_counters == 0);
		CHECK(find_permanent(m, b1)->minus_one_counters == 0);

		// -1/-1 killing a 2/2 via toughness <= 0.
		m.players[0].hand = {"wither_two"};
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, b1}));
		pass_both(m, catalog);
		CHECK(find_permanent(m, b1) == nullptr);

		// 0/0 creature with 2 +1/+1 and 2 -1/-1 cancels to 0/0 and dies to toughness SBA.
		CardDef zero = make_creature("zero_c", "Zero", "G", 0, 0);
		catalog.add(zero);
		const int z = add_perm(m, 0, "zero_c");
		find_permanent(m, z)->plus_one_counters = 2;
		find_permanent(m, z)->minus_one_counters = 2;
		check_state_based_actions(m, catalog);
		CHECK(find_permanent(m, z) == nullptr);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}

	SUBCASE("keyword_counters persist across turn cleanup")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains", "plains"};
		m.players[1].library = {"plains", "plains"};
		add_perm(m, 0, "island");
		const int bear0 = add_perm(m, 0, "bear");
		const int bear1 = add_perm(m, 1, "bear");
		m.players[0].hand = {"kw_spell"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bear0}));
		pass_both(m, catalog);
		CHECK(effective_keywords(m, *find_permanent(m, bear0), catalog).has(Keyword::flying));
		CHECK_FALSE(can_block(m, *find_permanent(m, bear1), *find_permanent(m, bear0), catalog));

		while (m.turn_number == 1)
		{
			if (needs_attacker_declaration(m))
			{
				REQUIRE(declare_attackers(m, catalog, m.active_player, {}));
			}
			else if (needs_cleanup_discard(m))
			{
				REQUIRE(discard_card(m, catalog, m.active_player, 0));
			}
			else
			{
				pass_both(m, catalog);
			}
		}
		CHECK(effective_keywords(m, *find_permanent(m, bear0), catalog).has(Keyword::flying));
	}

	SUBCASE("stun_counters consume 1 instead of untapping only while tapped")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "island");
		const int tapped_bear = add_perm(m, 0, "bear");
		const int untapped_bear = add_perm(m, 0, "bear");
		find_permanent(m, tapped_bear)->tapped = true;
		find_permanent(m, untapped_bear)->stun_counters = 2;
		m.players[0].hand = {"stun_spell"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, tapped_bear}));
		pass_both(m, catalog);
		CHECK(find_permanent(m, tapped_bear)->stun_counters == 2);

		untap_step(m, 0);
		CHECK(find_permanent(m, tapped_bear)->tapped);
		CHECK(find_permanent(m, tapped_bear)->stun_counters == 1);
		CHECK(find_permanent(m, untapped_bear)->stun_counters == 2); // untapped stays untouched

		untap_step(m, 0);
		CHECK(find_permanent(m, tapped_bear)->tapped);
		CHECK(find_permanent(m, tapped_bear)->stun_counters == 0);

		untap_step(m, 0);
		CHECK_FALSE(find_permanent(m, tapped_bear)->tapped);
		CHECK(find_permanent(m, tapped_bear)->stun_counters == 0);
	}

	SUBCASE("add_charge_counters targets non-creature permanents and pays charge_cost")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		const int bat = add_perm(m, 0, "battery");
		m.players[0].hand = {"charge_spell"};

		CHECK_FALSE(can_activate_ability(m, catalog, 0, bat, 0));
		REQUIRE(is_valid_effect_target(m, catalog, 0, charge_spell.effects.front(),
									   Target{TargetKind::permanent, bat}));
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bat}));
		pass_both(m, catalog);
		CHECK(find_permanent(m, bat)->charge_counters == 2);
		CHECK(can_activate_ability(m, catalog, 0, bat, 0));

		REQUIRE(activate_ability(m, catalog, 0, bat, 0, Target{TargetKind::player, 1}));
		CHECK(find_permanent(m, bat)->charge_counters == 0);
		pass_both(m, catalog);
		CHECK(m.players[1].life == 17);
		CHECK_FALSE(can_activate_ability(m, catalog, 0, bat, 0));
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}
}

TEST_CASE("wave1c: combinable ModifierFlags and asymmetric MatchRuleOverrides / EmblemDef")
{
	SUBCASE("ModifierFlags bitmask helpers and effective_modifiers")
	{
		CHECK(parse_modifier_flag(to_string(ModifierFlag::peasant)) == ModifierFlag::peasant);
		CHECK(parse_modifier_flag(to_string(ModifierFlag::tribal)) == ModifierFlag::tribal);
		CHECK_THROWS_AS(parse_modifier_flag("invalid_mod"), std::invalid_argument);

		ModifierFlags mf = ModifierFlags::from_modifier(DuelModifier::turbo_mana);
		CHECK(mf.has(ModifierFlag::turbo_mana));
		CHECK(mf.has(DuelModifier::turbo_mana));
		mf.add(ModifierFlag::peasant);
		mf.toggle(ModifierFlag::tribal);
		CHECK(mf.count() == 3);
		mf.toggle(ModifierFlag::tribal);
		CHECK_FALSE(mf.has(ModifierFlag::tribal));
		mf.remove(ModifierFlag::peasant);
		CHECK(mf.count() == 1);
		mf.clear();
		CHECK(mf.empty());
		CHECK(mf.has(DuelModifier::none));

		MatchRulesConfig cfg;
		cfg.modifier = DuelModifier::pauper;
		cfg.modifiers.add(ModifierFlag::singleton);
		const ModifierFlags eff = cfg.effective_modifiers();
		CHECK(eff.has(ModifierFlag::pauper));
		CHECK(eff.has(ModifierFlag::singleton));
		CHECK(cfg.has_modifier(DuelModifier::pauper));
		CHECK(cfg.has_modifier(ModifierFlag::singleton));
	}

	SUBCASE("combining turbo_mana, fast_start, emblem_power, and emblem_draw")
	{
		CardCatalog catalog = make_test_catalog();
		const std::vector<std::string> deck(20, "plains");
		ModifierFlags mods;
		mods.add(ModifierFlag::turbo_mana);
		mods.add(ModifierFlag::fast_start);
		mods.add(ModifierFlag::emblem_power);
		mods.add(ModifierFlag::emblem_draw);
		mods.add(ModifierFlag::peasant);
		mods.add(ModifierFlag::tribal);

		MatchState m = create_match(deck, deck, 77ULL, 4, 4, mods);
		CHECK(m.players[0].life == 15);
		CHECK(m.players[1].life == 15);
		CHECK(m.config.has_modifier(ModifierFlag::peasant));
		CHECK(m.config.has_modifier(ModifierFlag::tribal));

		// turbo_mana permits 2 lands per turn.
		REQUIRE(play_land(m, catalog, 0, 0, *catalog.find("plains")));
		REQUIRE(play_land(m, catalog, 0, 0, *catalog.find("plains")));
		CHECK_FALSE(can_play_land(m, catalog, 0, 0));

		// emblem_power buffs creatures +1/+1.
		const int b = add_perm(m, 0, "bear");
		CHECK(effective_power(m, *find_permanent(m, b), catalog) == 3);
		CHECK(effective_toughness(m, *find_permanent(m, b), catalog) == 3);

		// emblem_draw draws 2 cards in player 1's draw step.
		const std::size_t p1_hand_before = m.players[1].hand.size();
		while (m.active_player == 0)
		{
			if (needs_attacker_declaration(m))
			{
				REQUIRE(declare_attackers(m, catalog, 0, {}));
			}
			else if (needs_cleanup_discard(m))
			{
				REQUIRE(discard_card(m, catalog, 0, 0));
			}
			else
			{
				pass_both(m, catalog);
			}
		}
		CHECK(m.players[1].hand.size() == p1_hand_before + 2);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}

	SUBCASE("asymmetric MatchRuleOverrides and EmblemDef static buff + trigger isolation")
	{
		CardCatalog catalog = make_test_catalog();
		const std::vector<std::string> deck(20, "plains");

		MatchRuleOverrides ov;
		ov.sides[0].starting_life = 25;
		ov.sides[0].starting_hand_size = 5;
		StaticBuffDef buff0;
		buff0.scope = StaticBuffScope::friendly_creatures;
		buff0.power_delta = 2;
		buff0.toughness_delta = 1;
		buff0.keywords.add(Keyword::vigilance);
		buff0.protection_colors.add(ManaColor::white);
		EmblemDef emb0;
		emb0.id = ""; // empty id maps to "emblem"
		emb0.label = "Seat0 Crown";
		emb0.static_buffs.push_back(buff0);
		emb0.triggers.push_back(TriggerDef{
			TriggerEvent::at_upkeep,
			{SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}});
		ov.sides[0].emblems.push_back(emb0);

		ov.sides[1].starting_life = 12;
		ov.sides[1].starting_hand_size = 3;
		ov.sides[1].emblems.push_back(EmblemDef{
			"opp_crest",
			"Seat1 Crest",
			{},
			{TriggerDef{
				TriggerEvent::at_upkeep,
				{SpellEffect{EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target}}}}});

		ModifierFlags mods;
		mods.add(ModifierFlag::fast_start); // per-side life overrides must win
		MatchState m = create_match_with_mulligan(deck, deck, 99ULL, 0, 4, 4, mods, ov);
		CHECK(m.players[0].life == 25);
		CHECK(m.players[1].life == 12);
		CHECK(m.players[0].hand.size() == 5);
		CHECK(m.players[1].hand.size() == 3);

		REQUIRE(keep_hand(m, 0));
		REQUIRE(keep_hand(m, 1));
		const int b0 = add_perm(m, 0, "bear");
		const int b1 = add_perm(m, 1, "bear");
		const EffectiveStats s0 = effective_stats(m, *find_permanent(m, b0), catalog);
		const EffectiveStats s1 = effective_stats(m, *find_permanent(m, b1), catalog);
		CHECK(s0.power == 4);
		CHECK(s0.toughness == 3);
		CHECK(s0.keywords.has(Keyword::vigilance));
		CHECK(s0.protection_colors.has(ManaColor::white));
		CHECK(s1.power == 2);
		CHECK(s1.toughness == 2);
		CHECK_FALSE(s1.keywords.has(Keyword::vigilance));
		CHECK(s1.protection_colors.empty());

		// Advance to player 1's upkeep: only seat 1's emblem fires.
		while (m.active_player == 0)
		{
			if (needs_attacker_declaration(m))
			{
				REQUIRE(declare_attackers(m, catalog, m.active_player, {}));
			}
			else if (needs_cleanup_discard(m))
			{
				REQUIRE(discard_card(m, catalog, m.active_player, 0));
			}
			else
			{
				pass_both(m, catalog);
			}
		}
		REQUIRE(m.stack.size() == 1);
		CHECK(m.stack[0].controller == 1);
		CHECK(m.stack[0].card_id == "opp_crest");
		CHECK(m.stack[0].source_permanent_id == 0);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
		pass_both(m, catalog);
		CHECK(m.players[0].life == 24);
		CHECK(m.players[1].life == 13);

		// Advance to player 0's turn 3 upkeep: seat 0's empty-ID emblem ("emblem") fires.
		while (m.active_player == 1)
		{
			if (needs_attacker_declaration(m))
			{
				REQUIRE(declare_attackers(m, catalog, m.active_player, {}));
			}
			else if (needs_cleanup_discard(m))
			{
				REQUIRE(discard_card(m, catalog, m.active_player, 0));
			}
			else
			{
				pass_both(m, catalog);
			}
		}
		REQUIRE(m.stack.size() == 1);
		CHECK(m.stack[0].controller == 0);
		CHECK(m.stack[0].card_id == "emblem");
		CHECK(m.stack[0].source_permanent_id == 0);
		err.clear();
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
		pass_both(m, catalog);
		CHECK(m.players[0].life == 26);

		// Invalid overrides throw.
		MatchRuleOverrides bad_life;
		bad_life.sides[0].starting_life = 0;
		CHECK_THROWS_AS(create_match_with_mulligan(deck, deck, 1ULL, 0, 4, 4, {}, bad_life),
						std::invalid_argument);
		MatchRuleOverrides bad_hand;
		bad_hand.sides[1].starting_hand_size = -1;
		CHECK_THROWS_AS(create_match_with_mulligan(deck, deck, 1ULL, 0, 4, 4, {}, bad_hand),
						std::invalid_argument);
	}
}

TEST_CASE("wave1c: exile_instead_of_graveyard self_only")
{
	CardCatalog catalog = make_test_catalog();
	CardDef self_exiler = make_creature("self_exiler", "Rift Martyr", "B", 1, 1);
	self_exiler.replacements.push_back(
		ReplacementDef{ReplacementKind::exile_instead_of_graveyard, 0, true, true});
	self_exiler.triggers.push_back(
		TriggerDef{TriggerEvent::when_dies,
				   {SpellEffect{EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target}}});
	self_exiler.triggers.push_back(
		TriggerDef{TriggerEvent::when_leaves_battlefield,
				   {SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}});
	catalog.add(self_exiler);

	CardDef watcher = make_creature("death_watcher", "Soul Watcher", "B", 1, 1);
	watcher.triggers.push_back(
		TriggerDef{TriggerEvent::when_any_creature_dies,
				   {SpellEffect{EffectKind::deal_damage, 3, 0, 0, EffectTarget::default_target}}});
	catalog.add(watcher);

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	add_perm(m, 0, "swamp");
	add_perm(m, 0, "swamp");
	add_perm(m, 0, "swamp");
	add_perm(m, 0, "swamp");
	add_perm(m, 0, "swamp");
	add_perm(m, 0, "swamp");
	add_perm(m, 0, "swamp");
	m.players[0].hand = {"self_exiler", "destroy", "destroy"};
	REQUIRE(cast_spell(m, catalog, 0, 0));
	pass_both(m, catalog);
	int exiler_id = 0;
	for (const Permanent& p : m.battlefield)
	{
		if (p.card_id == "self_exiler")
		{
			exiler_id = p.instance_id;
		}
	}
	REQUIRE(exiler_id > 0);
	add_perm(m, 0, "death_watcher");
	const int bystander_id = add_perm(m, 0, "bear");

	// self_only must not affect another creature dying while self_exiler is on the battlefield.
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bystander_id}));
	pass_both(m, catalog);
	REQUIRE(needs_trigger_target(m)); // death_watcher targets any via deal_damage
	REQUIRE(choose_trigger_target(m, catalog, 0, Target{TargetKind::player, 1}));
	REQUIRE_FALSE(m.stack.empty());
	pass_both(m, catalog);
	CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(), "bear") !=
		  m.players[0].graveyard.end());
	CHECK(m.players[0].exile.empty());
	CHECK(m.players[1].life == 17);

	REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, exiler_id}));
	pass_both(m, catalog);
	REQUIRE_FALSE(m.stack.empty());
	pass_both(m, catalog);

	REQUIRE(m.players[0].exile.size() == 1);
	CHECK(m.players[0].exile[0] == "self_exiler");
	CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(), "self_exiler") ==
		  m.players[0].graveyard.end());
	CHECK(m.players[0].life == 22);
	CHECK(m.players[1].life == 17);
	std::string err;
	CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
}

TEST_CASE(
	"w6a: sacrifice_creature cost allows casting creature and token spells on full board (F0041)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef ash_fiend = make_creature("f0041_ash", "Cinder Fiend", "1B", 4, 3);
	ash_fiend.additional_cost = AdditionalCostDef{AdditionalCostKind::sacrifice_creature, 1};
	catalog.add(ash_fiend);

	CardDef sac_muster = make_spell("f0041_muster", "Grim Muster", "1W", CardType::sorcery,
									EffectKind::create_tokens, 2);
	if (sac_muster.effects.empty())
		sac_muster.effects.emplace_back();
	sac_muster.effects[0].token_card_id = "tok_soldier";
	sac_muster.additional_cost = AdditionalCostDef{AdditionalCostKind::sacrifice_creature, 1};
	catalog.add(sac_muster);

	// Creature spell with sacrifice_creature on full 4-slot board.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.config.max_creature_slots = 4;
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int bear_id = add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		m.players[0].hand = {"f0041_ash"};

		CHECK(can_cast_card(m, catalog, 0, 0));
		CastOptions opts;
		opts.additional_cost_perm_id = bear_id;
		REQUIRE(cast_spell(m, catalog, 0, 0, opts));
		pass_both(m, catalog);
		CHECK(occupied_creature_slots(m, catalog, 0) == 4);
		bool found_ash = false;
		for (const Permanent& p : m.battlefield)
		{
			if (p.controller == 0 && p.card_id == "f0041_ash")
			{
				found_ash = true;
			}
		}
		CHECK(found_ash);
	}

	// Token-creating spell with sacrifice_creature on full 4-slot board.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.config.max_creature_slots = 4;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		const int bear_id = add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		m.players[0].hand = {"f0041_muster"};

		CHECK(can_cast_card(m, catalog, 0, 0));
		CastOptions opts;
		opts.additional_cost_perm_id = bear_id;
		REQUIRE(cast_spell(m, catalog, 0, 0, opts));
		pass_both(m, catalog);
		CHECK(occupied_creature_slots(m, catalog, 0) == 4);
	}

	// Sacrificing 1 of 2 stacked tokens does not free a slot on a full board.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.config.max_creature_slots = 4;
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int bear_id = add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		const int tok_a = add_perm(m, 0, "tok_soldier");
		const int tok_b = add_perm(m, 0, "tok_soldier");
		find_permanent(m, tok_a)->is_token = true;
		find_permanent(m, tok_b)->is_token = true;
		m.players[0].hand = {"f0041_ash"};

		CHECK(can_cast_card(m, catalog, 0, 0));
		CastOptions bad_opts;
		bad_opts.additional_cost_perm_id = tok_a;
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, bad_opts));
		CastOptions ok_opts;
		ok_opts.additional_cost_perm_id = bear_id;
		CHECK(cast_spell(m, catalog, 0, 0, ok_opts));
	}
}

TEST_CASE("w6a: create_token_copy with use_x and X == 0 creates zero copies (F0048)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef x_clone = make_spell("f0048_x_clone", "Echo Split", "U", CardType::sorcery,
								 EffectKind::create_token_copy, 0);
	x_clone.has_x_cost = true;
	if (x_clone.effects.empty())
		x_clone.effects.emplace_back();
	x_clone.effects[0].use_x = true;
	x_clone.effects[0].target = EffectTarget::creature;
	catalog.add(x_clone);

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	add_perm(m, 0, "island");
	add_perm(m, 0, "island");
	add_perm(m, 0, "island");
	add_perm(m, 0, "island");
	const int bear_id = add_perm(m, 0, "bear");
	m.players[0].hand = {"f0048_x_clone", "f0048_x_clone"};

	CastOptions zero_opts;
	zero_opts.target = Target{TargetKind::permanent, bear_id};
	zero_opts.chosen_x = 0;
	REQUIRE(cast_spell(m, catalog, 0, 0, zero_opts));
	pass_both(m, catalog);

	int bear_count = 0;
	for (const Permanent& p : m.battlefield)
	{
		if (p.card_id == "bear")
		{
			++bear_count;
		}
	}
	CHECK(bear_count == 1);

	CastOptions two_opts;
	two_opts.target = Target{TargetKind::permanent, bear_id};
	two_opts.chosen_x = 2;
	REQUIRE(cast_spell(m, catalog, 0, 0, two_opts));
	pass_both(m, catalog);

	bear_count = 0;
	for (const Permanent& p : m.battlefield)
	{
		if (p.card_id == "bear")
		{
			++bear_count;
		}
	}
	CHECK(bear_count == 3);
}

TEST_CASE(
	"w6a: create_tokens and create_token_copy initialize Saga lore counter and Chapter I (F0049)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef tok_saga =
		make_spell("f0049_tok_saga", "Saga Echo", "", CardType::enchantment, EffectKind::none);
	tok_saga.is_token = true;
	tok_saga.saga_chapters.push_back(
		SagaChapterDef{1, "I", {SpellEffect{EffectKind::gain_life, 2}}});
	tok_saga.saga_chapters.push_back(
		SagaChapterDef{2, "II", {SpellEffect{EffectKind::draw_cards, 1}}});
	catalog.add(tok_saga);

	CardDef summon_saga = make_spell("f0049_summon", "Conjure Saga", "1W", CardType::sorcery,
									 EffectKind::create_tokens, 1);
	if (summon_saga.effects.empty())
		summon_saga.effects.emplace_back();
	summon_saga.effects[0].token_card_id = "f0049_tok_saga";
	catalog.add(summon_saga);

	CardDef one_ch_saga =
		make_spell("f0049_one_ch", "Brief Ode", "W", CardType::enchantment, EffectKind::none);
	one_ch_saga.saga_chapters.push_back(
		SagaChapterDef{1, "I", {SpellEffect{EffectKind::gain_life, 3}}});
	catalog.add(one_ch_saga);

	CardDef clone_perm = make_spell("f0049_clone", "Mirror Saga", "1U", CardType::sorcery,
									EffectKind::create_token_copy, 1);
	if (clone_perm.effects.empty())
		clone_perm.effects.emplace_back();
	clone_perm.effects[0].target = EffectTarget::default_target;
	catalog.add(clone_perm);

	// create_tokens with a 2-chapter Saga token.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		m.players[0].hand = {"f0049_summon"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);

		const Permanent* tok = nullptr;
		for (const Permanent& p : m.battlefield)
		{
			if (p.card_id == "f0049_tok_saga")
			{
				tok = &p;
			}
		}
		REQUIRE(tok != nullptr);
		CHECK(tok->is_token);
		CHECK(tok->saga_lore_counters == 1);
		CHECK_FALSE(tok->saga_final_chapter_queued);
		REQUIRE(m.stack.size() == 1);
		CHECK(m.stack[0].saga_chapter == 1);
		pass_both(m, catalog);
		CHECK(m.players[0].life == 22);
	}

	// create_token_copy targeting a 1-chapter Saga sets lore=1, final queued, and triggers Chapter
	// I.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		const int orig_id = add_perm(m, 0, "f0049_one_ch");
		find_permanent(m, orig_id)->saga_lore_counters = 1;
		m.players[0].hand = {"f0049_clone"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, orig_id}));
		pass_both(m, catalog);

		const Permanent* copy = nullptr;
		for (const Permanent& p : m.battlefield)
		{
			if (p.card_id == "f0049_one_ch" && p.is_token)
			{
				copy = &p;
			}
		}
		REQUIRE(copy != nullptr);
		CHECK(copy->saga_lore_counters == 1);
		CHECK(copy->saga_final_chapter_queued);
		REQUIRE(m.stack.size() == 1);
		CHECK(m.stack[0].saga_chapter == 1);
		const int copy_id = copy->instance_id;
		pass_both(m, catalog);
		CHECK(m.players[0].life == 23);
		CHECK(find_permanent(m, copy_id) == nullptr);
	}
}

TEST_CASE("d4a: Saga final chapter ending in PendingChoice stays alive until choice resolves "
		  "(F0020 F0115 F0122)")
{
	auto make_saga =
		[](const char* id, EffectKind kind, int amount, bool buff_opp_toughness = false)
	{
		CardDef saga;
		saga.id = id;
		saga.name = id;
		saga.cost = parse_mana_cost("R");
		saga.type = CardType::enchantment;
		saga.subtypes = {"Saga"};
		SagaChapterDef ch1;
		ch1.chapter = 1;
		ch1.effects = {SpellEffect{kind, amount}};
		saga.saga_chapters.push_back(ch1);
		if (buff_opp_toughness)
		{
			StaticBuffDef buff;
			buff.scope = StaticBuffScope::opponent_creatures;
			buff.toughness_delta = 2;
			saga.static_buffs.push_back(buff);
		}
		return saga;
	};

	CardCatalog catalog = make_test_catalog();
	catalog.add(make_saga("f0020_scry", EffectKind::scry, 1));
	catalog.add(make_saga("f0020_disc", EffectKind::discard_opponent, 1));
	catalog.add(make_saga("f0020_sac", EffectKind::opponent_sacrifices, 1, true));
	catalog.add(make_saga("f0020_fetch", EffectKind::fetch_basic_land, 1));
	catalog.add(make_creature("f0020_imp", "Fragile Imp", "B", 1, 1));
	CardDef rel;
	rel.id = "f0020_relic";
	rel.name = "Plain Relic";
	rel.cost = parse_mana_cost("1");
	rel.type = CardType::artifact;
	catalog.add(rel);

	auto find_perm_id = [](const MatchState& m, const char* card_id)
	{
		for (const Permanent& p : m.battlefield)
		{
			if (p.card_id == card_id)
			{
				return p.instance_id;
			}
		}
		return 0;
	};

	SUBCASE("scry final chapter")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"f0020_scry"};
		m.players[0].library = {"plains", "island"};
		add_perm(m, 0, "mountain");

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		const int saga_id = find_perm_id(m, "f0020_scry");
		REQUIRE(saga_id > 0);
		pass_both(m, catalog);

		REQUIRE(needs_scry_choice(m));
		CHECK(find_permanent(m, saga_id) != nullptr);
		CHECK(m.pending_scry()->after_source_permanent_id == saga_id);
		CHECK(m.pending_scry()->after_effects.empty());
		std::string inv_err;
		CHECK(check_match_invariants(m, catalog, &inv_err));

		REQUIRE(resolve_scry_choice(m, catalog, 0, false));
		CHECK_FALSE(needs_scry_choice(m));
		CHECK(find_permanent(m, saga_id) == nullptr);
		CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(),
						"f0020_scry") != m.players[0].graveyard.end());
		CHECK(check_match_invariants(m, catalog, &inv_err));
	}

	SUBCASE("discard_opponent final chapter")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"f0020_disc"};
		m.players[1].hand = {"plains"};
		add_perm(m, 0, "mountain");

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		const int saga_id = find_perm_id(m, "f0020_disc");
		REQUIRE(saga_id > 0);
		pass_both(m, catalog);

		REQUIRE(needs_forced_discard(m));
		CHECK(find_permanent(m, saga_id) != nullptr);
		CHECK(m.pending_discard()->after_source_permanent_id == saga_id);
		CHECK(m.pending_discard()->after_effects.empty());
		std::string inv_err;
		CHECK(check_match_invariants(m, catalog, &inv_err));

		REQUIRE(resolve_forced_discard(m, catalog, 1, 0));
		CHECK_FALSE(needs_forced_discard(m));
		CHECK(find_permanent(m, saga_id) == nullptr);
		CHECK(check_match_invariants(m, catalog, &inv_err));
	}

	SUBCASE("opponent_sacrifices final chapter with toughness buff avoids premature SBA softlock")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"f0020_sac"};
		add_perm(m, 0, "mountain");
		const int imp_id = add_perm(m, 1, "f0020_imp");
		const int imp2_id = add_perm(m, 1, "f0020_imp");
		add_perm(m, 1, "f0020_relic");

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		const int saga_id = find_perm_id(m, "f0020_sac");
		REQUIRE(saga_id > 0);
		// Mark 1 damage on both 1/1 imps (effective toughness is 3 while the Saga lives).
		find_permanent(m, imp_id)->damage = 1;
		find_permanent(m, imp2_id)->damage = 1;
		pass_both(m, catalog);

		REQUIRE(needs_forced_sacrifice(m));
		CHECK(find_permanent(m, saga_id) != nullptr);
		CHECK(find_permanent(m, imp_id) != nullptr);
		CHECK(find_permanent(m, imp2_id) != nullptr);
		CHECK(m.pending_sacrifice()->after_source_permanent_id == saga_id);
		CHECK(m.pending_sacrifice()->after_effects.empty());
		std::string inv_err;
		CHECK(check_match_invariants(m, catalog, &inv_err));

		REQUIRE(resolve_forced_sacrifice(m, catalog, 1, imp_id));
		CHECK_FALSE(needs_forced_sacrifice(m));
		CHECK(find_permanent(m, imp_id) == nullptr);
		CHECK(find_permanent(m, saga_id) == nullptr);
		// Once the Saga leaves, the surviving imp loses +0/+2 and dies to marked damage in SBA.
		CHECK(find_permanent(m, imp2_id) == nullptr);
		CHECK(check_match_invariants(m, catalog, &inv_err));
	}

	SUBCASE("fetch_basic_land final chapter")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"f0020_fetch"};
		m.players[0].library = {"plains", "island"};
		add_perm(m, 0, "mountain");

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		const int saga_id = find_perm_id(m, "f0020_fetch");
		REQUIRE(saga_id > 0);
		pass_both(m, catalog);

		REQUIRE(needs_land_fetch(m));
		CHECK(find_permanent(m, saga_id) != nullptr);
		CHECK(m.pending_land_fetch()->after_source_permanent_id == saga_id);
		CHECK(m.pending_land_fetch()->after_effects.empty());
		std::string inv_err;
		CHECK(check_match_invariants(m, catalog, &inv_err));

		REQUIRE(resolve_land_fetch(m, catalog, 0, ManaColor::white));
		CHECK_FALSE(needs_land_fetch(m));
		CHECK(find_permanent(m, saga_id) == nullptr);
		CHECK(check_match_invariants(m, catalog, &inv_err));
	}
}

TEST_CASE("d4a: spell post-resolution zone move is deferred until PendingChoice finishes (F0044)")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_spell("f0044_edict", "Grave Decree", "B", CardType::sorcery,
						   EffectKind::opponent_sacrifices, 1));
	CardDef scry_fb =
		make_spell("f0044_scry_fb", "Echo Scry", "U", CardType::sorcery, EffectKind::scry, 1);
	scry_fb.flashback_cost = parse_mana_cost("U");
	catalog.add(scry_fb);
	catalog.add(make_spell("f0044_bolt", "Fizzle Bolt", "R", CardType::instant,
						   EffectKind::deal_damage, 2));
	catalog.add(make_creature("f0044_dummy", "Dummy", "1", 1, 1));

	CardDef exiler = make_creature("f0044_exiler", "Void Keeper", "2B", 2, 2);
	ReplacementDef rep;
	rep.kind = ReplacementKind::exile_instead_of_graveyard;
	rep.controller_only = false;
	rep.self_only = false;
	exiler.replacements.push_back(rep);
	catalog.add(exiler);

	SUBCASE(
		"sacrificing exile_instead_of_graveyard creature lets resolving edict land in graveyard")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"f0044_edict"};
		add_perm(m, 0, "swamp");
		const int exiler_id = add_perm(m, 1, "f0044_exiler");
		// Second creature forces a PendingSacrifice choice instead of auto-sacrifice.
		add_perm(m, 1, "f0044_dummy");
		const std::size_t cards_before = total_cards_in_match(m);

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);

		REQUIRE(needs_forced_sacrifice(m));
		CHECK(m.pending_sacrifice()->defer_spell_move);
		CHECK(m.pending_sacrifice()->deferred_spell_card_id == "f0044_edict");
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile.empty());
		CHECK(total_cards_in_match(m) == cards_before);
		std::string inv_err;
		CHECK(check_match_invariants(m, catalog, &inv_err));

		REQUIRE(resolve_forced_sacrifice(m, catalog, 1, exiler_id));
		CHECK(find_permanent(m, exiler_id) == nullptr);
		CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(),
						"f0044_edict") != m.players[0].graveyard.end());
		CHECK(std::find(m.players[0].exile.begin(), m.players[0].exile.end(), "f0044_edict") ==
			  m.players[0].exile.end());
		CHECK(total_cards_in_match(m) == cards_before);
	}

	SUBCASE("flashback spell waits for PendingScry before moving to exile")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].graveyard = {"f0044_scry_fb"};
		m.players[0].library = {"plains", "island"};
		add_perm(m, 0, "island");
		const std::size_t cards_before = total_cards_in_match(m);

		REQUIRE(cast_flashback(m, catalog, 0, 0));
		pass_both(m, catalog);

		REQUIRE(needs_scry_choice(m));
		CHECK(m.pending_scry()->defer_spell_move);
		CHECK(m.pending_scry()->deferred_spell_from_flashback);
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile.empty());
		CHECK(total_cards_in_match(m) == cards_before);

		REQUIRE(resolve_scry_choice(m, catalog, 0, false));
		CHECK(m.players[0].graveyard.empty());
		REQUIRE(m.players[0].exile.size() == 1);
		CHECK(m.players[0].exile[0] == "f0044_scry_fb");
		CHECK(total_cards_in_match(m) == cards_before);
	}

	SUBCASE("fizzled spell still moves to graveyard immediately")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"f0044_bolt"};
		add_perm(m, 0, "mountain");
		const int dummy_id = add_perm(m, 1, "f0044_dummy");

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, dummy_id}));
		m.battlefield.pop_back();
		pass_both(m, catalog);

		CHECK_FALSE(m.has_pending_choice());
		REQUIRE(m.players[0].graveyard.size() == 1);
		CHECK(m.players[0].graveyard[0] == "f0044_bolt");
	}
}

TEST_CASE("m13 v5: delve, escape, convoke, kicker, loyalty allies, and multi-face cards")
{
	CardCatalog catalog = make_test_catalog();

	CardDef delve_draw = make_spell("delve_draw", "Delve Insight", "4U", CardType::sorcery,
									EffectKind::draw_cards, 2);
	delve_draw.has_delve = true;
	catalog.add(delve_draw);

	CardDef escape_bear = make_creature("escape_bear", "Risen Cub", "1G", 2, 2);
	escape_bear.escape_cost = parse_mana_cost("2G");
	escape_bear.escape_exile_count = 2;
	catalog.add(escape_bear);

	CardDef escape_bolt = make_spell("escape_bolt", "Repeating Spark", "1R", CardType::instant,
									 EffectKind::deal_damage, 2);
	escape_bolt.escape_cost = parse_mana_cost("2R");
	escape_bolt.escape_exile_count = 2;
	catalog.add(escape_bolt);

	CardDef convoke_giant = make_creature("convoke_giant", "Guild Giant", "1GU", 4, 4);
	convoke_giant.has_convoke = true;
	catalog.add(convoke_giant);

	CardDef gu_elf = make_creature("gu_elf", "Hybrid Elf", "GU", 1, 1);
	catalog.add(gu_elf);

	CardDef colorless_myr = make_creature("myr", "Tin Construct", "2", 1, 1);
	colorless_myr.color.reset();
	catalog.add(colorless_myr);

	CardDef kicker_bolt = make_spell("kicker_bolt", "Charged Bolt", "R", CardType::instant,
									 EffectKind::deal_damage, 2);
	kicker_bolt.kicker_cost = parse_mana_cost("1R");
	kicker_bolt.kicked_effects = {
		SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}};
	catalog.add(kicker_bolt);

	CardDef kicker_bear = make_creature("kicker_bear", "Growth Bear", "1G", 2, 2);
	kicker_bear.kicker_cost = parse_mana_cost("1G");
	kicker_bear.kicked_plus_counters = 2;
	catalog.add(kicker_bear);

	CardDef ally_hero;
	ally_hero.id = "ally_hero";
	ally_hero.name = "Club Captain";
	ally_hero.cost = parse_mana_cost("2W");
	ally_hero.type = CardType::ally;
	ally_hero.starting_loyalty = 3;
	ally_hero.loyalty_abilities.push_back(LoyaltyAbilityDef{
		"+1 Rally",
		1,
		{SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}},
		std::nullopt});
	EmblemDef captain_emblem;
	captain_emblem.id = "captain_emblem";
	captain_emblem.label = "Captain's Anthem";
	captain_emblem.static_buffs.push_back(
		StaticBuffDef{StaticBuffScope::friendly_creatures, {}, 1, 1, {}, 0, {}});
	ally_hero.loyalty_abilities.push_back(LoyaltyAbilityDef{"-3 Anthem", -3, {}, captain_emblem});
	catalog.add(ally_hero);

	CardDef dfc_wolf = make_creature("dfc_wolf", "Night Scout", "1G", 2, 2);
	dfc_wolf.multi_face_kind = MultiFaceKind::transform_dfc;
	dfc_wolf.activated_abilities.push_back(ActivatedAbilityDef{
		"Transform",
		{},
		false,
		false,
		false,
		false,
		{SpellEffect{EffectKind::transform_permanent, 0, 0, 0, EffectTarget::self}}});
	CardFaceDef wolf_back;
	wolf_back.name = "Moon Stalker";
	wolf_back.type = CardType::creature;
	wolf_back.color = ManaColor::green;
	wolf_back.power = 4;
	wolf_back.toughness = 4;
	wolf_back.keywords.add(Keyword::trample);
	dfc_wolf.back_face = wolf_back;
	catalog.add(dfc_wolf);

	CardDef adv_knight = make_creature("adv_knight", "Quest Knight", "2W", 3, 2);
	adv_knight.multi_face_kind = MultiFaceKind::adventure;
	CardFaceDef adv_back;
	adv_back.name = "Quick Draw";
	adv_back.cost = parse_mana_cost("W");
	adv_back.type = CardType::instant;
	adv_back.effects = {SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target}};
	adv_knight.back_face = adv_back;
	catalog.add(adv_knight);

	CardDef adv_scry = make_creature("adv_scry", "Seer Knight", "2U", 2, 2);
	adv_scry.multi_face_kind = MultiFaceKind::adventure;
	CardFaceDef adv_scry_back;
	adv_scry_back.name = "Peek Ahead";
	adv_scry_back.cost = parse_mana_cost("U");
	adv_scry_back.type = CardType::sorcery;
	adv_scry_back.effects = {SpellEffect{EffectKind::scry, 1, 0, 0, EffectTarget::default_target}};
	adv_scry.back_face = adv_scry_back;
	catalog.add(adv_scry);

	CardDef mdfc_card =
		make_spell("mdfc_card", "Sky Bolt", "1R", CardType::instant, EffectKind::deal_damage, 2);
	mdfc_card.multi_face_kind = MultiFaceKind::modal_dfc;
	CardFaceDef mdfc_land;
	mdfc_land.name = "Sky Peak";
	mdfc_land.type = CardType::land;
	mdfc_land.produces_colors = {ManaColor::red};
	mdfc_land.enters_tapped = false;
	mdfc_card.back_face = mdfc_land;
	catalog.add(mdfc_card);

	SUBCASE("enum round-trip codecs")
	{
		CHECK(to_string(CardType::ally) == "ally");
		CHECK(parse_card_type("ally") == CardType::ally);
		CHECK(to_string(EffectKind::transform_permanent) == "transform_permanent");
		CHECK(parse_effect_kind("transform_permanent") == EffectKind::transform_permanent);
		CHECK(to_string(MultiFaceKind::none) == "none");
		CHECK(parse_multi_face_kind("adventure") == MultiFaceKind::adventure);
		CHECK(parse_multi_face_kind("transform_dfc") == MultiFaceKind::transform_dfc);
		CHECK(parse_multi_face_kind("modal_dfc") == MultiFaceKind::modal_dfc);
		CHECK(parse_multi_face_kind("") == MultiFaceKind::none);
		CHECK(parse_command_kind(to_string(CommandKind::cast_escape)) == CommandKind::cast_escape);
		CHECK(parse_command_kind(to_string(CommandKind::cast_adventure_exile)) ==
			  CommandKind::cast_adventure_exile);
		CHECK(parse_command_kind(to_string(CommandKind::activate_loyalty_ability)) ==
			  CommandKind::activate_loyalty_ability);
	}

	SUBCASE("delve reduces generic cost capped at generic requirement and validates indices")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "island");
		m.players[0].hand = {"delve_draw"};
		m.players[0].graveyard = {"bear", "bear", "bear", "bear", "bear"};
		m.players[0].library = {"plains", "mountain", "forest"};
		CHECK(can_cast_card(m, catalog, 0, 0));

		// Reject duplicate delve indices.
		CastOptions bad_dup;
		bad_dup.delve_exile_indices = {0, 0, 1, 2};
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, bad_dup));

		// Reject excess delve indices (generic cost is 4, so 5 cards must fail).
		CastOptions bad_excess;
		bad_excess.delve_exile_indices = {0, 1, 2, 3, 4};
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, bad_excess));
		CHECK(m.players[0].graveyard.size() == 5);

		// Valid delve of 4 cards pays the full 4 generic; only 1 Island needed!
		CastOptions opts;
		opts.delve_exile_indices = {0, 1, 2, 3};
		REQUIRE(cast_spell(m, catalog, 0, 0, opts));
		CHECK(m.players[0].graveyard.size() == 1);
		CHECK(m.players[0].exile.size() == 4);
		pass_both(m, catalog);
		CHECK(m.players[0].hand.size() == 2);
		std::string err;
		CHECK(check_match_invariants(m, catalog, &err));
	}

	SUBCASE("escape casts permanents to battlefield and spells back to graveyard")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "forest");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "mountain");
		m.players[0].graveyard = {"escape_bear", "plains", "island"};
		REQUIRE(can_cast_escape(m, catalog, 0, 0));

		// Wrong exile count rejected.
		CastOptions bad;
		bad.escape_exile_indices = {1};
		CHECK_FALSE(cast_escape(m, catalog, 0, 0, bad));

		// Self-exile rejected.
		bad.escape_exile_indices = {0, 1};
		CHECK_FALSE(cast_escape(m, catalog, 0, 0, bad));

		MatchState initial = m;
		CastOptions esc;
		esc.escape_exile_indices = {1, 2};
		REQUIRE(cast_escape(m, catalog, 0, 0, esc));
		CHECK(m.stack.back().from_escape);
		CHECK(m.players[0].exile.size() == 2);
		CHECK(m.players[0].graveyard.empty());
		pass_both(m, catalog);
		CHECK(occupied_creature_slots(m, catalog, 0) == 1);
		CHECK(m.players[0].exile.size() == 2);

		// Verify replay of cast_escape command.
		MatchState replayed;
		const ReplayResult rr = replay_commands(initial, catalog, m.command_log, replayed, true);
		CHECK(rr.ok);
		CHECK(occupied_creature_slots(replayed, catalog, 0) == 1);

		// Escaped instant returns to graveyard (not exiled).
		MatchState ms;
		ms.phase = Phase::main_1;
		ms.active_player = 0;
		ms.priority_player = 0;
		add_perm(ms, 0, "mountain");
		add_perm(ms, 0, "plains");
		add_perm(ms, 0, "island");
		ms.players[0].graveyard = {"escape_bolt", "plains", "forest"};
		CastOptions ebolt;
		ebolt.target = Target{TargetKind::player, 1};
		ebolt.escape_exile_indices = {1, 2};
		REQUIRE(cast_escape(ms, catalog, 0, 0, ebolt));
		pass_both(ms, catalog);
		CHECK(ms.players[1].life == 18);
		REQUIRE(ms.players[0].graveyard.size() == 1);
		CHECK(ms.players[0].graveyard[0] == "escape_bolt");
		CHECK(ms.players[0].exile.size() == 2);
	}

	SUBCASE("convoke uses bipartite color matching and allows summoning-sick creatures")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		// Only 1 Forest (produces G); convoke a summoning-sick {G,U} elf for U
		// and a summoning-sick colorless Myr for {1}!
		add_perm(m, 0, "forest");
		const int elf_id = add_perm(m, 0, "gu_elf");
		find_permanent(m, elf_id)->summoning_sick = true;
		const int myr_id = add_perm(m, 0, "myr");
		find_permanent(m, myr_id)->summoning_sick = true;
		m.players[0].hand = {"convoke_giant"};
		CHECK(can_cast_card(m, catalog, 0, 0));

		CastOptions opts;
		opts.convoke_perm_ids = {elf_id, myr_id};
		REQUIRE(cast_spell(m, catalog, 0, 0, opts));
		CHECK(find_permanent(m, elf_id)->tapped);
		CHECK(find_permanent(m, myr_id)->tapped);
		pass_both(m, catalog);
		CHECK(occupied_creature_slots(m, catalog, 0) == 3);

		// Regression: {W}{U} spell (generic=0) with {W,U} creature listed BEFORE {W} creature
		// must use exact bipartite matching (A -> U, B -> W) and leave unrelated floating mana
		// untouched.
		CardDef wu_convoke = make_creature("wu_convoke", "Sky Warden", "WU", 2, 3);
		wu_convoke.has_convoke = true;
		catalog.add(wu_convoke);
		CardDef wu_ally = make_creature("wu_ally", "Azure Squire", "WU", 1, 1);
		catalog.add(wu_ally);
		CardDef w_ally = make_creature("w_ally", "Plain Squire", "W", 1, 1);
		catalog.add(w_ally);

		MatchState mw;
		mw.phase = Phase::main_1;
		mw.active_player = 0;
		mw.priority_player = 0;
		const int a_id = add_perm(mw, 0, "wu_ally");
		const int b_id = add_perm(mw, 0, "w_ally");
		mw.players[0].mana_pool.add(ManaColor::red, 1);
		mw.players[0].hand = {"wu_convoke"};
		CastOptions wu_opts;
		wu_opts.convoke_perm_ids = {a_id, b_id};
		REQUIRE(cast_spell(mw, catalog, 0, 0, wu_opts));
		CHECK(find_permanent(mw, a_id)->tapped);
		CHECK(find_permanent(mw, b_id)->tapped);
		// Exact bipartite payment consumes zero floating mana when both pips are convoked.
		CHECK(mw.players[0].mana_pool.colored[color_index(ManaColor::red)] == 1);
		pass_both(mw, catalog);
		CHECK(occupied_creature_slots(mw, catalog, 0) == 3);
		std::string err;
		CHECK(check_match_invariants(mw, catalog, &err));

		// Also verify {W}{U} with 0 floating succeeds strictly from bipartite matching.
		MatchState mw_zero;
		mw_zero.phase = Phase::main_1;
		mw_zero.active_player = 0;
		mw_zero.priority_player = 0;
		const int az = add_perm(mw_zero, 0, "wu_ally");
		const int bz = add_perm(mw_zero, 0, "w_ally");
		mw_zero.players[0].hand = {"wu_convoke"};
		REQUIRE(cast_spell(mw_zero, catalog, 0, 0,
						   CastOptions{{}, {}, 0, -1, 0, {}, false, false, {}, {}, {az, bz}}));
		CHECK(mw_zero.players[0].mana_pool.total() == 0);

		// Also verify {1}{W}{U} with floating {U} spends exact floating {U} when A+B convoke
		// {W} and {1}.
		CardDef wu1_convoke = make_creature("wu1_convoke", "Cloud Lancer", "1WU", 3, 3);
		wu1_convoke.has_convoke = true;
		catalog.add(wu1_convoke);
		MatchState mw2;
		mw2.phase = Phase::main_1;
		mw2.active_player = 0;
		mw2.priority_player = 0;
		const int a2 = add_perm(mw2, 0, "wu_ally");
		const int b2 = add_perm(mw2, 0, "w_ally");
		mw2.players[0].mana_pool.add(ManaColor::blue, 1);
		mw2.players[0].hand = {"wu1_convoke"};
		CastOptions wu1_opts;
		wu1_opts.convoke_perm_ids = {a2, b2};
		REQUIRE(cast_spell(mw2, catalog, 0, 0, wu1_opts));
		CHECK(mw2.players[0].mana_pool.total() == 0);
	}

	SUBCASE("kicker adds effects on spells and +1/+1 counters on permanents")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "island");
		m.players[0].hand = {"kicker_bolt", "kicker_bear"};
		m.players[0].library = {"plains"};

		CastOptions kb;
		kb.target = Target{TargetKind::player, 1};
		kb.kicked = true;
		REQUIRE(cast_spell(m, catalog, 0, 0, kb));
		CHECK(m.stack.back().was_kicked);
		pass_both(m, catalog);
		CHECK(m.players[1].life == 18);
		// Drew 1 card from kicked_effects.
		CHECK(m.players[0].hand.size() == 2);

		CastOptions kbear;
		kbear.kicked = true;
		REQUIRE(cast_spell(m, catalog, 0, 0, kbear));
		pass_both(m, catalog);
		REQUIRE(m.battlefield.back().card_id == "kicker_bear");
		CHECK(m.battlefield.back().plus_one_counters == 2);
		CHECK(effective_power(m, m.battlefield.back(), catalog) == 4);
		CHECK(effective_toughness(m, m.battlefield.back(), catalog) == 4);

		// Reject kicker on non-kicker card.
		m.players[0].hand = {"bear"};
		CastOptions bad;
		bad.kicked = true;
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, bad));
	}

	SUBCASE("loyalty ally slots, activation, emblem creation, damage, and SBA")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		// Fill all 4 creature slots — ally must still enter its own max_ally_slots=2!
		add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		add_perm(m, 0, "bear");
		m.players[0].hand = {"ally_hero"};
		CHECK(occupied_creature_slots(m, catalog, 0) == 4);
		CHECK(occupied_ally_slots(m, catalog, 0) == 0);
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(occupied_creature_slots(m, catalog, 0) == 4);
		CHECK(occupied_ally_slots(m, catalog, 0) == 1);
		const int ally_id = m.battlefield.back().instance_id;
		CHECK(m.battlefield.back().loyalty_counters == 3);

		// +1 loyalty once per turn.
		REQUIRE(can_activate_loyalty_ability(m, catalog, 0, ally_id, 0));
		REQUIRE(activate_loyalty_ability(m, catalog, 0, ally_id, 0));
		CHECK(find_permanent(m, ally_id)->loyalty_counters == 4);
		CHECK_FALSE(can_activate_loyalty_ability(m, catalog, 0, ally_id, 0));
		pass_both(m, catalog);
		CHECK(m.players[0].life == 22);

		// Spell damage hits ally via EffectTarget::any and reduces loyalty (bolt deals 2).
		m.players[0].hand = {"bolt"};
		add_perm(m, 0, "mountain");
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, ally_id}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, ally_id) != nullptr);
		CHECK(find_permanent(m, ally_id)->loyalty_counters == 2);

		// Next turn: -3 is illegal while loyalty is 1; bump to 2, wait no: test exact 0 emblem.
		untap_step(m, 0);
		CHECK_FALSE(can_activate_loyalty_ability(m, catalog, 0, ally_id, 1));
		find_permanent(m, ally_id)->loyalty_counters = 3;
		REQUIRE(activate_loyalty_ability(m, catalog, 0, ally_id, 1));
		// Ally dies immediately via SBA at 0 loyalty, while emblem ability resolves on stack!
		CHECK(find_permanent(m, ally_id) == nullptr);
		CHECK(m.players[0].graveyard == std::vector<std::string>{"bolt", "ally_hero"});
		REQUIRE(m.stack.size() == 1);
		pass_both(m, catalog);
		REQUIRE(m.config.overrides.sides[0].emblems.size() == 1);
		CHECK(m.config.overrides.sides[0].emblems[0].id == "captain_emblem");
		// Emblem +1/+1 buffs all 4 bears.
		for (const Permanent& p : m.battlefield)
		{
			if (p.card_id == "bear")
			{
				CHECK(effective_power(m, p, catalog) == 3);
				CHECK(effective_toughness(m, p, catalog) == 3);
			}
		}
		std::string err;
		CHECK(check_match_invariants(m, catalog, &err));
	}

	SUBCASE("transform_dfc flips face stats, keywords, and emits event")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.record_events = true;
		const int wolf_id = add_perm(m, 0, "dfc_wolf");
		CHECK(effective_power(m, *find_permanent(m, wolf_id), catalog) == 2);
		CHECK_FALSE(
			effective_keywords(m, *find_permanent(m, wolf_id), catalog).has(Keyword::trample));

		REQUIRE(activate_ability(m, catalog, 0, wolf_id, 0));
		pass_both(m, catalog);
		const Permanent* wolf = find_permanent(m, wolf_id);
		REQUIRE(wolf != nullptr);
		CHECK(wolf->transformed);
		CHECK(effective_card_def(*wolf, catalog).name == "Moon Stalker");
		CHECK(effective_power(m, *wolf, catalog) == 4);
		CHECK(effective_toughness(m, *wolf, catalog) == 4);
		CHECK(effective_keywords(m, *wolf, catalog).has(Keyword::trample));
		const bool saw_event =
			std::any_of(m.events.begin(), m.events.end(), [](const MatchEvent& ev)
						{ return ev.kind == MatchEventKind::permanent_transformed; });
		CHECK(saw_event);
	}

	SUBCASE("adventure exiles on resolution and casts front face from adventure_exile")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		m.players[0].hand = {"adv_knight"};

		CastOptions adv;
		adv.cast_back_face = true;
		REQUIRE(cast_spell(m, catalog, 0, 0, adv));
		pass_both(m, catalog);
		CHECK(m.players[0].life == 23);
		CHECK(m.players[0].graveyard.empty());
		REQUIRE(m.players[0].adventure_exile == std::vector<std::string>{"adv_knight"});
		REQUIRE(m.players[0].exile == std::vector<std::string>{"adv_knight"});

		REQUIRE(can_cast_adventure_exile(m, catalog, 0, 0));
		REQUIRE(cast_adventure_exile(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(m.players[0].adventure_exile.empty());
		CHECK(m.players[0].exile.empty());
		CHECK(occupied_creature_slots(m, catalog, 0) == 1);

		// Scry adventure defers exile move until scry choice resolves.
		MatchState ms;
		ms.phase = Phase::main_1;
		ms.active_player = 0;
		ms.priority_player = 0;
		add_perm(ms, 0, "island");
		ms.players[0].hand = {"adv_scry"};
		ms.players[0].library = {"plains"};
		REQUIRE(cast_spell(ms, catalog, 0, 0, adv));
		pass_both(ms, catalog);
		REQUIRE(needs_scry_choice(ms));
		REQUIRE(resolve_scry_choice(ms, catalog, 0, false));
		CHECK(ms.players[0].adventure_exile == std::vector<std::string>{"adv_scry"});
		CHECK(ms.players[0].exile == std::vector<std::string>{"adv_scry"});
	}

	SUBCASE("modal_dfc plays back-face land and replays cleanly via MatchCommand::flag")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = {"mdfc_card"};
		CHECK_FALSE(can_play_land(m, catalog, 0, 0, false));
		CHECK(can_play_land(m, catalog, 0, 0, true));

		MatchState initial = m;
		REQUIRE(play_land(m, catalog, 0, 0, *catalog.find("mdfc_card"), true));
		REQUIRE(m.battlefield.size() == 1);
		CHECK(m.battlefield[0].transformed);
		CHECK(effective_card_def(m.battlefield[0], catalog).type == CardType::land);
		CHECK(tap_land_for_mana(m, catalog, 0, m.battlefield[0].instance_id, ManaColor::red));
		CHECK(m.players[0].mana_pool.colored[color_index(ManaColor::red)] == 1);

		MatchState replayed;
		const ReplayResult rr = replay_commands(initial, catalog, m.command_log, replayed, true);
		CHECK(rr.ok);
		CHECK(replayed.battlefield[0].transformed);
		CHECK(replayed.players[0].mana_pool.colored[color_index(ManaColor::red)] == 1);
	}
}

namespace
{
bool cmp_int_desc(int a, int b) noexcept
{
	return a > b;
}
} // namespace

TEST_CASE("v5 fix-wave regressions: view parity, back-face aura, delve/convoke excess, "
		  "adventure discard, deal_damage_all allies, emblem deferral, DFC retrofit, compact_sort")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("PlayerMatchView exposes adventure_exiles, pending_triggers, and consecutive_passes")
	{
		MatchState m;
		m.players[0].adventure_exile = {"bear"};
		m.players[1].adventure_exile = {"knight"};
		m.consecutive_passes = 1;
		PendingTrigger trig;
		trig.controller = 1;
		trig.source_card_id = "bear";
		trig.event = TriggerEvent::when_enters;
		trig.effect = SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target};
		m.pending_triggers.push_back(trig);

		const PlayerMatchView view = make_player_view(m, 0, &catalog);
		CHECK(view.adventure_exiles[0] == std::vector<std::string>{"bear"});
		CHECK(view.adventure_exiles[1] == std::vector<std::string>{"knight"});
		REQUIRE(view.pending_triggers.size() == 1);
		CHECK(view.pending_triggers[0].controller == 1);
		CHECK(view.consecutive_passes == 1);

		MatchState redacted;
		redact_match_for_player(m, 0, redacted, 77, &catalog);
		CHECK(redacted.players[0].adventure_exile == std::vector<std::string>{"bear"});
		CHECK(redacted.players[1].adventure_exile == std::vector<std::string>{"knight"});
		CHECK(redacted.pending_triggers.size() == 1);
		CHECK(redacted.consecutive_passes == 1);
	}

	SUBCASE(
		"back-face aura resolves transformed and never inherits front-face kicker/delve/convoke")
	{
		CardDef mdfc_aura = make_creature("mdfc_aura", "Front Bear", "1G", 2, 2);
		mdfc_aura.multi_face_kind = MultiFaceKind::modal_dfc;
		mdfc_aura.kicker_cost = parse_mana_cost("1");
		mdfc_aura.kicked_plus_counters = 2;
		mdfc_aura.has_delve = true;
		mdfc_aura.has_convoke = true;
		CardFaceDef back;
		back.name = "Back Boon";
		back.cost = parse_mana_cost("1W");
		back.type = CardType::enchantment;
		back.rules_text = "Aura";
		mdfc_aura.back_face = back;
		// Mark front card as aura-capable via a standalone aura MDFC back-face check:
		// verify cast_back_face sets perm.transformed == true and blocks front-face mechanics.
		CardDef mdfc_front_aura = make_creature("mdfc_front_aura", "Front Aura", "1G", 2, 2);
		mdfc_front_aura.multi_face_kind = MultiFaceKind::modal_dfc;
		mdfc_front_aura.is_aura = true;
		mdfc_front_aura.kicker_cost = parse_mana_cost("1");
		mdfc_front_aura.has_delve = true;
		mdfc_front_aura.has_convoke = true;
		CardFaceDef aura_back;
		aura_back.name = "Enchanted Ward";
		aura_back.cost = parse_mana_cost("W");
		aura_back.type = CardType::enchantment;
		aura_back.subtypes = {"aura"};
		mdfc_front_aura.back_face = aura_back;
		catalog.add(mdfc_aura);
		catalog.add(mdfc_front_aura);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int host = add_perm(m, 0, "bear");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		m.players[0].graveyard = {"bear"};
		m.players[0].hand = {"mdfc_front_aura"};

		CastOptions kick_back;
		kick_back.cast_back_face = true;
		kick_back.kicked = true;
		kick_back.target = Target{TargetKind::permanent, host};
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, kick_back));

		CastOptions delve_back;
		delve_back.cast_back_face = true;
		delve_back.delve_exile_indices = {0};
		delve_back.target = Target{TargetKind::permanent, host};
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, delve_back));

		CastOptions convoke_back;
		convoke_back.cast_back_face = true;
		convoke_back.convoke_perm_ids = {host};
		convoke_back.target = Target{TargetKind::permanent, host};
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, convoke_back));

		CastOptions ok_back;
		ok_back.cast_back_face = true;
		REQUIRE(cast_spell(m, catalog, 0, 0, ok_back));
		pass_both(m, catalog);
		bool found_transformed_ench = false;
		for (const Permanent& p : m.battlefield)
		{
			if (p.card_id == "mdfc_front_aura")
			{
				found_transformed_ench = p.transformed;
			}
		}
		CHECK(found_transformed_ench);
	}

	SUBCASE("Delve excess exile and non-contributing Convoke creatures are rejected")
	{
		CardDef delve_spell = make_spell("delve_1u", "Delve Recall", "1U", CardType::sorcery,
										 EffectKind::draw_cards, 1);
		delve_spell.has_delve = true;
		catalog.add(delve_spell);

		CardDef convoke_spell = make_creature("conv_1w", "Convoke Ally", "1W", 2, 2);
		convoke_spell.has_convoke = true;
		catalog.add(convoke_spell);

		MatchState md;
		md.phase = Phase::main_1;
		md.active_player = 0;
		md.priority_player = 0;
		add_perm(md, 0, "island");
		md.players[0].graveyard = {"bear", "bear"};
		md.players[0].hand = {"delve_1u"};
		CastOptions excess_delve;
		excess_delve.delve_exile_indices = {0, 1}; // generic cost is only 1
		CHECK_FALSE(cast_spell(md, catalog, 0, 0, excess_delve));
		CHECK(md.players[0].graveyard.size() == 2);

		MatchState mc;
		mc.phase = Phase::main_1;
		mc.active_player = 0;
		mc.priority_player = 0;
		const int c1 = add_perm(mc, 0, "bear");
		const int c2 = add_perm(mc, 0, "bear");
		mc.players[0].mana_pool.add(ManaColor::white, 1);
		mc.players[0].hand = {"conv_1w"};
		CastOptions excess_convoke;
		excess_convoke.convoke_perm_ids = {c1, c2}; // generic cost is only 1
		CHECK_FALSE(cast_spell(mc, catalog, 0, 0, excess_convoke));
		CHECK_FALSE(find_permanent(mc, c1)->tapped);
		CHECK_FALSE(find_permanent(mc, c2)->tapped);
	}

	SUBCASE("casting from adventure_exile enforces AdditionalCostKind::discard_card")
	{
		CardDef adv_disc = make_creature("adv_disc", "Costly Knight", "1W", 2, 2);
		adv_disc.additional_cost.kind = AdditionalCostKind::discard_card;
		adv_disc.additional_cost.count = 1;
		adv_disc.multi_face_kind = MultiFaceKind::adventure;
		CardFaceDef back;
		back.name = "Boon";
		back.cost = parse_mana_cost("W");
		back.type = CardType::instant;
		back.effects = {SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}};
		adv_disc.back_face = back;
		catalog.add(adv_disc);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		m.players[0].adventure_exile = {"adv_disc"};
		m.players[0].exile = {"adv_disc"};
		m.players[0].hand = {"bear"};

		CastOptions opts;
		opts.additional_cost_hand_index = 0;
		REQUIRE(cast_adventure_exile(m, catalog, 0, 0, opts));
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].graveyard == std::vector<std::string>{"bear"});
		CHECK(m.players[0].adventure_exile.empty());
	}

	SUBCASE("deal_damage_all with EffectTarget::any damages allies")
	{
		CardDef ally = make_creature("dmg_ally", "Test Ally", "2W", 0, 0);
		ally.type = CardType::ally;
		ally.starting_loyalty = 3;
		catalog.add(ally);

		CardDef eq = make_spell("quake_any", "Quake", "R", CardType::sorcery,
								EffectKind::deal_damage_all, 3);
		eq.effects[0].target = EffectTarget::any;
		catalog.add(eq);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int ally_id = add_perm(m, 1, "dmg_ally");
		find_permanent(m, ally_id)->loyalty_counters = 3;
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"quake_any"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(find_permanent(m, ally_id) == nullptr);
		CHECK(m.players[1].life == 17);
	}

	SUBCASE("loyalty creates_emblem defers until mid-resolution scry finishes and emits event")
	{
		CardDef scry_ally = make_creature("scry_ally", "Oracle Ally", "2U", 0, 0);
		scry_ally.type = CardType::ally;
		scry_ally.starting_loyalty = 3;
		LoyaltyAbilityDef ult;
		ult.label = "-2 Emblem";
		ult.loyalty_delta = -2;
		ult.effects = {SpellEffect{EffectKind::scry, 1, 0, 0, EffectTarget::default_target}};
		EmblemDef emb;
		emb.id = "oracle_emb";
		emb.label = "Oracle Emblem";
		ult.creates_emblem = emb;
		scry_ally.loyalty_abilities.push_back(ult);
		catalog.add(scry_ally);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains"};
		const int aid = add_perm(m, 0, "scry_ally");
		find_permanent(m, aid)->loyalty_counters = 3;

		REQUIRE(activate_loyalty_ability(m, catalog, 0, aid, 0));
		pass_both(m, catalog);
		REQUIRE(needs_scry_choice(m));
		CHECK(m.config.overrides.sides[0].emblems.empty());
		REQUIRE(resolve_scry_choice(m, catalog, 0, false));
		REQUIRE(m.config.overrides.sides[0].emblems.size() == 1);
		CHECK(m.config.overrides.sides[0].emblems[0].id == "oracle_emb");
		const bool saw_emblem_event =
			std::any_of(m.events.begin(), m.events.end(),
						[](const MatchEvent& ev) { return ev.card_id == "oracle_emb"; });
		CHECK(saw_emblem_event);
	}

	SUBCASE("targeted kicked_effects are validated in cast_spell")
	{
		CardDef kick_burn = make_spell("kick_burn", "Spark Draw", "U", CardType::instant,
									   EffectKind::draw_cards, 1);
		kick_burn.kicker_cost = parse_mana_cost("R");
		kick_burn.kicked_effects = {
			SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any}};
		catalog.add(kick_burn);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"plains"};
		add_perm(m, 0, "island");
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"kick_burn"};

		CastOptions missing_target;
		missing_target.kicked = true;
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, missing_target));

		CastOptions ok;
		ok.kicked = true;
		ok.target = Target{TargetKind::player, 1};
		REQUIRE(cast_spell(m, catalog, 0, 0, ok));
		pass_both(m, catalog);
		CHECK(m.players[1].life == 18);
		CHECK(m.players[0].hand.size() == 1);
	}

	SUBCASE("compact_sort handles raw function pointers and null callbacks safely")
	{
		std::vector<int> vals{3, 1, 4, 1, 5};
		compact_sort(vals.begin(), vals.end(), cmp_int_desc);
		CHECK(vals == std::vector<int>{5, 4, 3, 1, 1});
		std::vector<int> svals{2, 5, 1, 4};
		compact_stable_sort(svals.begin(), svals.end(), cmp_int_desc);
		CHECK(svals == std::vector<int>{5, 4, 2, 1});
		compact_sort_raw(vals.data(), vals.size(), sizeof(int), nullptr, nullptr, nullptr);
		compact_stable_sort_raw(vals.data(), vals.size(), sizeof(int), nullptr, nullptr, nullptr);
		CHECK(vals == std::vector<int>{5, 4, 3, 1, 1});
	}

	SUBCASE("DFC retrofit: token copy preserves transformed, departing trigger uses back face, "
			"forced sacrifice sees transformed creature")
	{
		CardDef dfc = make_creature("dfc_flip", "Front Scholar", "1U", 1, 1);
		dfc.type = CardType::artifact;
		dfc.multi_face_kind = MultiFaceKind::transform_dfc;
		CardFaceDef back;
		back.name = "Back Warden";
		back.type = CardType::creature;
		back.power = 2;
		back.toughness = 2;
		back.triggers.push_back(TriggerDef{
			TriggerEvent::when_dies,
			{SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target}}});
		dfc.back_face = back;
		catalog.add(dfc);

		CardDef clone_sp = make_spell("clone_dfc", "Clone", "U", CardType::sorcery,
									  EffectKind::create_token_copy, 1);
		clone_sp.effects[0].target = EffectTarget::creature;
		catalog.add(clone_sp);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int orig = add_perm(m, 0, "dfc_flip");
		find_permanent(m, orig)->transformed = true;
		add_perm(m, 0, "island");
		m.players[0].hand = {"clone_dfc"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, orig}));
		pass_both(m, catalog);
		int token_id = -1;
		for (const Permanent& p : m.battlefield)
		{
			if (p.is_token)
			{
				token_id = p.instance_id;
				CHECK(p.transformed);
			}
		}
		REQUIRE(token_id > 0);

		// Forced sacrifice must recognize transformed DFC creature.
		m.set_pending_choice(PendingSacrifice{0, 1});
		CHECK(needs_forced_sacrifice(m, catalog));
		REQUIRE(resolve_forced_sacrifice(m, catalog, 0, orig));
		drain_stack_and_pending(m, catalog);
		CHECK(m.players[0].life == 23);
	}
}
