#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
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

namespace
{
	CardDef make_land(const char* id, const char* name, ManaColor color)
	{
		CardDef card;
		card.id = id;
		card.name = name;
		card.type = CardType::land;
		card.produces_colors = { color };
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
		card.effects = { SpellEffect{ kind, amount, power_delta, toughness_delta } };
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
		std::size_t stack_spells = 0;
		for (const StackItem& item : match.stack)
		{
			if (item.kind == StackItemKind::spell)
			{
				++stack_spells;
			}
		}
		std::size_t battlefield_cards = 0;
		for (const Permanent& perm : match.battlefield)
		{
			if (!perm.is_token)
			{
				++battlefield_cards;
			}
		}
		const PendingScry* scry = match.pending_scry();
		const std::size_t scry_cards = scry != nullptr ? scry->cards.size() : 0;
		std::size_t deferred_spells = 0;
		if (scry != nullptr && scry->defer_spell_move && !scry->deferred_spell_card_id.empty())
		{
			++deferred_spells;
		}
		else if (const PendingDiscard* disc = match.pending_discard();
			disc != nullptr && disc->defer_spell_move && !disc->deferred_spell_card_id.empty())
		{
			++deferred_spells;
		}
		else if (const PendingSacrifice* sac = match.pending_sacrifice();
			sac != nullptr && sac->defer_spell_move && !sac->deferred_spell_card_id.empty())
		{
			++deferred_spells;
		}
		else if (const PendingLandFetch* fetch = match.pending_land_fetch();
			fetch != nullptr && fetch->defer_spell_move && !fetch->deferred_spell_card_id.empty())
		{
			++deferred_spells;
		}
		return match.players[0].library.size() +
			match.players[0].hand.size() +
			match.players[0].graveyard.size() +
			match.players[0].exile.size() +
			match.players[1].library.size() +
			match.players[1].hand.size() +
			match.players[1].graveyard.size() +
			match.players[1].exile.size() +
			battlefield_cards +
			stack_spells +
			scry_cards +
			deferred_spells;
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

		CardDef surge = make_spell("surge", "Surge", "1G", CardType::instant, EffectKind::add_plus_counters, 1);
		if (surge.effects.empty()) surge.effects.emplace_back();
		surge.effects[0].target = EffectTarget::friendly_creature;
		cat.add(surge);

		CardDef grow_self = make_creature("grow_self", "Grow Self", "1G", 1, 1);
		grow_self.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self } } });
		cat.add(grow_self);

		CardDef mentor = make_creature("mentor", "Mentor", "1W", 1, 2);
		mentor.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::friendly_creature } } });
		cat.add(mentor);

		CardDef courier = make_creature("courier", "Courier", "1U", 1, 1, { Keyword::flying });
		courier.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } } });
		cat.add(courier);

		CardDef spark_etb = make_creature("spark_etb", "Spark ETB", "1R", 1, 1);
		spark_etb.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } } });
		cat.add(spark_etb);

		CardDef death_ping = make_creature("death_ping", "Death Ping", "1B", 2, 1);
		death_ping.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any } } });
		cat.add(death_ping);

		CardDef death_draw = make_creature("death_draw", "Death Draw", "1U", 2, 1);
		death_draw.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } } });
		cat.add(death_draw);

		CardDef death_counter = make_creature("death_counter", "Death Counter", "1G", 1, 1);
		death_counter.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::friendly_creature } } });
		cat.add(death_counter);

		CardDef fragile_boom = make_creature("fragile_boom", "Fragile Boom", "B", 1, 0);
		fragile_boom.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target } } });
		cat.add(fragile_boom);

		CardDef death_destroy = make_creature("death_destroy", "Death Destroy", "2B", 1, 1);
		death_destroy.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::destroy_creature, 0, 0, 0, EffectTarget::creature } } });
		cat.add(death_destroy);

		CardDef chain_a = make_creature("chain_a", "Chain A", "R", 1, 1);
		chain_a.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } } });
		cat.add(chain_a);

		CardDef soldier_tok = make_creature("tok_soldier", "Soldier", "", 1, 1);
		soldier_tok.is_token = true;
		soldier_tok.color = ManaColor::white;
		cat.add(soldier_tok);

		CardDef spirit_tok = make_creature("tok_spirit", "Spirit", "", 1, 1, { Keyword::flying });
		spirit_tok.is_token = true;
		spirit_tok.color = ManaColor::blue;
		cat.add(spirit_tok);

		CardDef ping_tok = make_creature("tok_ping", "Sparkling", "", 1, 1);
		ping_tok.is_token = true;
		ping_tok.color = ManaColor::red;
		ping_tok.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } } });
		cat.add(ping_tok);

		CardDef muster = make_spell("muster", "Muster", "1W", CardType::sorcery, EffectKind::create_tokens, 2);
		if (muster.effects.empty()) muster.effects.emplace_back();
		muster.effects[0].token_card_id = "tok_soldier";
		cat.add(muster);

		CardDef instant_spirits = make_spell("instant_spirits", "Call Spirits", "1U", CardType::instant, EffectKind::create_tokens, 2);
		if (instant_spirits.effects.empty()) instant_spirits.effects.emplace_back();
		instant_spirits.effects[0].token_card_id = "tok_spirit";
		cat.add(instant_spirits);

		CardDef spark_swarm = make_spell("spark_swarm", "Spark Swarm", "1R", CardType::sorcery, EffectKind::create_tokens, 2);
		if (spark_swarm.effects.empty()) spark_swarm.effects.emplace_back();
		spark_swarm.effects[0].token_card_id = "tok_ping";
		cat.add(spark_swarm);

		CardDef captain = make_creature("captain", "Token Captain", "2W", 2, 2);
		captain.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::create_tokens, 2, 0, 0, EffectTarget::default_target, "tok_soldier" } } });
		cat.add(captain);

		// v1.2 Artifacts & Equipment
		CardDef totem;
		totem.id = "totem";
		totem.name = "Brass Totem";
		totem.cost = parse_mana_cost("1");
		totem.type = CardType::artifact;
		cat.add(totem);

		CardDef blade;
		blade.id = "blade";
		blade.name = "Iron Blade";
		blade.cost = parse_mana_cost("1");
		blade.type = CardType::artifact;
		blade.is_equipment = true;
		blade.equip_cost = parse_mana_cost("2");
		blade.grants_power = 2;
		blade.grants_toughness = 1;
		blade.grants_keywords.add(Keyword::trample);
		blade.grants_keywords.add(Keyword::lifelink);
		cat.add(blade);

		// v1.3 Enchantments, Auras, Exile, Counterspells
		CardDef banner;
		banner.id = "banner";
		banner.name = "War Banner";
		banner.cost = parse_mana_cost("1W");
		banner.type = CardType::enchantment;
		cat.add(banner);

		CardDef wings;
		wings.id = "wings";
		wings.name = "Wind Wings";
		wings.cost = parse_mana_cost("1U");
		wings.type = CardType::enchantment;
		wings.is_aura = true;
		wings.grants_power = 1;
		wings.grants_toughness = 2;
		wings.grants_keywords.add(Keyword::flying);
		cat.add(wings);

		CardDef curse;
		curse.id = "curse";
		curse.name = "Blight Curse";
		curse.cost = parse_mana_cost("B");
		curse.type = CardType::enchantment;
		curse.is_aura = true;
		curse.grants_power = -1;
		curse.grants_toughness = -2;
		cat.add(curse);

		CardDef banish = make_spell("banish", "Banish", "2W", CardType::instant, EffectKind::exile_creature);
		cat.add(banish);

		CardDef negate = make_spell("negate", "Negate", "1U", CardType::instant, EffectKind::counter_spell);
		cat.add(negate);

		// v1.4 Dual lands, Trample/Lifelink/Reach, when_attacks
		CardDef dual_wu;
		dual_wu.id = "dual_wu";
		dual_wu.name = "Mist Harbor";
		dual_wu.type = CardType::land;
		dual_wu.produces_colors = { ManaColor::white, ManaColor::blue };
		dual_wu.enters_tapped = true;
		cat.add(dual_wu);

		CardDef dual_ub;
		dual_ub.id = "dual_ub";
		dual_ub.name = "Dusk Cove";
		dual_ub.type = CardType::land;
		dual_ub.produces_colors = { ManaColor::blue, ManaColor::black };
		dual_ub.enters_tapped = true;
		cat.add(dual_ub);

		CardDef dual_rg;
		dual_rg.id = "dual_rg";
		dual_rg.name = "Timber Ridge";
		dual_rg.type = CardType::land;
		dual_rg.produces_colors = { ManaColor::red, ManaColor::green };
		dual_rg.enters_tapped = false;
		cat.add(dual_rg);

		cat.add(make_creature("rhino", "Rhino", "2G", 5, 4, { Keyword::trample }));
		cat.add(make_creature("paladin", "Paladin", "1W", 3, 2, { Keyword::lifelink }));
		cat.add(make_creature("spider", "Spider", "1G", 1, 4, { Keyword::reach }));

		CardDef raider = make_creature("raider", "Raider", "1R", 2, 1, { Keyword::haste });
		raider.triggers.push_back(TriggerDef{ TriggerEvent::when_attacks, { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } } });
		cat.add(raider);

		CardDef battle_cry = make_creature("battle_cry", "Battle Cry", "1W", 2, 2);
		battle_cry.triggers.push_back(TriggerDef{ TriggerEvent::when_attacks, { SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self } } });
		cat.add(battle_cry);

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
	land.produces_colors = { ManaColor::red };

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

	// Verify target fizzle when target is destroyed before bottom bolt resolves.
	MatchState fizzle;
	fizzle.phase = Phase::main_1;
	fizzle.active_player = 0;
	fizzle.priority_player = 0;
	const int victim = add_perm(fizzle, 1, "bear");
	add_perm(fizzle, 0, "mountain");
	add_perm(fizzle, 0, "mountain");
	fizzle.players[0].hand = { "bolt", "bolt" };
	REQUIRE(cast_spell(fizzle, catalog, 0, 0, Target{ TargetKind::permanent, victim }));
	REQUIRE(cast_spell(fizzle, catalog, 0, 0, Target{ TargetKind::permanent, victim }));
	REQUIRE(fizzle.stack.size() == 2);
	pass_both(fizzle, catalog); // top bolt kills bear
	CHECK(find_permanent(fizzle, victim) == nullptr);
	CHECK(fizzle.players[1].graveyard == std::vector<std::string>{ "bear" });
	CHECK(fizzle.players[0].graveyard == std::vector<std::string>{ "bolt" });
	REQUIRE(fizzle.stack.size() == 1);
	pass_both(fizzle, catalog); // bottom bolt fizzles cleanly into caster's graveyard
	CHECK(fizzle.stack.empty());
	CHECK(fizzle.players[0].graveyard == std::vector<std::string>{ "bolt", "bolt" });
	CHECK(fizzle.players[1].life == 20);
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
		REQUIRE(order_blockers(match, catalog, 0, blks));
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

	CHECK(cast_spell(match, catalog, 0, 0, Target{})); // draw2
	CHECK(should_auto_pass(match, catalog, 0, false));
	CHECK_FALSE(should_auto_pass(match, catalog, 0, true));
	pass_both(match, catalog);
	CHECK(match.players[0].hand.size() == 4);

	CHECK(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, opp_c })); // freeze
	pass_both(match, catalog);
	CHECK(find_permanent(match, opp_c)->tapped);

	CHECK(cast_spell(match, catalog, 0, 0, Target{})); // heal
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
	CHECK_FALSE(effect_requires_target(SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self }));
	CHECK(effect_requires_target(SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::friendly_creature }));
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
	match.players[0].hand = { "surge" };

	// Surge is friendly_creature only: cannot target opponent bear.
	CHECK_FALSE(is_valid_target(match, catalog, 0, catalog.require("surge"), Target{ TargetKind::permanent, opp_bear }));
	CHECK(is_valid_target(match, catalog, 0, catalog.require("surge"), Target{ TargetKind::permanent, bear }));
	CHECK_FALSE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, opp_bear }));
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, bear }));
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
	match.players[1].library = { "mountain" };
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
	const std::array<int, 1> atks = { bear };
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	pass_both(match, catalog);
	const std::array<BlockAssignment, 1> blks = { BlockAssignment{ opp_bear, bear } };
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
		match.players[0].hand = { "grow_self" };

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
		match.players[0].hand = { "mentor" };

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		REQUIRE(needs_trigger_target(match));
		CHECK_FALSE(pass_priority(match, catalog, 0));
		CHECK_FALSE(choose_trigger_target(match, catalog, 1, Target{ TargetKind::permanent, own_bear }));
		CHECK_FALSE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::permanent, opp_bear }));

		const auto legal = legal_targets_for_pending_trigger(match, catalog, match.pending_triggers.front());
		CHECK(legal.size() == 2); // own_bear + mentor itself
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::permanent, own_bear }));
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
		match.players[0].library = { "island", "mountain" };
		add_perm(match, 0, "island");
		add_perm(match, 0, "island");
		add_perm(match, 0, "mountain");
		add_perm(match, 0, "mountain");
		match.players[0].hand = { "courier", "spark_etb" };

		REQUIRE(cast_spell(match, catalog, 0, 0)); // courier (draw 1)
		pass_both(match, catalog);
		REQUIRE(match.stack.size() == 1);
		pass_both(match, catalog);
		CHECK(match.players[0].hand.size() == 2); // spark_etb + drawn mountain

		REQUIRE(cast_spell(match, catalog, 0, 0)); // spark_etb (1 damage)
		pass_both(match, catalog);
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::player, 1 }));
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
		match.players[0].hand = { "destroy" };

		REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, victim }));
		pass_both(match, catalog);
		CHECK(find_permanent(match, victim) == nullptr);
		REQUIRE(needs_trigger_target(match));
		CHECK(match.pending_triggers.front().controller == 1);
		REQUIRE(choose_trigger_target(match, catalog, 1, Target{ TargetKind::player, 0 }));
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
		match.players[0].hand = { "fragile_boom" };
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
		match.players[0].library = { "mountain" };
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
	const std::array<int, 1> atks = { p0_ping };
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	pass_both(match, catalog);
	const std::array<BlockAssignment, 1> blks = { BlockAssignment{ p1_ping, p0_ping } };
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

	REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::player, 1 }));
	REQUIRE(needs_trigger_target(match));
	CHECK(match.pending_triggers.front().controller == 1);
	REQUIRE(choose_trigger_target(match, catalog, 1, Target{ TargetKind::player, 0 }));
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
		match.players[1].hand = { "bolt" };

		find_permanent(match, dd)->damage = 1;
		check_state_based_actions(match, catalog);
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::permanent, target_bear }));
		REQUIRE(match.stack.size() == 1);

		// Player 1 bolts their own bear before death_destroy trigger resolves.
		REQUIRE(pass_priority(match, catalog, 0));
		REQUIRE(cast_spell(match, catalog, 1, 0, Target{ TargetKind::permanent, target_bear }));
		pass_both(match, catalog);
		CHECK(find_permanent(match, target_bear) == nullptr);
		// Trigger resolves and fizzles cleanly, leaving nothing in graveyard except dead creatures & bolt.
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
	match.players[1].library = { "mountain" };
	match.phase = Phase::end;
	match.priority_player = 0;
	match.consecutive_passes = 0;
	pass_both(match, catalog);
	CHECK(match.turn_number == 2);
	CHECK(match.triggers_queued_this_turn == 0);
	CHECK(match.action_log.size() <= 64);
}

TEST_CASE("deterministic 30-seed AI-vs-AI soak test with v1.1 trigger and counter decks")
{
	const CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> deck_wg = {
		"plains","plains","plains","plains","plains","plains","plains","plains","plains","plains",
		"forest","forest","forest","forest","forest","forest","forest","forest","forest","forest",
		"grow_self","grow_self","grow_self","grow_self",
		"mentor","mentor","mentor","mentor",
		"surge","surge","surge","surge",
		"death_counter","death_counter","death_counter","death_counter",
		"guard","guard","heal","heal",
	};
	const std::vector<std::string> deck_ubr = {
		"island","island","island","island","island","island","island",
		"swamp","swamp","swamp","swamp","swamp","swamp","swamp",
		"mountain","mountain","mountain","mountain","mountain","mountain",
		"courier","courier","courier","courier",
		"spark_etb","spark_etb","spark_etb","spark_etb",
		"death_ping","death_ping","death_ping","death_ping",
		"death_draw","death_draw","death_draw","death_draw",
		"bolt","bolt","destroy","destroy",
	};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		MatchState match = create_match_with_mulligan(deck_wg, deck_ubr, seed * 101, static_cast<int>(seed % 2));
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				if (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) actor = 0;
				else actor = 1;
			}
			else if (needs_trigger_target(match))
			{
				actor = match.pending_triggers.front().controller;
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
			CHECK(match.action_log.size() <= 64);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 200);
	}
}

TEST_CASE("4-slot creature cap enforces limits, fizzles full board on resolution, and frees slots on death")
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

	// Cast 4th creature: allowed, and while it is on the stack fill the 4th slot with instant tokens!
	match.players[0].hand = { "bear", "instant_spirits" };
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
	match.players[0].hand = { "bear" };
	CHECK_FALSE(can_cast_card(match, catalog, 0, 0));

	// Killing a creature frees a slot.
	find_permanent(match, b3)->damage = 2;
	check_state_based_actions(match, catalog);
	CHECK(occupied_creature_slots(match, catalog, 0) == 3);
	CHECK(has_slot_for_creature(match, catalog, 0));
	CHECK(can_cast_card(match, catalog, 0, 0));
}

TEST_CASE("same-name tokens stack into 1 slot, bypass cap when stack exists, and never enter graveyard")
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
	match.players[0].hand = { "muster", "muster", "instant_spirits" };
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
		if (p.controller == 0 && p.is_token && p.card_id == "tok_soldier") ++soldier_count;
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
	m2.players[0].hand = { "spark_swarm" };
	REQUIRE(cast_spell(m2, catalog, 0, 0));
	pass_both(m2, catalog);
	const std::size_t gy_after_cast = m2.players[0].graveyard.size();
	REQUIRE(gy_after_cast == 1); // spark_swarm sorcery only

	int ping_id = -1;
	for (const Permanent& p : m2.battlefield)
	{
		if (p.is_token && p.card_id == "tok_ping") { ping_id = p.instance_id; break; }
	}
	REQUIRE(ping_id > 0);
	find_permanent(m2, ping_id)->damage = 1;
	check_state_based_actions(m2, catalog);
	CHECK(find_permanent(m2, ping_id) == nullptr);
	CHECK(m2.players[0].graveyard.size() == gy_after_cast); // Token vanished!
	REQUIRE(needs_trigger_target(m2));
	REQUIRE(choose_trigger_target(m2, catalog, 0, Target{ TargetKind::player, 1 }));
	pass_both(m2, catalog);
	CHECK(m2.players[1].life == 19);
}

TEST_CASE("partial token stack combat and multi-block work authentically")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.phase = Phase::combat_attackers;
	match.active_player = 0;
	match.priority_player = 0;

	std::vector<int> tok_ids;
	for (int i = 0; i < 4; ++i)
	{
		Permanent tok;
		tok.instance_id = match.next_instance_id++;
		tok.card_id = "tok_soldier";
		tok.controller = 0;
		tok.tapped = false;
		tok.summoning_sick = false;
		tok.is_token = true;
		match.battlefield.push_back(tok);
		tok_ids.push_back(tok.instance_id);
	}
	const int opp_bear = add_perm(match, 1, "bear");
	CHECK(occupied_creature_slots(match, catalog, 0) == 1);

	// Attack with only 3 of the 4 tokens.
	const std::array<int, 3> atks = { tok_ids[0], tok_ids[1], tok_ids[2] };
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	CHECK(find_permanent(match, tok_ids[0])->tapped);
	CHECK(find_permanent(match, tok_ids[1])->tapped);
	CHECK(find_permanent(match, tok_ids[2])->tapped);
	CHECK_FALSE(find_permanent(match, tok_ids[3])->tapped);

	pass_both(match, catalog);
	const std::array<BlockAssignment, 1> blks = { BlockAssignment{ opp_bear, tok_ids[0] } };
	REQUIRE(declare_blockers(match, catalog, 1, blks));
	pass_both(match, catalog);

	// 1 token died to bear, 2 went through for 2 damage, 1 stayed back untouched.
	CHECK(find_permanent(match, tok_ids[0]) == nullptr);
	CHECK(match.players[1].life == 18);
	CHECK(find_permanent(match, tok_ids[3]) != nullptr);
	CHECK_FALSE(find_permanent(match, tok_ids[3])->tapped);
	CHECK(match.players[0].graveyard.empty());
}

TEST_CASE("deterministic 30-seed AI-vs-AI soak test with token swarm decks respects 4-slot cap")
{
	const CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> deck_tokens_wu = {
		"plains","plains","plains","plains","plains","plains","plains","plains","plains","plains",
		"island","island","island","island","island","island","island","island","island","island",
		"muster","muster","muster","muster",
		"captain","captain","captain","captain",
		"instant_spirits","instant_spirits","instant_spirits","instant_spirits",
		"guard","guard","guard","guard",
		"buff","buff","heal","heal",
	};
	const std::vector<std::string> deck_tokens_rg = {
		"mountain","mountain","mountain","mountain","mountain","mountain","mountain","mountain","mountain","mountain",
		"forest","forest","forest","forest","forest","forest","forest","forest","forest","forest",
		"spark_swarm","spark_swarm","spark_swarm","spark_swarm",
		"runner","runner","runner","runner",
		"knight","knight","knight","knight",
		"bear","bear","bear","bear",
		"bolt","bolt","surge","surge",
	};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		MatchState match = create_match_with_mulligan(
			deck_tokens_wu, deck_tokens_rg, seed * 211, static_cast<int>(seed % 2), 4);
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor = (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0 : 1;
			}
			else if (needs_trigger_target(match))
			{
				actor = match.pending_triggers.front().controller;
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
			CHECK(occupied_creature_slots(match, catalog, 0) <= match.config.max_creature_slots);
			CHECK(occupied_creature_slots(match, catalog, 1) <= match.config.max_creature_slots);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 200);
	}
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
	match.players[0].hand = { "blade" };

	REQUIRE(cast_spell(match, catalog, 0, 0));
	pass_both(match, catalog);
	CHECK(occupied_support_slots(match, catalog, 0) == 1);

	int blade_id = -1;
	for (const Permanent& p : match.battlefield)
	{
		if (p.card_id == "blade") { blade_id = p.instance_id; break; }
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
	match.players[1].hand = { "bolt" };
	REQUIRE(activate_equip(match, catalog, 0, blade_id, b1));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(cast_spell(match, catalog, 1, 0, Target{ TargetKind::permanent, b1 }));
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
	match.players[0].hand = { "totem", "banner" };
	CHECK_FALSE(can_cast_card(match, catalog, 0, 0));
	CHECK_FALSE(can_cast_card(match, catalog, 0, 1));
}

TEST_CASE("v1.3 enchantments, auras, exile skipping when_dies, and counterspells")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("aura attaches, bypasses support slot cap, grants stats/keywords, and dies to graveyard on SBA")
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
		match.players[0].hand = { "wings", "curse" };

		// Aura bypasses support slot cap because it attaches!
		REQUIRE(can_cast_card(match, catalog, 0, 0));
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, bear }));
		pass_both(match, catalog);
		CHECK(occupied_support_slots(match, catalog, 0) == 4);
		CHECK(effective_power(match, *find_permanent(match, bear), catalog) == 3);
		CHECK(effective_toughness(match, *find_permanent(match, bear), catalog) == 4);
		CHECK(effective_keywords(match, *find_permanent(match, bear), catalog).has(Keyword::flying));

		// Curse gives -1/-2 and kills 1/1 runner via SBA, then curse goes to owner's graveyard!
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, opp_runner }));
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
		match.players[0].hand = { "banish" };

		REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, dp }));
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
		match.players[0].hand = { "banish" };
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, tok.instance_id }));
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
		match.players[0].hand = { "bear" };
		match.players[1].hand = { "negate" };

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
		REQUIRE(cast_spell(match, catalog, 1, 0, Target{ TargetKind::stack_item, bear_stack_id }));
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

TEST_CASE("v1.4 trample, lifelink, reach, when_attacks, and dual lands")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("reach blocks flying")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int owl = add_perm(match, 0, "owl");
		const int spider = add_perm(match, 1, "spider");
		const std::array<int, 1> atks = { owl };
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		CHECK(can_block(match, *find_permanent(match, spider), *find_permanent(match, owl), catalog));
	}

	SUBCASE("trample spills excess damage past blocker and through removed blocker")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int rhino = add_perm(match, 0, "rhino"); // 5/4 trample
		const int bear = add_perm(match, 1, "bear");   // 2/2
		const std::array<int, 1> atks = { rhino };
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ bear, rhino } };
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(find_permanent(match, bear) == nullptr);
		CHECK(match.players[1].life == 17); // 5 - 2 = 3 trample damage!

		// Removed blocker still tramples full 5 through.
		MatchState m2;
		m2.phase = Phase::combat_attackers;
		m2.active_player = 0;
		m2.priority_player = 0;
		const int r2 = add_perm(m2, 0, "rhino");
		const int run = add_perm(m2, 1, "runner");
		add_perm(m2, 0, "mountain");
		m2.players[0].hand = { "bolt" };
		const std::array<int, 1> atks2 = { r2 };
		REQUIRE(declare_attackers(m2, catalog, 0, atks2));
		pass_both(m2, catalog);
		const std::array<BlockAssignment, 1> blks2 = { BlockAssignment{ run, r2 } };
		REQUIRE(declare_blockers(m2, catalog, 1, blks2));
		REQUIRE(cast_spell(m2, catalog, 0, 0, Target{ TargetKind::permanent, run }));
		pass_both(m2, catalog);
		CHECK(find_permanent(m2, run) == nullptr);
		pass_both(m2, catalog);
		CHECK(m2.players[1].life == 15);
	}

	SUBCASE("lifelink heals controller simultaneously with combat damage")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[1].life = 2; // Taking 3 unblocked from bear would kill P1 without lifelink!
		const int bear = add_perm(match, 0, "bear");
		find_permanent(match, bear)->temp_power = 1; // 3/2
		const int paladin = add_perm(match, 1, "paladin"); // 3/2 lifelink
		const std::array<int, 1> atks = { bear };
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ paladin, bear } };
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(match.players[1].life == 5); // Blocked + gained 3 from lifelink!
		CHECK_FALSE(match_over(match));
	}

	SUBCASE("when_attacks fires in declare_attackers in APNAP order")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int raider = add_perm(match, 0, "raider", true);
		const int bc = add_perm(match, 0, "battle_cry", false);
		const std::array<int, 2> atks = { raider, bc };
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		// battle_cry self-counter is non-targeted; raider needs a target.
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::player, 1 }));
		REQUIRE(match.stack.size() == 2);
		pass_both(match, catalog); // raider ping resolves
		pass_both(match, catalog); // battle_cry +1/+1 resolves
		CHECK(match.players[1].life == 19);
		CHECK(find_permanent(match, bc)->plus_one_counters == 1);
	}

	SUBCASE("dual lands enters_tapped, chosen_color tap/undo, and smart auto-tap")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].hand = { "dual_wu", "dual_rg" };

		REQUIRE(play_land(match, 0, 0, catalog.require("dual_wu")));
		CHECK(match.battlefield.back().tapped); // enters_tapped = true

		untap_step(match, 0);
		REQUIRE(play_land(match, 0, 0, catalog.require("dual_rg")));
		CHECK_FALSE(match.battlefield.back().tapped); // enters_tapped = false

		const int wu_id = match.battlefield[0].instance_id;
		CHECK_FALSE(tap_land_for_mana(match, catalog, 0, wu_id, ManaColor::red));
		REQUIRE(tap_land_for_mana(match, catalog, 0, wu_id, ManaColor::blue));
		CHECK(match.players[0].mana_pool.colored[color_index(ManaColor::blue)] == 1);
		REQUIRE(undo_last_land_tap(match, catalog, 0));
		CHECK(match.players[0].mana_pool.colored[color_index(ManaColor::blue)] == 0);
		CHECK_FALSE(find_permanent(match, wu_id)->tapped);

		// Auto-tap puzzle: dual_wu {W,U} + dual_ub {U,B} paying WB!
		MatchState puz;
		puz.phase = Phase::main_1;
		puz.active_player = 0;
		puz.priority_player = 0;
		add_perm(puz, 0, "dual_wu");
		add_perm(puz, 0, "dual_ub");
		const auto plan = plan_auto_tap(puz, catalog, 0, parse_mana_cost("WB"));
		REQUIRE(plan.has_value());
		CHECK(plan->size() == 2);

		// Prefers basic land over dual land when basic covers the cost.
		const int basic_w = add_perm(puz, 0, "plains");
		const auto save_dual = plan_auto_tap(puz, catalog, 0, parse_mana_cost("W"));
		REQUIRE(save_dual.has_value());
		REQUIRE(save_dual->size() == 1);
		CHECK(save_dual->front() == basic_w);
	}
}

TEST_CASE("deterministic 30-seed v1.4 AI-vs-AI soak test conserves cards (including exile) and respects slot limits")
{
	const CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> deck_v14_wu = {
		"plains","plains","plains","plains","plains","plains",
		"island","island","island","island","island","island",
		"dual_wu","dual_wu","dual_wu","dual_wu",
		"paladin","paladin","paladin",
		"battle_cry","battle_cry","battle_cry",
		"owl","owl",
		"blade","blade",
		"wings","wings",
		"banish","banish","banish",
		"negate","negate","negate",
		"banner","banner",
		"totem","totem",
		"heal","heal",
	};
	const std::vector<std::string> deck_v14_brg = {
		"swamp","swamp","swamp","swamp",
		"mountain","mountain","mountain","mountain",
		"forest","forest","forest","forest",
		"dual_ub","dual_ub",
		"dual_rg","dual_rg","dual_rg","dual_rg",
		"raider","raider","raider",
		"rhino","rhino","rhino",
		"spider","spider","spider",
		"death_ping","death_ping",
		"curse","curse",
		"blade","blade",
		"bolt","bolt","bolt",
		"destroy","destroy",
		"bear","bear",
	};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		MatchState match = create_match_with_mulligan(
			deck_v14_wu, deck_v14_brg, seed * 313, static_cast<int>(seed % 2), 4, 4);
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor = (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0 : 1;
			}
			else if (needs_trigger_target(match))
			{
				actor = match.pending_triggers.front().controller;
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
			CHECK(occupied_creature_slots(match, catalog, 0) <= match.config.max_creature_slots);
			CHECK(occupied_creature_slots(match, catalog, 1) <= match.config.max_creature_slots);
			std::string inv_err;
			CHECK_MESSAGE(check_match_invariants(match, catalog, &inv_err), inv_err);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 200);
	}
}

TEST_CASE("v2.0 keywords: defender, flash, hexproof, indestructible, menace")
{
	CardCatalog catalog;
	catalog.add(make_land("plains", "Plains", ManaColor::white));
	catalog.add(make_land("island", "Island", ManaColor::blue));

	CardDef wall;
	wall.id = "wall";
	wall.name = "Stone Wall";
	wall.type = CardType::creature;
	wall.power = 0;
	wall.toughness = 5;
	wall.keywords.add(Keyword::defender);
	catalog.add(wall);

	CardDef flasher;
	flasher.id = "flasher";
	flasher.name = "Flash Sprite";
	flasher.cost = parse_mana_cost("U");
	flasher.type = CardType::creature;
	flasher.power = 2;
	flasher.toughness = 1;
	flasher.keywords.add(Keyword::flash);
	catalog.add(flasher);

	CardDef hex_guy;
	hex_guy.id = "hex";
	hex_guy.name = "Ward Bear";
	hex_guy.type = CardType::creature;
	hex_guy.power = 2;
	hex_guy.toughness = 2;
	hex_guy.keywords.add(Keyword::hexproof);
	catalog.add(hex_guy);

	CardDef ind_guy;
	ind_guy.id = "ind";
	ind_guy.name = "Iron Golem";
	ind_guy.type = CardType::creature;
	ind_guy.power = 3;
	ind_guy.toughness = 3;
	ind_guy.keywords.add(Keyword::indestructible);
	catalog.add(ind_guy);

	CardDef menace_guy;
	menace_guy.id = "menace";
	menace_guy.name = "Grim Stalker";
	menace_guy.type = CardType::creature;
	menace_guy.power = 3;
	menace_guy.toughness = 2;
	menace_guy.keywords.add(Keyword::menace);
	catalog.add(menace_guy);

	CardDef doom;
	doom.id = "doom";
	doom.name = "Doom";
	doom.type = CardType::instant;
	if (doom.effects.empty()) doom.effects.emplace_back();
	doom.effects[0].kind = EffectKind::destroy_creature;
	doom.effects[0].target = EffectTarget::creature;
	catalog.add(doom);

	CardDef wipe;
	wipe.id = "wipe";
	wipe.name = "Wrath";
	wipe.type = CardType::sorcery;
	if (wipe.effects.empty()) wipe.effects.emplace_back();
	wipe.effects[0].kind = EffectKind::destroy_all_creatures;
	catalog.add(wipe);

	CardDef buff;
	buff.id = "buff";
	buff.name = "Shrink";
	buff.type = CardType::instant;
	if (buff.effects.empty()) buff.effects.emplace_back();
	buff.effects[0].kind = EffectKind::buff_until_eot;
	buff.effects[0].power_delta = 0;
	buff.effects[0].toughness_delta = -3;
	buff.effects[0].target = EffectTarget::creature;
	catalog.add(buff);

	const std::vector<std::string> filler(10, "plains");
	MatchState match = create_match(filler, filler, 42);
	match.battlefield.clear();
	match.players[0].hand.clear();
	match.players[1].hand.clear();

	Permanent p_wall{ 1, "wall", 0, false, false };
	Permanent p_hex{ 2, "hex", 1, false, false };
	Permanent p_ind{ 3, "ind", 1, false, false };
	Permanent p_men{ 4, "menace", 0, false, false };
	Permanent p_blk1{ 5, "wall", 1, false, false };
	Permanent p_blk2{ 6, "wall", 1, false, false };
	Permanent p_land{ 7, "island", 1, false, false };
	match.next_instance_id = 10;
	match.battlefield = { p_wall, p_hex, p_ind, p_men, p_blk1, p_blk2, p_land };

	CHECK_FALSE(can_attack(match, *find_permanent(match, 1), catalog));
	CHECK(can_attack(match, *find_permanent(match, 4), catalog));

	CHECK_FALSE(is_valid_target(match, catalog, 0, doom, Target{ TargetKind::permanent, 2 }));
	CHECK(is_valid_target(match, catalog, 1, doom, Target{ TargetKind::permanent, 2 }));

	// Verify flash casting on opponent's turn with an open creature slot.
	match.config.max_creature_slots = 5;
	match.players[1].hand = { "flasher" };
	match.priority_player = 1;
	CHECK(can_cast_card(match, catalog, 1, 0));
	match.priority_player = 0;
	match.config.max_creature_slots = default_max_creature_slots;

	match.players[0].hand = { "wipe" };
	REQUIRE(cast_spell(match, catalog, 0, 0));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(find_permanent(match, 3) != nullptr);
	CHECK(find_permanent(match, 1) == nullptr);
	CHECK(find_permanent(match, 2) == nullptr);

	match.players[0].hand = { "buff" };
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, 3 }));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(find_permanent(match, 3) == nullptr);

	Permanent m_atk{ 20, "menace", 0, false, false };
	Permanent m_b1{ 21, "wall", 1, false, false };
	Permanent m_b2{ 22, "wall", 1, false, false };
	match.battlefield = { m_atk, m_b1, m_b2 };
	match.phase = Phase::combat_attackers;
	match.combat = {};
	const int atks[] = { 20 };
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	REQUIRE(needs_blocker_declaration(match));
	const BlockAssignment one_blk[] = { { 21, 20 } };
	const BlockAssignment two_blk[] = { { 21, 20 }, { 22, 20 } };
	CHECK_FALSE(declare_blockers(match, catalog, 1, one_blk));
	CHECK(declare_blockers(match, catalog, 1, two_blk));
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
	soldier.subtypes = { "soldier" };
	soldier.power = 1;
	soldier.toughness = 1;
	catalog.add(soldier);

	CardDef lord;
	lord.id = "lord";
	lord.name = "Captain";
	lord.type = CardType::creature;
	lord.subtypes = { "soldier" };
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
	if (mana_ab.effects.empty()) mana_ab.effects.emplace_back();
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
	if (ping_ab.effects.empty()) ping_ab.effects.emplace_back();
	ping_ab.effects[0].kind = EffectKind::deal_damage;
	ping_ab.effects[0].amount = 1;
	ping_ab.effects[0].target = EffectTarget::any;
	pinger.activated_abilities.push_back(ping_ab);
	catalog.add(pinger);

	CardDef scry_spell;
	scry_spell.id = "opt";
	scry_spell.name = "Opt";
	scry_spell.type = CardType::sorcery;
	SpellEffect e1; e1.kind = EffectKind::scry; e1.amount = 2;
	SpellEffect e2; e2.kind = EffectKind::draw_cards; e2.amount = 1;
	scry_spell.effects = { e1, e2 };
	catalog.add(scry_spell);

	CardDef reanim;
	reanim.id = "reanim";
	reanim.name = "Raise";
	reanim.type = CardType::sorcery;
	if (reanim.effects.empty()) reanim.effects.emplace_back();
	reanim.effects[0].kind = EffectKind::reanimate_creature;
	catalog.add(reanim);

	CardDef bounce;
	bounce.id = "bounce";
	bounce.name = "Unsummon";
	bounce.type = CardType::instant;
	if (bounce.effects.empty()) bounce.effects.emplace_back();
	bounce.effects[0].kind = EffectKind::bounce_creature;
	bounce.effects[0].target = EffectTarget::creature;
	catalog.add(bounce);

	CardDef mill_sp;
	mill_sp.id = "mill";
	mill_sp.name = "Tome Mill";
	mill_sp.type = CardType::sorcery;
	if (mill_sp.effects.empty()) mill_sp.effects.emplace_back();
	mill_sp.effects[0].kind = EffectKind::mill;
	mill_sp.effects[0].amount = 2;
	catalog.add(mill_sp);

	CardDef disc;
	disc.id = "disc";
	disc.name = "Mind Twist";
	disc.type = CardType::sorcery;
	if (disc.effects.empty()) disc.effects.emplace_back();
	disc.effects[0].kind = EffectKind::discard_opponent;
	disc.effects[0].amount = 1;
	catalog.add(disc);

	const std::vector<std::string> filler(10, "plains");
	MatchState match = create_match(filler, filler, 7);
	match.battlefield = {
		Permanent{ 1, "soldier", 0, false, false },
		Permanent{ 2, "lord", 0, false, false },
		Permanent{ 3, "dork", 0, false, false },
		Permanent{ 4, "pinger", 0, false, false },
	};
	match.next_instance_id = 10;

	CHECK(effective_power(match, *find_permanent(match, 1), catalog) == 2);
	CHECK(effective_toughness(match, *find_permanent(match, 1), catalog) == 2);
	CHECK(effective_keywords(match, *find_permanent(match, 1), catalog).has(Keyword::vigilance));
	CHECK(effective_power(match, *find_permanent(match, 2), catalog) == 2);

	REQUIRE(activate_ability(match, catalog, 0, 3, 0));
	CHECK(match.stack.empty());
	CHECK(match.players[0].mana_pool.colored[color_index(ManaColor::white)] == 1);
	REQUIRE(activate_ability(match, catalog, 0, 4, 0, Target{ TargetKind::player, 1 }));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(match.players[1].life == 19);
	CHECK(match.stats.total_damage_dealt[0] == 1);

	match.players[0].library = { "plains", "swamp", "lord", "soldier" };
	match.players[0].hand = { "opt" };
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

	match.players[1].library = { "plains" };
	match.players[0].hand = { "mill" };
	REQUIRE(cast_spell(match, catalog, 0, 0));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(match.players[1].library.empty());
	CHECK_FALSE(match_over(match));

	match.players[1].hand = { "plains", "swamp" };
	match.players[0].hand = { "disc" };
	REQUIRE(cast_spell(match, catalog, 0, 0));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	REQUIRE(needs_forced_discard(match));
	REQUIRE(resolve_forced_discard(match, catalog, 1, 0));
	CHECK_FALSE(needs_forced_discard(match));
	CHECK(match.players[1].hand.size() == 1);

	match.players[0].hand = { "bounce" };
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, 2 }));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(effective_power(match, *find_permanent(match, 1), catalog) == 1);
	CHECK_FALSE(effective_keywords(match, *find_permanent(match, 1), catalog).has(Keyword::vigilance));

	match.players[0].graveyard = { "lord" };
	match.players[0].hand = { "reanim" };
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::graveyard_card, 0 }));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(effective_power(match, *find_permanent(match, 1), catalog) == 2);
}

TEST_CASE("v2.0 randomized rules fuzz & invariant soak across AI difficulty tiers")
{
	CardCatalog catalog;
	catalog.add(make_land("plains", "Plains", ManaColor::white));
	catalog.add(make_land("island", "Island", ManaColor::blue));
	catalog.add(make_land("swamp", "Swamp", ManaColor::black));
	catalog.add(make_land("mountain", "Mountain", ManaColor::red));
	catalog.add(make_land("forest", "Forest", ManaColor::green));

	auto add_cr = [&catalog](std::string id, std::string cost, int p, int t, std::initializer_list<Keyword> kws = {}, std::string sub = {})
	{
		CardDef c;
		c.id = id; c.name = id; c.cost = parse_mana_cost(cost);
		c.type = CardType::creature; c.power = p; c.toughness = t;
		for (Keyword k : kws) c.keywords.add(k);
		if (!sub.empty()) c.subtypes.push_back(sub);
		catalog.add(c);
	};

	add_cr("sentry", "W", 0, 4, { Keyword::defender }, "soldier");
	add_cr("vanguard", "1W", 2, 2, { Keyword::vigilance }, "soldier");
	add_cr("stalker", "1B", 2, 1, { Keyword::menace });
	add_cr("warden", "2G", 2, 3, { Keyword::hexproof });
	add_cr("golem", "3", 3, 3, { Keyword::indestructible });
	add_cr("sprite", "1U", 2, 1, { Keyword::flash, Keyword::flying });
	add_cr("raider", "2R", 3, 2, { Keyword::haste, Keyword::trample });

	CardDef captain;
	captain.id = "captain"; captain.name = "Captain"; captain.cost = parse_mana_cost("2W");
	captain.type = CardType::creature; captain.power = 2; captain.toughness = 2; captain.subtypes = { "soldier" };
	StaticBuffDef sb; sb.scope = StaticBuffScope::other_friendly_creatures; sb.subtype = "soldier"; sb.power_delta = 1; sb.toughness_delta = 1;
	captain.static_buffs.push_back(sb);
	catalog.add(captain);

	CardDef dork;
	dork.id = "dork"; dork.name = "Dork"; dork.cost = parse_mana_cost("G");
	dork.type = CardType::creature; dork.power = 0; dork.toughness = 1;
	ActivatedAbilityDef ma; ma.label = "+G"; ma.tap = true; ma.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green } };
	dork.activated_abilities.push_back(ma);
	catalog.add(dork);

	CardDef pinger;
	pinger.id = "pinger"; pinger.name = "Pinger"; pinger.cost = parse_mana_cost("1R");
	pinger.type = CardType::creature; pinger.power = 1; pinger.toughness = 1;
	ActivatedAbilityDef pa; pa.label = "Ping"; pa.tap = true; pa.effects = { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } };
	pinger.activated_abilities.push_back(pa);
	catalog.add(pinger);

	CardDef wrath; wrath.id = "wrath"; wrath.name = "Wrath"; wrath.cost = parse_mana_cost("3W");
	wrath.type = CardType::sorcery; wrath.effects = { SpellEffect{ EffectKind::destroy_all_creatures } }; catalog.add(wrath);

	CardDef sweep; sweep.id = "sweep"; sweep.name = "Sweep"; sweep.cost = parse_mana_cost("2R");
	sweep.type = CardType::sorcery; sweep.effects = { SpellEffect{ EffectKind::deal_damage_all, 2 } }; catalog.add(sweep);

	CardDef unsummon; unsummon.id = "unsummon"; unsummon.name = "Unsummon"; unsummon.cost = parse_mana_cost("U");
	unsummon.type = CardType::instant; unsummon.effects = { SpellEffect{ EffectKind::bounce_creature, 0, 0, 0, EffectTarget::creature } }; catalog.add(unsummon);

	CardDef opt; opt.id = "opt"; opt.name = "Opt"; opt.cost = parse_mana_cost("U");
	opt.type = CardType::instant;
	SpellEffect sc; sc.kind = EffectKind::scry; sc.amount = 2;
	SpellEffect dr; dr.kind = EffectKind::draw_cards; dr.amount = 1;
	opt.effects = { sc, dr }; catalog.add(opt);

	CardDef mill; mill.id = "mill"; mill.name = "Mill"; mill.cost = parse_mana_cost("1U");
	mill.type = CardType::sorcery; mill.effects = { SpellEffect{ EffectKind::mill, 3 } }; catalog.add(mill);

	CardDef duress; duress.id = "duress"; duress.name = "Duress"; duress.cost = parse_mana_cost("1B");
	duress.type = CardType::sorcery; duress.effects = { SpellEffect{ EffectKind::discard_opponent, 1 } }; catalog.add(duress);

	CardDef raise; raise.id = "raise"; raise.name = "Raise"; raise.cost = parse_mana_cost("2B");
	raise.type = CardType::sorcery; raise.effects = { SpellEffect{ EffectKind::reanimate_creature } }; catalog.add(raise);

	CardDef anthem; anthem.id = "anthem"; anthem.name = "Anthem"; anthem.cost = parse_mana_cost("2W");
	anthem.type = CardType::enchantment;
	StaticBuffDef ab; ab.scope = StaticBuffScope::friendly_creatures; ab.power_delta = 1; ab.toughness_delta = 1;
	anthem.static_buffs.push_back(ab); catalog.add(anthem);

	CardDef smash; smash.id = "smash"; smash.name = "Smash"; smash.cost = parse_mana_cost("1G");
	smash.type = CardType::instant; smash.effects = { SpellEffect{ EffectKind::destroy_support } }; catalog.add(smash);

	const std::vector<std::string> deck_a = {
		"plains","plains","plains","plains","plains","plains","plains","plains",
		"island","island","island","island","island","island","island","island",
		"sentry","sentry","vanguard","vanguard","vanguard","captain","captain",
		"sprite","sprite","sprite","unsummon","unsummon","opt","opt","opt",
		"mill","mill","wrath","wrath","anthem","anthem","golem","golem","golem"
	};
	const std::vector<std::string> deck_b = {
		"swamp","swamp","swamp","swamp","mountain","mountain","mountain","mountain",
		"forest","forest","forest","forest","forest","forest","forest","forest",
		"stalker","stalker","stalker","warden","warden","warden","dork","dork","dork",
		"pinger","pinger","raider","raider","raider","sweep","sweep","duress","duress",
		"raise","raise","smash","smash","golem","golem"
	};

	const std::array<AiDifficulty, 3> tiers = {
		AiDifficulty::rookie, AiDifficulty::veteran, AiDifficulty::master
	};

	for (std::uint64_t seed = 1; seed <= 120; ++seed)
	{
		const AiDifficulty d0 = tiers[static_cast<std::size_t>(seed % 3)];
		const AiDifficulty d1 = tiers[static_cast<std::size_t>((seed / 3) % 3)];
		MatchState match = create_match_with_mulligan(
			deck_a, deck_b, seed * 9973, static_cast<int>(seed % 2), 4, 4);
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 6000 && match.turn_number <= 220)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor = (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0 : 1;
			}
			else if (needs_scry_choice(match))
			{
				actor = match.pending_scry()->player;
			}
			else if (needs_forced_discard(match))
			{
				actor = match.pending_discard()->player;
			}
			else if (needs_trigger_target(match))
			{
				actor = match.pending_triggers.front().controller;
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

			const AiDifficulty diff = (actor == 0) ? d0 : d1;
			REQUIRE(step_ai(match, catalog, actor, nullptr, diff));
			CHECK(total_cards_in_match(match) == expected_total);
			CHECK(occupied_creature_slots(match, catalog, 0) <= match.config.max_creature_slots);
			CHECK(occupied_creature_slots(match, catalog, 1) <= match.config.max_creature_slots);
			CHECK(occupied_support_slots(match, catalog, 0) <= match.config.max_support_slots);
			CHECK(occupied_support_slots(match, catalog, 1) <= match.config.max_support_slots);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 220);
	}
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
	CHECK(parse_trigger_event("when_deals_combat_damage") == TriggerEvent::when_deals_combat_damage);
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

TEST_CASE("v2.5 double_strike deals damage in both first-strike and regular steps")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("duelist", "Duelist", "2W", 2, 2, { Keyword::double_strike }));
	catalog.add(make_creature("duel_trmp", "Duelist Trample", "3R", 3, 3, { Keyword::double_strike, Keyword::trample }));
	catalog.add(make_creature("saboteur", "Saboteur", "2U", 2, 2, { Keyword::double_strike }));
	CardDef& sab = const_cast<CardDef&>(catalog.require("saboteur"));
	sab.triggers.push_back(TriggerDef{ TriggerEvent::when_deals_combat_damage, { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } } });

	SUBCASE("unblocked double_strike hits twice and triggers when_deals_combat_damage twice")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = { "plains", "island", "mountain" };
		const int s = add_perm(match, 0, "saboteur");
		const std::array<int, 1> atks = { s };
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		CHECK(match.phase == Phase::combat_first_strike_damage);
		CHECK(match.players[1].life == 18);
		REQUIRE(match.stack.size() == 1);
		pass_both(match, catalog); // resolve first draw trigger
		CHECK(match.players[0].hand.size() == 1);
		pass_both(match, catalog); // advance to regular combat_damage
		CHECK(match.phase == Phase::combat_damage);
		CHECK(match.players[1].life == 16);
		REQUIRE(match.stack.size() == 1);
		pass_both(match, catalog); // resolve second draw trigger
		CHECK(match.players[0].hand.size() == 2);
	}

	SUBCASE("blocked double_strike kills blocker in first strike and tramples full power in regular")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int dt = add_perm(match, 0, "duel_trmp");
		const int bear = add_perm(match, 1, "bear");
		const std::array<int, 1> atks = { dt };
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ bear, dt } };
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(match.phase == Phase::combat_first_strike_damage);
		CHECK(find_permanent(match, bear) == nullptr);
		CHECK(match.players[1].life == 19); // 3 - 2 = 1 trample in first strike
		pass_both(match, catalog);
		CHECK(match.phase == Phase::combat_damage);
		CHECK(match.players[1].life == 16); // full 3 trample in regular step
	}
}

TEST_CASE("v2.5 prowess and when_cast_noncreature fire on noncreature spells only")
{
	CardCatalog catalog = make_test_catalog();
	CardDef mage = make_creature("mage", "Prowess Mage", "1U", 1, 2, { Keyword::prowess });
	mage.triggers.push_back(TriggerDef{ TriggerEvent::when_cast_noncreature, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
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
	match.players[0].hand = { "bolt", "bear" };

	// Casting noncreature bolt triggers prowess + when_cast_noncreature.
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::player, 1 }));
	CHECK(match.stack.size() == 3); // bolt + prowess + gain_life
	pass_both(match, catalog); // gain_life resolves
	pass_both(match, catalog); // prowess resolves
	pass_both(match, catalog); // bolt resolves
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

TEST_CASE("v2.5 cant_attack and cant_block enforced directly and via Aura")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("pacified_atk", "No Atk", "1W", 2, 2, { Keyword::cant_attack }));
	catalog.add(make_creature("pacified_blk", "No Blk", "1R", 2, 2, { Keyword::cant_block }));
	CardDef pacify;
	pacify.id = "pacify";
	pacify.name = "Pacify";
	pacify.cost = parse_mana_cost("1W");
	pacify.type = CardType::enchantment;
	pacify.is_aura = true;
	pacify.grants_keywords.add(Keyword::cant_attack);
	pacify.grants_keywords.add(Keyword::cant_block);
	catalog.add(pacify);

	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	const int bear = add_perm(match, 1, "bear");
	const int no_atk = add_perm(match, 0, "pacified_atk");
	const int no_blk = add_perm(match, 1, "pacified_blk");
	const int normal = add_perm(match, 0, "guard");

	CHECK_FALSE(can_attack(match, *find_permanent(match, no_atk), catalog));
	CHECK(can_attack(match, *find_permanent(match, normal), catalog));

	// Pacify enemy bear so it can neither attack nor block.
	match.players[0].hand = { "pacify" };
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, bear }));
	pass_both(match, catalog);

	match.phase = Phase::combat_attackers;
	match.combat.attackers_declared = false;
	const std::array<int, 1> atks = { normal };
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	CHECK_FALSE(can_block(match, *find_permanent(match, bear), *find_permanent(match, normal), catalog));
	CHECK_FALSE(can_block(match, *find_permanent(match, no_blk), *find_permanent(match, normal), catalog));

	match.active_player = 1;
	CHECK_FALSE(can_attack(match, *find_permanent(match, bear), catalog));
}

TEST_CASE("v2.5 upkeep and end step triggers with smart empty-upkeep skip")
{
	CardCatalog catalog = make_test_catalog();
	CardDef relic;
	relic.id = "relic";
	relic.name = "Dawn Relic";
	relic.cost = parse_mana_cost("2");
	relic.type = CardType::artifact;
	relic.triggers.push_back(TriggerDef{ TriggerEvent::at_upkeep, { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } });
	relic.triggers.push_back(TriggerDef{ TriggerEvent::at_end_step, { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } } });
	catalog.add(relic);

	SUBCASE("empty upkeep skips directly to main_1")
	{
		MatchState match;
		match.phase = Phase::end;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[1].library = { "plains", "plains" };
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
		match.players[0].library = { "plains", "plains" };
		match.players[1].library = { "plains", "plains" };
		add_perm(match, 0, "relic");
		add_perm(match, 1, "relic");

		// Main 2 -> End triggers P0's at_end_step (targeted damage 1).
		pass_both(match, catalog);
		CHECK(match.phase == Phase::end);
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::player, 1 }));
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
	pridemate.triggers.push_back(TriggerDef{ TriggerEvent::when_gains_life, { SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self } } });
	catalog.add(pridemate);

	CardDef reaper = make_creature("reaper", "Reaper", "2B", 2, 3);
	reaper.triggers.push_back(TriggerDef{ TriggerEvent::when_any_creature_dies, { SpellEffect{ EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target } } });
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
	match.players[0].hand = { "destroy" };

	REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, victim }));
	pass_both(match, catalog); // destroy resolves -> triggers reaper drain_life
	REQUIRE(match.stack.size() == 1);
	pass_both(match, catalog); // drain_life resolves -> P1 loses 1, P0 gains 1 -> triggers pridemate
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
	match.players[0].hand = { "bolt", "buff" };

	// Self-targeting buff ignores own Ward cost (costs only W).
	const int p1 = add_perm(match, 0, "plains");
	CHECK(effective_cast_cost(match, catalog, 0, catalog.require("buff"), Target{ TargetKind::permanent, own_w }).total() == 1);
	REQUIRE(cast_spell(match, catalog, 0, 1, Target{ TargetKind::permanent, own_w }));
	pass_both(match, catalog);
	CHECK(effective_power(match, *find_permanent(match, own_w), catalog) == 4);

	// Bolt (R) targeting opponent's Ward 2 creature costs 2R (only 1 untapped mountain available).
	const ManaCost bolt_ward = effective_cast_cost(match, catalog, 0, catalog.require("bolt"), Target{ TargetKind::permanent, enemy_w });
	CHECK(bolt_ward.generic == 2);
	CHECK(bolt_ward.colored[color_index(ManaColor::red)] == 1);
	CHECK_FALSE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, enemy_w }));

	// Untap plains + add 1 more land -> now 3 mana available, bolt hits warded creature!
	find_permanent(match, p1)->tapped = false;
	add_perm(match, 0, "mountain");
	CHECK(effective_ward_cost(match, *find_permanent(match, enemy_w), catalog) == 2);
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::permanent, enemy_w }));
	CHECK(find_permanent(match, m1)->tapped);
	pass_both(match, catalog);
	CHECK(find_permanent(match, enemy_w) == nullptr);
}

TEST_CASE("v2.5 2-target spell fight and 1-target trigger fight")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_spell("clash", "Clash", "1G", CardType::sorcery, EffectKind::fight));
	CardDef brawler = make_creature("brawler", "Brawler", "2G", 3, 4, { Keyword::lifelink });
	brawler.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::fight, 0, 0, 0, EffectTarget::creature } } });
	catalog.add(brawler);

	SUBCASE("2-target fight spell honors deathtouch, indestructible, and own-creature zero ward")
	{
		CardDef ward_ally = make_creature("ward_ally", "Ward Ally", "1G", 2, 3, { Keyword::deathtouch });
		ward_ally.ward_cost = 3;
		catalog.add(ward_ally);
		catalog.add(make_creature("ind_foe", "Ind Foe", "2W", 1, 1, { Keyword::indestructible }));

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		const int ally = add_perm(match, 0, "ward_ally");
		const int foe = add_perm(match, 1, "giant");
		const int ind = add_perm(match, 1, "ind_foe");
		match.players[0].hand = { "clash" };

		CHECK(spell_requires_secondary_target(catalog.require("clash")));
		// Only 2 mana available, and own ward_ally's Ward 3 must NOT apply!
		REQUIRE(cast_spell(match, catalog, 0, 0,
			Target{ TargetKind::permanent, ally },
			Target{ TargetKind::permanent, foe }));
		pass_both(match, catalog);
		CHECK(find_permanent(match, foe) == nullptr); // killed by deathtouch
		CHECK(find_permanent(match, ally) == nullptr); // 3 damage kills 2/3 ally

		// Fight against indestructible leaves indestructible alive.
		const int ally2 = add_perm(match, 0, "giant");
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = { "clash" };
		REQUIRE(cast_spell(match, catalog, 0, 0,
			Target{ TargetKind::permanent, ally2 },
			Target{ TargetKind::permanent, ind }));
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
		match.players[0].hand = { "brawler" };

		REQUIRE(cast_spell(match, catalog, 0, 0, Target{}));
		pass_both(match, catalog); // resolves brawler ETB -> trigger waits for target
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::permanent, bear }));
		pass_both(match, catalog);
		CHECK(find_permanent(match, bear) == nullptr);
		CHECK(match.players[0].life == 13);
	}
}

TEST_CASE("v2.5 opponent_sacrifices handles 0, 1, and 2+ creatures and bypasses hexproof/indestructible")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_spell("edict", "Edict", "1B", CardType::sorcery, EffectKind::opponent_sacrifices, 1));
	catalog.add(make_creature("hex_ind", "Apex", "4G", 5, 5, { Keyword::hexproof, Keyword::indestructible }));

	SUBCASE("0 creatures is a no-op")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		add_perm(match, 0, "swamp");
		add_perm(match, 0, "swamp");
		match.players[0].hand = { "edict" };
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
		match.players[0].hand = { "edict" };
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
		match.players[0].hand = { "edict" };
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
		match.players[0].library = { "bear", "giant", "dual_wu" };
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = { "ramp" };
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
		match.players[0].library = { "bear", "island", "dual_wu" };
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = { "ramp" };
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
		match.players[0].library = { "plains", "mountain", "bear" };
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = { "ramp" };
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

TEST_CASE("v2.5 create_puzzle_match preserves exact board, hand, ordered library, and attachments")
{
	const CardCatalog catalog = make_test_catalog();
	PuzzleSpec spec;
	spec.starting_phase = Phase::main_1;
	spec.active_player = 0;
	spec.turn_number = 5;
	spec.player.life = 4;
	spec.player.hand = { "bolt" };
	spec.player.graveyard = { "bear" };
	spec.player.library = { "plains", "mountain" }; // mountain is top
	spec.player.battlefield.push_back(PuzzlePermanentSpec{
		"guard", false, false, false, 2, 1, { "wings" } });
	spec.opponent.life = 3;
	spec.opponent.battlefield.push_back(PuzzlePermanentSpec{
		"giant", true, false, false, 0, 0, {} });

	const MatchState m = create_puzzle_match(spec);
	CHECK(m.turn_number == 5);
	CHECK(m.phase == Phase::main_1);
	CHECK(m.players[0].life == 4);
	CHECK(m.players[1].life == 3);
	CHECK(m.players[0].hand == std::vector<std::string>{ "bolt" });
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

TEST_CASE("v2.5 preview_combat_outcomes matches double strike, deathtouch, trample, lifelink, indestructible")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("ds_trmp_ll", "Apex Duelist", "3WR", 3, 3,
		{ Keyword::double_strike, Keyword::trample, Keyword::lifelink }));
	catalog.add(make_creature("dt_wall", "DT Wall", "1B", 1, 4, { Keyword::deathtouch }));
	catalog.add(make_creature("ind_blk", "Ind Blk", "2W", 1, 1, { Keyword::indestructible }));

	MatchState match;
	match.phase = Phase::combat_blockers;
	match.active_player = 0;
	match.priority_player = 1;
	const int atk_ds = add_perm(match, 0, "ds_trmp_ll");
	const int atk_unblk = add_perm(match, 0, "paladin");
	const int blk_ind = add_perm(match, 1, "ind_blk");
	const int blk_dt = add_perm(match, 1, "dt_wall");

	const std::array<int, 2> atks = { atk_ds, atk_unblk };
	const std::array<BlockAssignment, 2> blks = {
		BlockAssignment{ blk_ind, atk_ds },
		BlockAssignment{ blk_dt, atk_ds },
	};
	const auto previews = preview_combat_outcomes(match, catalog, atks, blks);
	REQUIRE(previews.size() == 2);

	// Double strike + trample (3) blocked by 1/1 ind (1 dmg in FS, 0 lethal left in reg) and 1/4 dt (2 in FS, 2 in reg -> dies).
	CHECK(previews[0].attacker_id == atk_ds);
	CHECK(previews[0].attacker_dies); // dt_wall survives FS and kills attacker in regular step
	CHECK(previews[0].dead_blocker_ids == std::vector<int>{ blk_dt });
	CHECK(previews[0].trample_damage_to_player == 1); // 0 in FS (1 to ind, 2 to dt); 1 in reg (0 to ind, 2 to dt, 1 trample)
	CHECK(previews[0].attacker_lifelink_gain == 6);

	// Unblocked 3/2 lifelink paladin deals 3 unblocked & gains 3 life.
	CHECK(previews[1].attacker_id == atk_unblk);
	CHECK_FALSE(previews[1].attacker_dies);
	CHECK(previews[1].unblocked_damage_to_player == 3);
	CHECK(previews[1].attacker_lifelink_gain == 3);
}

TEST_CASE("v2.5 AI soak test with all new keywords, triggers, and effects")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("ds_k", "DS Knight", "2W", 2, 2, { Keyword::double_strike }));
	CardDef prm = make_creature("prm", "Prowess", "1U", 1, 2, { Keyword::prowess });
	prm.ward_cost = 1;
	prm.triggers.push_back(TriggerDef{ TriggerEvent::when_cast_noncreature, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
	catalog.add(prm);
	CardDef drain_s = make_spell("drain", "Drain", "1B", CardType::sorcery, EffectKind::drain_life, 2);
	catalog.add(drain_s);
	catalog.add(make_spell("edict", "Edict", "1B", CardType::sorcery, EffectKind::opponent_sacrifices, 1));
	catalog.add(make_spell("clash", "Clash", "1G", CardType::sorcery, EffectKind::fight));
	catalog.add(make_spell("ramp", "Ramp", "1G", CardType::sorcery, EffectKind::fetch_basic_land));
	CardDef pac;
	pac.id = "pac";
	pac.name = "Pacify";
	pac.cost = parse_mana_cost("1W");
	pac.type = CardType::enchantment;
	pac.is_aura = true;
	pac.grants_keywords.add(Keyword::cant_attack);
	pac.grants_keywords.add(Keyword::cant_block);
	catalog.add(pac);
	CardDef reaper = make_creature("reaper", "Reaper", "2B", 2, 3);
	reaper.ward_cost = 1;
	reaper.triggers.push_back(TriggerDef{ TriggerEvent::when_any_creature_dies, { SpellEffect{ EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target } } });
	catalog.add(reaper);

	const std::vector<std::string> deck_a = {
		"plains","plains","plains","plains","plains","plains","plains","plains",
		"island","island","island","island","island","island","island","island",
		"ds_k","ds_k","ds_k","ds_k","prm","prm","prm","prm",
		"guard","guard","guard","guard","pac","pac","pac","pac",
		"draw2","draw2","freeze","freeze","heal","heal","owl","owl"
	};
	const std::vector<std::string> deck_b = {
		"swamp","swamp","swamp","swamp","swamp","swamp","swamp","swamp",
		"forest","forest","forest","forest","forest","forest","forest","forest",
		"reaper","reaper","reaper","reaper","bear","bear","bear","bear",
		"giant","giant","giant","giant","drain","drain","drain","drain",
		"edict","edict","edict","clash","clash","ramp","ramp","ramp"
	};

	const std::array<AiDifficulty, 3> tiers = {
		AiDifficulty::rookie, AiDifficulty::veteran, AiDifficulty::master
	};
	for (std::uint64_t seed = 1; seed <= 45; ++seed)
	{
		const AiDifficulty d0 = tiers[static_cast<std::size_t>(seed % 3)];
		const AiDifficulty d1 = tiers[static_cast<std::size_t>((seed / 3) % 3)];
		MatchState match = create_match_with_mulligan(deck_a, deck_b, seed * 4211, static_cast<int>(seed % 2));
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor = (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0 : 1;
			}
			else if (needs_scry_choice(match)) actor = match.pending_scry()->player;
			else if (needs_forced_discard(match)) actor = match.pending_discard()->player;
			else if (needs_forced_sacrifice(match)) actor = match.pending_sacrifice()->player;
			else if (needs_land_fetch(match)) actor = match.pending_land_fetch()->player;
			else if (needs_trigger_target(match)) actor = match.pending_triggers.front().controller;
			else if (needs_attacker_declaration(match)) actor = match.active_player;
			else if (needs_blocker_declaration(match)) actor = 1 - match.active_player;
			else if (needs_cleanup_discard(match)) actor = match.active_player;
			else actor = match.priority_player;

			const AiDifficulty diff = (actor == 0) ? d0 : d1;
			REQUIRE(step_ai(match, catalog, actor, nullptr, diff));
			CHECK(total_cards_in_match(match) == expected_total);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 200);
	}
}

TEST_CASE("v3.0 enum string round-trips")
{
	CHECK(to_string(AdditionalCostKind::none) == "none");
	CHECK(to_string(AdditionalCostKind::sacrifice_creature) == "sacrifice_creature");
	CHECK(to_string(AdditionalCostKind::discard_card) == "discard_card");
	CHECK(parse_additional_cost_kind("none") == AdditionalCostKind::none);
	CHECK(parse_additional_cost_kind("sacrifice_creature") == AdditionalCostKind::sacrifice_creature);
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
	m0.effects = { SpellEffect{ EffectKind::deal_damage, 3, 0, 0, EffectTarget::any } };
	ModalOption m1;
	m1.label = "Draw 2";
	m1.effects = { SpellEffect{ EffectKind::draw_cards, 2, 0, 0, EffectTarget::default_target } };
	ModalOption m2;
	m2.label = "Destroy Creature";
	m2.effects = { SpellEffect{ EffectKind::destroy_creature, 0, 0, 0, EffectTarget::creature } };
	charm.modal_options = { m0, m1, m2 };
	catalog.add(charm);

	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	add_perm(match, 0, "mountain");
	add_perm(match, 0, "mountain");
	const int opp_bear = add_perm(match, 1, "bear");
	match.players[0].hand = { "charm" };
	match.players[0].library = { "plains", "plains", "plains" };

	// Mode 2 has legal creature targets; mode 1 has no targets.
	CHECK(legal_targets_for_mode(match, catalog, 0, charm, 1).empty());
	CHECK(legal_targets_for_mode(match, catalog, 0, charm, 2).size() == 1);
	CHECK(can_cast_card(match, catalog, 0, 0));

	// Missing / out-of-range mode fails cleanly without mutating state.
	CHECK_FALSE(cast_spell(match, catalog, 0, 0, CastOptions{ {}, {}, 0, -1 }));
	CHECK_FALSE(cast_spell(match, catalog, 0, 0, CastOptions{ {}, {}, 0, 5 }));
	CHECK(match.players[0].hand.size() == 1);

	// Mode 1 (Draw 2) with target fails cleanly.
	CHECK_FALSE(cast_spell(match, catalog, 0, 0, CastOptions{ Target{ TargetKind::player, 1 }, {}, 0, 1 }));
	CHECK(match.players[0].hand.size() == 1);

	// Cast mode 2 destroying opp_bear.
	CastOptions opts;
	opts.chosen_mode = 2;
	opts.target = Target{ TargetKind::permanent, opp_bear };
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
	ai_match.players[0].hand = { "charm" };
	ai_match.players[0].library = { "plains", "plains" };
	const AiDecision d = choose_ai_action(ai_match, catalog, 0, AiDifficulty::master);
	CHECK(d.kind == AiActionKind::cast_spell);
	CHECK(d.chosen_mode == 0);
	CHECK(d.target == Target{ TargetKind::player, 1 });
}

TEST_CASE("v3.0 Cycling works at instant speed and increments telemetry")
{
	CardCatalog catalog = make_test_catalog();
	CardDef cycler = make_creature("cycler", "Storm Drake", "4U", 4, 4, { Keyword::flying });
	cycler.cycling_cost = parse_mana_cost("1U");
	catalog.add(cycler);

	MatchState match;
	match.phase = Phase::combat_attackers; // Not main phase! Cycling is instant speed.
	match.combat.attackers_declared = true;
	match.active_player = 1;
	match.priority_player = 0;
	add_perm(match, 0, "island");
	add_perm(match, 0, "plains");
	match.players[0].hand = { "cycler" };
	match.players[0].library = { "bear" };

	CHECK(can_cycle_card(match, catalog, 0, 0));
	CHECK(has_any_legal_priority_action(match, catalog, 0));
	REQUIRE(cycle_card(match, catalog, 0, 0));
	CHECK(match.players[0].hand == std::vector<std::string>{ "bear" });
	CHECK(match.players[0].graveyard == std::vector<std::string>{ "cycler" });
	CHECK(match.stats.total_cyclings[0] == 1);
	CHECK(match.players[0].mana_pool.total() == 0);
}

TEST_CASE("v3.0 Flashback exiles on resolve, counter, AND fizzle")
{
	CardCatalog catalog = make_test_catalog();
	CardDef fb_bolt = make_spell("fb_bolt", "Recall Bolt", "R", CardType::instant, EffectKind::deal_damage, 2);
	fb_bolt.flashback_cost = parse_mana_cost("2R");
	catalog.add(fb_bolt);

	CardDef counter_s = make_spell("negate", "Negate", "1U", CardType::instant, EffectKind::counter_spell);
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
		m.players[0].graveyard = { "fb_bolt" };
		CHECK(can_cast_flashback(m, catalog, 0, 0));
		CHECK(has_any_legal_priority_action(m, catalog, 0));
		CastOptions opts;
		opts.target = Target{ TargetKind::player, 1 };
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(m.stack.back().from_flashback);
		CHECK(m.stats.total_flashbacks[0] == 1);
		CHECK(m.players[0].graveyard.empty());
		pass_both(m, catalog);
		CHECK(m.players[1].life == 18);
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile == std::vector<std::string>{ "fb_bolt" });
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
		m.players[0].graveyard = { "fb_bolt" };
		m.players[1].hand = { "negate" };
		CastOptions opts;
		opts.target = Target{ TargetKind::player, 1 };
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		const int fb_stack_id = m.stack.back().stack_id;
		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0, Target{ TargetKind::stack_item, fb_stack_id }));
		pass_both(m, catalog); // counter resolves
		CHECK(m.stack.empty());
		CHECK(m.players[1].life == 20);
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile == std::vector<std::string>{ "fb_bolt" });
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
		m.players[0].graveyard = { "fb_bolt" };
		CastOptions opts;
		opts.target = Target{ TargetKind::permanent, opp_bear };
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		// Remove target from battlefield before fb_bolt resolves.
		m.battlefield.erase(
			std::remove_if(m.battlefield.begin(), m.battlefield.end(),
				[opp_bear](const Permanent& p) { return p.instance_id == opp_bear; }),
			m.battlefield.end());
		pass_both(m, catalog);
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile == std::vector<std::string>{ "fb_bolt" });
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
	saga.saga_chapters.push_back(SagaChapterDef{ 1, "Draw 1", { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } } });
	saga.saga_chapters.push_back(SagaChapterDef{ 2, "Gain 3", { SpellEffect{ EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target } } });
	saga.saga_chapters.push_back(SagaChapterDef{ 3, "Deal 4", { SpellEffect{ EffectKind::deal_damage, 4, 0, 0, EffectTarget::any } } });
	catalog.add(saga);
	CHECK(is_saga(saga));

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	add_perm(m, 0, "mountain");
	add_perm(m, 0, "mountain");
	m.players[0].hand = { "saga_tale" };
	m.players[0].library = { "plains", "plains", "plains", "plains", "plains" };
	m.players[1].library = { "plains", "plains", "plains", "plains", "plains" };
	m.players[0].life = 15;

	REQUIRE(cast_spell(m, catalog, 0, 0));
	pass_both(m, catalog); // Saga resolves -> enters with lore 1, Ch.1 queued on stack!
	REQUIRE(m.battlefield.size() == 3);
	int saga_id = -1;
	for (const Permanent& p : m.battlefield)
	{
		if (p.card_id == "saga_tale") saga_id = p.instance_id;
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
	REQUIRE(choose_trigger_target(m, catalog, 0, Target{ TargetKind::player, 1 }));
	REQUIRE(m.stack.size() == 1);
	CHECK(m.stack.back().saga_chapter == 3);
	CHECK(find_permanent(m, saga_id) != nullptr); // Still on board while Ch.3 is on stack!

	pass_both(m, catalog); // Ch.3 resolves -> deals 4, THEN Saga sacrifices to graveyard!
	CHECK(m.players[1].life == 16);
	CHECK(m.stats.total_saga_chapters[0] == 3);
	CHECK(find_permanent(m, saga_id) == nullptr);
	CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(), "saga_tale")
		!= m.players[0].graveyard.end());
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
	x_burn.effects = { SpellEffect{ EffectKind::deal_damage, 0, 0, 0, EffectTarget::any, {}, std::nullopt, true } };
	catalog.add(x_burn);

	CardDef x_draw;
	x_draw.id = "x_draw";
	x_draw.name = "Mind X";
	x_draw.cost = parse_mana_cost("U");
	x_draw.type = CardType::sorcery;
	x_draw.has_x_cost = true;
	x_draw.effects = { SpellEffect{ EffectKind::draw_cards, 0, 0, 0, EffectTarget::default_target, {}, std::nullopt, true } };
	catalog.add(x_draw);

	// X=0 does 0 damage.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		m.players[0].hand = { "x_burn" };
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{ TargetKind::player, 1 }) == 0);
		CastOptions opts;
		opts.target = Target{ TargetKind::player, 1 };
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
		m.players[0].hand = { "x_burn" };
		const int max_x = max_affordable_x(m, catalog, 0, 0, Target{ TargetKind::player, 1 });
		CHECK(max_x == 3);
		// Overpaying X=4 fails safely.
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, CastOptions{ Target{ TargetKind::player, 1 }, {}, 4 }));
		CHECK(m.players[0].hand.size() == 1);
		CastOptions opts;
		opts.target = Target{ TargetKind::player, 1 };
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
		m.players[0].hand = { "x_draw" };
		m.players[0].library = { "plains", "plains", "plains" };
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
	CardDef sac_draw = make_spell("sac_draw", "Dark Bargain", "1B", CardType::sorcery, EffectKind::draw_cards, 2);
	sac_draw.additional_cost = AdditionalCostDef{ AdditionalCostKind::sacrifice_creature, 1 };
	catalog.add(sac_draw);

	CardDef disc_bolt = make_spell("disc_bolt", "Discard Bolt", "R", CardType::instant, EffectKind::deal_damage, 4);
	disc_bolt.additional_cost = AdditionalCostDef{ AdditionalCostKind::discard_card, 1 };
	catalog.add(disc_bolt);

	// Sacrifice creature cost: fails if no creature, fails if missing perm_id, leaves state untouched.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		m.players[0].hand = { "sac_draw" };
		m.players[0].library = { "plains", "plains", "plains" };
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
		m.players[0].hand = { "disc_bolt" };
		CHECK_FALSE(can_cast_card(m, catalog, 0, 0)); // Need another card to discard!

		m.players[0].hand = { "plains", "disc_bolt" };
		CHECK(can_cast_card(m, catalog, 0, 1));
		// Attempting to discard the spell itself fails without mutation.
		CastOptions bad;
		bad.target = Target{ TargetKind::player, 1 };
		bad.additional_cost_hand_index = std::size_t{ 1 };
		CHECK_FALSE(cast_spell(m, catalog, 0, 1, bad));
		CHECK_FALSE(m.battlefield[0].tapped);
		CHECK(m.players[0].hand.size() == 2);

		// Discard index 0 while casting index 1 works cleanly.
		CastOptions ok;
		ok.target = Target{ TargetKind::player, 1 };
		ok.additional_cost_hand_index = std::size_t{ 0 };
		REQUIRE(cast_spell(m, catalog, 0, 1, ok));
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "plains" });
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
		const std::array<int, 1> atks = { bear_id };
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

TEST_CASE("v3.0 AI soak test with Modal, Cycling, Flashback, Sagas, X-cost, Additional Costs, and DuelModifiers")
{
	CardCatalog catalog = make_test_catalog();

	CardDef charm;
	charm.id = "charm";
	charm.name = "Spark Charm";
	charm.cost = parse_mana_cost("1R");
	charm.type = CardType::instant;
	charm.modal_options = {
		ModalOption{ "Deal 2", { SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any } } },
		ModalOption{ "Draw 1", { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } } },
	};
	catalog.add(charm);

	CardDef cycler = make_creature("cycler", "Wind Drifter", "3U", 2, 3, { Keyword::flying });
	cycler.cycling_cost = parse_mana_cost("1U");
	catalog.add(cycler);

	CardDef fb_ping = make_spell("fb_ping", "Echo Bolt", "R", CardType::sorcery, EffectKind::deal_damage, 2);
	fb_ping.flashback_cost = parse_mana_cost("2R");
	catalog.add(fb_ping);

	CardDef saga;
	saga.id = "saga_story";
	saga.name = "Heroic Tale";
	saga.cost = parse_mana_cost("1G");
	saga.type = CardType::enchantment;
	saga.saga_chapters = {
		SagaChapterDef{ 1, "Gain 2", { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } },
		SagaChapterDef{ 2, "Draw 1", { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } } },
		SagaChapterDef{ 3, "Drain 2", { SpellEffect{ EffectKind::drain_life, 2, 0, 0, EffectTarget::default_target } } },
	};
	catalog.add(saga);

	CardDef x_blaze = make_spell("x_blaze", "Nova X", "R", CardType::sorcery, EffectKind::deal_damage, 0);
	x_blaze.has_x_cost = true;
	if (x_blaze.effects.empty()) x_blaze.effects.emplace_back();
	x_blaze.effects[0].use_x = true;
	catalog.add(x_blaze);

	CardDef sac_draw = make_spell("sac_draw", "Ritual Draw", "1B", CardType::sorcery, EffectKind::draw_cards, 2);
	sac_draw.additional_cost = AdditionalCostDef{ AdditionalCostKind::sacrifice_creature, 1 };
	catalog.add(sac_draw);

	CardDef disc_drain = make_spell("disc_drain", "Frenzy Drain", "B", CardType::sorcery, EffectKind::drain_life, 3);
	disc_drain.additional_cost = AdditionalCostDef{ AdditionalCostKind::discard_card, 1 };
	catalog.add(disc_drain);

	const std::vector<std::string> deck_a = {
		"mountain","mountain","mountain","mountain","mountain","mountain","mountain","mountain",
		"island","island","island","island","island","island","island","island",
		"runner","runner","runner","runner","knight","knight","knight","knight",
		"owl","owl","cycler","cycler","cycler","cycler",
		"charm","charm","charm","fb_ping","fb_ping","fb_ping","x_blaze","x_blaze","draw2","draw2"
	};
	const std::vector<std::string> deck_b = {
		"swamp","swamp","swamp","swamp","swamp","swamp","swamp","swamp",
		"forest","forest","forest","forest","forest","forest","forest","forest",
		"bear","bear","bear","bear","viper","viper","viper","viper",
		"giant","giant","giant","giant",
		"saga_story","saga_story","saga_story","saga_story",
		"sac_draw","sac_draw","disc_drain","disc_drain","destroy","destroy","heal","heal"
	};

	const std::array<DuelModifier, 5> mods = {
		DuelModifier::none,
		DuelModifier::turbo_mana,
		DuelModifier::fast_start,
		DuelModifier::emblem_power,
		DuelModifier::emblem_draw,
	};
	const std::array<AiDifficulty, 3> tiers = {
		AiDifficulty::rookie, AiDifficulty::veteran, AiDifficulty::master
	};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		const DuelModifier mod = mods[static_cast<std::size_t>(seed % mods.size())];
		const AiDifficulty d0 = tiers[static_cast<std::size_t>(seed % 3)];
		const AiDifficulty d1 = tiers[static_cast<std::size_t>((seed / 3) % 3)];
		MatchState match = create_match_with_mulligan(
			deck_a, deck_b, seed * 7919, static_cast<int>(seed % 2), 4, 4, mod);
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor = (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0 : 1;
			}
			else if (needs_scry_choice(match)) actor = match.pending_scry()->player;
			else if (needs_forced_discard(match)) actor = match.pending_discard()->player;
			else if (needs_forced_sacrifice(match)) actor = match.pending_sacrifice()->player;
			else if (needs_land_fetch(match)) actor = match.pending_land_fetch()->player;
			else if (needs_trigger_target(match)) actor = match.pending_triggers.front().controller;
			else if (needs_attacker_declaration(match)) actor = match.active_player;
			else if (needs_blocker_declaration(match)) actor = 1 - match.active_player;
			else if (needs_cleanup_discard(match)) actor = match.active_player;
			else actor = match.priority_player;

			const AiDifficulty diff = (actor == 0) ? d0 : d1;
			REQUIRE(step_ai(match, catalog, actor, nullptr, diff));
			CHECK(total_cards_in_match(match) == expected_total);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 200);
	}
}

namespace
{
	int count_permanents_by_id(const MatchState& match, const char* card_id, int controller = -1) noexcept
	{
		int count = 0;
		for (const Permanent& perm : match.battlefield)
		{
			if (perm.card_id == card_id && (controller < 0 || perm.controller == controller))
			{
				++count;
			}
		}
		return count;
	}

	int count_cards_in_zone(const std::vector<std::string>& zone, const char* card_id) noexcept
	{
		return static_cast<int>(std::count(zone.begin(), zone.end(), std::string(card_id)));
	}

	int find_perm_id_by_card(const MatchState& match, const char* card_id, int controller = -1) noexcept
	{
		for (const Permanent& perm : match.battlefield)
		{
			if (perm.card_id == card_id && (controller < 0 || perm.controller == controller))
			{
				return perm.instance_id;
			}
		}
		return -1;
	}

	void advance_to_next_turn_of(MatchState& match, const CardCatalog& catalog, int player)
	{
		const int start_turn = match.turn_number;
		int guard = 0;
		while (!match_over(match) &&
			(match.turn_number == start_turn || match.active_player != player || match.phase != Phase::main_1))
		{
			REQUIRE(++guard < 256);
			if (needs_scry_choice(match))
			{
				REQUIRE(resolve_scry_choice(match, catalog, match.pending_scry()->player, false));
			}
			else if (needs_land_fetch(match))
			{
				REQUIRE(resolve_land_fetch(
					match,
					catalog,
					match.pending_land_fetch()->player,
					match.pending_land_fetch()->available_colors.front()));
			}
			else if (needs_forced_discard(match))
			{
				REQUIRE(resolve_forced_discard(match, catalog, match.pending_discard()->player, 0));
			}
			else if (needs_forced_sacrifice(match))
			{
				const int p = match.pending_sacrifice()->player;
				int victim = -1;
				for (const Permanent& perm : match.battlefield)
				{
					const CardDef* d = catalog.find(perm.card_id);
					if (perm.controller == p && d != nullptr && d->type == CardType::creature)
					{
						victim = perm.instance_id;
						break;
					}
				}
				REQUIRE(victim > 0);
				REQUIRE(resolve_forced_sacrifice(match, catalog, p, victim));
			}
			else if (needs_trigger_target(match))
			{
				const PendingTrigger& front = match.pending_triggers.front();
				const auto legal = legal_targets_for_pending_trigger(match, catalog, front);
				REQUIRE(!legal.empty());
				REQUIRE(choose_trigger_target(match, catalog, front.controller, legal.front()));
			}
			else if (needs_attacker_declaration(match))
			{
				REQUIRE(declare_attackers(match, catalog, match.active_player, {}));
			}
			else if (needs_blocker_declaration(match))
			{
				REQUIRE(declare_blockers(match, catalog, 1 - match.active_player, {}));
			}
			else if (needs_cleanup_discard(match))
			{
				REQUIRE(discard_card(match, catalog, match.active_player, 0));
			}
			else
			{
				REQUIRE(pass_priority(match, catalog, match.priority_player));
			}
		}
	}

	void drain_stack_and_pending(MatchState& match, const CardCatalog& catalog, int max_steps = 256)
	{
		int steps = 0;
		while (!match_over(match) &&
			(!match.stack.empty() || needs_trigger_target(match) || needs_scry_choice(match) || needs_land_fetch(match)))
		{
			REQUIRE(++steps <= max_steps);
			if (needs_scry_choice(match))
			{
				REQUIRE(resolve_scry_choice(match, catalog, match.pending_scry()->player, false));
			}
			else if (needs_land_fetch(match))
			{
				REQUIRE(resolve_land_fetch(
					match,
					catalog,
					match.pending_land_fetch()->player,
					match.pending_land_fetch()->available_colors.front()));
			}
			else if (needs_trigger_target(match))
			{
				const PendingTrigger& front = match.pending_triggers.front();
				const auto legal = legal_targets_for_pending_trigger(match, catalog, front);
				REQUIRE(!legal.empty());
				REQUIRE(choose_trigger_target(match, catalog, front.controller, legal.front()));
			}
			else
			{
				pass_both(match, catalog);
			}
		}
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
		life_loop.triggers.push_back(TriggerDef{ TriggerEvent::when_gains_life, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
		catalog.add(life_loop);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].life = 20;
		match.players[0].library = { "plains", "plains", "plains" };
		match.players[1].library = { "plains", "plains", "plains" };
		add_perm(match, 0, "life_loop");
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		match.players[0].hand = { "heal" };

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
		drain_loop.triggers.push_back(TriggerDef{ TriggerEvent::when_gains_life, { SpellEffect{ EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target } } });
		catalog.add(drain_loop);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].life = 20;
		match.players[1].life = 200;
		match.players[0].library = { "plains", "plains", "plains" };
		match.players[1].library = { "plains", "plains", "plains" };
		add_perm(match, 0, "drain_loop");
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		match.players[0].hand = { "heal" };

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
		tok_loop.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::create_tokens, 1, 0, 0, EffectTarget::default_target, "tok_loop" } } });
		catalog.add(tok_loop);

		CardDef seed_tok = make_spell("seed_tok", "Seed Echo", "W", CardType::sorcery, EffectKind::create_tokens, 1);
		if (seed_tok.effects.empty()) seed_tok.effects.emplace_back();
		seed_tok.effects[0].token_card_id = "tok_loop";
		catalog.add(seed_tok);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = { "plains", "plains", "plains" };
		match.players[1].library = { "plains", "plains", "plains" };
		add_perm(match, 0, "plains");
		match.players[0].hand = { "seed_tok" };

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
		saga_cap.saga_chapters.push_back(SagaChapterDef{ 1, "Gain 2", { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } });
		saga_cap.saga_chapters.push_back(SagaChapterDef{ 2, "Draw 1", { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } } });
		catalog.add(saga_cap);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = { "plains", "plains", "plains", "plains" };
		match.players[1].library = { "plains", "plains", "plains", "plains" };
		match.triggers_queued_this_turn = max_triggers_per_turn;
		add_perm(match, 0, "plains");
		add_perm(match, 0, "plains");
		match.players[0].hand = { "saga_cap" };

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
		saga_adv.saga_chapters.push_back(SagaChapterDef{ 1, "Gain 1", { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
		saga_adv.saga_chapters.push_back(SagaChapterDef{ 2, "Gain 5", { SpellEffect{ EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target } } });
		catalog.add(saga_adv);

		CardDef upkeep_spark;
		upkeep_spark.id = "upkeep_spark";
		upkeep_spark.name = "Dawn Fountain";
		upkeep_spark.cost = parse_mana_cost("1W");
		upkeep_spark.type = CardType::enchantment;
		upkeep_spark.triggers.push_back(TriggerDef{ TriggerEvent::at_upkeep, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
		catalog.add(upkeep_spark);

		CardDef life_loop;
		life_loop.id = "life_loop";
		life_loop.name = "Vitality Mirror";
		life_loop.cost = parse_mana_cost("1W");
		life_loop.type = CardType::enchantment;
		life_loop.triggers.push_back(TriggerDef{ TriggerEvent::when_gains_life, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
		catalog.add(life_loop);

		catalog.add(make_spell("disenchant", "Disenchant", "W", CardType::instant, EffectKind::destroy_support));

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = { "plains", "plains", "plains", "plains", "plains", "plains" };
		match.players[1].library = { "plains", "plains", "plains", "plains", "plains", "plains" };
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
		REQUIRE(cast_spell(
			match,
			catalog,
			0,
			match.players[0].hand.size() - 1,
			Target{ TargetKind::permanent, mirror_id }));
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
	catalog.add(make_spell("naturalize", "Naturalize", "G", CardType::instant, EffectKind::destroy_support));
	catalog.add(make_spell("reclaim", "Reclaim", "1G", CardType::sorcery, EffectKind::return_from_graveyard));

	CardDef saga_tgt;
	saga_tgt.id = "saga_tgt";
	saga_tgt.name = "Targeted Tale";
	saga_tgt.cost = parse_mana_cost("1R");
	saga_tgt.type = CardType::enchantment;
	saga_tgt.saga_chapters.push_back(SagaChapterDef{ 1, "Ping 2", { SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any } } });
	saga_tgt.saga_chapters.push_back(SagaChapterDef{ 2, "Gain 2", { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } });
	saga_tgt.saga_chapters.push_back(SagaChapterDef{ 3, "Bolt 4", { SpellEffect{ EffectKind::deal_damage, 4, 0, 0, EffectTarget::any } } });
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
		match.players[0].hand = { "saga_tgt" };
		match.players[1].hand = { "naturalize" };

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		const int saga_id = find_perm_id_by_card(match, "saga_tgt", 0);
		REQUIRE(saga_id > 0);
		REQUIRE(needs_trigger_target(match));
		// Priority spells cannot be cast while a pending trigger awaits its target.
		CHECK_FALSE(cast_spell(match, catalog, 1, 0, Target{ TargetKind::permanent, saga_id }));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::player, 1 }));
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.back().saga_chapter == 1);

		REQUIRE(pass_priority(match, catalog, 0));
		REQUIRE(cast_spell(match, catalog, 1, 0, Target{ TargetKind::permanent, saga_id }));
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
		match.players[0].library = { "plains", "plains", "plains" };
		match.players[1].library = { "plains", "plains", "plains" };
		const int saga_id = add_perm(match, 0, "saga_tgt");
		find_permanent(match, saga_id)->saga_lore_counters = 2;
		add_perm(match, 1, "forest");
		match.players[1].hand = { "naturalize" };

		advance_to_next_turn_of(match, catalog, 0);
		REQUIRE(find_permanent(match, saga_id) != nullptr);
		CHECK(find_permanent(match, saga_id)->saga_lore_counters == 3);
		CHECK(find_permanent(match, saga_id)->saga_final_chapter_queued);
		REQUIRE(needs_trigger_target(match));
		check_state_based_actions(match, catalog);
		CHECK(find_permanent(match, saga_id) != nullptr);
		CHECK_FALSE(cast_spell(match, catalog, 1, 0, Target{ TargetKind::permanent, saga_id }));

		REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::player, 1 }));
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.back().saga_chapter == 3);
		CHECK(find_permanent(match, saga_id) != nullptr);

		REQUIRE(pass_priority(match, catalog, 0));
		REQUIRE(cast_spell(match, catalog, 1, 0, Target{ TargetKind::permanent, saga_id }));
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
		saga_scry.saga_chapters.push_back(SagaChapterDef{ 1, "Scry 1, Draw 1", {
				SpellEffect{ EffectKind::scry, 1, 0, 0, EffectTarget::default_target },
				SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target },
			} });
		catalog.add(saga_scry);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = { "plains", "island" }; // island on top
		add_perm(match, 0, "island");
		add_perm(match, 0, "island");
		match.players[0].hand = { "saga_scry" };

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
		CHECK(match.players[0].hand == std::vector<std::string>{ "island" });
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
		saga_ramp.saga_chapters.push_back(SagaChapterDef{ 1, "Fetch, Gain 3", {
				SpellEffect{ EffectKind::fetch_basic_land, 1, 0, 0, EffectTarget::default_target },
				SpellEffect{ EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target },
			} });
		catalog.add(saga_ramp);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = { "plains", "mountain" };
		add_perm(match, 0, "forest");
		add_perm(match, 0, "forest");
		match.players[0].hand = { "saga_ramp" };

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
		match.players[0].graveyard = { "saga_tgt" };
		match.players[0].hand = { "reclaim" };

		REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::graveyard_card, 0 }));
		pass_both(match, catalog);
		CHECK(match.players[0].graveyard == std::vector<std::string>{ "reclaim" });
		CHECK(match.players[0].hand == std::vector<std::string>{ "saga_tgt" });

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		const int saga_id = find_perm_id_by_card(match, "saga_tgt", 0);
		REQUIRE(saga_id > 0);
		CHECK(find_permanent(match, saga_id)->saga_lore_counters == 1);
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{ TargetKind::player, 1 }));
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
		m_saga.players[0].hand = { "saga_tgt", "flash_totem" };

		REQUIRE(cast_spell(m_saga, catalog, 0, 0)); // saga_tgt on stack (3/4 supports)
		REQUIRE(cast_spell(m_saga, catalog, 0, 0)); // flash_totem on top
		pass_both(m_saga, catalog); // flash_totem enters -> 4/4 supports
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
		m_art.players[0].hand = { "totem", "flash_totem" };

		REQUIRE(cast_spell(m_art, catalog, 0, 0)); // totem on stack (3/4 supports)
		REQUIRE(cast_spell(m_art, catalog, 0, 0)); // flash_totem on top
		pass_both(m_art, catalog); // flash_totem enters -> 4/4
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
		CardDef fb_x = make_spell("fb_x", "Echo Blaze", "R", CardType::sorcery, EffectKind::deal_damage, 0);
		fb_x.has_x_cost = true;
		if (fb_x.effects.empty()) fb_x.effects.emplace_back();
		fb_x.effects[0].use_x = true;
		fb_x.flashback_cost = parse_mana_cost("1R");
		catalog.add(fb_x);

		MatchState m0;
		m0.phase = Phase::main_1;
		m0.active_player = 0;
		m0.priority_player = 0;
		add_perm(m0, 0, "mountain");
		add_perm(m0, 0, "plains");
		m0.players[0].graveyard = { "fb_x" };
		CHECK(max_affordable_x(m0, catalog, 0, 0, Target{ TargetKind::player, 1 }, true) == 0);
		CastOptions opts0;
		opts0.target = Target{ TargetKind::player, 1 };
		opts0.chosen_x = 0;
		REQUIRE(cast_flashback(m0, catalog, 0, 0, opts0));
		pass_both(m0, catalog);
		CHECK(m0.players[1].life == 20);
		CHECK(m0.players[0].graveyard.empty());
		CHECK(m0.players[0].exile == std::vector<std::string>{ "fb_x" });

		MatchState mmax;
		mmax.phase = Phase::main_1;
		mmax.active_player = 0;
		mmax.priority_player = 0;
		add_perm(mmax, 0, "mountain");
		for (int i = 0; i < 4; ++i)
		{
			add_perm(mmax, 0, "plains");
		}
		mmax.players[0].graveyard = { "fb_x" };
		const int max_x = max_affordable_x(mmax, catalog, 0, 0, Target{ TargetKind::player, 1 }, true);
		CHECK(max_x == 3);
		CastOptions too_high;
		too_high.target = Target{ TargetKind::player, 1 };
		too_high.chosen_x = max_x + 1;
		CHECK_FALSE(cast_flashback(mmax, catalog, 0, 0, too_high));
		CHECK(mmax.players[0].graveyard == std::vector<std::string>{ "fb_x" });
		CastOptions ok;
		ok.target = Target{ TargetKind::player, 1 };
		ok.chosen_x = max_x;
		REQUIRE(cast_flashback(mmax, catalog, 0, 0, ok));
		pass_both(mmax, catalog);
		CHECK(mmax.players[1].life == 17);
		CHECK(mmax.players[0].exile == std::vector<std::string>{ "fb_x" });
	}

	SUBCASE("Flashback discard_card accepts 1 card in hand and rejects 0")
	{
		CardDef fb_disc = make_spell("fb_disc", "Recall Discard Bolt", "R", CardType::instant, EffectKind::deal_damage, 3);
		fb_disc.flashback_cost = parse_mana_cost("R");
		fb_disc.additional_cost = AdditionalCostDef{ AdditionalCostKind::discard_card, 1 };
		catalog.add(fb_disc);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		m.players[0].graveyard = { "fb_disc" };
		CHECK_FALSE(can_cast_flashback(m, catalog, 0, 0));
		CastOptions opts;
		opts.target = Target{ TargetKind::player, 1 };
		opts.additional_cost_hand_index = std::size_t{ 0 };
		CHECK_FALSE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "fb_disc" });

		m.players[0].hand = { "plains" };
		CHECK(can_cast_flashback(m, catalog, 0, 0));
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "plains" });
		pass_both(m, catalog);
		CHECK(m.players[1].life == 17);
		CHECK(m.players[0].exile == std::vector<std::string>{ "fb_disc" });
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "plains" });
	}

	SUBCASE("Flashback sacrifice_creature countered leaves creature in graveyard and exiles spell")
	{
		CardDef fb_sac = make_spell("fb_sac", "Dark Recall", "B", CardType::sorcery, EffectKind::draw_cards, 2);
		fb_sac.flashback_cost = parse_mana_cost("1B");
		fb_sac.additional_cost = AdditionalCostDef{ AdditionalCostKind::sacrifice_creature, 1 };
		catalog.add(fb_sac);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = { "plains", "plains", "plains" };
		const int bear_id = add_perm(m, 0, "bear");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 1, "island");
		add_perm(m, 1, "island");
		m.players[0].graveyard = { "fb_sac" };
		m.players[1].hand = { "negate" };

		CastOptions opts;
		opts.additional_cost_perm_id = bear_id;
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(find_permanent(m, bear_id) == nullptr);
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "bear" });
		const int stack_id = m.stack.back().stack_id;

		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0, Target{ TargetKind::stack_item, stack_id }));
		pass_both(m, catalog);
		CHECK(m.stack.empty());
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "bear" });
		CHECK(m.players[0].exile == std::vector<std::string>{ "fb_sac" });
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
			ModalOption{ "Bolt 3", { SpellEffect{ EffectKind::deal_damage, 3, 0, 0, EffectTarget::any } } },
			ModalOption{ "Draw 1", { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } } },
		};
		catalog.add(fb_modal);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = { "plains", "plains" };
		const int m1 = add_perm(m, 0, "mountain");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		m.players[0].graveyard = { "fb_modal" };

		CHECK_FALSE(cast_flashback(m, catalog, 0, 0, CastOptions{ {}, {}, 0, -1 }));
		CHECK_FALSE(cast_flashback(m, catalog, 0, 0, CastOptions{ {}, {}, 0, 9 }));
		CHECK_FALSE(find_permanent(m, m1)->tapped);
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "fb_modal" });

		CastOptions opts;
		opts.chosen_mode = 1;
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		pass_both(m, catalog);
		CHECK(m.players[0].hand == std::vector<std::string>{ "plains" });
		CHECK(m.players[0].graveyard.empty());
		CHECK(m.players[0].exile == std::vector<std::string>{ "fb_modal" });
	}
}

TEST_CASE("wave1c X-cost + Ward + AdditionalCostDef atomicity and secondary_target pricing")
{
	CardCatalog catalog = make_test_catalog();
	CardDef ward_bear = make_creature("ward_bear", "Ward Bear", "1G", 2, 2);
	ward_bear.ward_cost = 2;
	catalog.add(ward_bear);

	CardDef x_ward_sac = make_spell("x_ward_sac", "X Sac Bolt", "R", CardType::sorcery, EffectKind::deal_damage, 0);
	x_ward_sac.has_x_cost = true;
	if (x_ward_sac.effects.empty()) x_ward_sac.effects.emplace_back();
	x_ward_sac.effects[0].use_x = true;
	x_ward_sac.additional_cost = AdditionalCostDef{ AdditionalCostKind::sacrifice_creature, 1 };
	catalog.add(x_ward_sac);

	CardDef x_ward_disc = make_spell("x_ward_disc", "X Disc Bolt", "R", CardType::instant, EffectKind::deal_damage, 0);
	x_ward_disc.has_x_cost = true;
	if (x_ward_disc.effects.empty()) x_ward_disc.effects.emplace_back();
	x_ward_disc.effects[0].use_x = true;
	x_ward_disc.additional_cost = AdditionalCostDef{ AdditionalCostKind::discard_card, 1 };
	catalog.add(x_ward_disc);

	CardDef x_fight = make_spell("x_fight", "Dual X Fight", "G", CardType::sorcery, EffectKind::fight, 0);
	x_fight.has_x_cost = true;
	if (x_fight.effects.empty()) x_fight.effects.emplace_back();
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
		m.players[0].hand = { "x_ward_sac", "x_fight" };

		// 6 total mana, base cost R (1): own Ward and player do not deduct; opp Ward=2 deducts 2.
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{ TargetKind::permanent, own_ward }) == 5);
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{ TargetKind::player, 1 }) == 5);
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{ TargetKind::permanent, opp_ward }) == 3);

		// Dual-target X fight: base G (1) + secondary opponent Ward (2) -> max X = 3.
		CHECK(max_affordable_x(
			m,
			catalog,
			0,
			1,
			Target{ TargetKind::permanent, own_ward },
			false,
			Target{ TargetKind::permanent, opp_ward }) == 3);
		// Passing the same target twice does not double-charge Ward.
		CHECK(max_affordable_x(
			m,
			catalog,
			0,
			1,
			Target{ TargetKind::permanent, opp_ward },
			false,
			Target{ TargetKind::permanent, opp_ward }) == 3);
		CHECK(effective_cast_cost(
			m,
			catalog,
			0,
			catalog.require("x_fight"),
			Target{ TargetKind::permanent, own_ward },
			Target{ TargetKind::permanent, opp_ward }).total() == 3);
	}

	SUBCASE("failed X + Ward + AdditionalCost casts leave lands, pool, creatures, and hand untouched")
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
		m.players[0].mana_pool.add(ManaColor::red, 1); // floating pool must stay untouched on failure
		m.players[0].hand = { "x_ward_sac", "x_ward_disc", "plains" };

		// Floating R (1) + 3 lands (3) = 4 mana; base R (1) + Ward (2) => max X = 1.
		CHECK(max_affordable_x(m, catalog, 0, 0, Target{ TargetKind::permanent, opp_ward }) == 1);

		// Failure 1: X too high (X=2) with valid sacrifice cost.
		CastOptions fail_x;
		fail_x.target = Target{ TargetKind::permanent, opp_ward };
		fail_x.chosen_x = 2;
		fail_x.additional_cost_perm_id = own_bear;
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, fail_x));

		// Failure 2: missing sacrifice permanent ID with valid X=1.
		CastOptions fail_sac;
		fail_sac.target = Target{ TargetKind::permanent, opp_ward };
		fail_sac.chosen_x = 1;
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, fail_sac));

		// Failure 3: discard_card attempting to discard self.
		CastOptions fail_disc;
		fail_disc.target = Target{ TargetKind::permanent, opp_ward };
		fail_disc.chosen_x = 1;
		fail_disc.additional_cost_hand_index = std::size_t{ 1 };
		CHECK_FALSE(cast_spell(m, catalog, 0, 1, fail_disc));

		// Verify complete atomicity across all three failures.
		CHECK_FALSE(find_permanent(m, m1)->tapped);
		CHECK_FALSE(find_permanent(m, p1)->tapped);
		CHECK_FALSE(find_permanent(m, p2)->tapped);
		CHECK(m.players[0].mana_pool.colored[color_index(ManaColor::red)] == 1);
		CHECK(m.players[0].mana_pool.total() == 1);
		CHECK(find_permanent(m, own_bear) != nullptr);
		CHECK(m.players[0].hand == std::vector<std::string>{ "x_ward_sac", "x_ward_disc", "plains" });
		CHECK(m.stack.empty());

		// Valid X=1 + Ward=2 + sacrifice succeeds.
		CastOptions ok;
		ok.target = Target{ TargetKind::permanent, opp_ward };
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

TEST_CASE("wave1c combat lethality, draw SBA, and preview_combat_outcomes parity")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("defender at 2 life blocking 5/5 trample with 3/3 lifelink survives at 3 life")
	{
		catalog.add(make_creature("trmp_55", "Stampeder", "3G", 5, 5, { Keyword::trample }));
		catalog.add(make_creature("ll_33", "Lifelinker", "2W", 3, 3, { Keyword::lifelink }));

		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[1].life = 2;
		const int atk = add_perm(match, 0, "trmp_55");
		const int blk = add_perm(match, 1, "ll_33");

		const std::array<int, 1> atks = { atk };
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ blk, atk } };
		const auto preview = preview_combat_outcomes(match, catalog, atks, blks);
		REQUIRE(preview.size() == 1);
		CHECK(preview[0].trample_damage_to_player == 2);
		CHECK(preview[0].blocker_lifelink_gain == 3);
		CHECK_FALSE(preview[0].attacker_dies);
		CHECK(preview[0].dead_blocker_ids == std::vector<int>{ blk });

		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(match.players[1].life == 3);
		CHECK_FALSE(match_over(match));
		CHECK(find_permanent(match, atk) != nullptr);
		CHECK(find_permanent(match, blk) == nullptr);
	}

	SUBCASE("first-strike trample lethal kills defender before regular-step lifelink fires")
	{
		catalog.add(make_creature("fs_trmp_55", "Swift Trampler", "4R", 5, 5,
			{ Keyword::first_strike, Keyword::trample }));
		catalog.add(make_creature("ll_33", "Lifelinker", "2W", 3, 3, { Keyword::lifelink }));

		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[1].life = 2;
		const int atk = add_perm(match, 0, "fs_trmp_55");
		const int blk = add_perm(match, 1, "ll_33");

		const std::array<int, 1> atks = { atk };
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ blk, atk } };
		const auto preview = preview_combat_outcomes(match, catalog, atks, blks);
		REQUIRE(preview.size() == 1);
		CHECK(preview[0].trample_damage_to_player == 2);
		CHECK(preview[0].blocker_lifelink_gain == 0);
		CHECK_FALSE(preview[0].attacker_dies);
		CHECK(preview[0].dead_blocker_ids == std::vector<int>{ blk });

		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(match.players[1].life == 0);
		CHECK(match_over(match));
		REQUIRE(match.winner.has_value());
		CHECK(*match.winner == 0);
		CHECK_FALSE(match.is_draw);
	}

	SUBCASE("deal_damage_all dropping both players to <= 0 sets is_draw with no winner")
	{
		CardDef quake = make_spell("quake", "Quake", "2R", CardType::sorcery, EffectKind::deal_damage_all, 4);
		if (quake.effects.empty()) quake.effects.emplace_back();
		quake.effects[0].target = EffectTarget::any;
		catalog.add(quake);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].life = 3;
		match.players[1].life = 4;
		add_perm(match, 0, "mountain");
		add_perm(match, 0, "mountain");
		add_perm(match, 0, "mountain");
		match.players[0].hand = { "quake" };

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		CHECK(match.players[0].life == -1);
		CHECK(match.players[1].life == 0);
		CHECK(match_over(match));
		CHECK(match.is_draw);
		CHECK_FALSE(match.winner.has_value());
	}

	SUBCASE("double_strike + deathtouch + trample matches preview across 5/5, multi-block, and indestructible")
	{
		catalog.add(make_creature("ds_dt_trmp", "Apex Viper", "4BG", 3, 3,
			{ Keyword::double_strike, Keyword::deathtouch, Keyword::trample }));
		catalog.add(make_creature("big_55", "Goliath", "4G", 5, 5));
		catalog.add(make_creature("wall_24", "Bulwark", "2W", 2, 4));
		catalog.add(make_creature("ind_25", "Eternal Guard", "4W", 2, 5, { Keyword::indestructible }));

		auto run_and_verify = [&](const std::vector<const char*>& blocker_cards,
			int expected_trample,
			bool expected_atk_dies,
			std::size_t expected_dead_blockers)
		{
			MatchState match;
			match.phase = Phase::combat_attackers;
			match.active_player = 0;
			match.priority_player = 0;
			const int atk = add_perm(match, 0, "ds_dt_trmp");
			std::vector<BlockAssignment> blks;
			for (const char* cid : blocker_cards)
			{
				blks.push_back(BlockAssignment{ add_perm(match, 1, cid), atk });
			}
			const std::array<int, 1> atks = { atk };
			const auto preview = preview_combat_outcomes(match, catalog, atks, blks);
			REQUIRE(preview.size() == 1);
			CHECK(preview[0].trample_damage_to_player == expected_trample);
			CHECK(preview[0].attacker_dies == expected_atk_dies);
			CHECK(preview[0].dead_blocker_ids.size() == expected_dead_blockers);

			REQUIRE(declare_attackers(match, catalog, 0, atks));
			pass_both(match, catalog);
			REQUIRE(declare_blockers(match, catalog, 1, blks));
			if (needs_blocker_order(match))
			{
				REQUIRE(order_blockers(match, catalog, 0, blks));
			}
			pass_both(match, catalog); // first strike damage
			if (!match_over(match) && match.phase == Phase::combat_first_strike_damage)
			{
				pass_both(match, catalog); // regular damage
			}
			CHECK(20 - match.players[1].life == preview[0].trample_damage_to_player);
			CHECK((find_permanent(match, atk) == nullptr) == preview[0].attacker_dies);
			for (const BlockAssignment& b : blks)
			{
				const bool expected_dead =
					std::find(preview[0].dead_blocker_ids.begin(), preview[0].dead_blocker_ids.end(), b.blocker_id)
					!= preview[0].dead_blocker_ids.end();
				CHECK((find_permanent(match, b.blocker_id) == nullptr) == expected_dead);
			}
		};

		// vs 5/5: FS deals 1 DT + tramples 2 (5/5 dies); Reg tramples 3 -> total 5.
		run_and_verify({ "big_55" }, 5, false, 1);
		// vs two 2/4s: FS deals 1 DT each + tramples 1 (both die); Reg tramples 3 -> total 4.
		run_and_verify({ "wall_24", "wall_24" }, 4, false, 2);
		// vs 2/5 indestructible: FS deals 1 DT + tramples 2; SBA clears DT flag while keeping 1 marked damage, so Reg assigns 1 DT + tramples 2 -> total 4 (CR 704.5h / 702.2c / 702.19b).
		run_and_verify({ "ind_25" }, 4, false, 0);
	}

	SUBCASE("preview_combat_outcomes cascades lord death between first strike and regular steps")
	{
		CardDef lord = make_creature("fs_lord", "War Lord", "2W", 2, 2);
		lord.static_buffs.push_back(StaticBuffDef{
			StaticBuffScope::other_friendly_creatures, "", 0, 1, {} });
		catalog.add(lord);
		catalog.add(make_creature("ally_21", "Squire", "1W", 2, 1));
		catalog.add(make_creature("fs_22", "Duelist", "1R", 2, 2, { Keyword::first_strike }));

		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int atk_lord = add_perm(match, 0, "fs_lord");
		const int atk_squire = add_perm(match, 0, "ally_21");
		const int blk_fs = add_perm(match, 1, "fs_22");
		const int blk_bear = add_perm(match, 1, "bear");
		find_permanent(match, atk_squire)->damage = 1; // survives only with lord's +0/+1

		const std::array<int, 2> atks = { atk_lord, atk_squire };
		const std::array<BlockAssignment, 2> blks = {
			BlockAssignment{ blk_fs, atk_lord },
			BlockAssignment{ blk_bear, atk_squire },
		};
		const auto preview = preview_combat_outcomes(match, catalog, atks, blks);
		REQUIRE(preview.size() == 2);
		CHECK(preview[0].attacker_dies); // fs_22 kills lord in FS
		CHECK(preview[1].attacker_dies); // lord death removes +0/+1 -> squire dies to 1 marked dmg before reg step
		CHECK(preview[1].dead_blocker_ids.empty()); // squire died before dealing regular damage

		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog); // FS step kills lord and cascades to squire
		CHECK(find_permanent(match, atk_lord) == nullptr);
		CHECK(find_permanent(match, atk_squire) == nullptr);
		pass_both(match, catalog); // regular step
		CHECK(find_permanent(match, blk_bear) != nullptr);
	}
}

TEST_CASE("wave1c 4-slot full-board edge cases")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("reanimate_creature fizzles at 4/4 creature slots")
	{
		catalog.add(make_spell("reanimate", "Rise", "1B", CardType::sorcery, EffectKind::reanimate_creature));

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
		match.players[0].graveyard = { "courier" }; // has when_enters draw
		match.players[0].hand = { "reanimate" };
		match.players[0].library = { "plains" };

		REQUIRE(occupied_creature_slots(match, catalog, 0) == 4);
		REQUIRE(cast_spell(match, catalog, 0, 0, Target{ TargetKind::graveyard_card, 0 }));
		pass_both(match, catalog);
		CHECK(occupied_creature_slots(match, catalog, 0) == 4);
		CHECK(find_perm_id_by_card(match, "courier", 0) < 0);
		CHECK(match.players[0].graveyard == std::vector<std::string>{ "courier", "reanimate" });
		CHECK(match.players[0].hand.empty());
		// ETB draw must NOT have fired.
		CHECK(match.players[0].library == std::vector<std::string>{ "plains" });
	}

	SUBCASE("when_enters create_tokens at 4/4 stacks same token and blocks new token")
	{
		CardDef etb_same = make_creature("etb_same", "Recruiter", "1W", 1, 1);
		etb_same.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::create_tokens, 2, 0, 0, EffectTarget::default_target, "tok_soldier" } } });
		catalog.add(etb_same);

		CardDef etb_new = make_creature("etb_new", "Medium", "1U", 1, 1);
		etb_new.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::create_tokens, 2, 0, 0, EffectTarget::default_target, "tok_spirit" } } });
		catalog.add(etb_new);

		// 3/4 slots occupied (2 bears + 1 tok_soldier); casting etb_same fills 4/4, then ETB stacks!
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
		m_same.players[0].hand = { "etb_same" };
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
		m_new.players[0].hand = { "etb_new" };
		REQUIRE(cast_spell(m_new, catalog, 0, 0));
		drain_stack_and_pending(m_new, catalog);
		CHECK(occupied_creature_slots(m_new, catalog, 0) == 4);
		CHECK(count_permanents_by_id(m_new, "tok_spirit", 0) == 0);
	}

	SUBCASE("when_dies create_tokens at 4/4 stacks same token and blocks new token")
	{
		CardDef tok_same = make_creature("tok_same", "Cell", "", 1, 1);
		tok_same.is_token = true;
		tok_same.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::create_tokens, 2, 0, 0, EffectTarget::default_target, "tok_same" } } });
		catalog.add(tok_same);

		CardDef tok_diff = make_creature("tok_diff", "Husk", "", 1, 1);
		tok_diff.is_token = true;
		tok_diff.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::create_tokens, 2, 0, 0, EffectTarget::default_target, "tok_spirit" } } });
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
			m.players[0].hand = { "bolt" };
			REQUIRE(occupied_creature_slots(m, catalog, 0) == 4);
			REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, t1 }));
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
			SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature },
			SpellEffect{ EffectKind::draw_cards, 2, 0, 0, EffectTarget::default_target },
			SpellEffect{ EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target },
		};
		bolt_draw.flashback_cost = parse_mana_cost("2R");
		catalog.add(bolt_draw);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = { "plains", "plains", "plains" };
		const int bear_id = add_perm(m, 1, "bear");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		m.players[0].hand = { "bolt_draw", "bolt" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bear_id }));
		// Kill target before bolt_draw resolves.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bear_id }));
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
		CardDef fb_reanim = make_spell("fb_reanim", "Echo Rise", "1B", CardType::instant, EffectKind::reanimate_creature);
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
		m.players[0].graveyard = { "fb_reanim", "bear", "giant" };

		CastOptions opts;
		opts.target = Target{ TargetKind::graveyard_card, 1 };
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		CHECK(m.stack.back().target_card_id == "bear");
		pass_both(m, catalog);
		// With unique graveyard object IDs, erasing fb_reanim does NOT break bear's identity
		// and must NOT touch giant.
		CHECK(find_perm_id_by_card(m, "bear", 0) >= 0);
		CHECK(find_perm_id_by_card(m, "giant", 0) < 0);
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "giant" });
		CHECK(m.players[0].exile == std::vector<std::string>{ "fb_reanim" });
	}

	SUBCASE("ManaPool::pay preserves demanded colors and equalizes surpluses fairly")
	{
		ManaPool p;
		p.add(ManaColor::white, 1);
		p.add(ManaColor::blue, 2);
		p.add(ManaColor::red, 2);
		const std::array<int, mana_color_count> demand1 = { 1, 1, 0, 0, 0 };
		CHECK(p.pay(parse_mana_cost("1"), demand1));
		CHECK(p.colored[color_index(ManaColor::white)] == 1);
		CHECK(p.colored[color_index(ManaColor::blue)] == 2);
		CHECK(p.colored[color_index(ManaColor::red)] == 1);

		ManaPool eq;
		eq.add(ManaColor::blue, 3);
		eq.add(ManaColor::red, 3);
		const std::array<int, mana_color_count> demand2 = { 0, 1, 0, 0, 0 };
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
		dual_wu_untapped.produces_colors = { ManaColor::white, ManaColor::blue };
		catalog.add(dual_wu_untapped);

		CardDef util_forest;
		util_forest.id = "util_forest";
		util_forest.name = "Sage Grove";
		util_forest.type = CardType::land;
		util_forest.produces_colors = { ManaColor::green };
		ActivatedAbilityDef ab;
		ab.label = "Draw";
		ab.tap = true;
		ab.once_per_turn = true;
		ab.effects = { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } };
		util_forest.activated_abilities.push_back(ab);
		catalog.add(util_forest);

		// Give dual_wu_u a lower instance_id so instance_id tie-break would pick it without demand awareness.
		MatchState m_demand;
		m_demand.phase = Phase::main_1;
		m_demand.active_player = 0;
		m_demand.priority_player = 0;
		const int dual_id = add_perm(m_demand, 0, "dual_wu_u");
		const int plains_id = add_perm(m_demand, 0, "plains");
		m_demand.players[0].hand = { "freeze" }; // demands U=1
		const auto d_plan = plan_auto_tap(m_demand, catalog, 0, parse_mana_cost("1"));
		REQUIRE(d_plan.has_value());
		REQUIRE(d_plan->size() == 1);
		CHECK((*d_plan)[0] == plains_id);
		CHECK((*d_plan)[0] != dual_id);

		// Give util_forest a lower instance_id so tie-break would pick it without utility awareness.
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
		CardDef flood = make_spell("flood", "Token Flood", "W", CardType::sorcery, EffectKind::create_tokens, 50);
		if (flood.effects.empty()) flood.effects.emplace_back();
		flood.effects[0].token_card_id = "tok_soldier";
		catalog.add(flood);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		m.players[0].hand = { "flood" };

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
		m.players[0].hand = { "flood" };
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(static_cast<int>(m.battlefield.size()) == max_battlefield_permanents);

		// Another flood at the global cap creates 0 additional tokens.
		m.battlefield[0].tapped = false;
		m.players[0].hand = { "flood" };
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(static_cast<int>(m.battlefield.size()) == max_battlefield_permanents);
	}
}

TEST_CASE("wave1c mid-combat preview parity after first-strike damage and 3+ blocker overflow")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("fs_ll_33", "Swift Saint", "2W", 3, 3,
		{ Keyword::first_strike, Keyword::lifelink }));
	catalog.add(make_creature("ds_33", "Twin Blade", "2W", 3, 3, { Keyword::double_strike }));
	catalog.add(make_creature("ds_trmp_33", "Twin Trampler", "3G", 3, 3,
		{ Keyword::double_strike, Keyword::trample }));
	catalog.add(make_creature("wall_25", "Iron Wall", "2W", 2, 5));
	catalog.add(make_creature("ds_dt_trmp", "Apex Viper", "4BG", 3, 3,
		{ Keyword::double_strike, Keyword::deathtouch, Keyword::trample }));
	catalog.add(make_creature("wall_24", "Bulwark", "2W", 2, 4));

	SUBCASE("first-strike lifelink attacker with cleared blocker does not double-count in preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "fs_ll_33");
		const int blk = add_perm(m, 1, "bear");
		const std::array<int, 1> atks = { atk };
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ blk, atk } };

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog); // resolves first-strike damage; enters combat_first_strike_damage

		REQUIRE(m.phase == Phase::combat_first_strike_damage);
		CHECK(find_permanent(m, blk) == nullptr);
		CHECK(m.players[0].life == 23);

		const auto mid_preview = preview_combat_outcomes(m, catalog, m.combat.attackers, m.combat.blocks);
		REQUIRE(mid_preview.size() == 1);
		CHECK(mid_preview[0].unblocked_damage_to_player == 0);
		CHECK(mid_preview[0].trample_damage_to_player == 0);
		CHECK(mid_preview[0].attacker_lifelink_gain == 0);
		CHECK_FALSE(mid_preview[0].attacker_dies);

		pass_both(m, catalog); // regular damage step
		CHECK(m.players[0].life == 23);
		CHECK(m.players[1].life == 20);
		CHECK(find_permanent(m, atk) != nullptr);
	}

	SUBCASE("double_strike without trample and cleared blocker previews 0 unblocked damage")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "ds_33");
		const int blk = add_perm(m, 1, "bear");
		const std::array<int, 1> atks = { atk };
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ blk, atk } };

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);

		REQUIRE(m.phase == Phase::combat_first_strike_damage);
		CHECK(find_permanent(m, blk) == nullptr);
		const auto mid_preview = preview_combat_outcomes(m, catalog, m.combat.attackers, m.combat.blocks);
		REQUIRE(mid_preview.size() == 1);
		CHECK(mid_preview[0].unblocked_damage_to_player == 0);
		CHECK(mid_preview[0].trample_damage_to_player == 0);
		CHECK_FALSE(mid_preview[0].attacker_dies);

		pass_both(m, catalog);
		CHECK(m.players[1].life == 20);
		CHECK(find_permanent(m, atk) != nullptr);
	}

	SUBCASE("double_strike trample with cleared blocker previews only regular step damage")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "ds_trmp_33");
		const int blk = add_perm(m, 1, "bear");
		const std::array<int, 1> atks = { atk };
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ blk, atk } };

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);

		REQUIRE(m.phase == Phase::combat_first_strike_damage);
		const int life_after_fs = m.players[1].life;
		CHECK(life_after_fs == 19); // 1 trample left after killing 2/2
		const auto mid_preview = preview_combat_outcomes(m, catalog, m.combat.attackers, m.combat.blocks);
		REQUIRE(mid_preview.size() == 1);
		CHECK(mid_preview[0].unblocked_damage_to_player == 0);
		CHECK(mid_preview[0].trample_damage_to_player == 3);
		CHECK_FALSE(mid_preview[0].attacker_dies);

		pass_both(m, catalog);
		CHECK(life_after_fs - m.players[1].life == 3);
	}

	SUBCASE("first-strike attacker vs surviving wall does not double-hit wall in mid-combat preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "knight"); // 2/2 first_strike
		const int blk = add_perm(m, 1, "wall_25");
		const std::array<int, 1> atks = { atk };
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ blk, atk } };

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);

		REQUIRE(m.phase == Phase::combat_first_strike_damage);
		REQUIRE(find_permanent(m, blk) != nullptr);
		CHECK(find_permanent(m, blk)->damage == 2);
		const auto mid_preview = preview_combat_outcomes(m, catalog, m.combat.attackers, m.combat.blocks);
		REQUIRE(mid_preview.size() == 1);
		CHECK(mid_preview[0].attacker_dies);
		CHECK(mid_preview[0].dead_blocker_ids.empty());

		pass_both(m, catalog);
		CHECK(find_permanent(m, atk) == nullptr);
		REQUIRE(find_permanent(m, blk) != nullptr);
		CHECK(find_permanent(m, blk)->damage == 2);
	}

	SUBCASE("3-blocker and 4-blocker gang blocks overflow inline preview storage cleanly")
	{
		auto verify_gang = [&](const char* atk_id, const std::vector<const char*>& blk_ids,
			int expected_trample, bool expected_atk_dies, std::size_t expected_dead_blks)
		{
			MatchState m;
			m.phase = Phase::combat_attackers;
			m.active_player = 0;
			m.priority_player = 0;
			const int atk = add_perm(m, 0, atk_id);
			std::vector<BlockAssignment> blks;
			for (const char* cid : blk_ids)
			{
				blks.push_back(BlockAssignment{ add_perm(m, 1, cid), atk });
			}
			const std::array<int, 1> atks = { atk };
			const auto preview = preview_combat_outcomes(m, catalog, atks, blks);
			REQUIRE(preview.size() == 1);
			CHECK(preview[0].trample_damage_to_player == expected_trample);
			CHECK(preview[0].attacker_dies == expected_atk_dies);
			CHECK(preview[0].dead_blocker_ids.size() == expected_dead_blks);

			REQUIRE(declare_attackers(m, catalog, 0, atks));
			pass_both(m, catalog);
			REQUIRE(declare_blockers(m, catalog, 1, blks));
			if (needs_blocker_order(m))
			{
				REQUIRE(order_blockers(m, catalog, 0, blks));
			}
			pass_both(m, catalog);
			if (!match_over(m) && m.phase == Phase::combat_first_strike_damage)
			{
				pass_both(m, catalog);
			}
			CHECK(20 - m.players[1].life == preview[0].trample_damage_to_player);
			CHECK((find_permanent(m, atk) == nullptr) == preview[0].attacker_dies);
			for (const BlockAssignment& b : blks)
			{
				const bool expected_dead =
					std::find(preview[0].dead_blocker_ids.begin(), preview[0].dead_blocker_ids.end(), b.blocker_id)
					!= preview[0].dead_blocker_ids.end();
				CHECK((find_permanent(m, b.blocker_id) == nullptr) == expected_dead);
			}
		};

		// 3x 2/4s vs 3/3 double_strike deathtouch trample: FS assigns 1 DT each (all 3 die); Reg tramples 3.
		verify_gang("ds_dt_trmp", { "wall_24", "wall_24", "wall_24" }, 3, false, 3);
		// 4x 2/2 bears vs 5/4 trample rhino: rhino kills first 2 bears, dies to 8 damage, tramples 0.
		verify_gang("rhino", { "bear", "bear", "bear", "bear" }, 0, true, 2);
	}
}

TEST_CASE("wave1c AI combat identical-blocker deduplication and single-attacker path")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("menace_22", "Dread Imp", "1B", 2, 2, { Keyword::menace }));
	catalog.add(make_creature("menace_33", "Dread Stalker", "2R", 3, 3, { Keyword::menace }));
	catalog.add(make_creature("brute_33", "Iron Brute", "2G", 3, 3));

	SUBCASE("AI uses two identical creatures to double-block a menace attacker")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[1].life = 3;
		const int atk = add_perm(m, 0, "menace_33");
		const int b1 = add_perm(m, 1, "bear");
		const int b2 = add_perm(m, 1, "bear");

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{ atk }));
		pass_both(m, catalog);
		REQUIRE(needs_blocker_declaration(m));

		const AiDecision dec = choose_ai_action(m, catalog, 1, AiDifficulty::master);
		REQUIRE(dec.kind == AiActionKind::declare_blockers);
		REQUIRE(dec.blocks.size() == 2);
		CHECK(dec.blocks[0].blocker_id != dec.blocks[1].blocker_id);
		CHECK(((dec.blocks[0].blocker_id == b1 && dec.blocks[1].blocker_id == b2) ||
			(dec.blocks[0].blocker_id == b2 && dec.blocks[1].blocker_id == b1)));
		CHECK(declare_blockers(m, catalog, 1, dec.blocks));
	}

	SUBCASE("AI collapses 3+ identical tokens while still legally double-blocking menace")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[1].life = 3;
		const int atk = add_perm(m, 0, "menace_22");
		for (int i = 0; i < 3; ++i)
		{
			const int tok = add_perm(m, 1, "tok_soldier");
			find_permanent(m, tok)->is_token = true;
		}

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{ atk }));
		pass_both(m, catalog);
		const AiDecision dec = choose_ai_action(m, catalog, 1, AiDifficulty::master);
		REQUIRE(dec.kind == AiActionKind::declare_blockers);
		REQUIRE(dec.blocks.size() == 2);
		CHECK(dec.blocks[0].blocker_id != dec.blocks[1].blocker_id);
		CHECK(declare_blockers(m, catalog, 1, dec.blocks));
	}

	SUBCASE("AI double-blocks a non-menace 3/3 with two identical 2/2 creatures")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[1].life = 20;
		const int atk = add_perm(m, 0, "brute_33");
		const int b1 = add_perm(m, 1, "bear");
		const int b2 = add_perm(m, 1, "bear");

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{ atk }));
		pass_both(m, catalog);
		const AiDecision dec = choose_ai_action(m, catalog, 1, AiDifficulty::master);
		REQUIRE(dec.kind == AiActionKind::declare_blockers);
		REQUIRE(dec.blocks.size() == 2);
		CHECK(dec.blocks[0].blocker_id != dec.blocks[1].blocker_id);
		CHECK(((dec.blocks[0].blocker_id == b1 && dec.blocks[1].blocker_id == b2) ||
			(dec.blocks[0].blocker_id == b2 && dec.blocks[1].blocker_id == b1)));
		CHECK(declare_blockers(m, catalog, 1, dec.blocks));
	}

	SUBCASE("single eligible attacker exercises skip path cleanly")
	{
		MatchState m_open;
		m_open.phase = Phase::combat_attackers;
		m_open.active_player = 0;
		m_open.priority_player = 0;
		const int guard_id = add_perm(m_open, 0, "guard"); // 2/3 vigilance
		const AiDecision open_dec = choose_ai_action(m_open, catalog, 0, AiDifficulty::master);
		REQUIRE(open_dec.kind == AiActionKind::declare_attackers);
		CHECK(open_dec.attackers == std::vector<int>{ guard_id });

		MatchState m_bad;
		m_bad.phase = Phase::combat_attackers;
		m_bad.active_player = 0;
		m_bad.priority_player = 0;
		add_perm(m_bad, 0, "bear");
		add_perm(m_bad, 1, "giant"); // 3/4 eats bear cleanly
		const AiDecision bad_dec = choose_ai_action(m_bad, catalog, 0, AiDifficulty::master);
		REQUIRE(bad_dec.kind == AiActionKind::declare_attackers);
		CHECK(bad_dec.attackers.empty());
	}
}

TEST_CASE("wave1c AI targeting parity for indestructible, fetch_basic_land, sacrifice, and tap abilities")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("ind_22", "Steel Cub", "2W", 2, 2, { Keyword::indestructible }));
	CardDef x_bolt = make_spell("x_bolt", "X Bolt", "R", CardType::instant, EffectKind::deal_damage, 0);
	x_bolt.has_x_cost = true;
	if (x_bolt.effects.empty()) x_bolt.effects.emplace_back();
	x_bolt.effects[0].use_x = true;
	catalog.add(x_bolt);
	catalog.add(make_spell("fetch_land", "Wild Search", "1G", CardType::sorcery, EffectKind::fetch_basic_land, 1));

	SUBCASE("burn targeting excludes indestructible creatures from lethal kills")
	{
		MatchState m_both;
		m_both.phase = Phase::main_2;
		m_both.active_player = 0;
		m_both.priority_player = 0;
		m_both.players[0].library = { "plains" };
		m_both.players[1].library = { "plains" };
		add_perm(m_both, 1, "ind_22");
		const int bear_id = add_perm(m_both, 1, "bear");
		add_perm(m_both, 0, "mountain");
		m_both.players[0].hand = { "bolt" };

		const AiDecision dec_both = choose_ai_action(m_both, catalog, 0, AiDifficulty::master);
		REQUIRE(dec_both.kind == AiActionKind::cast_spell);
		CHECK(dec_both.target == Target{ TargetKind::permanent, bear_id });

		MatchState m_only_ind;
		m_only_ind.phase = Phase::main_2;
		m_only_ind.active_player = 0;
		m_only_ind.priority_player = 0;
		m_only_ind.players[0].library = { "plains" };
		m_only_ind.players[1].library = { "plains" };
		const int ind_id = add_perm(m_only_ind, 1, "ind_22");
		add_perm(m_only_ind, 0, "mountain");
		m_only_ind.players[0].hand = { "bolt" };

		const AiDecision dec_only = choose_ai_action(m_only_ind, catalog, 0, AiDifficulty::master);
		if (dec_only.kind == AiActionKind::cast_spell)
		{
			CHECK(dec_only.target != Target{ TargetKind::permanent, ind_id });
		}
	}

	SUBCASE("X-burn ignores indestructible creature for lethal check")
	{
		MatchState m_only_ind;
		m_only_ind.phase = Phase::main_1;
		m_only_ind.active_player = 0;
		m_only_ind.priority_player = 0;
		m_only_ind.players[0].library = { "plains" };
		m_only_ind.players[1].library = { "plains" };
		add_perm(m_only_ind, 1, "ind_22");
		for (int i = 0; i < 4; ++i)
		{
			add_perm(m_only_ind, 0, "mountain");
		}
		m_only_ind.players[0].hand = { "x_bolt" };
		const AiDecision dec_only = choose_ai_action(m_only_ind, catalog, 0, AiDifficulty::master);
		CHECK(dec_only.kind == AiActionKind::pass);

		MatchState m_both;
		m_both.phase = Phase::main_1;
		m_both.active_player = 0;
		m_both.priority_player = 0;
		m_both.players[0].library = { "plains" };
		m_both.players[1].library = { "plains" };
		add_perm(m_both, 1, "ind_22");
		const int bear_id = add_perm(m_both, 1, "bear");
		for (int i = 0; i < 4; ++i)
		{
			add_perm(m_both, 0, "mountain");
		}
		m_both.players[0].hand = { "x_bolt" };
		const AiDecision dec_both = choose_ai_action(m_both, catalog, 0, AiDifficulty::master);
		REQUIRE(dec_both.kind == AiActionKind::cast_spell);
		CHECK(dec_both.target == Target{ TargetKind::permanent, bear_id });
		CHECK(dec_both.chosen_x == 2);
	}

	SUBCASE("forced self-damage trigger prefers indestructible creature")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int bear_id = add_perm(m, 0, "bear");
		const int ind_id = add_perm(m, 0, "ind_22");
		PendingTrigger trig;
		trig.controller = 0;
		trig.source_card_id = "bolt";
		trig.source_permanent_id = bear_id;
		trig.event = TriggerEvent::when_enters;
		trig.effect = SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::friendly_creature };
		m.pending_triggers.push_back(trig);

		const AiDecision dec = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		REQUIRE(dec.kind == AiActionKind::choose_trigger_target);
		CHECK(dec.target == Target{ TargetKind::permanent, ind_id });
	}

	SUBCASE("fetch_basic_land uses is_basic_land_card and ignores non-basic dual lands")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = { "dual_wu", "dual_rg", "dual_wu", "dual_rg" };
		m.players[1].library = { "plains" };
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		m.players[0].hand = { "fetch_land" };

		const AiDecision no_basic = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		CHECK(no_basic.kind == AiActionKind::pass);

		m.players[0].library.push_back("plains");
		const AiDecision with_basic = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		CHECK(with_basic.kind == AiActionKind::cast_spell);
	}

	SUBCASE("AI prefers token for sacrifice_creature, respects lord buff in forced sacrifice, and keeps 3+ power untapped")
	{
		CardDef sac_draw = make_spell("sac_draw", "Dark Bargain", "1B", CardType::sorcery, EffectKind::draw_cards, 2);
		sac_draw.additional_cost = AdditionalCostDef{ AdditionalCostKind::sacrifice_creature, 1 };
		catalog.add(sac_draw);

		MatchState m_sac;
		m_sac.phase = Phase::main_1;
		m_sac.active_player = 0;
		m_sac.priority_player = 0;
		m_sac.players[0].library = { "plains", "plains", "plains", "plains", "plains", "plains" };
		m_sac.players[1].library = { "plains" };
		add_perm(m_sac, 0, "bear");
		const int tok_id = add_perm(m_sac, 0, "tok_soldier");
		find_permanent(m_sac, tok_id)->is_token = true;
		add_perm(m_sac, 0, "swamp");
		add_perm(m_sac, 0, "swamp");
		m_sac.players[0].hand = { "sac_draw" };

		const AiDecision sac_dec = choose_ai_action(m_sac, catalog, 0, AiDifficulty::master);
		REQUIRE(sac_dec.kind == AiActionKind::cast_spell);
		CHECK(sac_dec.additional_cost_perm_id == tok_id);

		CardDef knight_11 = make_creature("knight_11", "Squire", "W", 1, 1);
		knight_11.subtypes = { "knight" };
		catalog.add(knight_11);
		CardDef knight_banner;
		knight_banner.id = "knight_banner";
		knight_banner.name = "Order Banner";
		knight_banner.cost = parse_mana_cost("2W");
		knight_banner.type = CardType::enchantment;
		knight_banner.static_buffs.push_back(StaticBuffDef{
			StaticBuffScope::friendly_creatures, "knight", 3, 3, {} });
		catalog.add(knight_banner);

		MatchState m_fsac;
		m_fsac.phase = Phase::main_1;
		m_fsac.active_player = 0;
		m_fsac.priority_player = 0;
		add_perm(m_fsac, 0, "knight_banner");
		add_perm(m_fsac, 0, "knight_11"); // buffed to 4/4
		const int plain_bear = add_perm(m_fsac, 0, "bear");
		m_fsac.set_pending_choice(PendingSacrifice{ 0, 1 });

		const AiDecision fsac_dec = choose_ai_action(m_fsac, catalog, 0, AiDifficulty::master);
		REQUIRE(fsac_dec.kind == AiActionKind::forced_sacrifice);
		CHECK(fsac_dec.perm_id == plain_bear);

		CardDef tapper = make_creature("tapper_33", "Strong Tapper", "2W", 3, 3);
		ActivatedAbilityDef ping_self;
		ping_self.label = "Gain 1";
		ping_self.tap = true;
		ping_self.effects = { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } };
		tapper.activated_abilities.push_back(ping_self);
		catalog.add(tapper);

		MatchState m_tap;
		m_tap.phase = Phase::main_1;
		m_tap.active_player = 0;
		m_tap.priority_player = 0;
		m_tap.players[0].library = { "plains" };
		m_tap.players[1].library = { "plains" };
		add_perm(m_tap, 0, "tapper_33");
		const AiDecision tap_dec = choose_ai_action(m_tap, catalog, 0, AiDifficulty::master);
		CHECK(tap_dec.kind != AiActionKind::activate_ability);
	}
}

TEST_CASE("wave1c supplementary P0 gaps: dual opponent Ward, Flashback X+Ward, Flashback 608.2b fizzle, and demand/utility mana")
{
	CardCatalog catalog = make_test_catalog();
	CardDef ward_bear = make_creature("ward_bear", "Ward Bear", "1G", 2, 2);
	ward_bear.ward_cost = 2;
	catalog.add(ward_bear);

	CardDef x_fight = make_spell("x_fight", "Dual X Fight", "G", CardType::sorcery, EffectKind::fight, 0);
	x_fight.has_x_cost = true;
	if (x_fight.effects.empty()) x_fight.effects.emplace_back();
	x_fight.effects[0].use_x = true;
	catalog.add(x_fight);

	CardDef fb_x = make_spell("fb_x", "Echo Blaze", "R", CardType::sorcery, EffectKind::deal_damage, 0);
	fb_x.has_x_cost = true;
	if (fb_x.effects.empty()) fb_x.effects.emplace_back();
	fb_x.effects[0].use_x = true;
	fb_x.flashback_cost = parse_mana_cost("1R");
	catalog.add(fb_x);

	SUBCASE("dual opponent Ward pricing, legal fight cast_spell enforcement, and Ward-before-X discount")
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
		m.players[0].hand = { "x_fight" };

		// spell_ward_total stacks two distinct opponent Ward targets: G (1) + Ward(2) + Ward(2) = 5 -> max X = 1.
		const Target t_own{ TargetKind::permanent, own_c };
		const Target t1{ TargetKind::permanent, opp_w1 };
		const Target t2{ TargetKind::permanent, opp_w2 };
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
		CHECK(m.players[0].hand == std::vector<std::string>{ "x_fight" });

		// Legal dual-target fight (own_c, opp_w1): base G (1) + Ward(2) = 3 -> max X = 3 with 6 mana.
		CHECK(effective_cast_cost(m, catalog, 0, catalog.require("x_fight"), t_own, t1).total() == 3);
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
		CHECK(m.players[0].hand == std::vector<std::string>{ "x_fight" });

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

		// Ward-before-X: generic discount (-2) reduces X before Ward(2) is added, never reducing Ward.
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
		const Target mt_own{ TargetKind::permanent, mw_own };
		const Target mt_opp{ TargetKind::permanent, mw_opp };
		const int mw_forest = add_perm(mw, 0, "forest");
		add_perm(mw, 0, "plains");
		mw.players[0].hand = { "x_fight" };

		// Only G + 1 mana (2 total): -2 discount cannot cover Ward(2), so cost stays 2G (total 3).
		CHECK(effective_cast_cost(mw, catalog, 0, catalog.require("x_fight"), mt_own, mt_opp).total() == 3);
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
		m.players[0].graveyard = { "fb_x" };

		// 6 total mana; Flashback base 1R (2) + Ward (2) = 4 -> max X = 2.
		const Target t{ TargetKind::permanent, opp_w };
		CHECK(max_affordable_x(m, catalog, 0, 0, t, true) == 2);

		CastOptions fail_opts;
		fail_opts.target = t;
		fail_opts.chosen_x = 3;
		CHECK_FALSE(cast_flashback(m, catalog, 0, 0, fail_opts));
		CHECK_FALSE(find_permanent(m, m1)->tapped);
		CHECK(m.players[0].mana_pool.total() == 1);
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "fb_x" });
		CHECK(m.players[0].exile.empty());

		CastOptions ok_opts;
		ok_opts.target = t;
		ok_opts.chosen_x = 2;
		REQUIRE(cast_flashback(m, catalog, 0, 0, ok_opts));
		pass_both(m, catalog);
		CHECK(find_permanent(m, opp_w) == nullptr);
		CHECK(m.players[0].exile == std::vector<std::string>{ "fb_x" });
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
			SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature },
			SpellEffect{ EffectKind::draw_cards, 2, 0, 0, EffectTarget::default_target },
			SpellEffect{ EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target },
		};
		catalog.add(fb_cantrip);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = { "plains", "plains" };
		const int bear_id = add_perm(m, 1, "bear");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		m.players[0].graveyard = { "fb_cantrip" };
		m.players[0].hand = { "bolt" };

		CastOptions opts;
		opts.target = Target{ TargetKind::permanent, bear_id };
		REQUIRE(cast_flashback(m, catalog, 0, 0, opts));
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bear_id }));
		pass_both(m, catalog); // bolt kills bear
		pass_both(m, catalog); // fb_cantrip fizzles
		CHECK(m.players[0].hand.empty());
		CHECK(m.players[0].library.size() == 2);
		CHECK(m.players[0].life == 20);
		CHECK(m.players[0].graveyard == std::vector<std::string>{ "bolt" });
		CHECK(m.players[0].exile == std::vector<std::string>{ "fb_cantrip" });
	}

	SUBCASE("plan_auto_tap respects flashback and usable activated-ability future demand")
	{
		CardDef dual_wu_u;
		dual_wu_u.id = "dual_wu_u";
		dual_wu_u.name = "Bright Harbor";
		dual_wu_u.type = CardType::land;
		dual_wu_u.produces_colors = { ManaColor::white, ManaColor::blue };
		catalog.add(dual_wu_u);

		CardDef dual_wr_u;
		dual_wr_u.id = "dual_wr_u";
		dual_wr_u.name = "Sun Forge";
		dual_wr_u.type = CardType::land;
		dual_wr_u.produces_colors = { ManaColor::white, ManaColor::red };
		catalog.add(dual_wr_u);

		CardDef fb_blue = make_spell("fb_blue", "Echo Freeze", "U", CardType::instant, EffectKind::tap_creature);
		fb_blue.flashback_cost = parse_mana_cost("1U");
		catalog.add(fb_blue);

		CardDef blue_sink = make_creature("blue_sink", "Blue Mage", "1", 1, 1);
		ActivatedAbilityDef draw_ab;
		draw_ab.label = "Draw";
		draw_ab.mana_cost = parse_mana_cost("U");
		draw_ab.tap = true;
		draw_ab.once_per_turn = true;
		draw_ab.effects = { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } };
		blue_sink.activated_abilities.push_back(draw_ab);
		catalog.add(blue_sink);

		// Graveyard flashback demand preserves U dual land over plain W land.
		MatchState m_fb;
		m_fb.phase = Phase::main_1;
		m_fb.active_player = 0;
		m_fb.priority_player = 0;
		const int dual_fb = add_perm(m_fb, 0, "dual_wu_u");
		const int plains_fb = add_perm(m_fb, 0, "plains");
		m_fb.players[0].graveyard = { "fb_blue" };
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

	SUBCASE("declare_attackers and declare_blockers snapshot validation rejects illegal declarations")
	{
		catalog.add(make_creature("menace_33", "Dread Stalker", "2R", 3, 3, { Keyword::menace }));
		catalog.add(make_creature("shy_22", "Shy", "1W", 2, 2, { Keyword::cant_attack }));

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

		CHECK_FALSE(declare_attackers(m, catalog, 0, std::array<int, 1>{ shy_id }));
		CHECK_FALSE(declare_attackers(m, catalog, 0, std::array<int, 1>{ sick_id }));
		CHECK_FALSE(declare_attackers(m, catalog, 0, std::array<int, 2>{ vig_id, vig_id }));

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 2>{ vig_id, menace_id }));
		CHECK_FALSE(find_permanent(m, vig_id)->tapped);
		CHECK(find_permanent(m, menace_id)->tapped);

		pass_both(m, catalog);
		REQUIRE(needs_blocker_declaration(m));

		CHECK_FALSE(declare_blockers(m, catalog, 1, std::array<BlockAssignment, 1>{
			BlockAssignment{ b1, menace_id } }));
		CHECK_FALSE(declare_blockers(m, catalog, 1, std::array<BlockAssignment, 2>{
			BlockAssignment{ b1, vig_id }, BlockAssignment{ b1, menace_id } }));
		CHECK_FALSE(declare_blockers(m, catalog, 1, std::array<BlockAssignment, 1>{
			BlockAssignment{ shy_id, vig_id } }));
		CHECK_FALSE(declare_blockers(m, catalog, 1, std::array<BlockAssignment, 1>{
			BlockAssignment{ b1, shy_id } }));
		CHECK(declare_blockers(m, catalog, 1, std::array<BlockAssignment, 2>{
			BlockAssignment{ b1, menace_id }, BlockAssignment{ b2, menace_id } }));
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
		m3.players[0].hand = { "draw3" };
		m3.players[0].library = { "plains", "mountain" };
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
		CardDef reanim = make_spell("rise_one", "Rise One", "B", CardType::sorcery, EffectKind::reanimate_creature);
		catalog.add(reanim);
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "swamp");
		m.players[0].graveyard = { "bear", "bear" };
		m.players[0].graveyard_ids = { 101, 102 };
		m.next_instance_id = 103;
		m.players[0].hand = { "rise_one" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::graveyard_card, 102 }));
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
		m400.players[0].graveyard = { "bear" };
		m400.players[0].graveyard_ids = { 201 };
		m400.next_instance_id = 202;
		m400.players[0].hand = { "rise_one" };
		REQUIRE(cast_spell(m400, catalog, 0, 0, Target{ TargetKind::graveyard_card, 201 }));
		m400.players[0].graveyard_ids = { 301 };
		pass_both(m400, catalog);
		CHECK(find_perm_id_by_card(m400, "bear", 0) < 0);
		CHECK(m400.players[0].graveyard == std::vector<std::string>{ "bear", "rise_one" });
	}

	SUBCASE("effective_cast_cost saturates extreme ward values without overflow")
	{
		CardDef ward_king = make_creature("ward_king", "Ward King", "1W", 2, 2);
		ward_king.ward_cost = std::numeric_limits<int>::max();
		catalog.add(ward_king);
		CardDef ping = make_spell("ping_1", "Ping", "1R", CardType::instant, EffectKind::deal_damage, 1);
		catalog.add(ping);

		MatchState m;
		const int wk = add_perm(m, 1, "ward_king");
		const ManaCost cost = effective_cast_cost(
			m, catalog, 0, *catalog.find("ping_1"), Target{ TargetKind::permanent, wk });
		CHECK(cost.generic >= 1);
		CHECK(cost.generic == std::numeric_limits<int>::max());
	}

	SUBCASE("modal fight requires secondary target and choose_trigger_target rejects self-fight")
	{
		CardDef modal_fight = make_spell("modal_fight", "Modal Clash", "1G", CardType::sorcery, EffectKind::none);
		ModalOption opt1;
		opt1.label = "Draw";
		opt1.effects = { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::self, {} } };
		ModalOption opt2;
		opt2.label = "Fight";
		opt2.effects = { SpellEffect{ EffectKind::fight, 0, 0, 0, EffectTarget::default_target, {} } };
		modal_fight.modal_options = { opt1, opt2 };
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
		trig.effect = SpellEffect{ EffectKind::fight, 0, 0, 0, EffectTarget::default_target, {} };
		m.pending_triggers.push_back(trig);
		CHECK_FALSE(choose_trigger_target(m, catalog, 0, Target{ TargetKind::permanent, own }));
		CHECK(choose_trigger_target(m, catalog, 0, Target{ TargetKind::permanent, foe }));
	}
}

TEST_CASE("wave1d: landfall, other_creature_enters, block triggers, and multi-effect triggers")
{
	CardCatalog catalog = make_test_catalog();

	CardDef landfall_scout = make_creature("landfall_scout", "Landfall Scout", "1G", 1, 2);
	landfall_scout.triggers.push_back(TriggerDef{ TriggerEvent::when_land_enters, { SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self } } });
	catalog.add(landfall_scout);

	CardDef greet_ally = make_creature("greet_ally", "Ally Greeter", "1W", 1, 2);
	greet_ally.triggers.push_back(TriggerDef{ TriggerEvent::when_other_creature_enters, { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } });
	catalog.add(greet_ally);

	CardDef stalwart_blocker = make_creature("stalwart_blk", "Stalwart Blocker", "1W", 1, 4);
	stalwart_blocker.triggers.push_back(TriggerDef{ TriggerEvent::when_blocks, { SpellEffect{ EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target } } });
	catalog.add(stalwart_blocker);

	CardDef tricky_attacker = make_creature("tricky_atk", "Tricky Attacker", "2R", 3, 3);
	tricky_attacker.triggers.push_back(TriggerDef{ TriggerEvent::when_becomes_blocked, { SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self } } });
	catalog.add(tricky_attacker);

	CardDef fetch_spell = make_spell("ramp_fetch", "Ramp Fetch", "1G", CardType::sorcery, EffectKind::fetch_basic_land);
	catalog.add(fetch_spell);

	CardDef multi_trig_creature = make_creature("multi_trig", "Multi Trigger", "2B", 2, 2);
	TriggerDef multi_t;
	multi_t.event = TriggerEvent::when_enters;
	multi_t.effects = {
		SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target },
		SpellEffect{ EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target },
		SpellEffect{ EffectKind::add_plus_counters, 2, 0, 0, EffectTarget::self },
	};
	multi_trig_creature.triggers.push_back(multi_t);
	catalog.add(multi_trig_creature);

	CardDef multi_targeted_trig = make_creature("multi_tgt_trig", "Multi Targeted", "2R", 1, 1);
	TriggerDef multi_tt;
	multi_tt.event = TriggerEvent::when_enters;
	multi_tt.effects = {
		SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any },
		SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target },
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
		m.players[0].hand = { "forest", "ramp_fetch" };
		m.players[0].library = { "plains" };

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
		m.players[0].hand = { "greet_ally", "greet_ally" };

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

	SUBCASE("when_blocks and when_becomes_blocked fire after single block and wait for multi-block order")
	{
		MatchState single;
		single.phase = Phase::combat_attackers;
		single.active_player = 0;
		single.priority_player = 0;
		const int atk = add_perm(single, 0, "tricky_atk");
		const int blk = add_perm(single, 1, "stalwart_blk");
		REQUIRE(declare_attackers(single, catalog, 0, std::array<int, 1>{ atk }));
		pass_both(single, catalog);
		REQUIRE(declare_blockers(single, catalog, 1, std::array<BlockAssignment, 1>{
			BlockAssignment{ blk, atk } }));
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
		REQUIRE(declare_attackers(multi, catalog, 0, std::array<int, 1>{ matk }));
		pass_both(multi, catalog);
		REQUIRE(declare_blockers(multi, catalog, 1, std::array<BlockAssignment, 2>{
			BlockAssignment{ mblk1, matk },
			BlockAssignment{ mblk2, matk } }));
		REQUIRE(needs_blocker_order(multi));
		CHECK(multi.stack.empty()); // deferred until attacker declares blocker order
		REQUIRE(order_blockers(multi, catalog, 0, matk, std::array<int, 2>{ mblk2, mblk1 }));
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
		m.players[0].library = { "plains", "mountain" };
		m.players[0].hand = { "multi_trig" };

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog); // creature enters -> multi-effect trigger on stack
		const int mt_id = find_perm_id_by_card(m, "multi_trig", 0);
		REQUIRE(mt_id > 0);
		REQUIRE(m.stack.size() == 1);
		pass_both(m, catalog);
		CHECK(m.players[0].hand == std::vector<std::string>{ "mountain" });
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
		m2.players[0].library = { "plains" };
		m2.players[0].hand = { "multi_tgt_trig" };
		REQUIRE(cast_spell(m2, catalog, 0, 0));
		pass_both(m2, catalog);
		REQUIRE(needs_trigger_target(m2));
		REQUIRE(choose_trigger_target(m2, catalog, 0, Target{ TargetKind::player, 1 }));
		pass_both(m2, catalog);
		CHECK(m2.players[1].life == 18);
		CHECK(m2.players[0].hand == std::vector<std::string>{ "plains" });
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

	CardDef mint = make_spell("mint_coins", "Mint Coins", "1", CardType::sorcery, EffectKind::create_tokens, 2);
	if (mint.effects.empty()) mint.effects.emplace_back();
	mint.effects[0].token_card_id = "tok_coin";
	catalog.add(mint);

	CardDef clone_spell = make_spell("clone_perm", "Clone Perm", "1U", CardType::sorcery, EffectKind::create_token_copy, 1);
	if (clone_spell.effects.empty()) clone_spell.effects.emplace_back();
	clone_spell.effects[0].target = EffectTarget::creature;
	clone_spell.effects[0].haste = true;
	clone_spell.effects[0].sacrifice_at_end_step = true;
	catalog.add(clone_spell);

	CardDef clone_art = make_spell("clone_art", "Clone Art", "1U", CardType::sorcery, EffectKind::create_token_copy, 1);
	if (clone_art.effects.empty()) clone_art.effects.emplace_back();
	clone_art.effects[0].target = EffectTarget::default_target;
	catalog.add(clone_art);

	CardDef landfall_watcher = make_creature("lf_watch", "Land Watcher", "1G", 1, 1);
	landfall_watcher.triggers.push_back(TriggerDef{ TriggerEvent::when_land_enters, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
	catalog.add(landfall_watcher);

	SUBCASE("same non-creature artifact tokens stack into one support slot and ignore attached supports")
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
		m.players[0].hand = { "mint_coins", "mint_coins", "totem" };

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(occupied_support_slots(m, catalog, 0) == 1);
		CHECK_FALSE(has_slot_for_support(m, catalog, 0));
		CHECK(has_slot_for_token(m, catalog, 0, "tok_coin"));
		CHECK(has_token_stack(m, catalog, 0, "tok_coin"));
		CHECK(diagnose_cast_block(m, catalog, 0, 1) == CastBlockReason::no_support_slot);

		// Second mint_coins stacks onto the existing Coin token stack even at max_support_slots == 1.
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
		m.players[0].hand = { "clone_perm" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bear_id }));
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
		m.players[0].hand = { "clone_art", "clone_art" };
		CHECK_FALSE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, aura_m }));
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, tot_id }));
		pass_both(m, catalog);
		CHECK(has_token_stack(m, catalog, 0, "totem"));

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, isl_id }));
		pass_both(m, catalog);
		REQUIRE(m.stack.size() == 1); // landfall trigger queued
		pass_both(m, catalog);
		CHECK(m.players[0].life == 21);
		CHECK_FALSE(has_token_stack(m, catalog, 0, "island"));
		const bool has_island_token = std::any_of(
			m.battlefield.begin(),
			m.battlefield.end(),
			[](const Permanent& p) noexcept
			{
				return p.controller == 0 && p.is_token && p.card_id == "island";
			});
		CHECK(has_island_token);

		// Advance through end step -> temporary copy is sacrificed.
		pass_both(m, catalog); // main_1 -> combat_attackers
		REQUIRE(declare_attackers(m, catalog, 0, std::span<const int>{})); // -> main_2
		pass_both(m, catalog); // main_2 -> end (sacrifices token copy)
		CHECK(find_permanent(m, copy_id) == nullptr);
		CHECK(find_permanent(m, bear_id) != nullptr);

		// Exercise create_token_copy via activate_ability on a support and land, rejecting aura at activation.
		CardDef copy_any_art = make_creature("copy_any_art", "Artificer", "1U", 1, 1);
		ActivatedAbilityDef copy_ab;
		copy_ab.label = "Copy";
		copy_ab.effects = { SpellEffect{ EffectKind::create_token_copy, 1, 0, 0, EffectTarget::default_target } };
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

		CHECK_FALSE(activate_ability(m2, catalog, 0, src_id, 0, Target{ TargetKind::permanent, aura2 }));

		REQUIRE(activate_ability(m2, catalog, 0, src_id, 0, Target{ TargetKind::permanent, totem2 }));
		pass_both(m2, catalog);
		CHECK(has_token_stack(m2, catalog, 0, "totem"));

		REQUIRE(activate_ability(m2, catalog, 0, src_id, 0, Target{ TargetKind::permanent, land2 }));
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
		si.target = Target{ TargetKind::permanent, aura2 };
		si.kind = StackItemKind::triggered_ability;
		si.source_permanent_id = src_id;
		si.trigger_effect = SpellEffect{ EffectKind::create_token_copy, 1, 0, 0, EffectTarget::default_target };
		m2.stack.push_back(std::move(si));
		pass_both(m2, catalog);
		CHECK(m2.battlefield.size() == before_aura); // auras cannot be token-copied
	}
}

TEST_CASE("wave1d: blocker ordering and buff_until_eot temporary keywords")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("wall_23", "Wall 2/3", "1W", 2, 3));
	catalog.add(make_creature("chump_12", "Chump 1/2", "1W", 1, 2));
	catalog.add(make_creature("brute_33", "Brute 3/3", "2G", 3, 3));

	SUBCASE("attacker orders multi-blockers, rejects invalid calls, and changes combat deaths")
	{
		auto setup_multiblock = [&](MatchState& m, int& atk, int& blk_big, int& blk_small)
		{
			m.phase = Phase::combat_attackers;
			m.active_player = 0;
			m.priority_player = 0;
			atk = add_perm(m, 0, "brute_33");
			blk_big = add_perm(m, 1, "wall_23");
			blk_small = add_perm(m, 1, "chump_12");
			REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{ atk }));
			pass_both(m, catalog);
			REQUIRE(declare_blockers(m, catalog, 1, std::array<BlockAssignment, 2>{
				BlockAssignment{ blk_big, atk },
				BlockAssignment{ blk_small, atk } }));
			REQUIRE(needs_blocker_order(m));
		};

		MatchState m1;
		int atk1 = 0, big1 = 0, small1 = 0;
		setup_multiblock(m1, atk1, big1, small1);
		// Defender cannot order; invalid permutation rejected; pass_priority blocked while ordering.
		CHECK_FALSE(order_blockers(m1, catalog, 1, atk1, std::array<int, 2>{ big1, small1 }));
		CHECK_FALSE(order_blockers(m1, catalog, 0, atk1, std::array<int, 2>{ big1, big1 }));
		CHECK_FALSE(pass_priority(m1, catalog, 0));

		// Ordering 2/3 first kills 2/3 and leaves 1/2 alive.
		REQUIRE(order_blockers(m1, catalog, 0, atk1, std::array<int, 2>{ big1, small1 }));
		CHECK_FALSE(needs_blocker_order(m1));
		pass_both(m1, catalog); // resolves combat damage
		CHECK(find_permanent(m1, big1) == nullptr);
		CHECK(find_permanent(m1, small1) != nullptr);
		CHECK(find_permanent(m1, atk1) == nullptr);

		// Ordering 1/2 first using BlockAssignment overload kills 1/2 and leaves 2/3 alive.
		MatchState m2;
		int atk2 = 0, big2 = 0, small2 = 0;
		setup_multiblock(m2, atk2, big2, small2);
		REQUIRE(order_blockers(m2, catalog, 0, std::array<BlockAssignment, 2>{
			BlockAssignment{ small2, atk2 },
			BlockAssignment{ big2, atk2 } }));
		CHECK_FALSE(needs_blocker_order(m2));
		pass_both(m2, catalog);
		CHECK(find_permanent(m2, small2) == nullptr);
		CHECK(find_permanent(m2, big2) != nullptr);
		CHECK(find_permanent(m2, atk2) == nullptr);
	}

	SUBCASE("buff_until_eot grants temp_keywords that apply immediately and clear at cleanup")
	{
		CardDef shield_trick = make_spell("shield_trick", "Aegis Veil", "W", CardType::instant, EffectKind::buff_until_eot, 0, 0, 1);
		if (shield_trick.effects.empty()) shield_trick.effects.emplace_back();
		shield_trick.effects[0].target = EffectTarget::friendly_creature;
		shield_trick.effects[0].grants_keywords.add(Keyword::indestructible);
		shield_trick.effects[0].grants_keywords.add(Keyword::flying);
		catalog.add(shield_trick);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int bear_id = add_perm(m, 0, "bear");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "mountain");
		m.players[0].hand = { "shield_trick", "bolt" };
		m.players[0].library = { "plains" };
		m.players[1].library = { "plains" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bear_id }));
		pass_both(m, catalog);
		const Permanent* bear = find_permanent(m, bear_id);
		REQUIRE(bear != nullptr);
		CHECK(bear->temp_keywords.has(Keyword::indestructible));
		CHECK(bear->temp_keywords.has(Keyword::flying));
		CHECK(effective_keywords(m, *bear, catalog).has(Keyword::indestructible));
		CHECK(effective_keywords(m, *bear, catalog).has(Keyword::flying));

		// Lethal damage does not kill the buffed bear while indestructible is active.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bear_id }));
		pass_both(m, catalog);
		CHECK(find_permanent(m, bear_id) != nullptr);

		// Pass through turn end into player 1's turn: temp_keywords and damage clear.
		pass_both(m, catalog); // main_1 -> combat_attackers
		REQUIRE(declare_attackers(m, catalog, 0, std::span<const int>{})); // -> main_2
		pass_both(m, catalog); // main_2 -> end
		pass_both(m, catalog); // end -> cleanup -> next turn main_1
		REQUIRE(m.turn_number == 2);
		bear = find_permanent(m, bear_id);
		REQUIRE(bear != nullptr);
		CHECK(bear->temp_keywords.empty());
		CHECK(bear->damage == 0);
		CHECK_FALSE(effective_keywords(m, *bear, catalog).has(Keyword::indestructible));
		CHECK_FALSE(effective_keywords(m, *bear, catalog).has(Keyword::flying));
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
		ab.effects = { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } };
		pinger.activated_abilities.push_back(ab);
		catalog.add(pinger);

		MatchState m;
		add_perm(m, 0, "spell_disc");
		add_perm(m, 1, "tax_pillar");
		// draw2 costs 1U: discount -2 clamps generic to 0 -> U.
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 0, catalog.require("draw2"), {})) == "U");
		// giant costs 2G (creature): noncreature_only skips discount -> 2G.
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 0, catalog.require("giant"), {})) == "2G");
		// heal costs 1W (instant): -2 discount + 1 opponent tax = 0 generic -> W.
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 0, catalog.require("heal"), {})) == "W");
		// ability costs 2R: controller_abilities -1 -> 1R.
		CHECK(format_mana_cost(effective_ability_cost(
			m, catalog, 0, catalog.require("ping_ab").activated_abilities[0], {}, &catalog.require("ping_ab"))) == "1R");

		// Scaling adds +1 per artifact controlled by scaler's controller (spell_disc + tax_pillar + art_scaler = 2 owned by P0 if P0 owns scaler? Wait: P1 has tax_pillar).
		add_perm(m, 0, "art_scaler");
		// P0 controls 2 artifacts (spell_disc, art_scaler) -> all_spells gets +2; giant (2G) -> 4G.
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 0, catalog.require("giant"), {})) == "4G");
		CHECK(format_mana_cost(effective_cast_cost(m, catalog, 1, catalog.require("giant"), {})) == "4G");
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
		m.players[0].hand = { "plains", "bear" };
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
		watcher.triggers.push_back(TriggerDef{ TriggerEvent::when_gains_life, { SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self } } });
		catalog.add(watcher);

		CardDef drain = make_spell("drain3", "Drain 3", "2B", CardType::sorcery, EffectKind::drain_life, 3);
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
		m.players[0].hand = { "heal", "drain3" };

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
		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{ pal_id }));
		pass_both(m, catalog);
		CHECK(m.players[1].life == 14);
		CHECK(m.players[0].life == 20);
		CHECK(find_permanent(m, lw_id)->plus_one_counters == 0);
	}

	SUBCASE("aggregated static ward_delta and attached grants_ward_cost stack in effective_ward_cost")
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
		const ManaCost bolt_cost = effective_cast_cost(
			m, catalog, 0, catalog.require("bolt"), Target{ TargetKind::permanent, wb_id });
		CHECK(format_mana_cost(bolt_cost) == "6R");
	}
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
		m.players[0].hand = { "bolt" };
		add_perm(m, 0, "mountain");
		m.players[0].library = { "plains" };
		m.players[1].library = { "plains" };

		CHECK(has_any_legal_priority_action(m, catalog, 0));
		CHECK_FALSE(should_auto_pass(m, catalog, 0, false));

		// Empty hand: smart_auto auto-passes, hold_priority_once stops auto-pass and resets on pass.
		m.players[0].hand.clear();
		CHECK(should_auto_pass(m, catalog, 0, false));
		set_auto_pass_mode(m, 0, AutoPassMode::hold_priority_once);
		CHECK_FALSE(should_auto_pass(m, catalog, 0, false));
		REQUIRE(pass_priority(m, catalog, 0));
		CHECK(m.player_controls[0].auto_pass_mode == AutoPassMode::smart_auto);

		// pass_to_end skips player's priority even with legal action, except vs opponent stack item.
		m.priority_player = 0;
		m.consecutive_passes = 0;
		m.players[0].hand = { "bolt" };
		set_auto_pass_mode(m, 0, AutoPassMode::pass_to_end);
		CHECK(should_auto_pass(m, catalog, 0, false));

		StackItem opp_item;
		opp_item.stack_id = m.next_stack_id++;
		opp_item.card_id = "bolt";
		opp_item.controller = 1;
		opp_item.kind = StackItemKind::spell;
		opp_item.target = Target{ TargetKind::player, 0 };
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
		no_stop.players[0].library = { "plains", "plains" };
		no_stop.players[1].library = { "plains", "plains" };
		pass_both(no_stop, catalog);
		CHECK(no_stop.turn_number == 2);
		CHECK(no_stop.phase == Phase::main_1);

		MatchState with_stop;
		with_stop.phase = Phase::end;
		with_stop.active_player = 0;
		with_stop.priority_player = 0;
		with_stop.players[0].library = { "plains", "plains" };
		with_stop.players[1].library = { "plains", "plains" };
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
		m.players[1].hand = { "cycler_bear" };
		m.players[1].library = { "island" };

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{ atk }));
		CHECK(m.priority_player == 0);
		REQUIRE(pass_priority(m, catalog, 0));
		CHECK(m.priority_player == 1);
		CHECK(has_any_legal_priority_action(m, catalog, 1));
		CHECK(can_cycle_card(m, catalog, 1, 0));
		CHECK_FALSE(can_cycle_card(m, catalog, 0, 0));

		// Cycling works at instant speed during combat priority, resets consecutive_passes, keeps priority.
		REQUIRE(cycle_card(m, catalog, 1, 0));
		CHECK(m.consecutive_passes == 0);
		CHECK(m.priority_player == 1);
		CHECK(m.players[1].hand == std::vector<std::string>{ "island" });
		CHECK(m.players[1].graveyard == std::vector<std::string>{ "cycler_bear" });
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
	tap_g.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green } };
	mana_elf.activated_abilities.push_back(tap_g);
	catalog.add(mana_elf);

	CardDef sac_mana = make_creature("sac_mana", "Sac Lotus", "0", 0, 1);
	ActivatedAbilityDef sac_r;
	sac_r.label = "Sac for R";
	sac_r.sacrifice_self = true;
	sac_r.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red } };
	sac_mana.activated_abilities.push_back(sac_r);
	catalog.add(sac_mana);

	CardDef lf_watch = make_creature("lf_ping_u", "LF Watcher", "1G", 1, 1);
	lf_watch.triggers.push_back(TriggerDef{ TriggerEvent::when_land_enters, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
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
	filt.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::blue } };
	filter_art.activated_abilities.push_back(filt);
	catalog.add(filter_art);

	SUBCASE("play_land, tap_land_for_mana, and non-sacrificing pure mana ability undo cleanly")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = { "forest", "bear" };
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

		// undo_all_manual_land_taps unwinds both elf mana ability and forest tap, leaving play_land.
		undo_all_manual_land_taps(m, catalog, 0);
		CHECK_FALSE(find_permanent(m, elf_id)->tapped);
		CHECK_FALSE(find_permanent(m, forest_id)->tapped);
		CHECK(m.players[0].mana_pool.total() == 0);
		CHECK(m.player_controls[0].manual_mana_taps.empty());
		CHECK(next_undo_action_kind(m, 0) == UndoActionKind::play_land);

		// Undo play_land restores exact hand position and lands_played_this_turn.
		REQUIRE(undo_last_action(m, catalog, 0));
		CHECK(m.players[0].hand == std::vector<std::string>{ "forest", "bear" });
		CHECK(m.players[0].lands_played_this_turn == 0);
		CHECK(find_permanent(m, forest_id) == nullptr);
		CHECK_FALSE(can_undo_safely(m, 0));
	}

	SUBCASE("sacrifice mana ability, landfall trigger, RNG change, and priority pass invalidate undo")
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
		m_lf.players[0].hand = { "forest" };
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
		m_legacy.players[0].hand = { "forest" };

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

TEST_CASE("wave1d: MatchCommand replay parity and check_match_invariants across multi-seed AI games")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("menace_22", "Menace Imp", "1B", 2, 2, { Keyword::menace }));
	CardDef cycler = make_creature("cycle_ogre", "Cycle Ogre", "3R", 3, 2);
	cycler.cycling_cost = parse_mana_cost("1");
	catalog.add(cycler);
	CardDef fb_bolt = make_spell("fb_bolt", "Echo Bolt", "R", CardType::instant, EffectKind::deal_damage, 2);
	fb_bolt.flashback_cost = parse_mana_cost("2R");
	catalog.add(fb_bolt);

	SUBCASE("CommandKind string round-trip and invariant failure checks")
	{
		for (const CommandKind kind : {
			CommandKind::mulligan_hand,
			CommandKind::keep_hand,
			CommandKind::put_hand_card_on_bottom,
			CommandKind::tap_land_for_mana,
			CommandKind::undo_last_land_tap,
			CommandKind::undo_all_manual_land_taps,
			CommandKind::undo_last_action,
			CommandKind::play_land,
			CommandKind::cast_spell,
			CommandKind::cycle_card,
			CommandKind::cast_flashback,
			CommandKind::activate_equip,
			CommandKind::activate_ability,
			CommandKind::declare_attackers,
			CommandKind::declare_blockers,
			CommandKind::order_blockers,
			CommandKind::choose_trigger_target,
			CommandKind::resolve_scry_choice,
			CommandKind::resolve_forced_discard,
			CommandKind::resolve_forced_sacrifice,
			CommandKind::resolve_land_fetch,
			CommandKind::discard_card,
			CommandKind::pass_priority,
			CommandKind::set_phase_stop,
			CommandKind::set_auto_pass_mode,
		})
		{
			CHECK(parse_command_kind(to_string(kind)) == kind);
		}

		MatchState bad;
		bad.winner = 0;
		bad.is_draw = true;
		std::string err;
		CHECK_FALSE(check_match_invariants(bad, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_dup;
		add_perm(bad_dup, 0, "bear");
		Permanent dup = bad_dup.battlefield.back();
		bad_dup.battlefield.push_back(dup);
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_dup, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_combat;
		bad_combat.phase = Phase::main_1;
		bad_combat.combat.attackers.push_back(1);
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_combat, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState initial;
		MatchState replayed;
		MatchCommand bad_cmd;
		bad_cmd.kind = CommandKind::cast_spell;
		bad_cmd.player = 0;
		bad_cmd.zone_index = 99;
		const ReplayResult rr = replay_commands(
			initial, catalog, std::array<MatchCommand, 1>{ bad_cmd }, replayed, true);
		CHECK_FALSE(rr.ok);
		CHECK(rr.failed_index == 0);
		CHECK_FALSE(rr.error.empty());
	}

	SUBCASE("multi-seed AI games preserve invariants and replay deterministically to identical states")
	{
		const std::vector<std::string> deck_a{
			"mountain", "mountain", "mountain", "mountain", "mountain", "mountain", "mountain", "mountain",
			"plains", "plains", "plains", "plains", "plains", "plains", "plains",
			"runner", "runner", "knight", "knight", "guard", "guard", "paladin", "paladin",
			"raider", "battle_cry", "captain", "bolt", "bolt", "fb_bolt", "buff", "blade", "cycle_ogre",
			"muster", "heal", "dual_rg", "dual_rg", "forest", "forest", "bear", "rhino",
		};
		const std::vector<std::string> deck_b{
			"island", "island", "island", "island", "island", "island", "island", "island",
			"swamp", "swamp", "swamp", "swamp", "swamp", "swamp", "swamp",
			"owl", "owl", "courier", "courier", "death_ping", "death_draw", "menace_22", "menace_22",
			"dual_ub", "dual_ub", "destroy", "freeze", "negate", "draw2", "banish", "curse", "wings",
			"totem", "blade", "instant_spirits", "bear", "giant", "forest", "forest", "viper",
		};

		const std::array<std::pair<std::uint64_t, std::pair<AiDifficulty, AiDifficulty>>, 4> cases{ {
			{ 101u, { AiDifficulty::rookie, AiDifficulty::veteran } },
			{ 202u, { AiDifficulty::veteran, AiDifficulty::veteran } },
			{ 303u, { AiDifficulty::veteran, AiDifficulty::master } },
			{ 404u, { AiDifficulty::master, AiDifficulty::rookie } },
		} };

		auto assert_full_state_equal = [](const MatchState& lhs, const MatchState& rhs)
		{
			CHECK(lhs.winner == rhs.winner);
			CHECK(lhs.is_draw == rhs.is_draw);
			CHECK(lhs.turn_number == rhs.turn_number);
			CHECK(lhs.phase == rhs.phase);
			CHECK(lhs.active_player == rhs.active_player);
			CHECK(lhs.priority_player == rhs.priority_player);
			CHECK(lhs.consecutive_passes == rhs.consecutive_passes);
			CHECK(lhs.starting_player == rhs.starting_player);
			CHECK(lhs.rng_state == rhs.rng_state);
			CHECK(lhs.next_instance_id == rhs.next_instance_id);
			CHECK(lhs.next_stack_id == rhs.next_stack_id);
			CHECK(lhs.triggers_queued_this_turn == rhs.triggers_queued_this_turn);
			CHECK(lhs.stats == rhs.stats);

			for (std::size_t pi = 0; pi < 2; ++pi)
			{
				CHECK(lhs.players[pi].life == rhs.players[pi].life);
				CHECK(lhs.players[pi].hand == rhs.players[pi].hand);
				CHECK(lhs.players[pi].library == rhs.players[pi].library);
				CHECK(lhs.players[pi].graveyard == rhs.players[pi].graveyard);
				CHECK(lhs.players[pi].graveyard_ids == rhs.players[pi].graveyard_ids);
				CHECK(lhs.players[pi].exile == rhs.players[pi].exile);
				CHECK(lhs.players[pi].mana_pool.colored == rhs.players[pi].mana_pool.colored);
				CHECK(lhs.players[pi].mana_pool.colorless == rhs.players[pi].mana_pool.colorless);
				CHECK(lhs.players[pi].lands_played_this_turn == rhs.players[pi].lands_played_this_turn);
				CHECK(lhs.players[pi].lost_by_empty_draw == rhs.players[pi].lost_by_empty_draw);
				CHECK(lhs.players[pi].mulligans_taken == rhs.players[pi].mulligans_taken);
				CHECK(lhs.players[pi].mulligan_kept == rhs.players[pi].mulligan_kept);
				CHECK(lhs.players[pi].bottom_cards_needed == rhs.players[pi].bottom_cards_needed);
				CHECK(lhs.player_controls[pi].phase_stops == rhs.player_controls[pi].phase_stops);
				CHECK(lhs.player_controls[pi].auto_pass_mode == rhs.player_controls[pi].auto_pass_mode);
			}

			REQUIRE(lhs.battlefield.size() == rhs.battlefield.size());
			for (std::size_t bi = 0; bi < rhs.battlefield.size(); ++bi)
			{
				const Permanent& pa = lhs.battlefield[bi];
				const Permanent& pb = rhs.battlefield[bi];
				CHECK(pa.instance_id == pb.instance_id);
				CHECK(pa.card_id == pb.card_id);
				CHECK(pa.controller == pb.controller);
				CHECK(pa.tapped == pb.tapped);
				CHECK(pa.summoning_sick == pb.summoning_sick);
				CHECK(pa.is_token == pb.is_token);
				CHECK(pa.damage == pb.damage);
				CHECK(pa.plus_one_counters == pb.plus_one_counters);
				CHECK(pa.temp_power == pb.temp_power);
				CHECK(pa.temp_toughness == pb.temp_toughness);
				CHECK(pa.dealt_deathtouch_damage == pb.dealt_deathtouch_damage);
				CHECK(pa.attached_to == pb.attached_to);
				CHECK(pa.activated_mask_this_turn == pb.activated_mask_this_turn);
				CHECK(pa.saga_lore_counters == pb.saga_lore_counters);
				CHECK(pa.saga_final_chapter_queued == pb.saga_final_chapter_queued);
				CHECK(pa.temp_keywords == pb.temp_keywords);
				CHECK(pa.sacrifice_at_end_step == pb.sacrifice_at_end_step);
				CHECK(pa.shield_counters == pb.shield_counters);
				CHECK(pa.minus_one_counters == pb.minus_one_counters);
				CHECK(pa.keyword_counters == pb.keyword_counters);
				CHECK(pa.stun_counters == pb.stun_counters);
				CHECK(pa.charge_counters == pb.charge_counters);
				CHECK(pa.replacements == pb.replacements);
			}

			REQUIRE(lhs.stack.size() == rhs.stack.size());
			for (std::size_t si = 0; si < rhs.stack.size(); ++si)
			{
				const StackItem& sa = lhs.stack[si];
				const StackItem& sb = rhs.stack[si];
				CHECK(sa.stack_id == sb.stack_id);
				CHECK(sa.card_id == sb.card_id);
				CHECK(sa.controller == sb.controller);
				CHECK(sa.target == sb.target);
				CHECK(sa.secondary_target == sb.secondary_target);
				CHECK(sa.kind == sb.kind);
				CHECK(sa.trigger_event == sb.trigger_event);
				CHECK(sa.source_permanent_id == sb.source_permanent_id);
				CHECK(sa.ability_index == sb.ability_index);
				CHECK(sa.target_card_id == sb.target_card_id);
				CHECK(sa.extra_effects.size() == sb.extra_effects.size());
				CHECK(sa.chosen_x == sb.chosen_x);
				CHECK(sa.chosen_mode == sb.chosen_mode);
				CHECK(sa.from_flashback == sb.from_flashback);
				CHECK(sa.saga_chapter == sb.saga_chapter);
			}

			REQUIRE(lhs.pending_triggers.size() == rhs.pending_triggers.size());
			for (std::size_t ti = 0; ti < rhs.pending_triggers.size(); ++ti)
			{
				const PendingTrigger& ta = lhs.pending_triggers[ti];
				const PendingTrigger& tb = rhs.pending_triggers[ti];
				CHECK(ta.controller == tb.controller);
				CHECK(ta.source_card_id == tb.source_card_id);
				CHECK(ta.source_permanent_id == tb.source_permanent_id);
				CHECK(ta.event == tb.event);
				CHECK(ta.saga_chapter == tb.saga_chapter);
				CHECK(ta.extra_effects.size() == tb.extra_effects.size());
			}

			CHECK(lhs.has_pending_choice() == rhs.has_pending_choice());
			CHECK(lhs.pending_choice_player() == rhs.pending_choice_player());
			if (lhs.has_pending_choice() && rhs.has_pending_choice())
			{
				CHECK(lhs.pending_choice->index() == rhs.pending_choice->index());
				if (const PendingScry* sa = lhs.pending_scry())
				{
					const PendingScry* sb = rhs.pending_scry();
					REQUIRE(sb != nullptr);
					CHECK(sa->player == sb->player);
					CHECK(sa->cards == sb->cards);
					CHECK(sa->after_effects.size() == sb->after_effects.size());
				}
				else if (const PendingDiscard* da = lhs.pending_discard())
				{
					const PendingDiscard* db = rhs.pending_discard();
					REQUIRE(db != nullptr);
					CHECK(da->player == db->player);
					CHECK(da->remaining == db->remaining);
					CHECK(da->after_effects.size() == db->after_effects.size());
				}
				else if (const PendingSacrifice* sca = lhs.pending_sacrifice())
				{
					const PendingSacrifice* scb = rhs.pending_sacrifice();
					REQUIRE(scb != nullptr);
					CHECK(sca->player == scb->player);
					CHECK(sca->remaining == scb->remaining);
					CHECK(sca->after_effects.size() == scb->after_effects.size());
				}
				else if (const PendingLandFetch* fa = lhs.pending_land_fetch())
				{
					const PendingLandFetch* fb = rhs.pending_land_fetch();
					REQUIRE(fb != nullptr);
					CHECK(fa->player == fb->player);
					CHECK(fa->available_colors == fb->available_colors);
					CHECK(fa->after_effects.size() == fb->after_effects.size());
				}
				else if (const PendingTriggerTarget* tta = lhs.pending_trigger_target())
				{
					const PendingTriggerTarget* ttb = rhs.pending_trigger_target();
					REQUIRE(ttb != nullptr);
					CHECK(tta->player == ttb->player);
					CHECK(tta->trigger_index == ttb->trigger_index);
				}
			}

			CHECK(lhs.combat.attackers == rhs.combat.attackers);
			CHECK(lhs.combat.blocks == rhs.combat.blocks);
			CHECK(lhs.combat.blocked_attackers == rhs.combat.blocked_attackers);
			CHECK(lhs.combat.dealt_first_strike == rhs.combat.dealt_first_strike);
			CHECK(lhs.combat.attackers_declared == rhs.combat.attackers_declared);
			CHECK(lhs.combat.blockers_declared == rhs.combat.blockers_declared);
			CHECK(lhs.combat.blocker_order_declared == rhs.combat.blocker_order_declared);
			CHECK(lhs.combat.unordered_attackers == rhs.combat.unordered_attackers);
			CHECK(lhs.combat.prevent_combat_damage == rhs.combat.prevent_combat_damage);
		};

		for (const auto& [seed, diffs] : cases)
		{
			MatchState initial = create_match(deck_a, deck_b, seed);
			initial.record_log = false;
			initial.record_commands = true;
			std::string err;
			REQUIRE_MESSAGE(check_match_invariants(initial, catalog, &err), err);

			MatchState live = initial;
			int steps = 0;
			while (!match_over(live) && steps < 2000 && live.turn_number <= 200)
			{
				const int actor = needs_blocker_declaration(live)
					? (1 - live.active_player)
					: (live.pending_choice_player().has_value() &&
						(needs_forced_discard(live) || needs_forced_sacrifice(live) ||
							needs_scry_choice(live) || needs_land_fetch(live) ||
							needs_trigger_target(live))
						? *live.pending_choice_player()
						: (needs_trigger_target(live) ? live.pending_triggers.front().controller
							: (needs_attacker_declaration(live) || needs_blocker_order(live) || needs_cleanup_discard(live)
								? live.active_player
								: live.priority_player)));
				const AiDifficulty diff = (actor == 0) ? diffs.first : diffs.second;
				REQUIRE(step_ai(live, catalog, actor, nullptr, diff));
				REQUIRE_MESSAGE(check_match_invariants(live, catalog, &err), err);
				++steps;
			}
			CHECK(match_over(live));
			REQUIRE_FALSE(live.command_log.empty());

			MatchState replayed;
			const ReplayResult rr = replay_commands(initial, catalog, live.command_log, replayed, true);
			REQUIRE_MESSAGE(rr.ok, rr.error);
			CHECK(rr.applied_count == live.command_log.size());
			assert_full_state_equal(replayed, live);
		}
	}

	SUBCASE("replay_commands covers mulligan, undo, activate_ability, scry, forced discard/sacrifice, land fetch, phase stops, and auto-pass")
	{
		auto has_cmd_kind = [](const std::vector<MatchCommand>& cmds, CommandKind target_kind)
		{
			return std::any_of(cmds.begin(), cmds.end(),
				[target_kind](const MatchCommand& c) noexcept { return c.kind == target_kind; });
		};

		auto assert_replay_exact = [](const MatchState& lhs, const MatchState& rhs)
		{
			CHECK(lhs.turn_number == rhs.turn_number);
			CHECK(lhs.phase == rhs.phase);
			CHECK(lhs.active_player == rhs.active_player);
			CHECK(lhs.priority_player == rhs.priority_player);
			CHECK(lhs.winner == rhs.winner);
			CHECK(lhs.is_draw == rhs.is_draw);
			CHECK(lhs.consecutive_passes == rhs.consecutive_passes);
			CHECK(lhs.rng_state == rhs.rng_state);
			CHECK(lhs.next_instance_id == rhs.next_instance_id);
			CHECK(lhs.next_stack_id == rhs.next_stack_id);
			CHECK(lhs.stats == rhs.stats);
			for (std::size_t pi = 0; pi < 2; ++pi)
			{
				CHECK(lhs.players[pi].life == rhs.players[pi].life);
				CHECK(lhs.players[pi].hand == rhs.players[pi].hand);
				CHECK(lhs.players[pi].library == rhs.players[pi].library);
				CHECK(lhs.players[pi].graveyard == rhs.players[pi].graveyard);
				CHECK(lhs.players[pi].graveyard_ids == rhs.players[pi].graveyard_ids);
				CHECK(lhs.players[pi].exile == rhs.players[pi].exile);
				CHECK(lhs.players[pi].mana_pool.colored == rhs.players[pi].mana_pool.colored);
				CHECK(lhs.players[pi].mana_pool.colorless == rhs.players[pi].mana_pool.colorless);
				CHECK(lhs.players[pi].lands_played_this_turn == rhs.players[pi].lands_played_this_turn);
				CHECK(lhs.players[pi].mulligans_taken == rhs.players[pi].mulligans_taken);
				CHECK(lhs.players[pi].mulligan_kept == rhs.players[pi].mulligan_kept);
				CHECK(lhs.players[pi].bottom_cards_needed == rhs.players[pi].bottom_cards_needed);
				CHECK(lhs.player_controls[pi].phase_stops == rhs.player_controls[pi].phase_stops);
				CHECK(lhs.player_controls[pi].auto_pass_mode == rhs.player_controls[pi].auto_pass_mode);
			}
			REQUIRE(lhs.battlefield.size() == rhs.battlefield.size());
			for (std::size_t bi = 0; bi < rhs.battlefield.size(); ++bi)
			{
				CHECK(lhs.battlefield[bi].instance_id == rhs.battlefield[bi].instance_id);
				CHECK(lhs.battlefield[bi].card_id == rhs.battlefield[bi].card_id);
				CHECK(lhs.battlefield[bi].controller == rhs.battlefield[bi].controller);
				CHECK(lhs.battlefield[bi].tapped == rhs.battlefield[bi].tapped);
				CHECK(lhs.battlefield[bi].summoning_sick == rhs.battlefield[bi].summoning_sick);
				CHECK(lhs.battlefield[bi].is_token == rhs.battlefield[bi].is_token);
				CHECK(lhs.battlefield[bi].damage == rhs.battlefield[bi].damage);
				CHECK(lhs.battlefield[bi].plus_one_counters == rhs.battlefield[bi].plus_one_counters);
				CHECK(lhs.battlefield[bi].attached_to == rhs.battlefield[bi].attached_to);
				CHECK(lhs.battlefield[bi].activated_mask_this_turn == rhs.battlefield[bi].activated_mask_this_turn);
			}
			CHECK(lhs.stack.size() == rhs.stack.size());
			CHECK(lhs.pending_triggers.size() == rhs.pending_triggers.size());
			CHECK(lhs.has_pending_choice() == rhs.has_pending_choice());
		};

		// Part A: mulligan, play_land, tap/undo commands, phase stop, and auto-pass mode.
		const std::vector<std::string> forest_deck(40, "forest");
		MatchState init_a = create_match_with_mulligan(forest_deck, forest_deck, 777u, 0);
		init_a.record_log = false;
		init_a.record_commands = true;
		MatchState live_a = init_a;

		REQUIRE(mulligan_hand(live_a, 0));
		REQUIRE(keep_hand(live_a, 0));
		REQUIRE(keep_hand(live_a, 1));
		REQUIRE(put_hand_card_on_bottom(live_a, 0, 0));
		REQUIRE(play_land(live_a, catalog, 0, 0, catalog.require("forest")));
		const int f_id = find_perm_id_by_card(live_a, "forest", 0);
		REQUIRE(f_id > 0);
		REQUIRE(tap_land_for_mana(live_a, catalog, 0, f_id));
		REQUIRE(undo_last_land_tap(live_a, catalog, 0));
		REQUIRE(tap_land_for_mana(live_a, catalog, 0, f_id));
		undo_all_manual_land_taps(live_a, catalog, 0);
		REQUIRE(undo_last_action(live_a, catalog, 0));
		set_phase_stop(live_a, 0, Phase::end, true, true);
		set_auto_pass_mode(live_a, 0, AutoPassMode::hold_priority_once);

		CHECK(has_cmd_kind(live_a.command_log, CommandKind::mulligan_hand));
		CHECK(has_cmd_kind(live_a.command_log, CommandKind::keep_hand));
		CHECK(has_cmd_kind(live_a.command_log, CommandKind::put_hand_card_on_bottom));
		CHECK(has_cmd_kind(live_a.command_log, CommandKind::play_land));
		CHECK(has_cmd_kind(live_a.command_log, CommandKind::tap_land_for_mana));
		CHECK(has_cmd_kind(live_a.command_log, CommandKind::undo_last_land_tap));
		CHECK(has_cmd_kind(live_a.command_log, CommandKind::undo_all_manual_land_taps));
		CHECK(has_cmd_kind(live_a.command_log, CommandKind::undo_last_action));
		CHECK(has_cmd_kind(live_a.command_log, CommandKind::set_phase_stop));
		CHECK(has_cmd_kind(live_a.command_log, CommandKind::set_auto_pass_mode));

		MatchState replayed_a;
		const ReplayResult rra = replay_commands(init_a, catalog, live_a.command_log, replayed_a, true);
		REQUIRE_MESSAGE(rra.ok, rra.error);
		CHECK(rra.applied_count == live_a.command_log.size());
		assert_replay_exact(replayed_a, live_a);

		// Part B: activate_ability, scry, forced discard, forced sacrifice, and land fetch.
		CardDef rp_elf = make_creature("rp_elf", "Replay Elf", "G", 1, 1);
		ActivatedAbilityDef rp_tap_g;
		rp_tap_g.label = "Add G";
		rp_tap_g.tap = true;
		rp_tap_g.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green } };
		rp_elf.activated_abilities.push_back(rp_tap_g);
		catalog.add(rp_elf);
		catalog.add(make_spell("rp_scry", "Replay Scry", "U", CardType::sorcery, EffectKind::scry, 1));
		catalog.add(make_spell("rp_rot", "Replay Rot", "1B", CardType::sorcery, EffectKind::discard_opponent, 1));
		catalog.add(make_spell("rp_edict", "Replay Edict", "1B", CardType::sorcery, EffectKind::opponent_sacrifices, 1));
		catalog.add(make_spell("rp_ramp", "Replay Ramp", "1G", CardType::sorcery, EffectKind::fetch_basic_land, 1));

		MatchState init_b;
		init_b.phase = Phase::main_1;
		init_b.active_player = 0;
		init_b.priority_player = 0;
		init_b.record_log = false;
		init_b.record_commands = true;
		init_b.players[0].library = { "plains", "island", "swamp", "forest" };
		init_b.players[0].hand = { "rp_scry", "rp_rot", "rp_edict", "rp_ramp" };
		init_b.players[1].hand = { "bear", "giant" };
		const int elf_b = add_perm(init_b, 0, "rp_elf");
		add_perm(init_b, 0, "island");
		add_perm(init_b, 0, "swamp");
		add_perm(init_b, 0, "swamp");
		add_perm(init_b, 0, "forest");
		add_perm(init_b, 0, "plains");
		add_perm(init_b, 0, "plains");
		add_perm(init_b, 0, "plains");
		const int opp_b1 = add_perm(init_b, 1, "bear");
		(void)add_perm(init_b, 1, "bear");

		std::string err_b;
		REQUIRE_MESSAGE(check_match_invariants(init_b, catalog, &err_b), err_b);
		MatchState live_b = init_b;

		REQUIRE(activate_ability(live_b, catalog, 0, elf_b, 0));
		REQUIRE(cast_spell(live_b, catalog, 0, 0)); // rp_scry
		pass_both(live_b, catalog);
		REQUIRE(resolve_scry_choice(live_b, catalog, 0, true));

		REQUIRE(cast_spell(live_b, catalog, 0, 0)); // rp_rot
		pass_both(live_b, catalog);
		REQUIRE(resolve_forced_discard(live_b, catalog, 1, 0));

		REQUIRE(cast_spell(live_b, catalog, 0, 0)); // rp_edict
		pass_both(live_b, catalog);
		REQUIRE(resolve_forced_sacrifice(live_b, catalog, 1, opp_b1));

		REQUIRE(cast_spell(live_b, catalog, 0, 0)); // rp_ramp
		pass_both(live_b, catalog);
		REQUIRE(resolve_land_fetch(live_b, catalog, 0, ManaColor::green));

		CHECK(has_cmd_kind(live_b.command_log, CommandKind::activate_ability));
		CHECK(has_cmd_kind(live_b.command_log, CommandKind::resolve_scry_choice));
		CHECK(has_cmd_kind(live_b.command_log, CommandKind::resolve_forced_discard));
		CHECK(has_cmd_kind(live_b.command_log, CommandKind::resolve_forced_sacrifice));
		CHECK(has_cmd_kind(live_b.command_log, CommandKind::resolve_land_fetch));

		MatchState replayed_b;
		const ReplayResult rrb = replay_commands(init_b, catalog, live_b.command_log, replayed_b, true);
		REQUIRE_MESSAGE(rrb.ok, rrb.error);
		CHECK(rrb.applied_count == live_b.command_log.size());
		assert_replay_exact(replayed_b, live_b);
	}
}

TEST_CASE("wave1d: diagnose_cast_block, compute_mana_shortfall, and unblocked CombatOutcomePreview")
{
	CardCatalog catalog = make_test_catalog();

	CardDef sac_spell = make_spell("sac_draw", "Sac Draw", "B", CardType::sorcery, EffectKind::draw_cards, 2);
	sac_spell.additional_cost = AdditionalCostDef{ AdditionalCostKind::sacrifice_creature, 1 };
	catalog.add(sac_spell);

	SUBCASE("diagnose_cast_block reports every blocking reason accurately")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = { "plains", "bolt", "bear", "totem", "muster", "destroy", "sac_draw", "nonexistent" };
		m.players[0].graveyard = { "bear" };

		CHECK(diagnose_cast_block(m, catalog, 2, 0) == CastBlockReason::invalid_player);
		CHECK(diagnose_cast_block(m, catalog, 0, 99) == CastBlockReason::invalid_zone_index);
		CHECK(diagnose_cast_block(m, catalog, 0, 0) == CastBlockReason::is_land);
		CHECK(diagnose_cast_block(m, catalog, 0, 7) == CastBlockReason::unknown_card);
		CHECK(diagnose_cast_block(m, catalog, 0, 0, true) == CastBlockReason::no_flashback);
		CHECK(diagnose_cast_block(m, catalog, 0, 6) == CastBlockReason::insufficient_additional_cost);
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

		m.set_pending_choice(PendingScry{ 0, { "plains" }, {}, {}, {}, 0, "", "" });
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
		ma.players[0].hand = { "wings", "bolt" };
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

		// Modal spell diagnostic aggregation: no_token_slot, no_legal_target, insufficient_mana, none.
		CardDef modal_tok_only;
		modal_tok_only.id = "modal_tok_only";
		modal_tok_only.name = "Dual Token Choice";
		modal_tok_only.cost = parse_mana_cost("1W");
		modal_tok_only.type = CardType::sorcery;
		modal_tok_only.modal_options = {
			ModalOption{ "Soldier", { SpellEffect{ EffectKind::create_tokens, 1, 0, 0, EffectTarget::default_target, "tok_soldier" } } },
			ModalOption{ "Spirit", { SpellEffect{ EffectKind::create_tokens, 1, 0, 0, EffectTarget::default_target, "tok_spirit" } } },
		};
		catalog.add(modal_tok_only);

		CardDef modal_mix;
		modal_mix.id = "modal_mix";
		modal_mix.name = "Token Or Counter";
		modal_mix.cost = parse_mana_cost("1U");
		modal_mix.type = CardType::instant;
		modal_mix.modal_options = {
			ModalOption{ "Soldier", { SpellEffect{ EffectKind::create_tokens, 1, 0, 0, EffectTarget::default_target, "tok_soldier" } } },
			ModalOption{ "Counter", { SpellEffect{ EffectKind::counter_spell, 0, 0, 0, EffectTarget::default_target } } },
		};
		catalog.add(modal_mix);

		MatchState mm;
		mm.phase = Phase::main_1;
		mm.active_player = 0;
		mm.priority_player = 0;
		mm.config.max_creature_slots = 1;
		add_perm(mm, 0, "bear");
		mm.players[0].hand = { "modal_tok_only", "modal_mix" };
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
		const ManaShortfall r_short = compute_mana_shortfall(m2, catalog, 0, parse_mana_cost("2RR"));
		CHECK_FALSE(r_short.affordable);
		CHECK(r_short.colored_short[color_index(ManaColor::red)] == 1);
		CHECK(r_short.generic_short == 2);
		CHECK(r_short.total_short == 3);

		// Floating mana reduces shortfall.
		m2.players[0].mana_pool.add(ManaColor::red, 1);
		const ManaShortfall reduced = compute_mana_shortfall(m2, catalog, 0, parse_mana_cost("2RR"));
		CHECK(reduced.colored_short[color_index(ManaColor::red)] == 0);
		CHECK(reduced.generic_short == 2);
		CHECK(reduced.total_short == 2);
	}

	SUBCASE("CombatOutcomePreview projects unblocked face, double strike, trample, lifelink, and lifegain prevention")
	{
		catalog.add(make_creature("ds_life", "Twin Radiant", "2W", 3, 2, { Keyword::double_strike, Keyword::lifelink }));
		catalog.add(make_creature("ds_tramp", "Twin Crusher", "3RG", 4, 4, { Keyword::double_strike, Keyword::trample }));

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
		const int blk_id = add_perm(m, 1, "bear"); // 2/2 blocker dies on first strike; 2 + 4 trample

		const auto prev = preview_combat_outcomes(
			m, catalog,
			std::array<int, 2>{ ds_id, dt_id },
			std::array<BlockAssignment, 1>{ BlockAssignment{ blk_id, dt_id } });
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
		CHECK(prev[1].dead_blocker_ids == std::vector<int>{ blk_id });

		// Lifegain prevention zeroes lifelink gain in preview.
		add_perm(m, 1, "no_lg");
		const auto prev_no_lg = preview_combat_outcomes(
			m, catalog, std::array<int, 1>{ ds_id }, std::span<const BlockAssignment>{});
		REQUIRE(prev_no_lg.size() == 1);
		CHECK(prev_no_lg[0].attacker_lifelink_gain == 0);
		CHECK(prev_no_lg[0].total_player_damage == 6);
	}
}

TEST_CASE("wave1d: AI instant timing, mana reservation, activate_equip, multi-effect valuation, and step_ai_budgeted parity")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("master AI holds non-lethal instant burn and vanilla creatures during main_1")
	{
		MatchState m_burn;
		m_burn.phase = Phase::main_1;
		m_burn.active_player = 0;
		m_burn.priority_player = 0;
		add_perm(m_burn, 0, "mountain");
		m_burn.players[0].hand = { "bolt" };
		m_burn.players[1].life = 10;
		const AiDecision burn_dec = choose_ai_action(m_burn, catalog, 0, AiDifficulty::master);
		CHECK(burn_dec.kind == AiActionKind::pass);

		// Vanilla creature held until main_2 when combat is non-trivial.
		MatchState m_hold;
		m_hold.phase = Phase::main_1;
		m_hold.active_player = 0;
		m_hold.priority_player = 0;
		add_perm(m_hold, 0, "forest");
		add_perm(m_hold, 0, "forest");
		add_perm(m_hold, 0, "bear");
		add_perm(m_hold, 1, "bear");
		m_hold.players[0].hand = { "bear" };
		const AiDecision hold_dec = choose_ai_action(m_hold, catalog, 0, AiDifficulty::master);
		CHECK(hold_dec.kind == AiActionKind::pass);
	}

	SUBCASE("master AI reserves mana for counterspell when opponent has cards in hand")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		m.players[0].hand = { "negate", "owl" };
		m.players[1].hand = { "bear" };
		const AiDecision dec = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		CHECK(dec.kind == AiActionKind::pass);
	}

	SUBCASE("choose_ai_action selects activate_equip preferring ready attacker over summoning-sick creature")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int blade_id = add_perm(m, 0, "blade");
		const int ready_id = add_perm(m, 0, "bear", false);
		const int sick_id = add_perm(m, 0, "bear", true);
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		m.players[0].library = { "plains" };
		m.players[1].library = { "plains" };

		const AiDecision dec = choose_ai_action(m, catalog, 0, AiDifficulty::veteran);
		REQUIRE(dec.kind == AiActionKind::activate_equip);
		CHECK(dec.perm_id == blade_id);
		CHECK(dec.target == Target{ TargetKind::permanent, ready_id });
		CHECK(dec.target.id != sick_id);
	}

	SUBCASE("multi-effect valuation favors add_mana spell that unlocks a bigger card in hand")
	{
		CardDef ritual;
		ritual.id = "ritual_draw";
		ritual.name = "Ritual Spark";
		ritual.cost = parse_mana_cost("R");
		ritual.type = CardType::sorcery;
		ritual.effects = {
			SpellEffect{ EffectKind::add_mana, 2, 0, 0, EffectTarget::default_target, {}, ManaColor::green },
			SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target },
		};
		catalog.add(ritual);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "forest");
		m.players[0].hand = { "ritual_draw", "giant" };
		m.players[0].library = { "plains", "forest" };

		const AiDecision dec = choose_ai_action(m, catalog, 0, AiDifficulty::veteran);
		REQUIRE(dec.kind == AiActionKind::cast_spell);
		CHECK(dec.hand_index == 0);
	}

	SUBCASE("step_ai_budgeted spans multiple ticks and matches choose_ai_action exactly")
	{
		CardDef fb_draw = make_spell("fb_draw", "Echo Draw", "1U", CardType::sorcery, EffectKind::draw_cards, 1);
		fb_draw.flashback_cost = parse_mana_cost("1U");
		catalog.add(fb_draw);

		MatchState base;
		base.phase = Phase::main_1;
		base.active_player = 0;
		base.priority_player = 0;
		for (int i = 0; i < 3; ++i)
		{
			add_perm(base, 0, "island");
			add_perm(base, 0, "forest");
		}
		add_perm(base, 0, "blade");
		add_perm(base, 0, "bear", false);
		add_perm(base, 1, "bear", false);
		base.players[0].hand = { "draw2", "giant", "owl" };
		base.players[0].graveyard = { "fb_draw" };
		base.players[0].library = { "plains", "forest", "island" };
		base.players[1].library = { "plains", "forest", "island" };

		for (const AiDifficulty diff : { AiDifficulty::veteran, AiDifficulty::master })
		{
			MatchState sync_state = base;
			const AiDecision expected = choose_ai_action(sync_state, catalog, 0, diff);
			std::string sync_summary;
			REQUIRE(step_ai(sync_state, catalog, 0, &sync_summary, diff));

			MatchState bud_state = base;
			AiThinkJob job;
			std::string bud_summary;
			bool complete = false;
			int ticks = 0;
			bool acted = false;
			while (!acted && ticks < 64)
			{
				acted = step_ai_budgeted(
					bud_state, catalog, 0, job, 1, &bud_summary, diff, &complete);
				++ticks;
			}
			REQUIRE(acted);
			CHECK(complete);
			CHECK(ticks > 1);
			CHECK(bud_summary == expected.summary);
			CHECK(bud_summary == sync_summary);
			CHECK(bud_state.priority_player == sync_state.priority_player);
			CHECK(bud_state.players[0].hand == sync_state.players[0].hand);
			CHECK(bud_state.players[0].graveyard == sync_state.players[0].graveyard);
			CHECK(bud_state.stack.size() == sync_state.stack.size());
			if (!sync_state.stack.empty())
			{
				CHECK(bud_state.stack.back().card_id == sync_state.stack.back().card_id);
				CHECK(bud_state.stack.back().target == sync_state.stack.back().target);
			}
		}

		// Stale job restarts cleanly if state changes mid-think.
		MatchState stale_state = base;
		AiThinkJob job;
		bool complete = false;
		CHECK_FALSE(step_ai_budgeted(stale_state, catalog, 0, job, 1, nullptr, AiDifficulty::veteran, &complete));
		CHECK_FALSE(complete);
		pass_both(stale_state, catalog); // main_1 -> combat_attackers (p0 still acts)
		REQUIRE(needs_attacker_declaration(stale_state));
		std::string stale_summary;
		const AiDecision after_expected = choose_ai_action(stale_state, catalog, 0, AiDifficulty::veteran);
		CHECK(step_ai_budgeted(stale_state, catalog, 0, job, 1, &stale_summary, AiDifficulty::veteran, &complete));
		CHECK(complete);
		CHECK(stale_summary == after_expected.summary);
	}
}

TEST_CASE("wave1b: activate_ability with sacrifice_self fires when_any_creature_dies")
{
	CardCatalog catalog = make_test_catalog();

	CardDef sac_life_creature = make_creature("sac_life_c", "Martyr", "W", 1, 1);
	sac_life_creature.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
	ActivatedAbilityDef sac_life_ab;
	sac_life_ab.label = "Sacrifice for life";
	sac_life_ab.sacrifice_self = true;
	sac_life_ab.effects = { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } };
	sac_life_creature.activated_abilities.push_back(sac_life_ab);
	catalog.add(sac_life_creature);

	CardDef sac_mana_creature = make_creature("sac_mana_c", "Spark Vessel", "R", 1, 1);
	ActivatedAbilityDef sac_mana_ab;
	sac_mana_ab.label = "Sacrifice for red";
	sac_mana_ab.sacrifice_self = true;
	sac_mana_ab.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red } };
	sac_mana_creature.activated_abilities.push_back(sac_mana_ab);
	catalog.add(sac_mana_creature);

	CardDef death_watcher = make_creature("death_watcher", "Mourner", "1B", 1, 2);
	death_watcher.triggers.push_back(TriggerDef{ TriggerEvent::when_any_creature_dies, { SpellEffect{ EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target } } });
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
		tap_cc.effects = { SpellEffect{ EffectKind::add_mana, 2, 0, 0, EffectTarget::default_target, {}, std::nullopt } };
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
	etb_land.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } });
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
	landfall_bear.triggers.push_back(TriggerDef{ TriggerEvent::when_land_enters, { SpellEffect{ EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self } } });
	catalog.add(landfall_bear);

	catalog.add(make_spell("ramp", "Ramp", "1G", CardType::sorcery, EffectKind::fetch_basic_land));
	catalog.add(make_spell("copy_perm", "Mirror Copy", "1U", CardType::sorcery, EffectKind::create_token_copy, 1));

	SUBCASE("4-arg play_land fires when_enters, rejects empty id, preserves undo for plain lands, and checks static enters_tapped")
	{
		MatchState m_empty;
		m_empty.phase = Phase::main_1;
		m_empty.active_player = 0;
		m_empty.priority_player = 0;
		m_empty.players[0].hand = { "" };
		CardDef unnamed_land = make_land("", "Unnamed", ManaColor::green);
		CHECK_FALSE(play_land(m_empty, 0, 0, unnamed_land));

		MatchState m_plain;
		m_plain.phase = Phase::main_1;
		m_plain.active_player = 0;
		m_plain.priority_player = 0;
		m_plain.players[0].hand = { "forest" };
		REQUIRE(play_land(m_plain, 0, 0, catalog.require("forest")));
		CHECK(m_plain.stack.empty());
		REQUIRE(m_plain.player_controls[0].undo_stack.size() == 1);
		CHECK(m_plain.player_controls[0].undo_stack[0].kind == UndoActionKind::play_land);
		CHECK_FALSE(m_plain.battlefield[0].tapped);

		MatchState m_etb;
		m_etb.phase = Phase::main_1;
		m_etb.active_player = 0;
		m_etb.priority_player = 0;
		m_etb.players[0].hand = { "etb_forest" };
		REQUIRE(play_land(m_etb, 0, 0, etb_land));
		CHECK(m_etb.player_controls[0].undo_stack.empty());
		REQUIRE(m_etb.stack.size() == 1);
		pass_both(m_etb, catalog);
		CHECK(m_etb.players[0].life == 22);

		// A land carrying its own enters_tapped_scope static rule is NOT bypassed by 4-arg play_land.
		MatchState m_self_tap;
		m_self_tap.phase = Phase::main_1;
		m_self_tap.active_player = 0;
		m_self_tap.priority_player = 0;
		add_perm(m_self_tap, 1, "self_tap_land");
		m_self_tap.players[0].hand = { "self_tap_land" };
		REQUIRE(play_land(m_self_tap, 0, 0, self_tap_land));
		CHECK(m_self_tap.battlefield.back().tapped);

		// 5-arg play_land evaluates external battlefield enters_tapped_scope and landfall triggers.
		MatchState m_full;
		m_full.phase = Phase::main_1;
		m_full.active_player = 0;
		m_full.priority_player = 0;
		const int lf = add_perm(m_full, 0, "landfall_bear");
		add_perm(m_full, 1, "tap_all_lands");
		m_full.players[0].hand = { "etb_forest" };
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
		m.players[0].hand = { "ramp" };
		m.players[0].library = { "etb_forest" };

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
		m.players[0].hand = { "ramp" };
		m.players[0].library = { "plains", "etb_forest" };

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
		m.players[0].hand = { "copy_perm" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, shrine }));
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

	SUBCASE("armed combat_attackers stop opens priority with attackers_declared and skips to main_2")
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

	SUBCASE("has_any_legal_priority_action includes re-equipping already-attached equipment only when another host exists")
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

TEST_CASE("wave1b: compute_open_mana handles lands, dorks, rocks, Treasures, exclusions, and leaves auto-tap land-only")
{
	CardCatalog catalog = make_test_catalog();

	CardDef mana_dork = make_creature("mana_dork", "Leaf Tender", "G", 0, 1);
	ActivatedAbilityDef dork_ab;
	dork_ab.label = "Add G";
	dork_ab.tap = true;
	dork_ab.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green } };
	mana_dork.activated_abilities.push_back(dork_ab);
	catalog.add(mana_dork);

	CardDef hasty_dork = make_creature("hasty_dork", "Swift Tender", "G", 1, 1, { Keyword::haste });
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
	rock_ab.effects = { SpellEffect{ EffectKind::add_mana, 2, 0, 0, EffectTarget::default_target } };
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
	tr_red.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red } };
	ActivatedAbilityDef tr_white = tr_red;
	tr_white.label = "Sac for W";
	if (tr_white.effects.empty()) tr_white.effects.emplace_back();
	tr_white.effects[0].mana_color = ManaColor::white;
	treasure.activated_abilities = { tr_red, tr_white };
	catalog.add(treasure);

	CardDef excluded_rock;
	excluded_rock.id = "excl_rock";
	excluded_rock.name = "Filtered Relic";
	excluded_rock.cost = parse_mana_cost("1");
	excluded_rock.type = CardType::artifact;
	ActivatedAbilityDef once_ab;
	once_ab.label = "Once U";
	once_ab.once_per_turn = true;
	once_ab.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::blue } };
	ActivatedAbilityDef costed_ab;
	costed_ab.label = "Filter BB";
	costed_ab.mana_cost = parse_mana_cost("1");
	costed_ab.effects = { SpellEffect{ EffectKind::add_mana, 2, 0, 0, EffectTarget::default_target, {}, ManaColor::black } };
	ActivatedAbilityDef sorc_ab;
	sorc_ab.label = "Sorcery W";
	sorc_ab.sorcery_speed = true;
	sorc_ab.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::white } };
	excluded_rock.activated_abilities = { once_ab, costed_ab, sorc_ab };
	catalog.add(excluded_rock);

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	m.players[0].mana_pool.add(ManaColor::blue, 1);

	add_perm(m, 0, "forest");                           // +1 land (G)
	add_perm(m, 0, "mana_dork", true);                  // summoning-sick -> excluded
	add_perm(m, 0, "hasty_dork", true);                 // haste -> +1 non-land (G)
	const int tapped_dork = add_perm(m, 0, "mana_dork", false);
	find_permanent(m, tapped_dork)->tapped = true;      // tapped -> excluded
	const int rock_id = add_perm(m, 0, "mana_rock", true); // artifact ignores sickness -> +2 colorless
	const int tr_id = add_perm(m, 0, "treasure_tok", true); // merged mutually exclusive -> +1 (R/W, sac)
	const int excl_id = add_perm(m, 0, "excl_rock", false);
	find_permanent(m, excl_id)->activated_mask_this_turn = 1u; // once_ab spent; costed_ab excluded; sorc_ab active in main_1

	const OpenManaSummary sum = compute_open_mana(m, catalog, 0);
	CHECK(sum.pool_mana == 1);
	CHECK(sum.land_mana == 1);
	CHECK(sum.non_land_mana == 5); // hasty_dork(1) + rock(2) + treasure(1) + sorc_ab(1)
	CHECK(sum.total_mana == 7);
	CHECK(sum.colored_sources[color_index(ManaColor::green)] == 2); // forest + hasty_dork
	CHECK(sum.colored_sources[color_index(ManaColor::red)] == 1);   // treasure (not double-counted)
	CHECK(sum.colored_sources[color_index(ManaColor::white)] == 2); // treasure + sorc_ab
	CHECK(sum.colored_sources[color_index(ManaColor::blue)] == 0);  // once_ab spent; pool mana is not a battlefield source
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

TEST_CASE("wave1b: CostModifierDef on equip/cycle/abilities and static ward_delta on triggers and non-creatures")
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
	ping_ab.effects = { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } };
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

	SUBCASE("CostModifierDef controller_abilities discounts and taxes equip, cycle, and activated abilities")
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
		m.players[0].hand = { "cycler_2" };
		m.players[0].library = { "mountain" };

		CHECK(effective_equip_cost(m, catalog, 0, catalog.require("blade")).generic == 1);
		CHECK(effective_cycling_cost(m, catalog, 0, cycler).generic == 1);
		CHECK(effective_ability_cost(m, catalog, 0, ping_ab, {}, &ping_ab_art).generic == 1);

		// With 1 land, discounted cycling succeeds and taps that 1 land.
		CHECK(can_cycle_card(m, catalog, 0, 0));
		REQUIRE(cycle_card(m, catalog, 0, 0));
		CHECK(m.players[0].hand.size() == 1);
		CHECK(m.players[0].hand[0] == "mountain");

		// Untap and verify discounted equip succeeds with 1 land (puts equip ability on stack).
		for (Permanent& p : m.battlefield) p.tapped = false;
		CHECK(can_activate_equip(m, catalog, 0, blade_id, bear_id));
		REQUIRE(activate_equip(m, catalog, 0, blade_id, bear_id));
		pass_both(m, catalog);
		CHECK(find_permanent(m, blade_id)->attached_to == bear_id);

		// Add two tax enchantments (net +1) -> equip cost becomes 3, cycling becomes 3.
		add_perm(m, 0, "ab_tax");
		add_perm(m, 0, "ab_tax");
		const int bear_2 = add_perm(m, 0, "bear");
		add_perm(m, 0, "plains"); // 2 lands total
		for (Permanent& p : m.battlefield) p.tapped = false;
		m.players[0].hand = { "cycler_2" };
		CHECK(effective_equip_cost(m, catalog, 0, catalog.require("blade")).generic == 3);
		CHECK(effective_cycling_cost(m, catalog, 0, cycler).generic == 3);
		CHECK_FALSE(can_activate_equip(m, catalog, 0, blade_id, bear_2));
		CHECK_FALSE(activate_equip(m, catalog, 0, blade_id, bear_2));
		CHECK_FALSE(can_cycle_card(m, catalog, 0, 0));
		CHECK_FALSE(cycle_card(m, catalog, 0, 0));
		CHECK(effective_ability_cost(m, catalog, 0, ping_ab, {}, &ping_ab_art).generic == 3);
		CHECK_FALSE(can_activate_ability(m, catalog, 0, wand_id, 0));
	}

	SUBCASE("effective_ward_cost clamps INT_MAX overflow and is enforced on triggered abilities for creatures and non-creatures")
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
		c_trig.effect = SpellEffect{ EffectKind::destroy_creature, 0, 0, 0, EffectTarget::creature };
		m_trig.pending_triggers.push_back(c_trig);

		add_perm(m_trig, 0, "plains");
		add_perm(m_trig, 0, "plains");
		CHECK(legal_targets_for_pending_trigger(m_trig, catalog, c_trig).empty());
		CHECK_FALSE(choose_trigger_target(m_trig, catalog, 0, Target{ TargetKind::permanent, target_c }));

		add_perm(m_trig, 0, "plains"); // 3 open mana
		const std::vector<Target> c_targets = legal_targets_for_pending_trigger(m_trig, catalog, c_trig);
		REQUIRE(c_targets.size() == 1);
		CHECK(c_targets[0] == Target{ TargetKind::permanent, target_c });
		REQUIRE(choose_trigger_target(m_trig, catalog, 0, Target{ TargetKind::permanent, target_c }));
		int tapped_lands = 0;
		for (const Permanent& p : m_trig.battlefield)
		{
			if (p.controller == 0 && p.tapped) ++tapped_lands;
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
		s_trig.effect = SpellEffect{ EffectKind::destroy_support, 0, 0, 0, EffectTarget::default_target };
		m_supp.pending_triggers.push_back(s_trig);

		add_perm(m_supp, 0, "plains");
		CHECK(legal_targets_for_pending_trigger(m_supp, catalog, s_trig).empty());
		CHECK_FALSE(choose_trigger_target(m_supp, catalog, 0, Target{ TargetKind::permanent, supp_id }));

		add_perm(m_supp, 0, "plains");
		const std::vector<Target> s_targets = legal_targets_for_pending_trigger(m_supp, catalog, s_trig);
		REQUIRE(s_targets.size() == 1);
		CHECK(s_targets[0] == Target{ TargetKind::permanent, supp_id });
		REQUIRE(choose_trigger_target(m_supp, catalog, 0, Target{ TargetKind::permanent, supp_id }));
		int supp_tapped = 0;
		for (const Permanent& p : m_supp.battlefield)
		{
			if (p.controller == 0 && p.tapped) ++supp_tapped;
		}
		CHECK(supp_tapped == 2);
	}
}

TEST_CASE("wave1b: AI main-1 burn hold via effects[], Ward/X reservation, bounded instant lookahead, and cached posture")
{
	CardCatalog catalog = make_test_catalog();

	CardDef bolt_arr;
	bolt_arr.id = "bolt_arr";
	bolt_arr.name = "Array Bolt";
	bolt_arr.cost = parse_mana_cost("R");
	bolt_arr.type = CardType::instant;
	bolt_arr.flashback_cost = parse_mana_cost("R");
	bolt_arr.effects = {
		SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any },
	};
	catalog.add(bolt_arr);

	CardDef instant_kill = make_spell("instant_kill", "Instant Doom", "1B", CardType::instant, EffectKind::destroy_creature);
	catalog.add(instant_kill);

	CardDef ward_creature = make_creature("ward2_bear", "Warded Bear", "1G", 2, 2);
	ward_creature.ward_cost = 2;
	catalog.add(ward_creature);

	CardDef x_burn;
	x_burn.id = "x_burn";
	x_burn.name = "Blaze X";
	x_burn.cost = parse_mana_cost("R");
	x_burn.has_x_cost = true;
	x_burn.type = CardType::instant;
	x_burn.effects = { SpellEffect{ EffectKind::deal_damage, 0, 0, 0, EffectTarget::creature, {}, std::nullopt, true } };
	catalog.add(x_burn);

	CardDef x_burn_any = x_burn;
	x_burn_any.id = "x_burn_any";
	x_burn_any.name = "Flare X";
	if (x_burn_any.effects.empty()) x_burn_any.effects.emplace_back();
	x_burn_any.effects[0].target = EffectTarget::any;
	catalog.add(x_burn_any);

	SUBCASE("master AI holds non-lethal instant burn defined via effects[] in hand and graveyard flashback")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		m.players[0].hand = { "bolt_arr" };
		m.players[1].life = 10;
		CHECK(choose_ai_action(m, catalog, 0, AiDifficulty::master).kind == AiActionKind::pass);

		// Lethal burn defined via effects[] is cast immediately in main_1.
		m.players[1].life = 2;
		CHECK(choose_ai_action(m, catalog, 0, AiDifficulty::master).kind == AiActionKind::cast_spell);

		// Graveyard flashback non-lethal burn defined via effects[] is held in main_1.
		m.players[0].hand.clear();
		m.players[0].graveyard = { "bolt_arr" };
		m.players[1].life = 10;
		CHECK(choose_ai_action(m, catalog, 0, AiDifficulty::master).kind == AiActionKind::pass);
	}

	SUBCASE("compute_reserved_mana_plan accounts for Ward and X cost")
	{
		// Ward-aware reservation: instant_kill (1B) vs ward 2 creature = 3B (4 total).
		// In main_2 with 4 lands, master reserves 3B and must pass instead of casting bear (1G).
		MatchState m_ward;
		m_ward.phase = Phase::main_2;
		m_ward.active_player = 0;
		m_ward.priority_player = 0;
		add_perm(m_ward, 0, "swamp");
		add_perm(m_ward, 0, "forest");
		add_perm(m_ward, 0, "plains");
		add_perm(m_ward, 0, "plains");
		add_perm(m_ward, 1, "ward2_bear");
		m_ward.players[0].hand = { "instant_kill", "bear" };
		AiThinkJob job_ward;
		begin_ai_think(job_ward, m_ward, 0, AiDifficulty::master);
		(void)step_ai_think(job_ward, m_ward, catalog, 1);
		REQUIRE(job_ward.has_reserved_mana);
		CHECK(job_ward.reserved_hand_index == 0);
		CHECK(job_ward.reserved_mana.generic == 3);
		CHECK(job_ward.reserved_mana.colored[color_index(ManaColor::black)] == 1);
		CHECK(job_ward.reserved_mana.total() == 4);
		CHECK(choose_ai_action(m_ward, catalog, 0, AiDifficulty::master).kind == AiActionKind::pass);

		// With 6 lands (enough for bear AND 3B warded kill), AI casts bear.
		add_perm(m_ward, 0, "plains");
		add_perm(m_ward, 0, "plains");
		const AiDecision ward_dec_rich = choose_ai_action(m_ward, catalog, 0, AiDifficulty::master);
		CHECK(ward_dec_rich.kind == AiActionKind::cast_spell);
		CHECK(ward_dec_rich.hand_index == 1);

		// X-aware reservation: creature-targeted x_burn (XR) vs 2/2 creature needs X=2 -> 2R (3 total).
		// With 3 lands in main_2, master reserves 2R and does not cast bear (1G, hand_index 1).
		MatchState m_x;
		m_x.phase = Phase::main_2;
		m_x.active_player = 0;
		m_x.priority_player = 0;
		add_perm(m_x, 0, "mountain");
		add_perm(m_x, 0, "forest");
		add_perm(m_x, 0, "plains");
		add_perm(m_x, 1, "bear");
		m_x.players[0].hand = { "x_burn", "bear" };
		AiThinkJob job_x;
		begin_ai_think(job_x, m_x, 0, AiDifficulty::master);
		(void)step_ai_think(job_x, m_x, catalog, 1);
		REQUIRE(job_x.has_reserved_mana);
		CHECK(job_x.reserved_hand_index == 0);
		CHECK(job_x.reserved_mana.generic == 2);
		CHECK(job_x.reserved_mana.colored[color_index(ManaColor::red)] == 1);
		CHECK(job_x.reserved_mana.total() == 3);
		const AiDecision x_dec_tight = choose_ai_action(m_x, catalog, 0, AiDifficulty::master);
		CHECK_FALSE((x_dec_tight.kind == AiActionKind::cast_spell && x_dec_tight.hand_index == 1));

		// With 5 lands (enough for bear AND 2R X-burn), AI is free to cast spells.
		add_perm(m_x, 0, "plains");
		add_perm(m_x, 0, "plains");
		CHECK(choose_ai_action(m_x, catalog, 0, AiDifficulty::master).kind == AiActionKind::cast_spell);

		// For EffectTarget::any X-burn, compute_reactive_reserve_cost() takes the minimum cost
		// across legal targets (including opponent player at base X=1 -> 1R).
		MatchState m_x_any;
		m_x_any.phase = Phase::main_2;
		m_x_any.active_player = 0;
		m_x_any.priority_player = 0;
		add_perm(m_x_any, 0, "mountain");
		add_perm(m_x_any, 0, "forest");
		add_perm(m_x_any, 0, "plains");
		add_perm(m_x_any, 1, "bear");
		m_x_any.players[0].hand = { "x_burn_any", "bear" };
		AiThinkJob job_x_any;
		begin_ai_think(job_x_any, m_x_any, 0, AiDifficulty::master);
		(void)step_ai_think(job_x_any, m_x_any, catalog, 1);
		REQUIRE(job_x_any.has_reserved_mana);
		CHECK(job_x_any.reserved_mana.generic == 1);
		CHECK(job_x_any.reserved_mana.colored[color_index(ManaColor::red)] == 1);
		CHECK(job_x_any.reserved_mana.total() == 2);
	}

	SUBCASE("bounded instant/flash 1-ply lookahead caps instant_sims_executed at 6 and caches BoardPosture in AiThinkJob")
	{
		CardDef flash_bear = make_creature("flash_bear", "Ambush Bear", "1G", 2, 2, { Keyword::flash });
		catalog.add(flash_bear);

		MatchState m;
		m.phase = Phase::end;
		m.active_player = 1;
		m.priority_player = 0;
		for (int i = 0; i < 4; ++i)
		{
			add_perm(m, 0, "forest");
			add_perm(m, 0, "island");
			add_perm(m, 0, "plains");
			add_perm(m, 0, "mountain");
		}
		add_perm(m, 0, "giant"); // 3/4
		add_perm(m, 1, "bear");  // 2/2
		add_perm(m, 1, "island");
		add_perm(m, 1, "island");
		m.players[0].hand = {
			"flash_bear", "flash_bear", "flash_bear", "flash_bear",
			"bolt", "bolt", "heal", "heal",
		};
		m.players[0].library = { "plains", "forest" };
		m.players[1].library = { "plains", "forest" };
		m.players[0].life = 10;
		m.players[1].life = 12;

		AiThinkJob job;
		begin_ai_think(job, m, 0, AiDifficulty::veteran);
		REQUIRE_FALSE(step_ai_think(job, m, catalog, 1));
		// Verify cached BoardPosture fields populated on first tick.
		CHECK(job.stage != AiThinkStage::init);
		CHECK(job.my_creatures == 1);
		CHECK(job.opp_creatures == 1);
		CHECK(job.my_power == 3);
		CHECK(job.opp_power == 2);
		CHECK(job.my_clock == 4);  // ceil(12 / 3)
		CHECK(job.opp_clock == 5); // ceil(10 / 2)
		CHECK(job.opp_untapped_lands == 2);
		CHECK_FALSE(job.combat_non_trivial); // opponent's end step -> no own ready attacker
		CHECK(job.instant_sims_executed == 1);

		// Confirm combat_non_trivial is also cached accurately during own main_1.
		MatchState m_m1 = m;
		m_m1.phase = Phase::main_1;
		m_m1.active_player = 0;
		m_m1.priority_player = 0;
		AiThinkJob job_m1;
		begin_ai_think(job_m1, m_m1, 0, AiDifficulty::veteran);
		(void)step_ai_think(job_m1, m_m1, catalog, 1);
		CHECK(job_m1.combat_non_trivial);

		int ticks = 1;
		while (!job.ready && ticks < 32)
		{
			(void)step_ai_think(job, m, catalog, 1);
			++ticks;
		}
		REQUIRE(job.ready);
		CHECK(job.instant_sims_executed == 6);
		CHECK(job.sims_executed >= 6);

		// Multi-tick budgeted step matches synchronous choose_ai_action.
		const AiDecision sync_dec = choose_ai_action(m, catalog, 0, AiDifficulty::veteran);
		CHECK(job.best_decision.kind == sync_dec.kind);
		CHECK(job.best_decision.summary == sync_dec.summary);

		// Reset clears cached posture fields and instant_sims_executed.
		job.reset();
		CHECK(job.my_power == 0);
		CHECK(job.opp_power == 0);
		CHECK(job.opp_untapped_lands == 0);
		CHECK(job.instant_sims_executed == 0);
	}
}

TEST_CASE("wave1b: check_match_invariants extensions and apply_command false returns")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("check_match_invariants catches unknown catalog card IDs across zones")
	{
		std::string err;

		MatchState bad_lib;
		bad_lib.players[0].library = { "missing_card" };
		CHECK_FALSE(check_match_invariants(bad_lib, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_hand;
		bad_hand.players[0].hand = { "missing_card" };
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_hand, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_gy;
		bad_gy.players[0].graveyard = { "missing_card" };
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_gy, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_exile;
		bad_exile.players[0].exile = { "missing_card" };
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
		bad_scry.set_pending_choice(PendingScry{ 0, { "missing_card" }, {}, {}, {}, 0, "", "" });
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_scry, catalog, &err));
		CHECK_FALSE(err.empty());

		MatchState bad_scry_after;
		bad_scry_after.set_pending_choice(PendingScry{ 0, { "plains" }, {}, {}, {}, 0, "", "missing_card" });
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
		valid.players[0].hand = { "forest" };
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
		bad_mana_ab_tap.player_controls[0].undo_stack[0].auto_tapped_perm_ids = { 9999 };
		CHECK_FALSE(check_match_invariants(bad_mana_ab_tap, catalog, &err));
	}

	SUBCASE("apply_command returns false cleanly for invalid undo_all_manual_land_taps, set_phase_stop, and set_auto_pass_mode")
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

TEST_CASE("wave1a: PendingChoice variant partition and multi-seed exclusivity soak")
{
	static_assert(std::is_same_v<decltype(MatchState::config), MatchRulesConfig>);
	static_assert(std::is_same_v<decltype(MatchState::stats), MatchStats>);
	static_assert(std::is_same_v<decltype(MatchState::pending_choice), std::optional<PendingChoice>>);
	static_assert(std::variant_size_v<PendingChoice> == 5);
	static_assert(std::is_same_v<
		PendingChoice,
		std::variant<
			PendingScry,
			PendingDiscard,
			PendingSacrifice,
			PendingLandFetch,
			PendingTriggerTarget>>);

	auto count_active_pending_choices = [](const MatchState& s) noexcept -> int
	{
		return (needs_scry_choice(s) ? 1 : 0) +
			(needs_forced_discard(s) ? 1 : 0) +
			(needs_forced_sacrifice(s) ? 1 : 0) +
			(needs_land_fetch(s) ? 1 : 0) +
			(needs_trigger_target(s) ? 1 : 0);
	};

	CardCatalog catalog = make_test_catalog();

	CardDef scry_draw = make_spell("opt_soak", "Soak Opt", "U", CardType::sorcery, EffectKind::none);
	scry_draw.effects = {
		SpellEffect{ EffectKind::scry, 1, 0, 0, EffectTarget::default_target },
		SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target },
	};
	catalog.add(scry_draw);

	CardDef mind_rot = make_spell("rot_soak", "Soak Rot", "1B", CardType::sorcery, EffectKind::discard_opponent, 1);
	catalog.add(mind_rot);

	CardDef double_edict = make_spell("edict2_soak", "Double Edict", "1B", CardType::sorcery, EffectKind::opponent_sacrifices, 2);
	catalog.add(double_edict);

	CardDef ramp_soak = make_spell("ramp_soak", "Soak Ramp", "1G", CardType::sorcery, EffectKind::fetch_basic_land, 1);
	catalog.add(ramp_soak);

	CardDef dying_ping = make_creature("dying_ping", "Death Spark", "B", 1, 1);
	dying_ping.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } } });
	catalog.add(dying_ping);

	CardDef etb_ping = make_creature("etb_ping", "Spark Scout", "1R", 2, 1);
	etb_ping.triggers.push_back(TriggerDef{ TriggerEvent::when_enters, { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } } });
	catalog.add(etb_ping);

	SUBCASE("PendingChoice typed accessors and mid-sacrifice trigger defer cleanly")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int dp1 = add_perm(m, 1, "dying_ping");
		const int b1 = add_perm(m, 1, "bear");
		(void)add_perm(m, 1, "bear");
		m.players[0].hand = { "edict2_soak" };

		CHECK_FALSE(m.has_pending_choice());
		CHECK(m.pending_choice_player() == std::nullopt);
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);

		REQUIRE(m.has_pending_choice());
		REQUIRE(m.pending_sacrifice() != nullptr);
		CHECK(m.pending_scry() == nullptr);
		CHECK(m.pending_discard() == nullptr);
		CHECK(m.pending_land_fetch() == nullptr);
		CHECK(m.pending_trigger_target() == nullptr);
		CHECK(m.pending_choice_player() == 1);
		CHECK(count_active_pending_choices(m) == 1);

		// Sacrificing dying_ping queues a targeted when_dies trigger while 1 sacrifice remains.
		// PendingSacrifice must stay active without being overwritten by PendingTriggerTarget.
		REQUIRE(resolve_forced_sacrifice(m, catalog, 1, dp1));
		REQUIRE(m.pending_sacrifice() != nullptr);
		CHECK(m.pending_sacrifice()->remaining == 1);
		CHECK(m.pending_trigger_target() == nullptr);
		CHECK_FALSE(needs_trigger_target(m));
		CHECK(needs_forced_sacrifice(m));
		CHECK(count_active_pending_choices(m) == 1);
		CHECK_FALSE(m.pending_triggers.empty());

		// Finishing the second sacrifice clears PendingSacrifice and promotes PendingTriggerTarget.
		REQUIRE(resolve_forced_sacrifice(m, catalog, 1, b1));
		CHECK(m.pending_sacrifice() == nullptr);
		REQUIRE(m.pending_trigger_target() != nullptr);
		CHECK(m.pending_trigger_target()->player == 1);
		CHECK(m.pending_trigger_target()->trigger_index == 0u);
		CHECK(needs_trigger_target(m));
		CHECK(count_active_pending_choices(m) == 1);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		REQUIRE(choose_trigger_target(m, catalog, 1, Target{ TargetKind::player, 0 }));
		CHECK_FALSE(m.has_pending_choice());
		CHECK(count_active_pending_choices(m) == 0);

		// check_match_invariants rejects invalid PendingTriggerTarget bounds and controller mismatch.
		MatchState bad_trig_choice;
		bad_trig_choice.set_pending_choice(PendingTriggerTarget{ 0, 0 });
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_trig_choice, catalog, &err));
		CHECK_FALSE(err.empty());

		PendingTrigger pt;
		pt.controller = 1;
		pt.source_card_id = "dying_ping";
		pt.source_permanent_id = 0;
		bad_trig_choice.pending_triggers.push_back(pt);
		err.clear();
		CHECK_FALSE(check_match_invariants(bad_trig_choice, catalog, &err));
		CHECK_FALSE(err.empty());

		// PendingSacrifice clears without deadlock when sacrificing a toughness lord kills remaining creatures via SBAs.
		CardDef t_lord = make_creature("sac_t_lord", "Shield Captain", "1W", 2, 2);
		t_lord.static_buffs.push_back(StaticBuffDef{
			StaticBuffScope::other_friendly_creatures, "", 0, 1, {} });
		catalog.add(t_lord);

		CardDef edict_after = make_spell("edict2_after", "Edict Drain", "1B", CardType::sorcery, EffectKind::none);
		edict_after.effects = {
			SpellEffect{ EffectKind::opponent_sacrifices, 2, 0, 0, EffectTarget::default_target },
			SpellEffect{ EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target },
		};
		catalog.add(edict_after);

		MatchState m_dl;
		m_dl.phase = Phase::main_1;
		m_dl.active_player = 0;
		m_dl.priority_player = 0;
		add_perm(m_dl, 0, "swamp");
		add_perm(m_dl, 0, "swamp");
		const int dl_lord = add_perm(m_dl, 1, "sac_t_lord");
		const int dl_runner = add_perm(m_dl, 1, "runner");
		const int dl_runner2 = add_perm(m_dl, 1, "runner");
		find_permanent(m_dl, dl_runner)->damage = 1; // survives only with lord's +0/+1
		find_permanent(m_dl, dl_runner2)->damage = 1;
		m_dl.players[0].hand = { "edict2_after" };

		REQUIRE(cast_spell(m_dl, catalog, 0, 0));
		pass_both(m_dl, catalog);
		// Three creatures > 2 required sacrifices opens PendingSacrifice (<= 2 auto-sacrifices all).
		REQUIRE(m_dl.pending_sacrifice() != nullptr);
		CHECK(m_dl.pending_sacrifice()->remaining == 2);

		REQUIRE(resolve_forced_sacrifice(m_dl, catalog, 1, dl_lord));
		CHECK(find_permanent(m_dl, dl_lord) == nullptr);
		CHECK(find_permanent(m_dl, dl_runner) == nullptr); // killed by SBA after losing lord
		CHECK(find_permanent(m_dl, dl_runner2) == nullptr);
		CHECK_FALSE(m_dl.has_pending_choice());
		CHECK_FALSE(needs_forced_sacrifice(m_dl));
		CHECK(m_dl.players[0].life == 23); // continuation after_effects still executed
		err.clear();
		CHECK_MESSAGE(check_match_invariants(m_dl, catalog, &err), err);
	}

	SUBCASE("multi-seed AI soak keeps at most one pending choice active at every priority boundary")
	{
		const std::vector<std::string> deck = {
			"plains", "plains", "island", "island", "island",
			"swamp", "swamp", "swamp", "mountain", "mountain",
			"forest", "forest", "plains", "island", "swamp",
			"mountain", "forest", "plains", "island", "swamp",
			"opt_soak", "opt_soak", "opt_soak",
			"rot_soak", "rot_soak", "rot_soak",
			"edict2_soak", "edict2_soak", "edict2_soak",
			"ramp_soak", "ramp_soak", "ramp_soak",
			"dying_ping", "dying_ping", "dying_ping",
			"etb_ping", "etb_ping", "etb_ping",
			"bear", "bear",
		};
		int observed_pending_boundaries = 0;
		for (std::uint64_t seed = 1; seed <= 8; ++seed)
		{
			MatchState match = create_match_with_mulligan(deck, deck, 5000ULL + seed * 37ULL, static_cast<int>(seed % 2));
			int steps = 0;
			while (!match_over(match) && steps < 600)
			{
				const int active_choices = count_active_pending_choices(match);
				CHECK(active_choices <= 1);
				if (active_choices == 1)
				{
					++observed_pending_boundaries;
					REQUIRE(match.pending_choice_player().has_value());
					const int cp = *match.pending_choice_player();
					CHECK((cp == 0 || cp == 1));
				}
				std::string err;
				REQUIRE_MESSAGE(check_match_invariants(match, catalog, &err), err);

				int actor = match.priority_player;
				if (match.phase == Phase::mulligan)
				{
					actor = (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0 : 1;
				}
				else if (const std::optional<int> cp = match.pending_choice_player(); cp.has_value())
				{
					actor = *cp;
				}
				else if (needs_attacker_declaration(match) || needs_blocker_order(match) || needs_cleanup_discard(match))
				{
					actor = match.active_player;
				}
				else if (needs_blocker_declaration(match))
				{
					actor = 1 - match.active_player;
				}
				REQUIRE(step_ai(match, catalog, actor, nullptr, AiDifficulty::veteran));
				++steps;
			}
			CHECK(count_active_pending_choices(match) <= 1);
		}
		CHECK(observed_pending_boundaries > 0);
	}
}

TEST_CASE("wave1c: replacement effects, prevent_combat_damage, shield_counters, protection, cast/leaves triggers, and prowess")
{
	SUBCASE("enum codecs and ManaColorFlags helpers")
	{
		CHECK(to_string(ReplacementKind::none) == "none");
		CHECK(to_string(ReplacementKind::enters_with_plus_counters) == "enters_with_plus_counters");
		CHECK(to_string(ReplacementKind::exile_instead_of_graveyard) == "exile_instead_of_graveyard");
		CHECK(to_string(ReplacementKind::prevent_next_damage) == "prevent_next_damage");
		CHECK(to_string(ReplacementKind::double_tokens) == "double_tokens");
		CHECK(parse_replacement_kind("enters_with_plus_counters") == ReplacementKind::enters_with_plus_counters);
		CHECK(parse_replacement_kind("exile_instead_of_graveyard") == ReplacementKind::exile_instead_of_graveyard);
		CHECK(parse_replacement_kind("prevent_next_damage") == ReplacementKind::prevent_next_damage);
		CHECK(parse_replacement_kind("double_tokens") == ReplacementKind::double_tokens);
		CHECK_THROWS_AS(parse_replacement_kind("bogus_rep"), std::invalid_argument);

		CHECK(parse_trigger_event(to_string(TriggerEvent::when_cast_self)) == TriggerEvent::when_cast_self);
		CHECK(parse_trigger_event(to_string(TriggerEvent::when_cast_creature)) == TriggerEvent::when_cast_creature);
		CHECK(parse_trigger_event(to_string(TriggerEvent::when_leaves_battlefield)) == TriggerEvent::when_leaves_battlefield);

		CHECK(parse_effect_kind(to_string(EffectKind::prevent_combat_damage)) == EffectKind::prevent_combat_damage);
		CHECK(parse_effect_kind(to_string(EffectKind::add_shield_counters)) == EffectKind::add_shield_counters);
		CHECK(parse_effect_kind(to_string(EffectKind::add_minus_counters)) == EffectKind::add_minus_counters);
		CHECK(parse_effect_kind(to_string(EffectKind::add_keyword_counter)) == EffectKind::add_keyword_counter);
		CHECK(parse_effect_kind(to_string(EffectKind::add_stun_counters)) == EffectKind::add_stun_counters);
		CHECK(parse_effect_kind(to_string(EffectKind::add_charge_counters)) == EffectKind::add_charge_counters);

		ManaColorFlags flags;
		CHECK(flags.empty());
		CHECK(flags.count() == 0);
		flags.add(ManaColor::red);
		flags.add(ManaColor::white);
		flags.add(ManaColor::red);
		CHECK(flags.has(ManaColor::red));
		CHECK(flags.has(ManaColor::white));
		CHECK_FALSE(flags.has(ManaColor::blue));
		CHECK(flags.count() == 2);
		flags.remove(ManaColor::red);
		CHECK_FALSE(flags.has(ManaColor::red));
		CHECK(flags.count() == 1);
		flags.clear();
		CHECK(flags.empty());

		CardDef multi_spell = make_spell("rw_spell", "RW Spell", "RW", CardType::instant, EffectKind::gain_life, 1);
		const ManaColorFlags spell_colors = card_color_flags(multi_spell);
		CHECK(spell_colors.has(ManaColor::red));
		CHECK(spell_colors.has(ManaColor::white));
		CHECK(spell_colors.count() == 2);

		ManaColorFlags prot_red;
		prot_red.add(ManaColor::red);
		CHECK(source_matches_protection(prot_red, &multi_spell));
		CHECK_FALSE(source_matches_protection(prot_red, nullptr));
		ManaColorFlags prot_blue;
		prot_blue.add(ManaColor::blue);
		CHECK_FALSE(source_matches_protection(prot_blue, &multi_spell));
	}

	SUBCASE("enters_with_plus_counters saves 0/0 creatures before SBAs and honors scoping")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef self_zero = make_creature("self_zero", "Hydra Hatchling", "G", 0, 0);
		self_zero.replacements.push_back(ReplacementDef{
			ReplacementKind::enters_with_plus_counters, 2, true, true });
		catalog.add(self_zero);

		CardDef bare_zero = make_creature("bare_zero", "Blank Construct", "G", 0, 0);
		catalog.add(bare_zero);

		CardDef ally_anthem = make_spell("ally_anthem", "Growth Banner", "1G", CardType::enchantment, EffectKind::none);
		ally_anthem.replacements.push_back(ReplacementDef{
			ReplacementKind::enters_with_plus_counters, 1, true, false });
		catalog.add(ally_anthem);

		CardDef global_anthem = make_spell("global_anthem", "Shared Banner", "1G", CardType::enchantment, EffectKind::none);
		global_anthem.replacements.push_back(ReplacementDef{
			ReplacementKind::enters_with_plus_counters, 1, false, false });
		catalog.add(global_anthem);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "ally_anthem");
		m.players[0].hand = { "self_zero" };

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);

		// Enters with 2 (self) + 1 (ally anthem) = 3 +1/+1 counters and survives SBAs.
		const Permanent* entered = nullptr;
		for (const Permanent& p : m.battlefield)
		{
			if (p.card_id == "self_zero")
			{
				entered = &p;
			}
		}
		REQUIRE(entered != nullptr);
		CHECK(entered->plus_one_counters == 3);
		CHECK(effective_power(m, *entered, catalog) == 3);
		CHECK(effective_toughness(m, *entered, catalog) == 3);

		// controller_only = true does NOT save opponent's 0/0.
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "forest");
		m.players[1].hand = { "bare_zero" };
		REQUIRE(cast_spell(m, catalog, 1, 0));
		pass_both(m, catalog);
		CHECK(std::find(m.players[1].graveyard.begin(), m.players[1].graveyard.end(), "bare_zero") != m.players[1].graveyard.end());

		// controller_only = false saves opponent's 0/0.
		add_perm(m, 0, "global_anthem");
		add_perm(m, 1, "forest");
		m.players[1].hand = { "bare_zero" };
		REQUIRE(cast_spell(m, catalog, 1, 0));
		pass_both(m, catalog);
		const Permanent* opp_zero = nullptr;
		for (const Permanent& p : m.battlefield)
		{
			if (p.controller == 1 && p.card_id == "bare_zero")
			{
				opp_zero = &p;
			}
		}
		REQUIRE(opp_zero != nullptr);
		CHECK(opp_zero->plus_one_counters == 1);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}

	SUBCASE("exile_instead_of_graveyard suppresses death triggers but keeps when_leaves_battlefield")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef leaf_martyr = make_creature("leaf_martyr", "Rift Martyr", "B", 1, 1);
		leaf_martyr.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target } } });
		leaf_martyr.triggers.push_back(TriggerDef{ TriggerEvent::when_leaves_battlefield, { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } });
		catalog.add(leaf_martyr);

		CardDef watcher = make_creature("death_watcher", "Soul Watcher", "B", 1, 1);
		watcher.triggers.push_back(TriggerDef{ TriggerEvent::when_any_creature_dies, { SpellEffect{ EffectKind::deal_damage, 3, 0, 0, EffectTarget::default_target } } });
		catalog.add(watcher);

		CardDef rip_ench = make_spell("rip_ench", "Rest Seal", "1W", CardType::enchantment, EffectKind::none);
		rip_ench.replacements.push_back(ReplacementDef{
			ReplacementKind::exile_instead_of_graveyard, 0, false, false });
		catalog.add(rip_ench);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "rip_ench");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int martyr_id = add_perm(m, 0, "leaf_martyr");
		add_perm(m, 0, "death_watcher");
		m.players[0].hand = { "destroy" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, martyr_id }));
		pass_both(m, catalog);
		// Resolve when_leaves_battlefield trigger.
		REQUIRE_FALSE(m.stack.empty());
		pass_both(m, catalog);

		CHECK(std::find(m.players[0].exile.begin(), m.players[0].exile.end(), "leaf_martyr") != m.players[0].exile.end());
		CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(), "leaf_martyr") == m.players[0].graveyard.end());
		CHECK(m.players[0].life == 22); // +2 from when_leaves_battlefield, NOT +5 from when_dies
		CHECK(m.players[1].life == 20); // when_any_creature_dies suppressed

		// Global replacement redirects opponent's death_ping to exile and suppresses its when_dies trigger.
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int opp_dp = add_perm(m, 1, "death_ping");
		m.players[0].hand = { "destroy" };
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, opp_dp }));
		pass_both(m, catalog);
		REQUIRE(m.players[1].exile.size() == 1);
		CHECK(m.players[1].exile[0] == "death_ping");
		CHECK(m.players[1].graveyard.empty());
		CHECK(m.stack.empty());
		CHECK(m.pending_triggers.empty());
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		// controller_only=true, self_only=false exiles controller permanents while opponent permanents die normally.
		CardDef ctrl_rip = make_spell("ctrl_rip", "One-Sided Seal", "1W", CardType::enchantment, EffectKind::none);
		ctrl_rip.replacements.push_back(ReplacementDef{
			ReplacementKind::exile_instead_of_graveyard, 0, true, false });
		catalog.add(ctrl_rip);

		MatchState mc;
		mc.phase = Phase::main_1;
		mc.active_player = 0;
		mc.priority_player = 0;
		add_perm(mc, 0, "ctrl_rip");
		for (int i = 0; i < 6; ++i)
		{
			add_perm(mc, 0, "swamp");
		}
		const int own_martyr = add_perm(mc, 0, "leaf_martyr");
		const int opp_death_ping = add_perm(mc, 1, "death_ping");
		mc.players[0].hand = { "destroy", "destroy" };

		REQUIRE(cast_spell(mc, catalog, 0, 0, Target{ TargetKind::permanent, own_martyr }));
		pass_both(mc, catalog);
		REQUIRE_FALSE(mc.stack.empty()); // when_leaves_battlefield only
		pass_both(mc, catalog);
		// controller_only=true, self_only=false also exiles player 0's resolved sorcery ("destroy").
		CHECK(mc.players[0].exile == std::vector<std::string>{ "leaf_martyr", "destroy" });
		CHECK(std::find(mc.players[0].graveyard.begin(), mc.players[0].graveyard.end(), "leaf_martyr") == mc.players[0].graveyard.end());
		CHECK(mc.players[0].life == 22); // +2 from when_leaves_battlefield, NOT +5 from when_dies

		REQUIRE(cast_spell(mc, catalog, 0, 0, Target{ TargetKind::permanent, opp_death_ping }));
		pass_both(mc, catalog);
		REQUIRE(mc.players[1].graveyard == std::vector<std::string>{ "death_ping" });
		CHECK(mc.players[1].exile.empty());
		REQUIRE(needs_trigger_target(mc));
		REQUIRE(choose_trigger_target(mc, catalog, 1, Target{ TargetKind::player, 0 }));
		pass_both(mc, catalog);
		CHECK(mc.players[0].life == 20); // opponent's when_dies fired normally
		err.clear();
		CHECK_MESSAGE(check_match_invariants(mc, catalog, &err), err);
	}

	SUBCASE("prevent_next_damage absorbs spell and combat damage and updates preview")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef warded_bear = make_creature("warded_bear", "Warded Bear", "1G", 2, 2);
		warded_bear.replacements.push_back(ReplacementDef{
			ReplacementKind::prevent_next_damage, 3, true, true });
		catalog.add(warded_bear);

		CardDef aura_prev = make_spell("aura_prev", "Mist Screen", "1W", CardType::enchantment, EffectKind::none);
		aura_prev.replacements.push_back(ReplacementDef{
			ReplacementKind::prevent_next_damage, 2, true, false });
		catalog.add(aura_prev);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		m.players[0].hand = { "warded_bear", "bolt", "bolt" };

		// Cast warded_bear so enter_battlefield populates perm.replacements.
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		int wb_id = 0;
		for (const Permanent& p : m.battlefield)
		{
			if (p.card_id == "warded_bear")
			{
				wb_id = p.instance_id;
			}
		}
		REQUIRE(wb_id > 0);
		REQUIRE(find_permanent(m, wb_id)->replacements.size() == 1);
		CHECK(find_permanent(m, wb_id)->replacements[0].amount == 3);

		// First Bolt (2 damage) completely prevented, 1 prevention remains.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, wb_id }));
		pass_both(m, catalog);
		CHECK(find_permanent(m, wb_id)->damage == 0);
		REQUIRE(find_permanent(m, wb_id)->replacements.size() == 1);
		CHECK(find_permanent(m, wb_id)->replacements[0].amount == 1);

		// Second Bolt (2 damage): 1 prevented, 1 marked, replacement exhausted and removed.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, wb_id }));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, wb_id) != nullptr);
		CHECK(find_permanent(m, wb_id)->damage == 1);
		CHECK(find_permanent(m, wb_id)->replacements.empty());

		// Self-only prevent_next_damage (3) is reflected in preview_combat_outcomes.
		MatchState spm;
		spm.phase = Phase::main_1;
		spm.active_player = 1;
		spm.priority_player = 1;
		add_perm(spm, 1, "forest");
		add_perm(spm, 1, "forest");
		spm.players[1].hand = { "warded_bear" };
		REQUIRE(cast_spell(spm, catalog, 1, 0));
		pass_both(spm, catalog);
		int wb_blk = 0;
		for (const Permanent& p : spm.battlefield)
		{
			if (p.card_id == "warded_bear")
			{
				wb_blk = p.instance_id;
			}
		}
		REQUIRE(wb_blk > 0);
		spm.phase = Phase::combat_attackers;
		spm.active_player = 0;
		spm.priority_player = 0;
		const int satk = add_perm(spm, 0, "bear");
		const auto self_preview = preview_combat_outcomes(
			spm, catalog, std::vector<int>{ satk }, std::vector<BlockAssignment>{ { wb_blk, satk } });
		REQUIRE(self_preview.size() == 1);
		CHECK(self_preview[0].attacker_dies);
		CHECK(self_preview[0].dead_blocker_ids.empty());
		// Execute actual combat and verify parity with preview_combat_outcomes.
		REQUIRE(declare_attackers(spm, catalog, 0, std::vector<int>{ satk }));
		pass_both(spm, catalog);
		REQUIRE(declare_blockers(spm, catalog, 1, std::vector<BlockAssignment>{ { wb_blk, satk } }));
		pass_both(spm, catalog);
		CHECK((find_permanent(spm, satk) == nullptr) == self_preview[0].attacker_dies);
		CHECK((find_permanent(spm, wb_blk) == nullptr) == !self_preview[0].dead_blocker_ids.empty());
		REQUIRE(find_permanent(spm, wb_blk) != nullptr);
		CHECK(find_permanent(spm, wb_blk)->damage == 0);
		std::string spm_err;
		CHECK_MESSAGE(check_match_invariants(spm, catalog, &spm_err), spm_err);

		// Non-self prevent_next_damage (2) prevents combat damage during resolution.
		MatchState cm;
		cm.phase = Phase::main_1;
		cm.active_player = 1;
		cm.priority_player = 1;
		const int atk = add_perm(cm, 0, "bear");
		const int blk = add_perm(cm, 1, "bear");
		cm.players[1].hand = { "aura_prev" };
		add_perm(cm, 1, "plains");
		add_perm(cm, 1, "plains");
		REQUIRE(cast_spell(cm, catalog, 1, 0));
		pass_both(cm, catalog);
		cm.phase = Phase::combat_attackers;
		cm.active_player = 0;
		cm.priority_player = 0;

		const std::vector<int> attackers{ atk };
		const std::vector<BlockAssignment> blocks{ BlockAssignment{ blk, atk } };
		REQUIRE(declare_attackers(cm, catalog, 0, attackers));
		pass_both(cm, catalog);
		REQUIRE(declare_blockers(cm, catalog, 1, blocks));
		pass_both(cm, catalog);

		CHECK(find_permanent(cm, atk) == nullptr);
		REQUIRE(find_permanent(cm, blk) != nullptr);
		CHECK(find_permanent(cm, blk)->damage == 0);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(cm, catalog, &err), err);
	}

	SUBCASE("double_tokens multiplies, scopes, stacks, and respects max_tokens_per_effect")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef make_two = make_spell("make_two", "Twin Call", "1W", CardType::sorcery, EffectKind::create_tokens, 2);
		if (make_two.effects.empty()) make_two.effects.emplace_back();
		make_two.effects[0].token_card_id = "tok_soldier";
		catalog.add(make_two);

		CardDef make_twelve = make_spell("make_twelve", "Legion Call", "1W", CardType::sorcery, EffectKind::create_tokens, 12);
		if (make_twelve.effects.empty()) make_twelve.effects.emplace_back();
		make_twelve.effects[0].token_card_id = "tok_soldier";
		catalog.add(make_twelve);

		CardDef doubler = make_spell("doubler", "Token Loom", "1W", CardType::enchantment, EffectKind::none);
		doubler.replacements.push_back(ReplacementDef{
			ReplacementKind::double_tokens, 2, true, false });
		catalog.add(doubler);

		auto count_tokens = [](const MatchState& s, int controller)
		{
			int n = 0;
			for (const Permanent& p : s.battlefield)
			{
				if (p.controller == controller && p.is_token && p.card_id == "tok_soldier")
				{
					++n;
				}
			}
			return n;
		};

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "doubler");
		m.players[0].hand = { "make_two" };
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(count_tokens(m, 0) == 4);

		// Opponent does not get doubled tokens when controller_only = true.
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "plains");
		add_perm(m, 1, "plains");
		m.players[1].hand = { "make_two" };
		REQUIRE(cast_spell(m, catalog, 1, 0));
		pass_both(m, catalog);
		CHECK(count_tokens(m, 1) == 2);

		// Two doublers stack (2 * 2 * 2 = 8).
		MatchState m2;
		m2.phase = Phase::main_1;
		m2.active_player = 0;
		m2.priority_player = 0;
		add_perm(m2, 0, "plains");
		add_perm(m2, 0, "plains");
		add_perm(m2, 0, "doubler");
		add_perm(m2, 0, "doubler");
		m2.players[0].hand = { "make_two" };
		REQUIRE(cast_spell(m2, catalog, 0, 0));
		pass_both(m2, catalog);
		CHECK(count_tokens(m2, 0) == 8);

		// 12 * 2 capped at max_tokens_per_effect (20).
		MatchState m3;
		m3.phase = Phase::main_1;
		m3.active_player = 0;
		m3.priority_player = 0;
		add_perm(m3, 0, "plains");
		add_perm(m3, 0, "plains");
		add_perm(m3, 0, "doubler");
		m3.players[0].hand = { "make_twelve" };
		REQUIRE(cast_spell(m3, catalog, 0, 0));
		pass_both(m3, catalog);
		CHECK(count_tokens(m3, 0) == max_tokens_per_effect);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m3, catalog, &err), err);
	}

	SUBCASE("prevent_combat_damage stops combat damage only and resets next turn")
	{
		CardCatalog catalog = make_test_catalog();
		catalog.add(make_spell("fog", "Fog", "G", CardType::instant, EffectKind::prevent_combat_damage));

		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "giant"); // 3/4 (blocked)
		const int unblk = add_perm(m, 0, "bear"); // 2/2 (unblocked)
		const int blk = add_perm(m, 1, "bear");  // 2/2
		add_perm(m, 1, "forest");
		add_perm(m, 0, "mountain");
		m.players[1].hand = { "fog" };
		m.players[0].hand = { "bolt" };
		m.players[0].library = { "plains", "plains" };
		m.players[1].library = { "plains", "plains" };

		const std::vector<int> attackers{ atk, unblk };
		REQUIRE(declare_attackers(m, catalog, 0, attackers));
		pass_both(m, catalog);
		const std::vector<BlockAssignment> blocks{ BlockAssignment{ blk, atk } };
		REQUIRE(declare_blockers(m, catalog, 1, blocks));
		// Seat 0 passes, Seat 1 casts Fog.
		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0));
		pass_both(m, catalog);
		REQUIRE(m.combat.prevent_combat_damage);
		while (m.phase != Phase::main_2)
		{
			pass_both(m, catalog);
		}

		CHECK(m.phase == Phase::main_2);
		CHECK(m.combat.prevent_combat_damage); // persists past clear_combat()
		CHECK(find_permanent(m, atk) != nullptr);
		CHECK(find_permanent(m, unblk) != nullptr);
		CHECK(find_permanent(m, blk) != nullptr);
		CHECK(find_permanent(m, atk)->damage == 0);
		CHECK(find_permanent(m, blk)->damage == 0);
		CHECK(m.players[1].life == 20); // verifies unblocked bear combat damage was prevented
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		// Non-combat Bolt still deals damage.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::player, 1 }));
		pass_both(m, catalog);
		CHECK(m.players[1].life == 18);

		// Advancing to next turn resets prevent_combat_damage.
		while (m.turn_number == 1)
		{
			pass_both(m, catalog);
		}
		CHECK_FALSE(m.combat.prevent_combat_damage);
	}

	SUBCASE("shield_counters absorb lethal damage, destroy, deathtouch, and grouped combat damage")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef shield_spell = make_spell("shield_spell", "Aegis Veil", "W", CardType::instant, EffectKind::add_shield_counters, 1);
		if (shield_spell.effects.empty()) shield_spell.effects.emplace_back();
		shield_spell.effects[0].target = EffectTarget::friendly_creature;
		catalog.add(shield_spell);

		CardDef ping = make_spell("ping", "Spark", "R", CardType::instant, EffectKind::deal_damage, 1);
		catalog.add(ping);

		CardDef self_shield = make_creature("self_shield", "Guard Bot", "1W", 2, 2);
		ActivatedAbilityDef ab;
		ab.label = "Shield Up";
		ab.mana_cost = parse_mana_cost("W");
		ab.effects = { SpellEffect{ EffectKind::add_shield_counters, 1, 0, 0, EffectTarget::self } };
		self_shield.activated_abilities.push_back(ab);
		catalog.add(self_shield);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int bot_id = add_perm(m, 0, "self_shield");
		m.players[0].hand = { "shield_spell", "ping", "bolt", "destroy" };

		// Grant 1 shield via spell and 1 via EffectTarget::self ability.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bot_id }));
		pass_both(m, catalog);
		REQUIRE(activate_ability(m, catalog, 0, bot_id, 0));
		pass_both(m, catalog);
		CHECK(find_permanent(m, bot_id)->shield_counters == 2);

		// Non-lethal 1 damage does NOT consume a shield counter.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bot_id }));
		pass_both(m, catalog);
		CHECK(find_permanent(m, bot_id)->damage == 1);
		CHECK(find_permanent(m, bot_id)->shield_counters == 2);

		// Lethal 2 damage (1+2 >= 2) consumes 1 shield counter and marks 0 extra damage.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bot_id }));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, bot_id) != nullptr);
		CHECK(find_permanent(m, bot_id)->damage == 1);
		CHECK(find_permanent(m, bot_id)->shield_counters == 1);

		// Destroy consumes the remaining shield counter without destroying the creature.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bot_id }));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, bot_id) != nullptr);
		CHECK(find_permanent(m, bot_id)->shield_counters == 0);

		// Deathtouch combat damage consumes 1 shield counter.
		MatchState dt;
		dt.phase = Phase::combat_attackers;
		dt.active_player = 0;
		dt.priority_player = 0;
		const int giant = add_perm(dt, 0, "giant"); // 3/4
		find_permanent(dt, giant)->shield_counters = 1;
		const int viper = add_perm(dt, 1, "viper"); // 1/1 deathtouch
		REQUIRE(declare_attackers(dt, catalog, 0, std::vector<int>{ giant }));
		pass_both(dt, catalog);
		REQUIRE(declare_blockers(dt, catalog, 1, std::vector<BlockAssignment>{ { viper, giant } }));
		pass_both(dt, catalog);
		REQUIRE(find_permanent(dt, giant) != nullptr);
		CHECK(find_permanent(dt, giant)->shield_counters == 0);
		CHECK(find_permanent(dt, giant)->damage == 0);
		CHECK(find_permanent(dt, viper) == nullptr);

		// Simultaneous combat damage from two 2/2 blockers consumes only 1 shield counter on a 4/4.
		CardDef brute = make_creature("brute4", "Brute", "4", 4, 4);
		catalog.add(brute);
		MatchState sim;
		sim.phase = Phase::combat_attackers;
		sim.active_player = 0;
		sim.priority_player = 0;
		const int br = add_perm(sim, 0, "brute4");
		find_permanent(sim, br)->shield_counters = 2;
		const int b1 = add_perm(sim, 1, "bear");
		const int b2 = add_perm(sim, 1, "bear");
		REQUIRE(declare_attackers(sim, catalog, 0, std::vector<int>{ br }));
		pass_both(sim, catalog);
		REQUIRE(declare_blockers(sim, catalog, 1, std::vector<BlockAssignment>{ { b1, br }, { b2, br } }));
		REQUIRE(order_blockers(sim, catalog, 0, br, std::vector<int>{ b1, b2 }));
		pass_both(sim, catalog);
		REQUIRE(find_permanent(sim, br) != nullptr);
		CHECK(find_permanent(sim, br)->shield_counters == 1);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(sim, catalog, &err), err);
	}

	SUBCASE("ManaColorFlags protection blocks targeting, blocking, equip, aura SBA, and damage")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef prot_rw = make_creature("prot_rw", "Prism Knight", "2", 2, 2);
		prot_rw.protection_colors.add(ManaColor::red);
		prot_rw.protection_colors.add(ManaColor::white);
		catalog.add(prot_rw);

		CardDef red_blade = make_spell("red_blade", "Ember Blade", "1R", CardType::artifact, EffectKind::none);
		red_blade.is_equipment = true;
		red_blade.equip_cost = parse_mana_cost("1");
		red_blade.grants_power = 2;
		catalog.add(red_blade);

		CardDef white_blade = make_spell("white_blade", "Dawn Blade", "1W", CardType::artifact, EffectKind::none);
		white_blade.is_equipment = true;
		white_blade.equip_cost = parse_mana_cost("1");
		white_blade.grants_power = 1;
		catalog.add(white_blade);

		CardDef white_aura = make_spell("white_aura", "Light Halo", "W", CardType::enchantment, EffectKind::none);
		white_aura.is_aura = true;
		white_aura.grants_toughness = 1;
		catalog.add(white_aura);

		CardDef white_lord = make_creature("white_lord", "Dawn Warder", "1W", 1, 1);
		StaticBuffDef prot_buff;
		prot_buff.scope = StaticBuffScope::friendly_creatures;
		prot_buff.protection_colors.add(ManaColor::white);
		white_lord.static_buffs.push_back(prot_buff);
		catalog.add(white_lord);

		CardDef red_sweep = make_spell("red_sweep", "Pyro Wave", "1R", CardType::sorcery, EffectKind::deal_damage_all, 3);
		catalog.add(red_sweep);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "island");
		add_perm(m, 0, "plains");
		const int pk = add_perm(m, 0, "prot_rw");
		const int rb = add_perm(m, 0, "red_blade");
		const int b0 = add_perm(m, 0, "bear");
		const int runner1 = add_perm(m, 1, "runner"); // red
		const int bear1 = add_perm(m, 1, "bear");     // green

		// Targeting: red Bolt blocked, blue Freeze allowed.
		CHECK_FALSE(is_valid_target(m, catalog, 0, *catalog.find("bolt"), Target{ TargetKind::permanent, pk }));
		CHECK(is_valid_target(m, catalog, 0, *catalog.find("freeze"), Target{ TargetKind::permanent, pk }));

		// Equipping: red equipment blocked on prot_rw, allowed on bear.
		CHECK_FALSE(can_activate_equip(m, catalog, 0, rb, pk));
		CHECK(can_activate_equip(m, catalog, 0, rb, b0));

		// Blocking: declare pk as attacker, then red runner blocked, green bear allowed.
		m.phase = Phase::combat_attackers;
		REQUIRE(declare_attackers(m, catalog, 0, std::vector<int>{ pk }));
		CHECK_FALSE(can_block(m, *find_permanent(m, runner1), *find_permanent(m, pk), catalog));
		CHECK(can_block(m, *find_permanent(m, bear1), *find_permanent(m, pk), catalog));
		m.combat.attackers.clear();
		m.combat.attackers_declared = false;
		m.phase = Phase::main_1;

		// Non-targeted red damage prevented on prot_rw, kills green bear.
		m.players[0].hand = { "red_sweep" };
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, pk) != nullptr);
		CHECK(find_permanent(m, pk)->damage == 0);
		CHECK(find_permanent(m, b0) == nullptr);

		// Combat damage from red attacker/blocker prevented.
		MatchState cm;
		cm.phase = Phase::combat_attackers;
		cm.active_player = 0;
		cm.priority_player = 0;
		const int red_atk = add_perm(cm, 0, "runner");
		const int pk_blk = add_perm(cm, 1, "prot_rw");
		REQUIRE(declare_attackers(cm, catalog, 0, std::vector<int>{ red_atk }));
		pass_both(cm, catalog);
		REQUIRE(declare_blockers(cm, catalog, 1, std::vector<BlockAssignment>{ { pk_blk, red_atk } }));
		pass_both(cm, catalog);
		REQUIRE(find_permanent(cm, pk_blk) != nullptr);
		CHECK(find_permanent(cm, pk_blk)->damage == 0);
		CHECK(find_permanent(cm, red_atk) == nullptr);

		// SBA detaches white equipment and drops white aura when host gains protection from white.
		MatchState sba;
		sba.phase = Phase::main_1;
		sba.active_player = 0;
		sba.priority_player = 0;
		const int host = add_perm(sba, 0, "bear");
		const int wb = add_perm(sba, 0, "white_blade");
		const int wa = add_perm(sba, 0, "white_aura");
		find_permanent(sba, wb)->attached_to = host;
		find_permanent(sba, wa)->attached_to = host;
		add_perm(sba, 0, "white_lord");
		check_state_based_actions(sba, catalog);
		REQUIRE(find_permanent(sba, wb) != nullptr);
		CHECK(find_permanent(sba, wb)->attached_to == 0);
		CHECK(find_permanent(sba, wa) == nullptr);
		CHECK(std::find(sba.players[0].graveyard.begin(), sba.players[0].graveyard.end(), "white_aura") != sba.players[0].graveyard.end());
		std::string err;
		CHECK_MESSAGE(check_match_invariants(sba, catalog, &err), err);
	}

	SUBCASE("when_cast_self, when_cast_creature, and when_leaves_battlefield")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef counter_spell = make_spell("cspell", "Negate", "1U", CardType::instant, EffectKind::counter_spell);
		catalog.add(counter_spell);

		CardDef cast_self = make_creature("cast_self", "Omen Drake", "1U", 2, 2);
		cast_self.triggers.push_back(TriggerDef{ TriggerEvent::when_cast_self, { SpellEffect{ EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target } } });
		catalog.add(cast_self);

		CardDef cast_watcher = make_creature("cast_watch", "Hearth Caller", "1G", 1, 2);
		cast_watcher.triggers.push_back(TriggerDef{ TriggerEvent::when_cast_creature, { SpellEffect{ EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target } } });
		catalog.add(cast_watcher);

		CardDef leaves_dude = make_creature("leaves_dude", "Echo Spirit", "1W", 1, 1);
		leaves_dude.triggers.push_back(TriggerDef{ TriggerEvent::when_leaves_battlefield, { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } });
		catalog.add(leaves_dude);

		catalog.add(make_spell("exile_sp", "Banish", "W", CardType::sorcery, EffectKind::exile_creature));
		catalog.add(make_spell("bounce_sp", "Unsummon", "U", CardType::instant, EffectKind::bounce_creature));
		catalog.add(make_spell("edict_sp", "Edict", "B", CardType::sorcery, EffectKind::opponent_sacrifices, 1));

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		add_perm(m, 0, "mountain");
		add_perm(m, 1, "island");
		add_perm(m, 1, "island");
		add_perm(m, 0, "cast_watch");
		m.players[0].hand = { "bolt", "cast_self" };
		m.players[0].library = { "plains", "plains" };
		m.players[1].hand = { "cspell" };

		// Noncreature Bolt does NOT trigger when_cast_creature.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::player, 1 }));
		CHECK(m.stack.size() == 1);
		pass_both(m, catalog);
		CHECK(m.players[0].library.size() == 2);

		// Casting cast_self queues BOTH when_cast_self and when_cast_creature above the spell.
		REQUIRE(cast_spell(m, catalog, 0, 0));
		REQUIRE(m.stack.size() == 3);
		const int spell_stack_id = m.stack[0].stack_id;
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		// Opponent counters the creature spell; cast triggers STILL resolve!
		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0, Target{ TargetKind::stack_item, spell_stack_id }));
		pass_both(m, catalog); // counterspell resolves
		pass_both(m, catalog); // top cast trigger resolves
		pass_both(m, catalog); // bottom cast trigger resolves
		CHECK(m.stack.empty());
		CHECK(m.players[0].life == 23);
		CHECK(m.players[0].library.size() == 1);

		// when_leaves_battlefield fires on destroy, exile, bounce, and sacrifice.
		MatchState lv;
		lv.phase = Phase::main_1;
		lv.active_player = 0;
		lv.priority_player = 0;
		for (int i = 0; i < 6; ++i) add_perm(lv, 0, "swamp");
		for (int i = 0; i < 2; ++i) add_perm(lv, 0, "plains");
		for (int i = 0; i < 2; ++i) add_perm(lv, 0, "island");
		const int d1 = add_perm(lv, 0, "leaves_dude");
		lv.players[0].hand = { "destroy", "exile_sp", "bounce_sp" };
		REQUIRE(cast_spell(lv, catalog, 0, 0, Target{ TargetKind::permanent, d1 }));
		pass_both(lv, catalog);
		pass_both(lv, catalog);
		CHECK(lv.players[0].life == 22);

		const int d2 = add_perm(lv, 0, "leaves_dude");
		REQUIRE(cast_spell(lv, catalog, 0, 0, Target{ TargetKind::permanent, d2 }));
		pass_both(lv, catalog);
		pass_both(lv, catalog);
		CHECK(lv.players[0].life == 24);

		const int d3 = add_perm(lv, 0, "leaves_dude");
		REQUIRE(cast_spell(lv, catalog, 0, 0, Target{ TargetKind::permanent, d3 }));
		pass_both(lv, catalog);
		pass_both(lv, catalog);
		CHECK(lv.players[0].life == 26);

		// Sacrifice via opponent's Edict (2 creatures so PendingSacrifice prompts choice).
		lv.active_player = 1;
		lv.priority_player = 1;
		add_perm(lv, 1, "swamp");
		lv.players[1].hand = { "edict_sp" };
		const int d4 = add_perm(lv, 0, "leaves_dude");
		(void)add_perm(lv, 0, "bear");
		REQUIRE(cast_spell(lv, catalog, 1, 0));
		pass_both(lv, catalog);
		REQUIRE(resolve_forced_sacrifice(lv, catalog, 0, d4));
		pass_both(lv, catalog);
		CHECK(lv.players[0].life == 28);
		err.clear();
		CHECK_MESSAGE(check_match_invariants(lv, catalog, &err), err);
	}

	SUBCASE("prowess queues through enqueue_triggers, honors trigger cap, and respects APNAP")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef prowess_dude = make_creature("prow_dude", "Monk", "1R", 2, 2, { Keyword::prowess });
		catalog.add(prowess_dude);

		CardDef nc_watch = make_creature("nc_watch", "Spell Watcher", "1U", 1, 2);
		nc_watch.triggers.push_back(TriggerDef{ TriggerEvent::when_cast_noncreature, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
		catalog.add(nc_watch);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		const int pd = add_perm(m, 0, "prow_dude");
		add_perm(m, 0, "nc_watch");
		m.players[0].hand = { "heal", "heal" };

		// Casting noncreature queues prowess + when_cast_noncreature on stack (not immediate buff).
		REQUIRE(cast_spell(m, catalog, 0, 0));
		REQUIRE(m.stack.size() == 3);
		CHECK(m.triggers_queued_this_turn == 2);
		CHECK(effective_power(m, *find_permanent(m, pd), catalog) == 2);
		bool saw_prowess_item = false;
		for (const StackItem& si : m.stack)
		{
			if (si.kind == StackItemKind::triggered_ability && si.source_permanent_id == pd)
			{
				saw_prowess_item = true;
			}
		}
		CHECK(saw_prowess_item);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		pass_both(m, catalog);
		pass_both(m, catalog);
		pass_both(m, catalog);
		CHECK(effective_power(m, *find_permanent(m, pd), catalog) == 3);
		CHECK(effective_toughness(m, *find_permanent(m, pd), catalog) == 3);

		// At max_triggers_per_turn, prowess no longer queues.
		m.triggers_queued_this_turn = max_triggers_per_turn;
		REQUIRE(cast_spell(m, catalog, 0, 0));
		CHECK(m.stack.size() == 1);
		pass_both(m, catalog);
		CHECK(effective_power(m, *find_permanent(m, pd), catalog) == 3);

		// APNAP order check: active player's trigger resolves second (pushed first), non-active first.
		MatchState ap;
		ap.phase = Phase::main_1;
		ap.active_player = 0;
		ap.priority_player = 0;
		ap.config.overrides.sides[0].emblems.push_back(EmblemDef{
			"emb_0", "Active Emblem", {},
			{ TriggerDef{ TriggerEvent::when_any_creature_dies, { SpellEffect{ EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target } } } } });
		ap.config.overrides.sides[1].emblems.push_back(EmblemDef{
			"emb_1", "NonActive Emblem", {},
			{ TriggerDef{ TriggerEvent::when_any_creature_dies, { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } } } });
		add_perm(ap, 0, "swamp");
		add_perm(ap, 0, "swamp");
		add_perm(ap, 0, "swamp");
		const int victim = add_perm(ap, 1, "bear");
		ap.players[0].hand = { "destroy" };
		REQUIRE(cast_spell(ap, catalog, 0, 0, Target{ TargetKind::permanent, victim }));
		pass_both(ap, catalog);
		REQUIRE(ap.stack.size() == 2);
		CHECK(ap.stack[0].controller == 0); // active player on bottom
		CHECK(ap.stack[1].controller == 1); // non-active player on top (resolves first)
		err.clear();
		CHECK_MESSAGE(check_match_invariants(ap, catalog, &err), err);
		pass_both(ap, catalog); // player 1 gains 2 -> 22
		CHECK(ap.players[1].life == 22);
		pass_both(ap, catalog); // player 0 drains 1 -> p1 21, p0 21
		CHECK(ap.players[1].life == 21);
		CHECK(ap.players[0].life == 21);

		// Symmetric APNAP check with active_player == 1: player 1 on bottom, player 0 on top (resolves first).
		MatchState ap2;
		ap2.phase = Phase::main_1;
		ap2.active_player = 1;
		ap2.priority_player = 1;
		ap2.config.overrides.sides[0].emblems.push_back(EmblemDef{
			"emb_0", "NonActive Emblem", {},
			{ TriggerDef{ TriggerEvent::when_any_creature_dies, { SpellEffect{ EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target } } } } });
		ap2.config.overrides.sides[1].emblems.push_back(EmblemDef{
			"emb_1", "Active Emblem", {},
			{ TriggerDef{ TriggerEvent::when_any_creature_dies, { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } } } });
		add_perm(ap2, 1, "swamp");
		add_perm(ap2, 1, "swamp");
		add_perm(ap2, 1, "swamp");
		const int victim2 = add_perm(ap2, 0, "bear");
		ap2.players[1].hand = { "destroy" };
		REQUIRE(cast_spell(ap2, catalog, 1, 0, Target{ TargetKind::permanent, victim2 }));
		pass_both(ap2, catalog);
		REQUIRE(ap2.stack.size() == 2);
		CHECK(ap2.stack[0].controller == 1); // active player on bottom
		CHECK(ap2.stack[1].controller == 0); // non-active player on top (resolves first)
		pass_both(ap2, catalog); // player 0 drains 1 -> p0 21, p1 19
		CHECK(ap2.players[0].life == 21);
		CHECK(ap2.players[1].life == 19);
		pass_both(ap2, catalog); // player 1 gains 2 -> p1 21
		CHECK(ap2.players[1].life == 21);
	}
}

TEST_CASE("wave1c: minus-one counters, 704.5q annihilation, keyword counters, stun counters, and charge counters")
{
	CardCatalog catalog = make_test_catalog();
	CardDef wither_sp = make_spell("wither_sp", "Blight Mark", "B", CardType::instant, EffectKind::add_minus_counters, 1);
	catalog.add(wither_sp);
	CardDef wither_two = make_spell("wither_two", "Double Blight", "1B", CardType::instant, EffectKind::add_minus_counters, 2);
	catalog.add(wither_two);

	CardDef kw_spell = make_spell("kw_spell", "Wing Rune", "U", CardType::instant, EffectKind::add_keyword_counter);
	kw_spell.effects[0].grants_keywords.add(Keyword::flying);
	catalog.add(kw_spell);

	CardDef stun_spell = make_spell("stun_spell", "Frost Lock", "U", CardType::instant, EffectKind::add_stun_counters, 2);
	catalog.add(stun_spell);

	CardDef charge_spell = make_spell("charge_spell", "Fuel Cell", "1", CardType::instant, EffectKind::add_charge_counters, 2);
	catalog.add(charge_spell);

	CardDef battery = make_spell("battery", "Arc Reactor", "2", CardType::artifact, EffectKind::none);
	ActivatedAbilityDef charge_ab;
	charge_ab.label = "Discharge";
	charge_ab.charge_cost = 2;
	charge_ab.effects = { SpellEffect{ EffectKind::deal_damage, 3, 0, 0, EffectTarget::any } };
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
		m.players[0].hand = { "wither_sp" };
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, b1 }));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, b1) != nullptr);
		CHECK(find_permanent(m, b1)->plus_one_counters == 2);
		CHECK(find_permanent(m, b1)->minus_one_counters == 0);
		CHECK(effective_power(m, *find_permanent(m, b1), catalog) == 4);

		// Equal 2/2 annihilate to 0/0.
		m.players[0].hand = { "wither_two" };
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, b1 }));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, b1) != nullptr);
		CHECK(find_permanent(m, b1)->plus_one_counters == 0);
		CHECK(find_permanent(m, b1)->minus_one_counters == 0);

		// -1/-1 killing a 2/2 via toughness <= 0.
		m.players[0].hand = { "wither_two" };
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, b1 }));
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
		m.players[0].library = { "plains", "plains" };
		m.players[1].library = { "plains", "plains" };
		add_perm(m, 0, "island");
		const int bear0 = add_perm(m, 0, "bear");
		const int bear1 = add_perm(m, 1, "bear");
		m.players[0].hand = { "kw_spell" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bear0 }));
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
		m.players[0].hand = { "stun_spell" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, tapped_bear }));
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
		m.players[0].hand = { "charge_spell" };

		CHECK_FALSE(can_activate_ability(m, catalog, 0, bat, 0));
		REQUIRE(is_valid_effect_target(m, catalog, 0, charge_spell.effects.front(), Target{ TargetKind::permanent, bat }));
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bat }));
		pass_both(m, catalog);
		CHECK(find_permanent(m, bat)->charge_counters == 2);
		CHECK(can_activate_ability(m, catalog, 0, bat, 0));

		REQUIRE(activate_ability(m, catalog, 0, bat, 0, Target{ TargetKind::player, 1 }));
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
		emb0.triggers.push_back(TriggerDef{ TriggerEvent::at_upkeep, { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } });
		ov.sides[0].emblems.push_back(emb0);

		ov.sides[1].starting_life = 12;
		ov.sides[1].starting_hand_size = 3;
		ov.sides[1].emblems.push_back(EmblemDef{
			"opp_crest", "Seat1 Crest", {},
			{ TriggerDef{ TriggerEvent::at_upkeep, { SpellEffect{ EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target } } } } });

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
		CHECK_THROWS_AS(create_match_with_mulligan(deck, deck, 1ULL, 0, 4, 4, {}, bad_life), std::invalid_argument);
		MatchRuleOverrides bad_hand;
		bad_hand.sides[1].starting_hand_size = -1;
		CHECK_THROWS_AS(create_match_with_mulligan(deck, deck, 1ULL, 0, 4, 4, {}, bad_hand), std::invalid_argument);
	}
}

TEST_CASE("wave1c: SandboxConfig and create_sandbox_match with Goldfish AI")
{
	CardCatalog catalog = make_test_catalog();
	CardDef nonbasic = make_land("guild_hall", "Guild Hall", ManaColor::white);
	nonbasic.produces_colors = { ManaColor::white, ManaColor::blue };
	catalog.add(nonbasic);

	const std::vector<std::string> deck0 = {
		"mountain", "mountain", "mountain", "mountain", "mountain",
		"runner", "runner", "runner", "bear", "bear",
		"bolt", "bolt", "bolt", "bolt", "bolt",
		"guild_hall", "guild_hall", "forest", "forest", "forest",
	};
	const std::vector<std::string> deck1 = {
		"plains", "plains", "mountain", "mountain", "forest",
		"bear", "bear", "giant", "giant", "bolt",
		"bolt", "bolt", "runner", "runner", "plains",
		"mountain", "forest", "plains", "mountain", "forest",
	};

	SUBCASE("custom life, hand size, starting lands, starting player, and validation")
	{
		SandboxConfig cfg;
		cfg.deck_0 = { "guild_hall", "guild_hall", "plains", "bear", "bear", "bear", "bear", "bear" };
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
			if (p.controller == 0) { ++p0_lands; if (p.card_id == "plains") ++p0_plains; }
			if (p.controller == 1) { ++p1_lands; }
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

	SUBCASE("goldfish_ai keeps mulligans, casts nothing, declares 0 attackers/blockers, and passes cleanly")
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
				actor = (!m.players[0].mulligan_kept || m.players[0].bottom_cards_needed > 0) ? 0 : 1;
			}
			else if (const std::optional<int> cp = m.pending_choice_player(); cp.has_value())
			{
				actor = *cp;
			}
			else if (needs_attacker_declaration(m) || needs_blocker_order(m) || needs_cleanup_discard(m))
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

		// Deterministic direct check ensuring Goldfish explicitly declares 0 attackers and 0 blockers even if P0 bolted the bear early.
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
			REQUIRE(declare_attackers(gb, catalog, 0, std::array<int, 1>{ p0_atk }));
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

TEST_CASE("wave1c: PuzzleSpec v4.0 setup (survive, starting_active_player, counters, exile, starting_stack)")
{
	CHECK(parse_puzzle_goal(to_string(PuzzleGoal::lethal)) == PuzzleGoal::lethal);
	CHECK(parse_puzzle_goal(to_string(PuzzleGoal::survive)) == PuzzleGoal::survive);
	CHECK_THROWS_AS(parse_puzzle_goal("unknown_goal"), std::invalid_argument);

	CardCatalog catalog = make_test_catalog();
	CardDef warded = make_creature("puz_warded", "Warded Guard", "1W", 2, 2);
	warded.replacements.push_back(ReplacementDef{
		ReplacementKind::prevent_next_damage, 2, true, true });
	catalog.add(warded);

	CardDef saga = make_spell("puz_saga", "Chronicle", "1W", CardType::enchantment, EffectKind::none);
	saga.saga_chapters.push_back(SagaChapterDef{ 1, "I", { SpellEffect{ EffectKind::gain_life, 1 } } });
	saga.saga_chapters.push_back(SagaChapterDef{ 2, "II", { SpellEffect{ EffectKind::draw_cards, 1 } } });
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
	spec.player.exile = { "bolt" };
	spec.player.library = { "plains", "plains" };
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
	spec.opponent.exile = { "bear" };
	spec.opponent.library = { "forest", "forest" };
	spec.starting_stack.push_back(PuzzleStackItemSpec{
		"bolt", 1, Target{ TargetKind::player, 0 }, {}, 0, -1, true });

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
	CHECK(m.players[0].exile == std::vector<std::string>{ "bolt" });
	CHECK(m.players[1].exile == std::vector<std::string>{ "bear" });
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
	if (pure_ab.effects.empty()) pure_ab.effects.emplace_back();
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
	mixed_ab.effects = { add_two, heal_one };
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
	CardDef saga = make_spell("surv_saga", "Watchful Saga", "1W", CardType::enchantment, EffectKind::none);
	saga.saga_chapters.push_back(SagaChapterDef{ 1, "I", { SpellEffect{ EffectKind::gain_life, 1 } } });
	saga.saga_chapters.push_back(SagaChapterDef{ 2, "II", { SpellEffect{ EffectKind::draw_cards, 1 } } });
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

TEST_CASE("wave11b: survive_turn_limit guards opponent empty library and stays 0 for lethal puzzles (F567)")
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
	for (int step = 0; step < 32 && !match_over(opp_empty) && opp_empty.turn_number <= opp_empty_spec.turn_limit; ++step)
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
	for (int step = 0; step < 32 && !match_over(lethal_match) && lethal_match.turn_number <= lethal_spec.turn_limit; ++step)
	{
		REQUIRE(pass_priority(lethal_match, catalog, lethal_match.priority_player));
	}
	CHECK(match_over(lethal_match));
	CHECK(lethal_match.winner == 0);
	CHECK(lethal_match.players[1].lost_by_empty_draw);
}

TEST_CASE("wave1c: multi-seed PendingChoice exclusivity soak across v4.0 mechanics")
{
	static_assert(std::is_same_v<std::variant_alternative_t<0, PendingChoice>, PendingScry>);
	static_assert(std::is_same_v<std::variant_alternative_t<1, PendingChoice>, PendingDiscard>);
	static_assert(std::is_same_v<std::variant_alternative_t<2, PendingChoice>, PendingSacrifice>);
	static_assert(std::is_same_v<std::variant_alternative_t<3, PendingChoice>, PendingLandFetch>);
	static_assert(std::is_same_v<std::variant_alternative_t<4, PendingChoice>, PendingTriggerTarget>);
	static_assert(std::variant_size_v<PendingChoice> == 5);

	auto count_active_pending_choices = [](const MatchState& s) noexcept -> int
	{
		return (needs_scry_choice(s) ? 1 : 0) +
			(needs_forced_discard(s) ? 1 : 0) +
			(needs_forced_sacrifice(s) ? 1 : 0) +
			(needs_land_fetch(s) ? 1 : 0) +
			(needs_trigger_target(s) ? 1 : 0);
	};

	CardCatalog catalog = make_test_catalog();
	CardDef shield_c = make_creature("v4_shield", "Aegis Monk", "1W", 2, 2, { Keyword::prowess });
	shield_c.protection_colors.add(ManaColor::red);
	shield_c.triggers.push_back(TriggerDef{ TriggerEvent::when_leaves_battlefield, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
	catalog.add(shield_c);

	CardDef zero_hydra = make_creature("v4_hydra", "Seed Hydra", "G", 0, 0);
	zero_hydra.replacements.push_back(ReplacementDef{
		ReplacementKind::enters_with_plus_counters, 2, true, true });
	zero_hydra.triggers.push_back(TriggerDef{ TriggerEvent::when_cast_self, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } });
	catalog.add(zero_hydra);

	CardDef warded_cat = make_creature("v4_cat", "Prism Cat", "1G", 1, 2);
	warded_cat.replacements.push_back(ReplacementDef{
		ReplacementKind::prevent_next_damage, 2, true, true });
	warded_cat.triggers.push_back(TriggerDef{ TriggerEvent::when_cast_creature, { SpellEffect{ EffectKind::add_charge_counters, 1, 0, 0, EffectTarget::self } } });
	catalog.add(warded_cat);

	CardDef exiler = make_creature("v4_exiler", "Void Stalker", "1B", 2, 1);
	exiler.replacements.push_back(ReplacementDef{
		ReplacementKind::exile_instead_of_graveyard, 0, true, true });
	catalog.add(exiler);

	CardDef shield_sp = make_spell("v4_shield_sp", "Ward Burst", "W", CardType::instant, EffectKind::add_shield_counters, 1);
	if (shield_sp.effects.empty()) shield_sp.effects.emplace_back();
	shield_sp.effects[0].target = EffectTarget::friendly_creature;
	catalog.add(shield_sp);

	CardDef minus_sp = make_spell("v4_minus_sp", "Wither Drop", "B", CardType::instant, EffectKind::add_minus_counters, 1);
	catalog.add(minus_sp);

	CardDef stun_sp = make_spell("v4_stun_sp", "Chill Pulse", "U", CardType::instant, EffectKind::add_stun_counters, 1);
	catalog.add(stun_sp);

	CardDef kw_sp = make_spell("v4_kw_sp", "Feather Mark", "W", CardType::instant, EffectKind::add_keyword_counter);
	kw_sp.effects[0].grants_keywords.add(Keyword::flying);
	catalog.add(kw_sp);

	CardDef fog_sp = make_spell("v4_fog", "Dense Fog", "G", CardType::instant, EffectKind::prevent_combat_damage);
	catalog.add(fog_sp);

	CardDef edict_sp = make_spell("v4_edict", "Hex Edict", "1B", CardType::sorcery, EffectKind::opponent_sacrifices, 1);
	catalog.add(edict_sp);

	CardDef scry_sp = make_spell("v4_scry", "Peek", "U", CardType::sorcery, EffectKind::scry, 1);
	catalog.add(scry_sp);

	CardDef rot_sp = make_spell("v4_rot", "Shred", "1B", CardType::sorcery, EffectKind::discard_opponent, 1);
	catalog.add(rot_sp);

	CardDef ramp_sp = make_spell("v4_ramp", "Scout Land", "1G", CardType::sorcery, EffectKind::fetch_basic_land, 1);
	catalog.add(ramp_sp);

	const std::vector<std::string> deck = {
		"plains", "plains", "plains", "island", "island", "island",
		"swamp", "swamp", "swamp", "mountain", "mountain", "forest", "forest", "forest",
		"v4_shield", "v4_shield", "v4_hydra", "v4_hydra",
		"v4_cat", "v4_cat", "v4_exiler", "v4_exiler",
		"v4_shield_sp", "v4_shield_sp", "v4_minus_sp", "v4_minus_sp",
		"v4_stun_sp", "v4_stun_sp", "v4_kw_sp", "v4_fog",
		"v4_edict", "v4_edict", "v4_scry", "v4_rot", "v4_ramp",
		"bolt", "destroy", "bear", "bear", "runner",
	};

	ModifierFlags mods;
	mods.add(ModifierFlag::turbo_mana);
	mods.add(ModifierFlag::emblem_power);
	MatchRuleOverrides ov;
	ov.sides[0].emblems.push_back(EmblemDef{
		"soak_emb", "Soak Emblem", {},
		{ TriggerDef{ TriggerEvent::at_upkeep, { SpellEffect{ EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target } } } } });

	int observed_boundaries = 0;
	for (std::uint64_t seed = 1; seed <= 8; ++seed)
	{
		MatchState m = create_match_with_mulligan(deck, deck, 9000ULL + seed * 53ULL, static_cast<int>(seed % 2), 4, 4, mods, ov);
		int steps = 0;
		while (!match_over(m) && steps < 500)
		{
			const int active_choices = count_active_pending_choices(m);
			CHECK(active_choices <= 1);
			if (active_choices == 1)
			{
				++observed_boundaries;
			}
			std::string err;
			REQUIRE_MESSAGE(check_match_invariants(m, catalog, &err), err);

			int actor = m.priority_player;
			if (m.phase == Phase::mulligan)
			{
				actor = (!m.players[0].mulligan_kept || m.players[0].bottom_cards_needed > 0) ? 0 : 1;
			}
			else if (const std::optional<int> cp = m.pending_choice_player(); cp.has_value())
			{
				actor = *cp;
			}
			else if (needs_attacker_declaration(m) || needs_blocker_order(m) || needs_cleanup_discard(m))
			{
				actor = m.active_player;
			}
			else if (needs_blocker_declaration(m))
			{
				actor = 1 - m.active_player;
			}
			REQUIRE(step_ai(m, catalog, actor, nullptr, AiDifficulty::veteran));
			++steps;
		}
		CHECK(count_active_pending_choices(m) <= 1);
	}
	CHECK(observed_boundaries > 0);
}

TEST_CASE("wave1c: exile_instead_of_graveyard self_only")
{
	CardCatalog catalog = make_test_catalog();
	CardDef self_exiler = make_creature("self_exiler", "Rift Martyr", "B", 1, 1);
	self_exiler.replacements.push_back(ReplacementDef{
		ReplacementKind::exile_instead_of_graveyard, 0, true, true });
	self_exiler.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target } } });
	self_exiler.triggers.push_back(TriggerDef{ TriggerEvent::when_leaves_battlefield, { SpellEffect{ EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target } } });
	catalog.add(self_exiler);

	CardDef watcher = make_creature("death_watcher", "Soul Watcher", "B", 1, 1);
	watcher.triggers.push_back(TriggerDef{ TriggerEvent::when_any_creature_dies, { SpellEffect{ EffectKind::deal_damage, 3, 0, 0, EffectTarget::default_target } } });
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
	m.players[0].hand = { "self_exiler", "destroy", "destroy" };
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
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, bystander_id }));
	pass_both(m, catalog);
	REQUIRE(needs_trigger_target(m)); // death_watcher targets any via deal_damage
	REQUIRE(choose_trigger_target(m, catalog, 0, Target{ TargetKind::player, 1 }));
	REQUIRE_FALSE(m.stack.empty());
	pass_both(m, catalog);
	CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(), "bear") != m.players[0].graveyard.end());
	CHECK(m.players[0].exile.empty());
	CHECK(m.players[1].life == 17);

	REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, exiler_id }));
	pass_both(m, catalog);
	REQUIRE_FALSE(m.stack.empty());
	pass_both(m, catalog);

	REQUIRE(m.players[0].exile.size() == 1);
	CHECK(m.players[0].exile[0] == "self_exiler");
	CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(), "self_exiler") == m.players[0].graveyard.end());
	CHECK(m.players[0].life == 22);
	CHECK(m.players[1].life == 17);
	std::string err;
	CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
}

TEST_CASE("w6a: orphaned PendingSacrifice is rejected by invariants and cleared with after_effects (F0004)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef toughness_lord = make_creature("f0004_lord", "Bastion Warden", "1W", 2, 2);
	toughness_lord.static_buffs.push_back(StaticBuffDef{
		StaticBuffScope::other_friendly_creatures, "", 0, 1 });
	catalog.add(toughness_lord);

	CardDef edict_heal = make_spell(
		"f0004_edict_heal", "Cull and Mend", "1B", CardType::sorcery, EffectKind::none);
	edict_heal.effects = {
		SpellEffect{ EffectKind::opponent_sacrifices, 2 },
		SpellEffect{ EffectKind::gain_life, 3 },
	};
	catalog.add(edict_heal);

	// Part 1: crafted unsatisfiable PendingSacrifice (only non-creature land) is rejected.
	MatchState orphaned;
	orphaned.phase = Phase::main_1;
	orphaned.active_player = 0;
	orphaned.priority_player = 0;
	const int opp_land_id = add_perm(orphaned, 1, "plains");
	orphaned.set_pending_choice(PendingSacrifice{ 1, 1 });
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
	m.players[0].hand = { "f0004_edict_heal" };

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

	CardDef blast_scry = make_spell(
		"f0040_blast_scry", "Pyre Peek", "R", CardType::instant, EffectKind::none);
	blast_scry.effects = {
		SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any },
		SpellEffect{ EffectKind::scry, 1 },
	};
	catalog.add(blast_scry);

	CardDef sweep_edict = make_spell(
		"f0040_sweep_edict", "Scorch Edict", "2RB", CardType::sorcery, EffectKind::none);
	sweep_edict.effects = {
		SpellEffect{ EffectKind::deal_damage_all, 2 },
		SpellEffect{ EffectKind::opponent_sacrifices, 1 },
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
		SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any },
		SpellEffect{ EffectKind::scry, 1 },
	};
	ab_relic.activated_abilities.push_back(ab);
	catalog.add(ab_relic);

	CardDef trig_mage = make_creature("f0040_trig_mage", "Ember Seer", "1R", 1, 1);
	TriggerDef trig;
	trig.event = TriggerEvent::when_enters;
	trig.effects = {
		SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any },
		SpellEffect{ EffectKind::scry, 1 },
	};
	trig_mage.triggers.push_back(trig);
	catalog.add(trig_mage);

	// 1) Spell path: [deal_damage(2), scry(1)] defers lethal SBA & death trigger until scry resolves.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = { "plains", "island" };
		m.players[1].library = { "mountain" };
		add_perm(m, 0, "mountain");
		const int victim_id = add_perm(m, 1, "death_draw");
		m.players[0].hand = { "f0040_blast_scry" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, victim_id }));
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
		m.players[0].hand = { "f0040_sweep_edict" };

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
		m.players[0].library = { "plains", "island" };
		const int wand_id = add_perm(m, 0, "f0040_ab_relic");
		const int victim_id = add_perm(m, 1, "bear");

		REQUIRE(activate_ability(m, catalog, 0, wand_id, 0, Target{ TargetKind::permanent, victim_id }));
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
		m.players[0].library = { "plains", "island" };
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		const int victim_id = add_perm(m, 1, "bear");
		m.players[0].hand = { "f0040_trig_mage" };

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		REQUIRE(needs_trigger_target(m));
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{ TargetKind::permanent, victim_id }));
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

TEST_CASE("w6a: AI mulligan does not softlock at opening hand sizes 0, 1, or 2 (F0104)")
{
	CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> zero_land_deck(20, "bear");

	for (const int hand_size : { 0, 1, 2 })
	{
		MatchRuleOverrides ov;
		ov.sides[0].starting_hand_size = hand_size;
		ov.sides[1].starting_hand_size = 7;

		MatchState m = create_match_with_mulligan(
			zero_land_deck, zero_land_deck, 4104ULL + static_cast<std::uint64_t>(hand_size),
			0, default_max_creature_slots, default_max_support_slots, ModifierFlags{}, ov);

		if (hand_size == 0)
		{
			CHECK_FALSE(can_mulligan(m, 0));
		}
		else
		{
			CHECK(can_mulligan(m, 0));
		}

		for (int step = 0; step < 5 && m.phase == Phase::mulligan && !m.players[0].mulligan_kept; ++step)
		{
			REQUIRE(step_ai(m, catalog, 0, nullptr, AiDifficulty::veteran));
		}
		CHECK(m.players[0].mulligan_kept);
		CHECK(m.players[0].mulligans_taken <= hand_size);
		CHECK_FALSE(can_mulligan(m, 0));
	}
}

TEST_CASE("w6a: compute_open_mana preserves per-color ability indices and order-independent colorless (F0128)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef prism;
	prism.id = "f0128_prism";
	prism.name = "Five-Color Prism";
	prism.cost = parse_mana_cost("1");
	prism.type = CardType::artifact;
	const std::array<ManaColor, mana_color_count> all_colors = {
		ManaColor::white, ManaColor::blue, ManaColor::black, ManaColor::red, ManaColor::green
	};
	for (const ManaColor mc : all_colors)
	{
		ActivatedAbilityDef ab;
		ab.label = "Add 1";
		ab.tap = true;
		ab.sacrifice_self = true;
		ab.effects = { SpellEffect{ EffectKind::add_mana, 1 } };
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
		blue_ab.effects = { SpellEffect{ EffectKind::add_mana, 1 } };
		blue_ab.effects[0].mana_color = ManaColor::blue;
		ActivatedAbilityDef cl_ab;
		cl_ab.label = "Add 1";
		cl_ab.tap = true;
		cl_ab.effects = { SpellEffect{ EffectKind::add_mana, 1 } };
		if (colored_first)
		{
			rock.activated_abilities = { blue_ab, cl_ab };
		}
		else
		{
			rock.activated_abilities = { cl_ab, blue_ab };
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
	for (const bool colored_first : { true, false })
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
		CHECK(*prod.color_ability_indices[color_index(ManaColor::blue)] == (colored_first ? std::size_t{ 0 } : std::size_t{ 1 }));
		CHECK(*prod.colorless_ability_index == (colored_first ? std::size_t{ 1 } : std::size_t{ 0 }));
	}
}

TEST_CASE("w6a: has_any_legal_priority_action accounts for non-land mana producers (F0022)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef dork = make_creature("f0022_dork", "Petal Dork", "G", 0, 1);
	ActivatedAbilityDef tap_r;
	tap_r.label = "Add R";
	tap_r.tap = true;
	tap_r.effects = { SpellEffect{ EffectKind::add_mana, 1 } };
	tap_r.effects[0].mana_color = ManaColor::red;
	dork.activated_abilities.push_back(tap_r);
	catalog.add(dork);

	CardDef prism;
	prism.id = "f0022_prism";
	prism.name = "Mana Bauble";
	prism.cost = parse_mana_cost("1");
	prism.type = CardType::artifact;
	for (const ManaColor mc : { ManaColor::white, ManaColor::red })
	{
		ActivatedAbilityDef ab;
		ab.label = "Add 1";
		ab.tap = true;
		ab.sacrifice_self = true;
		ab.effects = { SpellEffect{ EffectKind::add_mana, 1 } };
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
		m.players[0].hand = { "bolt" };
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
		m.players[0].hand = { "bolt" };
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
		m.players[0].hand = { "knight" }; // cost 1R
		CHECK_FALSE(has_any_legal_priority_action(m, catalog, 0));
		m.players[0].hand = { "bolt" }; // cost R
		CHECK(has_any_legal_priority_action(m, catalog, 0));
		CHECK_FALSE(should_auto_pass(m, catalog, 0, false));
	}
}

TEST_CASE("w6a: sacrifice_creature cost allows casting creature and token spells on full board (F0041)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef ash_fiend = make_creature("f0041_ash", "Cinder Fiend", "1B", 4, 3);
	ash_fiend.additional_cost = AdditionalCostDef{ AdditionalCostKind::sacrifice_creature, 1 };
	catalog.add(ash_fiend);

	CardDef sac_muster = make_spell("f0041_muster", "Grim Muster", "1W", CardType::sorcery, EffectKind::create_tokens, 2);
	if (sac_muster.effects.empty()) sac_muster.effects.emplace_back();
	sac_muster.effects[0].token_card_id = "tok_soldier";
	sac_muster.additional_cost = AdditionalCostDef{ AdditionalCostKind::sacrifice_creature, 1 };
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
		m.players[0].hand = { "f0041_ash" };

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
		m.players[0].hand = { "f0041_muster" };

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
		m.players[0].hand = { "f0041_ash" };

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

	CardDef x_clone = make_spell(
		"f0048_x_clone", "Echo Split", "U", CardType::sorcery, EffectKind::create_token_copy, 0);
	x_clone.has_x_cost = true;
	if (x_clone.effects.empty()) x_clone.effects.emplace_back();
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
	m.players[0].hand = { "f0048_x_clone", "f0048_x_clone" };

	CastOptions zero_opts;
	zero_opts.target = Target{ TargetKind::permanent, bear_id };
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
	two_opts.target = Target{ TargetKind::permanent, bear_id };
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

TEST_CASE("w6a: create_tokens and create_token_copy initialize Saga lore counter and Chapter I (F0049)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef tok_saga = make_spell("f0049_tok_saga", "Saga Echo", "", CardType::enchantment, EffectKind::none);
	tok_saga.is_token = true;
	tok_saga.saga_chapters.push_back(SagaChapterDef{ 1, "I", { SpellEffect{ EffectKind::gain_life, 2 } } });
	tok_saga.saga_chapters.push_back(SagaChapterDef{ 2, "II", { SpellEffect{ EffectKind::draw_cards, 1 } } });
	catalog.add(tok_saga);

	CardDef summon_saga = make_spell("f0049_summon", "Conjure Saga", "1W", CardType::sorcery, EffectKind::create_tokens, 1);
	if (summon_saga.effects.empty()) summon_saga.effects.emplace_back();
	summon_saga.effects[0].token_card_id = "f0049_tok_saga";
	catalog.add(summon_saga);

	CardDef one_ch_saga = make_spell("f0049_one_ch", "Brief Ode", "W", CardType::enchantment, EffectKind::none);
	one_ch_saga.saga_chapters.push_back(SagaChapterDef{ 1, "I", { SpellEffect{ EffectKind::gain_life, 3 } } });
	catalog.add(one_ch_saga);

	CardDef clone_perm = make_spell("f0049_clone", "Mirror Saga", "1U", CardType::sorcery, EffectKind::create_token_copy, 1);
	if (clone_perm.effects.empty()) clone_perm.effects.emplace_back();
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
		m.players[0].hand = { "f0049_summon" };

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

	// create_token_copy targeting a 1-chapter Saga sets lore=1, final queued, and triggers Chapter I.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		const int orig_id = add_perm(m, 0, "f0049_one_ch");
		find_permanent(m, orig_id)->saga_lore_counters = 1;
		m.players[0].hand = { "f0049_clone" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, orig_id }));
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

TEST_CASE("w6a: AI blocker beam breaks ties deterministically independent of battlefield order (F0136)")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("f0136_brut", "Heavy Golem", "4G", 5, 5));
	// 3/1 and 1/4 have identical creature_value (11).
	catalog.add(make_creature("f0136_glass", "Glass Striker", "1R", 3, 1));
	catalog.add(make_creature("f0136_wall", "Calm Tortoise", "1U", 1, 4));

	auto run_block_decision = [&](bool reverse_order) -> std::vector<BlockAssignment>
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 5;

		const int atk_a = add_perm(m, 0, "f0136_brut");
		const int atk_b = add_perm(m, 0, "f0136_brut");
		add_perm(m, 1, "f0136_glass");
		add_perm(m, 1, "f0136_wall");
		add_perm(m, 1, "f0136_glass");
		add_perm(m, 1, "f0136_wall");

		if (reverse_order)
		{
			std::reverse(m.battlefield.begin(), m.battlefield.end());
		}
		const std::array<int, 2> atks = { atk_a, atk_b };
		REQUIRE(declare_attackers(m, catalog, 0, atks));
		REQUIRE(m.phase == Phase::combat_attackers);
		pass_both(m, catalog);
		REQUIRE(needs_blocker_declaration(m));
		REQUIRE(step_ai(m, catalog, 1, nullptr, AiDifficulty::master));
		return m.combat.blocks;
	};

	const std::vector<BlockAssignment> blocks_fwd = run_block_decision(false);
	const std::vector<BlockAssignment> blocks_rev = run_block_decision(true);
	REQUIRE_FALSE(blocks_fwd.empty());
	REQUIRE(blocks_fwd.size() == blocks_rev.size());
	for (std::size_t i = 0; i < blocks_fwd.size(); ++i)
	{
		CHECK(blocks_fwd[i].attacker_id == blocks_rev[i].attacker_id);
		CHECK(blocks_fwd[i].blocker_id == blocks_rev[i].blocker_id);
	}
}

TEST_CASE("w6a: AI does not cast prevent_combat_damage during Phase::combat_damage (F0080)")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_spell("f0080_fog", "Canopy Haze", "G", CardType::instant, EffectKind::prevent_combat_damage));
	catalog.add(make_creature("f0080_giant", "Siege Beast", "3G", 5, 5));

	// In Phase::combat_damage, regular damage already happened; Fog must not be cast.
	{
		MatchState m;
		m.phase = Phase::combat_damage;
		m.active_player = 0;
		m.priority_player = 1;
		m.players[0].life = 20;
		m.players[1].life = 3;
		const int atk_id = add_perm(m, 0, "f0080_giant");
		add_perm(m, 1, "forest");
		m.combat.attackers = { atk_id };
		m.combat.attackers_declared = true;
		m.combat.blockers_declared = true;
		m.players[1].hand = { "f0080_fog" };

		REQUIRE(step_ai(m, catalog, 1, nullptr, AiDifficulty::master));
		CHECK(m.stack.empty());
		CHECK(m.players[1].hand.size() == 1);
		CHECK_FALSE(m.combat.prevent_combat_damage);
	}

	// Control: in Phase::combat_blockers before damage, AI does cast Fog against lethal.
	{
		MatchState m;
		m.phase = Phase::combat_blockers;
		m.active_player = 0;
		m.priority_player = 1;
		m.players[0].life = 20;
		m.players[1].life = 3;
		const int atk_id = add_perm(m, 0, "f0080_giant");
		add_perm(m, 1, "forest");
		m.combat.attackers = { atk_id };
		m.combat.attackers_declared = true;
		m.combat.blockers_declared = true;
		m.players[1].hand = { "f0080_fog" };

		REQUIRE(step_ai(m, catalog, 1, nullptr, AiDifficulty::master));
		REQUIRE(m.stack.size() == 1);
		CHECK(m.stack[0].card_id == "f0080_fog");
	}
}

TEST_CASE("w6a: AI bounds zero-effective-cost repeatable activated abilities (F0105)")
{
	CardCatalog catalog = make_test_catalog();

	CardDef free_heal;
	free_heal.id = "f0105_heal";
	free_heal.name = "Endless Well";
	free_heal.cost = parse_mana_cost("1");
	free_heal.type = CardType::artifact;
	ActivatedAbilityDef heal_ab;
	heal_ab.label = "Gain 2";
	heal_ab.effects = { SpellEffect{ EffectKind::gain_life, 2 } };
	free_heal.activated_abilities.push_back(heal_ab);
	catalog.add(free_heal);

	CardDef free_scry;
	free_scry.id = "f0105_scry";
	free_scry.name = "Endless Lens";
	free_scry.cost = parse_mana_cost("1");
	free_scry.type = CardType::artifact;
	ActivatedAbilityDef scry_ab;
	scry_ab.label = "Scry 1";
	scry_ab.effects = { SpellEffect{ EffectKind::scry, 1 } };
	free_scry.activated_abilities.push_back(scry_ab);
	catalog.add(free_scry);

	// 1) Does not stack multiple unresolved copies of a 0-cost repeatable ability.
	{
		MatchState m;
		m.record_commands = true;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 8;
		const int well_id = add_perm(m, 0, "f0105_heal");
		REQUIRE(activate_ability(m, catalog, 0, well_id, 0));
		REQUIRE(m.stack.size() == 1);

		REQUIRE(step_ai(m, catalog, 0, nullptr, AiDifficulty::veteran));
		CHECK(m.stack.size() == 1);
	}

	// 2) Stops re-activating non-scry 0-cost repeatable ability after the per-turn cap.
	{
		MatchState m;
		m.record_commands = true;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 2;
		const int well_id = add_perm(m, 0, "f0105_heal");

		int activations = 0;
		for (int step = 0; step < 30 && m.phase == Phase::main_1 && !match_over(m); ++step)
		{
			const std::size_t cmds_before = m.command_log.size();
			const int actor = m.priority_player;
			REQUIRE(step_ai(m, catalog, actor, nullptr, AiDifficulty::veteran));
			if (m.command_log.size() > cmds_before &&
				m.command_log.back().kind == CommandKind::activate_ability &&
				m.command_log.back().permanent_id == well_id)
			{
				++activations;
			}
		}
		CHECK(activations <= 4);
		CHECK(m.phase != Phase::main_1);
	}

	// 3) Stops re-activating scry-only 0-cost repeatable ability after 1 activation.
	{
		MatchState m;
		m.record_commands = true;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = { "plains", "island", "swamp" };
		const int lens_id = add_perm(m, 0, "f0105_scry");

		int activations = 0;
		for (int step = 0; step < 20 && m.phase == Phase::main_1 && !match_over(m); ++step)
		{
			const std::size_t cmds_before = m.command_log.size();
			const int actor = m.pending_choice_player().value_or(m.priority_player);
			REQUIRE(step_ai(m, catalog, actor, nullptr, AiDifficulty::veteran));
			if (m.command_log.size() > cmds_before &&
				m.command_log.back().kind == CommandKind::activate_ability &&
				m.command_log.back().permanent_id == lens_id)
			{
				++activations;
			}
		}
		CHECK(activations <= 1);
		CHECK(m.phase != Phase::main_1);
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
		SpellEffect{ EffectKind::draw_cards, 1 },
		SpellEffect{ EffectKind::deal_damage, 3, 0, 0, EffectTarget::any },
	};
	catalog.add(gamble);

	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[0].library.clear();
		m.players[0].hand = { "f0010_gamble" };
		m.players[1].life = 3;
		add_perm(m, 0, "mountain");

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::player, 1 }));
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

TEST_CASE("d4a: Saga final chapter ending in PendingChoice stays alive until choice resolves (F0020 F0115 F0122)")
{
	auto make_saga = [](const char* id, EffectKind kind, int amount, bool buff_opp_toughness = false)
	{
		CardDef saga;
		saga.id = id;
		saga.name = id;
		saga.cost = parse_mana_cost("R");
		saga.type = CardType::enchantment;
		saga.subtypes = { "Saga" };
		SagaChapterDef ch1;
		ch1.chapter = 1;
		ch1.effects = { SpellEffect{ kind, amount } };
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
		m.players[0].hand = { "f0020_scry" };
		m.players[0].library = { "plains", "island" };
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
		CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(), "f0020_scry")
			!= m.players[0].graveyard.end());
		CHECK(check_match_invariants(m, catalog, &inv_err));
	}

	SUBCASE("discard_opponent final chapter")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = { "f0020_disc" };
		m.players[1].hand = { "plains" };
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
		m.players[0].hand = { "f0020_sac" };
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
		m.players[0].hand = { "f0020_fetch" };
		m.players[0].library = { "plains", "island" };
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
	catalog.add(make_spell("f0044_edict", "Grave Decree", "B", CardType::sorcery, EffectKind::opponent_sacrifices, 1));
	CardDef scry_fb = make_spell("f0044_scry_fb", "Echo Scry", "U", CardType::sorcery, EffectKind::scry, 1);
	scry_fb.flashback_cost = parse_mana_cost("U");
	catalog.add(scry_fb);
	catalog.add(make_spell("f0044_bolt", "Fizzle Bolt", "R", CardType::instant, EffectKind::deal_damage, 2));
	catalog.add(make_creature("f0044_dummy", "Dummy", "1", 1, 1));

	CardDef exiler = make_creature("f0044_exiler", "Void Keeper", "2B", 2, 2);
	ReplacementDef rep;
	rep.kind = ReplacementKind::exile_instead_of_graveyard;
	rep.controller_only = false;
	rep.self_only = false;
	exiler.replacements.push_back(rep);
	catalog.add(exiler);

	SUBCASE("sacrificing exile_instead_of_graveyard creature lets resolving edict land in graveyard")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].hand = { "f0044_edict" };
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
		CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(), "f0044_edict")
			!= m.players[0].graveyard.end());
		CHECK(std::find(m.players[0].exile.begin(), m.players[0].exile.end(), "f0044_edict")
			== m.players[0].exile.end());
		CHECK(total_cards_in_match(m) == cards_before);
	}

	SUBCASE("flashback spell waits for PendingScry before moving to exile")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].graveyard = { "f0044_scry_fb" };
		m.players[0].library = { "plains", "island" };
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
		m.players[0].hand = { "f0044_bolt" };
		add_perm(m, 0, "mountain");
		const int dummy_id = add_perm(m, 1, "f0044_dummy");

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, dummy_id }));
		m.battlefield.pop_back();
		pass_both(m, catalog);

		CHECK_FALSE(m.has_pending_choice());
		REQUIRE(m.players[0].graveyard.size() == 1);
		CHECK(m.players[0].graveyard[0] == "f0044_bolt");
	}
}

TEST_CASE("d4a: LKI preserves granted lifelink and deathtouch after source leaves battlefield (F0046 F0126)")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("f0046_wall", "Tall Wall", "2", 0, 5));
	catalog.add(make_spell("f0046_kill", "Doom", "B", CardType::instant, EffectKind::destroy_creature));
	catalog.add(make_spell("f0046_bounce", "Snap Back", "U", CardType::instant, EffectKind::bounce_creature));

	CardDef aura;
	aura.id = "f0046_aura";
	aura.name = "Venom Blessing";
	aura.cost = parse_mana_cost("W");
	aura.type = CardType::enchantment;
	aura.is_aura = true;
	aura.grants_keywords.add(Keyword::lifelink);
	aura.grants_keywords.add(Keyword::deathtouch);
	catalog.add(aura);

	CardDef dies_ping = make_creature("f0046_dies", "Pyre Acolyte", "R", 1, 1);
	dies_ping.triggers.push_back(TriggerDef{ TriggerEvent::when_dies, { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } } });
	catalog.add(dies_ping);

	CardDef leaves_ping = make_creature("f0046_leaves", "Ember Warden", "R", 1, 1);
	leaves_ping.triggers.push_back(TriggerDef{ TriggerEvent::when_leaves_battlefield, { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } } });
	catalog.add(leaves_ping);

	CardDef sac_ping = make_creature("f0046_sac", "Cinder Zealot", "R", 1, 1);
	ActivatedAbilityDef sac_ab;
	sac_ab.label = "Sac ping";
	sac_ab.sacrifice_self = true;
	sac_ab.effects = { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } };
	sac_ping.activated_abilities.push_back(sac_ab);
	catalog.add(sac_ping);

	CardDef tap_ping = make_creature("f0046_tap", "Spark Mage", "R", 1, 1);
	ActivatedAbilityDef tap_ab;
	tap_ab.label = "Tap ping";
	tap_ab.tap = true;
	tap_ab.effects = { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::any } };
	tap_ping.activated_abilities.push_back(tap_ab);
	catalog.add(tap_ping);

	SUBCASE("when_dies inherits aura-granted lifelink and deathtouch")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		const int src_id = add_perm(m, 0, "f0046_dies");
		const int aura_id = add_perm(m, 0, "f0046_aura");
		find_permanent(m, aura_id)->attached_to = src_id;
		const int wall_id = add_perm(m, 1, "f0046_wall");
		add_perm(m, 0, "swamp");
		m.players[0].hand = { "f0046_kill" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, src_id }));
		pass_both(m, catalog);
		REQUIRE(needs_trigger_target(m));
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{ TargetKind::permanent, wall_id }));
		pass_both(m, catalog);

		CHECK(m.players[0].life == 11);
		CHECK(find_permanent(m, wall_id) == nullptr);
	}

	SUBCASE("when_leaves_battlefield inherits keyword_counters")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		const int src_id = add_perm(m, 0, "f0046_leaves");
		find_permanent(m, src_id)->keyword_counters.add(Keyword::lifelink);
		find_permanent(m, src_id)->keyword_counters.add(Keyword::deathtouch);
		const int wall_id = add_perm(m, 1, "f0046_wall");
		add_perm(m, 0, "island");
		m.players[0].hand = { "f0046_bounce" };

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, src_id }));
		pass_both(m, catalog);
		REQUIRE(needs_trigger_target(m));
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{ TargetKind::permanent, wall_id }));
		pass_both(m, catalog);

		CHECK(m.players[0].life == 11);
		CHECK(find_permanent(m, wall_id) == nullptr);
	}

	SUBCASE("sacrifice_self ability inherits EmblemDef static_buff keywords")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		EmblemDef emb;
		emb.id = "f0046_emblem";
		emb.label = "Venom Crest";
		StaticBuffDef buff;
		buff.scope = StaticBuffScope::friendly_creatures;
		buff.keywords.add(Keyword::lifelink);
		buff.keywords.add(Keyword::deathtouch);
		emb.static_buffs.push_back(buff);
		m.config.overrides.sides[0].emblems.push_back(emb);

		const int src_id = add_perm(m, 0, "f0046_sac");
		const int wall_id = add_perm(m, 1, "f0046_wall");

		REQUIRE(activate_ability(m, catalog, 0, src_id, 0, Target{ TargetKind::permanent, wall_id }));
		CHECK(find_permanent(m, src_id) == nullptr);
		pass_both(m, catalog);

		CHECK(m.players[0].life == 11);
		CHECK(find_permanent(m, wall_id) == nullptr);
	}

	SUBCASE("activated ability killed in response keeps temp_keywords")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		const int src_id = add_perm(m, 0, "f0046_tap");
		find_permanent(m, src_id)->temp_keywords.add(Keyword::lifelink);
		find_permanent(m, src_id)->temp_keywords.add(Keyword::deathtouch);
		const int wall_id = add_perm(m, 1, "f0046_wall");
		add_perm(m, 1, "swamp");
		m.players[1].hand = { "f0046_kill" };

		REQUIRE(activate_ability(m, catalog, 0, src_id, 0, Target{ TargetKind::permanent, wall_id }));
		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0, Target{ TargetKind::permanent, src_id }));
		pass_both(m, catalog);
		CHECK(find_permanent(m, src_id) == nullptr);
		pass_both(m, catalog);

		CHECK(m.players[0].life == 11);
		CHECK(find_permanent(m, wall_id) == nullptr);
	}
}

TEST_CASE("d4a: AI does not self-target flashback return_from_graveyard (F0073)")
{
	CardCatalog catalog = make_test_catalog();
	CardDef reclaim = make_spell(
		"f0073_reclaim", "Soul Reclaim", "5B", CardType::sorcery, EffectKind::return_from_graveyard, 1);
	reclaim.flashback_cost = parse_mana_cost("1B");
	catalog.add(reclaim);

	const std::array<AiDifficulty, 3> diffs = {
		AiDifficulty::rookie, AiDifficulty::veteran, AiDifficulty::master
	};
	for (const AiDifficulty diff : diffs)
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "swamp");
		add_perm(m, 1, "swamp");
		m.players[1].graveyard = { "plains", "f0073_reclaim" };

		const AiDecision d = choose_ai_action(m, catalog, 1, diff);
		REQUIRE(d.kind == AiActionKind::cast_flashback);
		CHECK(d.graveyard_index == 1);
		REQUIRE(d.target.kind == TargetKind::graveyard_card);
		const std::optional<std::size_t> chosen_idx =
			find_graveyard_target_index(m, 1, d.target.id);
		REQUIRE(chosen_idx.has_value());
		CHECK(*chosen_idx == 0);
		CHECK(apply_ai_decision(m, catalog, 1, d));
	}

	// Only card in graveyard is the flashback spell itself: must not target self.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "swamp");
		add_perm(m, 1, "swamp");
		m.players[1].graveyard = { "f0073_reclaim" };

		const AiDecision d = choose_ai_action(m, catalog, 1, AiDifficulty::rookie);
		CHECK(d.kind == AiActionKind::pass);
	}
}

TEST_CASE("d4a: AI excludes tapping utility land when checking Ward affordability (F0074)")
{
	CardCatalog catalog = make_test_catalog();
	CardDef util_land = make_land("f0074_util", "Cinder Spire", ManaColor::red);
	ActivatedAbilityDef ping;
	ping.label = "Ping 2";
	ping.tap = true;
	ping.effects = { SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature } };
	util_land.activated_abilities.push_back(ping);
	catalog.add(util_land);

	CardDef mana_util = make_land("f0074_mana_util", "Flame Basin", ManaColor::red);
	ActivatedAbilityDef add_r;
	add_r.label = "Add R";
	add_r.tap = true;
	add_r.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red } };
	mana_util.activated_abilities.push_back(add_r);
	catalog.add(mana_util);

	catalog.add(make_spell("f0074_burn", "Bolt", "1R", CardType::instant, EffectKind::deal_damage, 3));

	CardDef warded = make_creature("f0074_warded", "Ward Bear", "1G", 2, 2);
	warded.ward_cost = 1;
	catalog.add(warded);

	// Alone, tapping the utility land cannot also pay Ward 1.
	for (const AiDifficulty diff : { AiDifficulty::rookie, AiDifficulty::veteran })
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "f0074_util");
		add_perm(m, 0, "f0074_warded");

		const AiDecision d = choose_ai_action(m, catalog, 1, diff);
		CHECK(d.kind != AiActionKind::activate_ability);
	}

	// With a second land to pay Ward 1, AI can activate the utility land.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 1;
		m.priority_player = 1;
		const int util_id = add_perm(m, 1, "f0074_util");
		add_perm(m, 1, "mountain");
		const int ward_id = add_perm(m, 0, "f0074_warded");

		const AiDecision d = choose_ai_action(m, catalog, 1, AiDifficulty::veteran);
		REQUIRE(d.kind == AiActionKind::activate_ability);
		CHECK(d.perm_id == util_id);
		CHECK(d.target == Target{ TargetKind::permanent, ward_id });
		CHECK(apply_ai_decision(m, catalog, 1, d));
	}

	// score_add_mana_unlock must not double-count tapping mana_util to unlock a 1R spell.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "f0074_mana_util");
		m.players[1].hand = { "f0074_burn" };

		const AiDecision d = choose_ai_action(m, catalog, 1, AiDifficulty::rookie);
		CHECK(d.kind != AiActionKind::activate_ability);
	}
}

TEST_CASE("d4a: AI evaluates duplicate permanents with activated fight using each instance_id (F0077)")
{
	CardCatalog catalog = make_test_catalog();
	CardDef brawler = make_creature("f0077_brawler", "Arena Brawler", "1G", 1, 1);
	ActivatedAbilityDef fight_ab;
	fight_ab.label = "Fight";
	fight_ab.mana_cost = parse_mana_cost("G");
	fight_ab.tap = true;
	fight_ab.effects = { SpellEffect{ EffectKind::fight, 0 } };
	brawler.activated_abilities.push_back(fight_ab);
	catalog.add(brawler);
	catalog.add(make_creature("f0077_brute", "Cave Brute", "2G", 3, 3));

	// Copy 1 (weak 1/1) precedes Copy 2 (4/4): AI must pick Copy 2.
	for (const AiDifficulty diff : { AiDifficulty::rookie, AiDifficulty::veteran })
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "f0077_brawler");
		const int strong_id = add_perm(m, 1, "f0077_brawler");
		find_permanent(m, strong_id)->plus_one_counters = 3;
		add_perm(m, 1, "forest");
		const int brute_id = add_perm(m, 0, "f0077_brute");

		const AiDecision d = choose_ai_action(m, catalog, 1, diff);
		REQUIRE(d.kind == AiActionKind::activate_ability);
		CHECK(d.perm_id == strong_id);
		CHECK(d.target == Target{ TargetKind::permanent, brute_id });
		CHECK(apply_ai_decision(m, catalog, 1, d));
	}

	// Copy 1 (4/4) is tapped/unavailable; Copy 2 (1/1) must NOT fight the 3/3.
	for (const AiDifficulty diff : { AiDifficulty::rookie, AiDifficulty::veteran })
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 1;
		m.priority_player = 1;
		const int strong_id = add_perm(m, 1, "f0077_brawler");
		find_permanent(m, strong_id)->plus_one_counters = 3;
		find_permanent(m, strong_id)->tapped = true;
		add_perm(m, 1, "f0077_brawler");
		add_perm(m, 1, "forest");
		add_perm(m, 0, "f0077_brute");

		const AiDecision d = choose_ai_action(m, catalog, 1, diff);
		CHECK(d.kind != AiActionKind::activate_ability);
	}
}

TEST_CASE("d4a: indestructible creature does not consume shield counter on lethal or deathtouch damage (F0111)")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("f0111_ind", "Iron Saint", "2W", 2, 2, { Keyword::indestructible }));
	catalog.add(make_creature("f0111_mortal", "Shield Guard", "1W", 2, 2));
	catalog.add(make_creature("f0111_ll", "Sun Knight", "2W", 3, 3, { Keyword::lifelink }));
	catalog.add(make_creature("f0111_dtll", "Bane Fang", "1B", 1, 1, { Keyword::deathtouch, Keyword::lifelink }));

	CardDef ping_src = make_creature("f0111_pinger", "Soul Lancer", "1R", 1, 1, { Keyword::lifelink });
	ActivatedAbilityDef ping3;
	ping3.label = "Ping 3";
	ping3.effects = { SpellEffect{ EffectKind::deal_damage, 3, 0, 0, EffectTarget::creature } };
	ping_src.activated_abilities.push_back(ping3);
	catalog.add(ping_src);

	CardDef dt_ping_src = make_creature("f0111_dtpinger", "Fang Lancer", "1B", 1, 1, { Keyword::deathtouch, Keyword::lifelink });
	ActivatedAbilityDef ping1;
	ping1.label = "Ping 1";
	ping1.effects = { SpellEffect{ EffectKind::deal_damage, 1, 0, 0, EffectTarget::creature } };
	dt_ping_src.activated_abilities.push_back(ping1);
	catalog.add(dt_ping_src);

	SUBCASE("non-combat lethal and deathtouch damage keep shield and grant lifelink")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		const int ind_id = add_perm(m, 1, "f0111_ind");
		find_permanent(m, ind_id)->shield_counters = 1;
		const int pinger_id = add_perm(m, 0, "f0111_pinger");
		const int dt_id = add_perm(m, 0, "f0111_dtpinger");

		REQUIRE(activate_ability(m, catalog, 0, pinger_id, 0, Target{ TargetKind::permanent, ind_id }));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, ind_id) != nullptr);
		CHECK(find_permanent(m, ind_id)->shield_counters == 1);
		CHECK(m.players[0].life == 13);

		REQUIRE(activate_ability(m, catalog, 0, dt_id, 0, Target{ TargetKind::permanent, ind_id }));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, ind_id) != nullptr);
		CHECK(find_permanent(m, ind_id)->shield_counters == 1);
		CHECK(m.players[0].life == 14);
	}

	SUBCASE("combat damage and preview keep shield and grant lifelink for indestructible")
	{
		for (const char* atk_card : { "f0111_ll", "f0111_dtll" })
		{
			const int expected_gain = (std::string(atk_card) == "f0111_ll") ? 3 : 1;
			MatchState m;
			m.phase = Phase::combat_attackers;
			m.active_player = 0;
			m.priority_player = 0;
			m.players[0].life = 10;
			m.players[1].life = 20;
			const int atk_id = add_perm(m, 0, atk_card);
			const int blk_id = add_perm(m, 1, "f0111_ind");
			find_permanent(m, blk_id)->shield_counters = 1;

			const std::array<int, 1> atks = { atk_id };
			const std::array<BlockAssignment, 1> blks = { BlockAssignment{ blk_id, atk_id } };
			const auto previews = preview_combat_outcomes(m, catalog, atks, blks);
			REQUIRE(previews.size() == 1);
			CHECK(previews[0].dead_blocker_ids.empty());
			CHECK(previews[0].attacker_lifelink_gain == expected_gain);

			REQUIRE(declare_attackers(m, catalog, 0, atks));
			pass_both(m, catalog);
			REQUIRE(declare_blockers(m, catalog, 1, blks));
			pass_both(m, catalog);

			REQUIRE(find_permanent(m, blk_id) != nullptr);
			CHECK(find_permanent(m, blk_id)->shield_counters == 1);
			CHECK(m.players[0].life == 10 + expected_gain);
		}
	}

	SUBCASE("control: mortal shielded creature consumes shield and stops lifelink")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		m.players[1].life = 20;
		const int atk_id = add_perm(m, 0, "f0111_ll");
		const int blk_id = add_perm(m, 1, "f0111_mortal");
		find_permanent(m, blk_id)->shield_counters = 1;

		const std::array<int, 1> atks = { atk_id };
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ blk_id, atk_id } };
		const auto previews = preview_combat_outcomes(m, catalog, atks, blks);
		REQUIRE(previews.size() == 1);
		CHECK(previews[0].dead_blocker_ids.empty());
		CHECK(previews[0].attacker_lifelink_gain == 0);

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);

		REQUIRE(find_permanent(m, blk_id) != nullptr);
		CHECK(find_permanent(m, blk_id)->shield_counters == 0);
		CHECK(m.players[0].life == 10);
	}

	SUBCASE("AI blocker scoring credits first-strike lifelink against indestructible shielded attacker")
	{
		CardDef fs_ll = make_creature(
			"f0111_fsll", "Dawn Duelist", "2W", 3, 3, { Keyword::first_strike, Keyword::lifelink });
		catalog.add(fs_ll);

		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 1;
		const int ind_atk = add_perm(m, 0, "f0111_ind");
		find_permanent(m, ind_atk)->shield_counters = 1;
		const int mortal_atk = add_perm(m, 0, "f0111_mortal");
		find_permanent(m, mortal_atk)->shield_counters = 1;
		const int blk_id = add_perm(m, 1, "f0111_fsll");

		const std::array<int, 2> atks = { ind_atk, mortal_atk };
		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(needs_blocker_declaration(m));

		const AiDecision d = choose_ai_action(m, catalog, 1, AiDifficulty::master);
		REQUIRE(d.kind == AiActionKind::declare_blockers);
		REQUIRE(d.blocks.size() == 1);
		CHECK(d.blocks[0].blocker_id == blk_id);
		CHECK(d.blocks[0].attacker_id == ind_atk);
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
	tap_mana.effects = { SpellEffect{ EffectKind::add_mana, 1 } };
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
	CardDef clash = make_creature(
		"f0125_clash", "Crimson Clasher", "2R", 2, 2, { Keyword::deathtouch, Keyword::lifelink });
	clash.color = ManaColor::red;
	clash.triggers.push_back(TriggerDef{ TriggerEvent::at_upkeep, { SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any } } });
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
		m.players[0].library = { "plains" };
		m.players[1].library = { "plains" };
		EmblemDef emb;
		emb.id = "f0125_clash";
		emb.label = "Solar Crest";
		emb.triggers.push_back(TriggerDef{ TriggerEvent::at_upkeep, { SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::any } } });
		m.config.overrides.sides[0].emblems.push_back(emb);
		const int pro_red_id = add_perm(m, 1, "f0125_prored");

		// Trigger upkeep by passing from P1's end step into P0's turn 2.
		m.phase = Phase::end;
		m.active_player = 1;
		m.priority_player = 1;
		pass_both(m, catalog);

		REQUIRE(needs_trigger_target(m));
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{ TargetKind::permanent, pro_red_id }));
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
		m.players[0].library = { "plains" };
		m.players[1].library = { "plains" };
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
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{ TargetKind::permanent, wall_id }));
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

TEST_CASE("d4a: is_supported_emblem_trigger_event matches watcher events and AI eval skips unsupported (F0127)")
{
	CHECK(is_supported_emblem_trigger_event(TriggerEvent::at_upkeep));
	CHECK(is_supported_emblem_trigger_event(TriggerEvent::at_end_step));
	CHECK(is_supported_emblem_trigger_event(TriggerEvent::when_cast_noncreature));
	CHECK(is_supported_emblem_trigger_event(TriggerEvent::when_cast_creature));
	CHECK(is_supported_emblem_trigger_event(TriggerEvent::when_gains_life));
	CHECK(is_supported_emblem_trigger_event(TriggerEvent::when_any_creature_dies));
	CHECK(is_supported_emblem_trigger_event(TriggerEvent::when_land_enters));
	CHECK(is_supported_emblem_trigger_event(TriggerEvent::when_other_creature_enters));

	const std::array<TriggerEvent, 8> unsupported = {
		TriggerEvent::when_enters,
		TriggerEvent::when_dies,
		TriggerEvent::when_attacks,
		TriggerEvent::when_deals_combat_damage,
		TriggerEvent::when_blocks,
		TriggerEvent::when_becomes_blocked,
		TriggerEvent::when_cast_self,
		TriggerEvent::when_leaves_battlefield,
	};
	for (const TriggerEvent ev : unsupported)
	{
		CHECK_FALSE(is_supported_emblem_trigger_event(ev));
	}

	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("f0127_atk", "Scout", "1R", 2, 2));

	MatchState base;
	base.phase = Phase::combat_attackers;
	base.active_player = 0;
	base.priority_player = 0;
	const int atk_id = add_perm(base, 0, "f0127_atk");
	const int base_score = evaluate_board(base, catalog, 0);

	for (const TriggerEvent ev : unsupported)
	{
		MatchState with_emb = base;
		EmblemDef emb;
		emb.id = "f0127_emb";
		emb.triggers.push_back(TriggerDef{ ev, { SpellEffect{ EffectKind::draw_cards, 2 } } });
		with_emb.config.overrides.sides[0].emblems.push_back(emb);
		CHECK(evaluate_board(with_emb, catalog, 0) == base_score);
	}

	MatchState with_upkeep = base;
	EmblemDef upkeep_emb;
	upkeep_emb.id = "f0127_upkeep";
	upkeep_emb.triggers.push_back(TriggerDef{ TriggerEvent::at_upkeep, { SpellEffect{ EffectKind::draw_cards, 2 } } });
	with_upkeep.config.overrides.sides[0].emblems.push_back(upkeep_emb);
	CHECK(evaluate_board(with_upkeep, catalog, 0) > base_score);

	// Unsupported combat emblem trigger does not fire when declaring attackers.
	MatchState atk_state = base;
	EmblemDef atk_emb;
	atk_emb.id = "f0127_atk_emb";
	atk_emb.triggers.push_back(TriggerDef{ TriggerEvent::when_attacks, { SpellEffect{ EffectKind::gain_life, 5 } } });
	atk_state.config.overrides.sides[0].emblems.push_back(atk_emb);
	const std::array<int, 1> atks = { atk_id };
	REQUIRE(declare_attackers(atk_state, catalog, 0, atks));
	CHECK(atk_state.stack.empty());
	CHECK(atk_state.players[0].life == 20);
}

TEST_CASE("d4a: compute_cast_mana_shortfall matches diagnose_cast_block under cost modifiers, Ward, modal, and flashback (F0131)")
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

	catalog.add(make_spell("f0131_study", "Quick Study", "1U", CardType::sorcery, EffectKind::draw_cards, 1));
	catalog.add(make_spell("f0131_burn", "Spark", "R", CardType::instant, EffectKind::deal_damage, 2));

	CardDef burn_c;
	burn_c.id = "f0131_burn_c";
	burn_c.name = "Creature Spark";
	burn_c.cost = parse_mana_cost("R");
	burn_c.type = CardType::instant;
	burn_c.effects = { SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature } };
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
	m0.effects = { SpellEffect{ EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature } };
	ModalOption m1;
	m1.label = "Draw";
	m1.effects = { SpellEffect{ EffectKind::draw_cards, 1 } };
	modal.modal_options = { m0, m1 };
	catalog.add(modal);

	CardDef fb = make_spell("f0131_fb", "Recall", "4B", CardType::sorcery, EffectKind::return_from_graveyard, 1);
	fb.flashback_cost = parse_mana_cost("1B");
	catalog.add(fb);

	SUBCASE("cost reduction removes generic shortfall")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "f0131_lectern");
		m.players[0].hand = { "f0131_study" };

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
		m.players[0].hand = { "f0131_burn_c" };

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
		m.players[0].hand = { "f0131_modal" };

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
		m.players[0].graveyard = { "plains", "f0131_fb" };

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
	m.players[0].hand = { "m12_friendly_aura" };

	const CardDef& fdef = catalog.require("m12_friendly_aura");
	const CardDef& adef = catalog.require("m12_any_aura");
	CHECK(adef.aura_target == EffectTarget::creature);
	CHECK(fdef.aura_target == EffectTarget::friendly_creature);
	CHECK(fdef.effects.empty());

	CHECK(is_valid_target(m, catalog, 0, fdef, Target{ TargetKind::permanent, my_bear }));
	CHECK_FALSE(is_valid_target(m, catalog, 0, fdef, Target{ TargetKind::permanent, opp_bear }));
	CHECK(is_valid_target(m, catalog, 0, adef, Target{ TargetKind::permanent, my_bear }));
	CHECK(is_valid_target(m, catalog, 0, adef, Target{ TargetKind::permanent, opp_bear }));

	const std::vector<Target> f_targets = legal_targets_for_card(m, catalog, 0, fdef);
	REQUIRE(f_targets.size() == 1);
	CHECK(f_targets[0] == Target{ TargetKind::permanent, my_bear });
	CHECK(legal_targets_for_card(m, catalog, 0, adef).size() == 2);

	const AiDecision ai_pick = choose_ai_action(m, catalog, 0, AiDifficulty::veteran);
	if (ai_pick.kind == AiActionKind::cast_spell)
	{
		CHECK(ai_pick.target == Target{ TargetKind::permanent, my_bear });
	}

	CHECK_FALSE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, opp_bear }));
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, my_bear }));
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
		ctrl.manual_tapped_lands = { static_cast<int>(10 + p) };
		ctrl.manual_tapped_colors = { ManaColor::red };
		ctrl.manual_mana_taps.push_back(ManualManaTap{ static_cast<int>(10 + p), { ManaColor::red }, 0, true, -1 });
		ctrl.undo_stack.push_back(UndoAction{});
		ctrl.phase_stops.set_stop(Phase::upkeep, p == 0, true);
		ctrl.auto_pass_mode = (p == 0) ? AutoPassMode::hold_priority_once : AutoPassMode::pass_to_end;
	}

	MatchState dst;
	dst.player_controls[0].manual_tapped_lands = { 99 };
	dst.player_controls[0].undo_stack.push_back(UndoAction{});
	dst.player_controls[0].phase_stops.set_stop(Phase::end, true, true);
	dst.player_controls[0].auto_pass_mode = AutoPassMode::pass_to_end;
	dst.player_controls[1].manual_tapped_colors = { ManaColor::blue };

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

TEST_CASE("M12.3a combat damage preview first_strike_player_damage parity and empty live_blockers")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("m12_fs_guy", "First Striker", "1R", 3, 2, { Keyword::first_strike }));
	catalog.add(make_creature("m12_ds_guy", "Double Striker", "1RW", 2, 2, { Keyword::double_strike }));
	catalog.add(make_creature("m12_fs_tramp", "Blitz Rhino", "2RG", 5, 4, { Keyword::first_strike, Keyword::trample }));
	catalog.add(make_creature("m12_ds_tramp", "Twin Rhino", "2RG", 3, 3, { Keyword::double_strike, Keyword::trample }));

	SUBCASE("unblocked first strike matches preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "m12_fs_guy");
		const std::array<int, 1> atks = { atk };
		const auto previews = preview_combat_outcomes(m, catalog, atks, {});
		REQUIRE(previews.size() == 1);
		CHECK(previews[0].first_strike_player_damage == 3);
		CHECK(previews[0].unblocked_damage_to_player == 3);
		CHECK(previews[0].total_player_damage == 3);

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		if (needs_blocker_declaration(m))
		{
			REQUIRE(declare_blockers(m, catalog, 1, {}));
			pass_both(m, catalog);
		}
		CHECK(m.phase == Phase::combat_first_strike_damage);
		CHECK(20 - m.players[1].life == previews[0].first_strike_player_damage);
		pass_both(m, catalog);
		CHECK(20 - m.players[1].life == previews[0].total_player_damage);
	}

	SUBCASE("unblocked double strike matches first strike and total preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "m12_ds_guy");
		const std::array<int, 1> atks = { atk };
		const auto previews = preview_combat_outcomes(m, catalog, atks, {});
		REQUIRE(previews.size() == 1);
		CHECK(previews[0].has_double_strike);
		CHECK(previews[0].strike_count == 2);
		CHECK(previews[0].first_strike_player_damage == 2);
		CHECK(previews[0].total_player_damage == 4);

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		if (needs_blocker_declaration(m))
		{
			REQUIRE(declare_blockers(m, catalog, 1, {}));
			pass_both(m, catalog);
		}
		CHECK(m.phase == Phase::combat_first_strike_damage);
		CHECK(20 - m.players[1].life == previews[0].first_strike_player_damage);
		pass_both(m, catalog);
		CHECK(20 - m.players[1].life == previews[0].total_player_damage);
	}

	SUBCASE("blocked first-strike and double-strike tramplers match preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int fs_atk = add_perm(m, 0, "m12_fs_tramp");
		const int bear = add_perm(m, 1, "bear");
		const std::array<int, 1> atks = { fs_atk };
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ bear, fs_atk } };
		const auto previews = preview_combat_outcomes(m, catalog, atks, blks);
		REQUIRE(previews.size() == 1);
		CHECK(previews[0].first_strike_player_damage == 3);
		CHECK(previews[0].trample_damage_to_player == 3);
		CHECK(previews[0].total_player_damage == 3);

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);
		CHECK(20 - m.players[1].life == previews[0].first_strike_player_damage);
		pass_both(m, catalog);
		CHECK(20 - m.players[1].life == previews[0].total_player_damage);

		MatchState m2;
		m2.phase = Phase::combat_attackers;
		m2.active_player = 0;
		m2.priority_player = 0;
		const int ds_atk = add_perm(m2, 0, "m12_ds_tramp");
		const int bear2 = add_perm(m2, 1, "bear");
		const std::array<int, 1> atks2 = { ds_atk };
		const std::array<BlockAssignment, 1> blks2 = { BlockAssignment{ bear2, ds_atk } };
		const auto p2 = preview_combat_outcomes(m2, catalog, atks2, blks2);
		REQUIRE(p2.size() == 1);
		CHECK(p2[0].first_strike_player_damage == 1);
		CHECK(p2[0].trample_damage_to_player == 4);
		CHECK(p2[0].total_player_damage == 4);

		REQUIRE(declare_attackers(m2, catalog, 0, atks2));
		pass_both(m2, catalog);
		REQUIRE(declare_blockers(m2, catalog, 1, blks2));
		pass_both(m2, catalog);
		CHECK(20 - m2.players[1].life == p2[0].first_strike_player_damage);
		pass_both(m2, catalog);
		CHECK(20 - m2.players[1].life == p2[0].total_player_damage);
	}

	SUBCASE("blocked non-trample attacker with empty live_blockers deals 0 face damage")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int giant = add_perm(m, 0, "giant");
		const int runner = add_perm(m, 1, "runner");
		add_perm(m, 0, "mountain");
		m.players[0].hand = { "bolt" };

		const std::array<int, 1> atks = { giant };
		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		const std::array<BlockAssignment, 1> blks = { BlockAssignment{ runner, giant } };
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, runner }));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, runner) == nullptr);
		pass_both(m, catalog);
		CHECK(m.players[1].life == 20);

		// Directly verify empty live_blockers (already marked blocked, zero remaining blocks)
		// deals 0 face damage for non-trample, while trample still hits face for full power.
		MatchState direct;
		direct.phase = Phase::combat_blockers;
		direct.active_player = 0;
		direct.priority_player = 0;
		const int g2 = add_perm(direct, 0, "giant");
		const int r2 = add_perm(direct, 0, "rhino");
		direct.combat.attackers_declared = true;
		direct.combat.blockers_declared = true;
		direct.combat.attackers = { g2, r2 };
		direct.combat.blocked_attackers = { g2, r2 };
		direct.combat.blocks.clear();
		pass_both(direct, catalog);
		CHECK(direct.players[1].life == 15);
	}
}

TEST_CASE("M12.3a MatchEvent emission and copy_for_sim disables event recording")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_spell("m12_bounce", "Snap Back", "U", CardType::instant, EffectKind::bounce_creature));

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
	m.players[0].hand = { "spark_etb", "bolt", "m12_bounce" };
	m.players[1].hand = { "negate" };
	const int opp_bear = add_perm(m, 1, "bear");
	const int my_paladin = add_perm(m, 0, "paladin");

	// Cast spark_etb (zone_changed cast) -> resolves -> trigger_queued (when_enters)
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{}));
	pass_both(m, catalog);
	REQUIRE(choose_trigger_target(m, catalog, 0, Target{ TargetKind::player, 1 }));
	pass_both(m, catalog);

	// Cast bolt, opponent counters it with negate
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::player, 1 }));
	const int bolt_stack_id = m.stack.back().stack_id;
	REQUIRE(pass_priority(m, catalog, 0));
	REQUIRE(cast_spell(m, catalog, 1, 0, Target{ TargetKind::stack_item, bolt_stack_id }));
	const int negate_stack_id = m.stack.back().stack_id;
	pass_both(m, catalog); // negate resolves, counters bolt

	// Bounce opponent's bear
	REQUIRE(cast_spell(m, catalog, 0, 0, Target{ TargetKind::permanent, opp_bear }));
	pass_both(m, catalog);

	// Combat with lifelink paladin + lethal match end
	m.players[1].life = 3;
	m.phase = Phase::combat_attackers;
	m.active_player = 0;
	m.priority_player = 0;
	m.consecutive_passes = 0;
	const std::array<int, 1> atks = { my_paladin };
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
		if (ev.kind == MatchEventKind::life_changed &&
			ev.life_cause == LifeChangeCause::lifelink &&
			ev.player == 0 &&
			ev.delta == 3 &&
			ev.source_permanent_id == my_paladin)
		{
			saw_lifelink = true;
		}
		if (ev.kind == MatchEventKind::stack_resolved &&
			ev.stack_id == bolt_stack_id &&
			ev.countered_by_stack_id == negate_stack_id &&
			!ev.fizzled &&
			ev.card_id == "bolt")
		{
			saw_countered = true;
		}
		if (ev.kind == MatchEventKind::zone_changed &&
			ev.zone_reason == ZoneChangeReason::bounce &&
			ev.from_zone == MatchZone::battlefield &&
			ev.to_zone == MatchZone::hand &&
			ev.card_id == "bear")
		{
			saw_bounce = true;
		}
		if (ev.kind == MatchEventKind::trigger_queued &&
			ev.trigger_event == TriggerEvent::when_enters &&
			ev.source_card_id == "spark_etb")
		{
			saw_trigger_queued = true;
		}
		if (ev.kind == MatchEventKind::damage_dealt && ev.amount > 0)
		{
			saw_damage = true;
		}
		if (ev.kind == MatchEventKind::zone_changed &&
			ev.zone_reason == ZoneChangeReason::cast &&
			ev.to_zone == MatchZone::stack)
		{
			saw_zone_cast = true;
		}
		if (ev.kind == MatchEventKind::match_ended &&
			ev.winner == 0 &&
			!ev.is_draw)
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

TEST_CASE("M12.3a AI hidden-state invariance for opponent hand and library order")
{
	const CardCatalog catalog = make_test_catalog();

	auto make_base = []()
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 16;
		m.players[1].life = 14;
		m.players[0].hand = { "bolt", "bear", "mountain" };
		m.players[0].library = { "plains", "forest", "island" };
		m.players[1].hand = { "negate", "giant", "destroy" };
		m.players[1].library = { "plains", "island", "swamp", "mountain", "forest", "rhino" };
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		add_perm(m, 1, "island");
		add_perm(m, 1, "island");
		add_perm(m, 1, "bear");
		return m;
	};

	const MatchState a = make_base();
	MatchState b = make_base();
	// Mutate opponent hidden hand contents (same count) and reverse library order (same count).
	b.players[1].hand = { "owl", "heal", "banner" };
	std::reverse(b.players[1].library.begin(), b.players[1].library.end());
	std::swap(b.players[1].library[1], b.players[1].library[4]);

	for (const AiDifficulty diff : { AiDifficulty::rookie, AiDifficulty::veteran, AiDifficulty::master })
	{
		AiThinkJob job_a;
		AiThinkJob job_b;
		begin_ai_think(job_a, a, 0, diff);
		begin_ai_think(job_b, b, 0, diff);
		CHECK(job_a.state_fingerprint == job_b.state_fingerprint);

		const AiDecision da = choose_ai_action(a, catalog, 0, diff);
		const AiDecision db = choose_ai_action(b, catalog, 0, diff);
		CHECK(da.kind == db.kind);
		CHECK(da.hand_index == db.hand_index);
		CHECK(da.target == db.target);
		CHECK(da.secondary_target == db.secondary_target);
		CHECK(da.perm_id == db.perm_id);
		CHECK(da.ability_index == db.ability_index);
		CHECK(da.chosen_x == db.chosen_x);
		CHECK(da.chosen_mode == db.chosen_mode);
		CHECK(da.attackers == db.attackers);
		CHECK(da.blocks == db.blocks);
		CHECK(da.summary == db.summary);
	}

	// Mutating the AI's own hand contents must change the state fingerprint.
	MatchState c = make_base();
	c.players[0].hand[0] = "heal";
	AiThinkJob job_base;
	AiThinkJob job_own;
	begin_ai_think(job_base, a, 0, AiDifficulty::veteran);
	begin_ai_think(job_own, c, 0, AiDifficulty::veteran);
	CHECK(job_base.state_fingerprint != job_own.state_fingerprint);
}

TEST_CASE("M12.3a step_ai_think respects strict max_sims_per_tick across multi-producer mana")
{
	CardCatalog catalog = make_test_catalog();

	CardDef multi_rock;
	multi_rock.id = "m12_multi_rock";
	multi_rock.name = "M12 Prism Rock";
	multi_rock.cost = parse_mana_cost("2");
	multi_rock.type = CardType::artifact;
	ActivatedAbilityDef add_r;
	add_r.label = "+R";
	add_r.tap = true;
	add_r.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red } };
	ActivatedAbilityDef add_u;
	add_u.label = "+U";
	add_u.tap = true;
	add_u.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::blue } };
	multi_rock.activated_abilities = { add_r, add_u };
	catalog.add(multi_rock);

	CardDef green_rock;
	green_rock.id = "m12_green_rock";
	green_rock.name = "M12 Moss Rock";
	green_rock.cost = parse_mana_cost("1");
	green_rock.type = CardType::artifact;
	ActivatedAbilityDef add_g;
	add_g.label = "+G";
	add_g.tap = true;
	add_g.effects = { SpellEffect{ EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green } };
	green_rock.activated_abilities = { add_g };
	catalog.add(green_rock);

	CardDef combo_wrath = make_spell("m12_combo_wrath", "M12 Bad Wrath", "2RG", CardType::sorcery, EffectKind::destroy_all_creatures);
	catalog.add(combo_wrath);

	CardDef combo_beater = make_creature("m12_combo_beater", "M12 Hydra", "2RG", 4, 4, { Keyword::trample });
	catalog.add(combo_beater);

	CardDef combo_modal;
	combo_modal.id = "m12_combo_modal";
	combo_modal.name = "M12 Choice";
	combo_modal.cost = parse_mana_cost("2RG");
	combo_modal.type = CardType::sorcery;
	combo_modal.modal_options = {
		ModalOption{ "Burn", { SpellEffect{ EffectKind::deal_damage, 3, 0, 0, EffectTarget::any } } },
		ModalOption{ "Grow", { SpellEffect{ EffectKind::add_plus_counters, 2, 0, 0, EffectTarget::friendly_creature } } },
	};
	catalog.add(combo_modal);

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	m.players[0].life = 20;
	m.players[1].life = 20;
	m.players[0].library = { "mountain", "forest", "island", "plains" };
	m.players[0].hand = { "m12_combo_wrath", "m12_combo_modal", "m12_combo_beater" };
	add_perm(m, 0, "plains");
	add_perm(m, 0, "plains");
	add_perm(m, 0, "m12_multi_rock");
	add_perm(m, 0, "m12_green_rock");
	add_perm(m, 0, "giant");
	add_perm(m, 0, "bear");

	for (const AiDifficulty diff : { AiDifficulty::veteran, AiDifficulty::master })
	{
		const AiDecision expected = choose_ai_action(m, catalog, 0, diff);
		CHECK(expected.kind == AiActionKind::activate_ability);
		for (const int budget : { 1, 2, 3 })
		{
			AiThinkJob job;
			begin_ai_think(job, m, 0, diff);
			bool saw_multi_producer_stage = false;
			int ticks = 0;
			while (!job.ready && ticks < 200)
			{
				const int before = job.sims_executed;
				const bool done = step_ai_think(job, m, catalog, budget);
				const int delta = job.sims_executed - before;
				CHECK(delta >= 0);
				CHECK(delta <= budget);
				if (job.stage == AiThinkStage::mana_multi_producer)
				{
					saw_multi_producer_stage = true;
				}
				if (done)
				{
					CHECK(job.ready);
				}
				++ticks;
			}
			REQUIRE(job.ready);
			if (budget == 1)
			{
				CHECK(saw_multi_producer_stage);
			}
			CHECK(job.best_decision.kind == expected.kind);
			CHECK(job.best_decision.perm_id == expected.perm_id);
			CHECK(job.best_decision.ability_index == expected.ability_index);
			CHECK(job.best_decision.hand_index == expected.hand_index);
			CHECK(job.best_decision.target == expected.target);
		}
	}
}
