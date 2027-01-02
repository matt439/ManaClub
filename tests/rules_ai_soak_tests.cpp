#include "tests/rules_test_helpers.h"

#include <doctest/doctest.h>

#include "rules/ai.h"
#include "rules/ai_ismcts.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/coach.h"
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

TEST_CASE("deterministic AI-vs-AI soak test terminates and conserves all cards")
{
	const CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> deck_rw = {
		"mountain", "mountain", "mountain", "mountain", "mountain", "mountain", "mountain",
		"mountain", "mountain", "mountain", "plains",	"plains",	"plains",	"plains",
		"plains",	"plains",	"plains",	"plains",	"plains",	"plains",	"runner",
		"runner",	"runner",	"runner",	"knight",	"knight",	"knight",	"knight",
		"guard",	"guard",	"guard",	"guard",	"bolt",		"bolt",		"bolt",
		"bolt",		"buff",		"buff",		"heal",		"heal",
	};
	const std::vector<std::string> deck_bg = {
		"swamp",   "swamp",	  "swamp",	 "swamp",	"swamp",  "swamp",	"swamp",  "swamp",
		"swamp",   "swamp",	  "forest",	 "forest",	"forest", "forest", "forest", "forest",
		"forest",  "forest",  "forest",	 "forest",	"viper",  "viper",	"viper",  "viper",
		"bear",	   "bear",	  "bear",	 "bear",	"giant",  "giant",	"giant",  "giant",
		"destroy", "destroy", "destroy", "destroy", "buff",	  "buff",	"buff",	  "buff",
	};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		MatchState match =
			create_match_with_mulligan(deck_rw, deck_bg, seed * 37, static_cast<int>(seed % 2));
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 4000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				if (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0)
					actor = 0;
				else
					actor = 1;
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

TEST_CASE("deterministic 30-seed AI-vs-AI soak test with v1.1 trigger and counter decks")
{
	const CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> deck_wg = {
		"plains", "plains", "plains",		 "plains",		  "plains",		   "plains",
		"plains", "plains", "plains",		 "plains",		  "forest",		   "forest",
		"forest", "forest", "forest",		 "forest",		  "forest",		   "forest",
		"forest", "forest", "grow_self",	 "grow_self",	  "grow_self",	   "grow_self",
		"mentor", "mentor", "mentor",		 "mentor",		  "surge",		   "surge",
		"surge",  "surge",	"death_counter", "death_counter", "death_counter", "death_counter",
		"guard",  "guard",	"heal",			 "heal",
	};
	const std::vector<std::string> deck_ubr = {
		"island",	  "island",		"island",	  "island",		"island",	  "island",
		"island",	  "swamp",		"swamp",	  "swamp",		"swamp",	  "swamp",
		"swamp",	  "swamp",		"mountain",	  "mountain",	"mountain",	  "mountain",
		"mountain",	  "mountain",	"courier",	  "courier",	"courier",	  "courier",
		"spark_etb",  "spark_etb",	"spark_etb",  "spark_etb",	"death_ping", "death_ping",
		"death_ping", "death_ping", "death_draw", "death_draw", "death_draw", "death_draw",
		"bolt",		  "bolt",		"destroy",	  "destroy",
	};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		MatchState match =
			create_match_with_mulligan(deck_wg, deck_ubr, seed * 101, static_cast<int>(seed % 2));
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				if (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0)
					actor = 0;
				else
					actor = 1;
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

TEST_CASE("deterministic 30-seed AI-vs-AI soak test with token swarm decks respects 4-slot cap")
{
	const CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> deck_tokens_wu = {
		"plains",
		"plains",
		"plains",
		"plains",
		"plains",
		"plains",
		"plains",
		"plains",
		"plains",
		"plains",
		"island",
		"island",
		"island",
		"island",
		"island",
		"island",
		"island",
		"island",
		"island",
		"island",
		"muster",
		"muster",
		"muster",
		"muster",
		"captain",
		"captain",
		"captain",
		"captain",
		"instant_spirits",
		"instant_spirits",
		"instant_spirits",
		"instant_spirits",
		"guard",
		"guard",
		"guard",
		"guard",
		"buff",
		"buff",
		"heal",
		"heal",
	};
	const std::vector<std::string> deck_tokens_rg = {
		"mountain", "mountain", "mountain",	   "mountain",	  "mountain",	 "mountain",
		"mountain", "mountain", "mountain",	   "mountain",	  "forest",		 "forest",
		"forest",	"forest",	"forest",	   "forest",	  "forest",		 "forest",
		"forest",	"forest",	"spark_swarm", "spark_swarm", "spark_swarm", "spark_swarm",
		"runner",	"runner",	"runner",	   "runner",	  "knight",		 "knight",
		"knight",	"knight",	"bear",		   "bear",		  "bear",		 "bear",
		"bolt",		"bolt",		"surge",	   "surge",
	};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		MatchState match = create_match_with_mulligan(deck_tokens_wu, deck_tokens_rg, seed * 211,
													  static_cast<int>(seed % 2), 4);
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor =
					(!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0)
						? 0
						: 1;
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

TEST_CASE("deterministic 30-seed v1.4 AI-vs-AI soak test conserves cards (including exile) and "
		  "respects slot limits")
{
	const CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> deck_v14_wu = {
		"plains",	  "plains",	 "plains",	"plains",  "plains",  "plains",		"island",
		"island",	  "island",	 "island",	"island",  "island",  "dual_wu",	"dual_wu",
		"dual_wu",	  "dual_wu", "paladin", "paladin", "paladin", "battle_cry", "battle_cry",
		"battle_cry", "owl",	 "owl",		"blade",   "blade",	  "wings",		"wings",
		"banish",	  "banish",	 "banish",	"negate",  "negate",  "negate",		"banner",
		"banner",	  "totem",	 "totem",	"heal",	   "heal",
	};
	const std::vector<std::string> deck_v14_brg = {
		"swamp",	  "swamp",	 "swamp",	"swamp",   "mountain", "mountain", "mountain",
		"mountain",	  "forest",	 "forest",	"forest",  "forest",   "dual_ub",  "dual_ub",
		"dual_rg",	  "dual_rg", "dual_rg", "dual_rg", "raider",   "raider",   "raider",
		"rhino",	  "rhino",	 "rhino",	"spider",  "spider",   "spider",   "death_ping",
		"death_ping", "curse",	 "curse",	"blade",   "blade",	   "bolt",	   "bolt",
		"bolt",		  "destroy", "destroy", "bear",	   "bear",
	};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		MatchState match = create_match_with_mulligan(deck_v14_wu, deck_v14_brg, seed * 313,
													  static_cast<int>(seed % 2), 4, 4);
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor =
					(!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0)
						? 0
						: 1;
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

TEST_CASE("v2.0 randomized rules fuzz & invariant soak across AI difficulty tiers")
{
	CardCatalog catalog;
	catalog.add(make_land("plains", "Plains", ManaColor::white));
	catalog.add(make_land("island", "Island", ManaColor::blue));
	catalog.add(make_land("swamp", "Swamp", ManaColor::black));
	catalog.add(make_land("mountain", "Mountain", ManaColor::red));
	catalog.add(make_land("forest", "Forest", ManaColor::green));

	auto add_cr = [&catalog](std::string id, std::string cost, int p, int t,
							 std::initializer_list<Keyword> kws = {}, std::string sub = {})
	{
		CardDef c;
		c.id = id;
		c.name = id;
		c.cost = parse_mana_cost(cost);
		c.type = CardType::creature;
		c.power = p;
		c.toughness = t;
		for (Keyword k : kws)
			c.keywords.add(k);
		if (!sub.empty())
			c.subtypes.push_back(sub);
		catalog.add(c);
	};

	add_cr("sentry", "W", 0, 4, {Keyword::defender}, "soldier");
	add_cr("vanguard", "1W", 2, 2, {Keyword::vigilance}, "soldier");
	add_cr("stalker", "1B", 2, 1, {Keyword::menace});
	add_cr("warden", "2G", 2, 3, {Keyword::hexproof});
	add_cr("golem", "3", 3, 3, {Keyword::indestructible});
	add_cr("sprite", "1U", 2, 1, {Keyword::flash, Keyword::flying});
	add_cr("raider", "2R", 3, 2, {Keyword::haste, Keyword::trample});

	CardDef captain;
	captain.id = "captain";
	captain.name = "Captain";
	captain.cost = parse_mana_cost("2W");
	captain.type = CardType::creature;
	captain.power = 2;
	captain.toughness = 2;
	captain.subtypes = {"soldier"};
	StaticBuffDef sb;
	sb.scope = StaticBuffScope::other_friendly_creatures;
	sb.subtype = "soldier";
	sb.power_delta = 1;
	sb.toughness_delta = 1;
	captain.static_buffs.push_back(sb);
	catalog.add(captain);

	CardDef dork;
	dork.id = "dork";
	dork.name = "Dork";
	dork.cost = parse_mana_cost("G");
	dork.type = CardType::creature;
	dork.power = 0;
	dork.toughness = 1;
	ActivatedAbilityDef ma;
	ma.label = "+G";
	ma.tap = true;
	ma.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green}};
	dork.activated_abilities.push_back(ma);
	catalog.add(dork);

	CardDef pinger;
	pinger.id = "pinger";
	pinger.name = "Pinger";
	pinger.cost = parse_mana_cost("1R");
	pinger.type = CardType::creature;
	pinger.power = 1;
	pinger.toughness = 1;
	ActivatedAbilityDef pa;
	pa.label = "Ping";
	pa.tap = true;
	pa.effects = {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}};
	pinger.activated_abilities.push_back(pa);
	catalog.add(pinger);

	CardDef wrath;
	wrath.id = "wrath";
	wrath.name = "Wrath";
	wrath.cost = parse_mana_cost("3W");
	wrath.type = CardType::sorcery;
	wrath.effects = {SpellEffect{EffectKind::destroy_all_creatures}};
	catalog.add(wrath);

	CardDef sweep;
	sweep.id = "sweep";
	sweep.name = "Sweep";
	sweep.cost = parse_mana_cost("2R");
	sweep.type = CardType::sorcery;
	sweep.effects = {SpellEffect{EffectKind::deal_damage_all, 2}};
	catalog.add(sweep);

	CardDef unsummon;
	unsummon.id = "unsummon";
	unsummon.name = "Unsummon";
	unsummon.cost = parse_mana_cost("U");
	unsummon.type = CardType::instant;
	unsummon.effects = {SpellEffect{EffectKind::bounce_creature, 0, 0, 0, EffectTarget::creature}};
	catalog.add(unsummon);

	CardDef opt;
	opt.id = "opt";
	opt.name = "Opt";
	opt.cost = parse_mana_cost("U");
	opt.type = CardType::instant;
	SpellEffect sc;
	sc.kind = EffectKind::scry;
	sc.amount = 2;
	SpellEffect dr;
	dr.kind = EffectKind::draw_cards;
	dr.amount = 1;
	opt.effects = {sc, dr};
	catalog.add(opt);

	CardDef mill;
	mill.id = "mill";
	mill.name = "Mill";
	mill.cost = parse_mana_cost("1U");
	mill.type = CardType::sorcery;
	mill.effects = {SpellEffect{EffectKind::mill, 3}};
	catalog.add(mill);

	CardDef duress;
	duress.id = "duress";
	duress.name = "Duress";
	duress.cost = parse_mana_cost("1B");
	duress.type = CardType::sorcery;
	duress.effects = {SpellEffect{EffectKind::discard_opponent, 1}};
	catalog.add(duress);

	CardDef raise;
	raise.id = "raise";
	raise.name = "Raise";
	raise.cost = parse_mana_cost("2B");
	raise.type = CardType::sorcery;
	raise.effects = {SpellEffect{EffectKind::reanimate_creature}};
	catalog.add(raise);

	CardDef anthem;
	anthem.id = "anthem";
	anthem.name = "Anthem";
	anthem.cost = parse_mana_cost("2W");
	anthem.type = CardType::enchantment;
	StaticBuffDef ab;
	ab.scope = StaticBuffScope::friendly_creatures;
	ab.power_delta = 1;
	ab.toughness_delta = 1;
	anthem.static_buffs.push_back(ab);
	catalog.add(anthem);

	CardDef smash;
	smash.id = "smash";
	smash.name = "Smash";
	smash.cost = parse_mana_cost("1G");
	smash.type = CardType::instant;
	smash.effects = {SpellEffect{EffectKind::destroy_support}};
	catalog.add(smash);

	const std::vector<std::string> deck_a = {
		"plains", "plains", "plains",	"plains",	"plains",	"plains",  "plains",  "plains",
		"island", "island", "island",	"island",	"island",	"island",  "island",  "island",
		"sentry", "sentry", "vanguard", "vanguard", "vanguard", "captain", "captain", "sprite",
		"sprite", "sprite", "unsummon", "unsummon", "opt",		"opt",	   "opt",	  "mill",
		"mill",	  "wrath",	"wrath",	"anthem",	"anthem",	"golem",   "golem",	  "golem"};
	const std::vector<std::string> deck_b = {
		"swamp",   "swamp",	  "swamp",	 "swamp",  "mountain", "mountain", "mountain", "mountain",
		"forest",  "forest",  "forest",	 "forest", "forest",   "forest",   "forest",   "forest",
		"stalker", "stalker", "stalker", "warden", "warden",   "warden",   "dork",	   "dork",
		"dork",	   "pinger",  "pinger",	 "raider", "raider",   "raider",   "sweep",	   "sweep",
		"duress",  "duress",  "raise",	 "raise",  "smash",	   "smash",	   "golem",	   "golem"};

	const std::array<AiDifficulty, 3> tiers = {AiDifficulty::rookie, AiDifficulty::veteran,
											   AiDifficulty::master};

	for (std::uint64_t seed = 1; seed <= 120; ++seed)
	{
		const AiDifficulty d0 = tiers[static_cast<std::size_t>(seed % 3)];
		const AiDifficulty d1 = tiers[static_cast<std::size_t>((seed / 3) % 3)];
		MatchState match = create_match_with_mulligan(deck_a, deck_b, seed * 9973,
													  static_cast<int>(seed % 2), 4, 4);
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 6000 && match.turn_number <= 220)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor =
					(!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0)
						? 0
						: 1;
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

TEST_CASE("v2.5 AI soak test with all new keywords, triggers, and effects")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("ds_k", "DS Knight", "2W", 2, 2, {Keyword::double_strike}));
	CardDef prm = make_creature("prm", "Prowess", "1U", 1, 2, {Keyword::prowess});
	prm.ward_cost = 1;
	prm.triggers.push_back(
		TriggerDef{TriggerEvent::when_cast_noncreature,
				   {SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
	catalog.add(prm);
	CardDef drain_s =
		make_spell("drain", "Drain", "1B", CardType::sorcery, EffectKind::drain_life, 2);
	catalog.add(drain_s);
	catalog.add(
		make_spell("edict", "Edict", "1B", CardType::sorcery, EffectKind::opponent_sacrifices, 1));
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
	reaper.triggers.push_back(
		TriggerDef{TriggerEvent::when_any_creature_dies,
				   {SpellEffect{EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target}}});
	catalog.add(reaper);

	const std::vector<std::string> deck_a = {
		"plains", "plains", "plains", "plains", "plains", "plains", "plains", "plains",
		"island", "island", "island", "island", "island", "island", "island", "island",
		"ds_k",	  "ds_k",	"ds_k",	  "ds_k",	"prm",	  "prm",	"prm",	  "prm",
		"guard",  "guard",	"guard",  "guard",	"pac",	  "pac",	"pac",	  "pac",
		"draw2",  "draw2",	"freeze", "freeze", "heal",	  "heal",	"owl",	  "owl"};
	const std::vector<std::string> deck_b = {
		"swamp",  "swamp",	"swamp",  "swamp",	"swamp",  "swamp",	"swamp",  "swamp",
		"forest", "forest", "forest", "forest", "forest", "forest", "forest", "forest",
		"reaper", "reaper", "reaper", "reaper", "bear",	  "bear",	"bear",	  "bear",
		"giant",  "giant",	"giant",  "giant",	"drain",  "drain",	"drain",  "drain",
		"edict",  "edict",	"edict",  "clash",	"clash",  "ramp",	"ramp",	  "ramp"};

	const std::array<AiDifficulty, 3> tiers = {AiDifficulty::rookie, AiDifficulty::veteran,
											   AiDifficulty::master};
	for (std::uint64_t seed = 1; seed <= 45; ++seed)
	{
		const AiDifficulty d0 = tiers[static_cast<std::size_t>(seed % 3)];
		const AiDifficulty d1 = tiers[static_cast<std::size_t>((seed / 3) % 3)];
		MatchState match =
			create_match_with_mulligan(deck_a, deck_b, seed * 4211, static_cast<int>(seed % 2));
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor =
					(!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0)
						? 0
						: 1;
			}
			else if (needs_scry_choice(match))
				actor = match.pending_scry()->player;
			else if (needs_forced_discard(match))
				actor = match.pending_discard()->player;
			else if (needs_forced_sacrifice(match))
				actor = match.pending_sacrifice()->player;
			else if (needs_land_fetch(match))
				actor = match.pending_land_fetch()->player;
			else if (needs_trigger_target(match))
				actor = match.pending_triggers.front().controller;
			else if (needs_attacker_declaration(match))
				actor = match.active_player;
			else if (needs_blocker_declaration(match))
				actor = 1 - match.active_player;
			else if (needs_cleanup_discard(match))
				actor = match.active_player;
			else
				actor = match.priority_player;

			const AiDifficulty diff = (actor == 0) ? d0 : d1;
			REQUIRE(step_ai(match, catalog, actor, nullptr, diff));
			CHECK(total_cards_in_match(match) == expected_total);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 200);
	}
}

TEST_CASE("v3.0 AI soak test with Modal, Cycling, Flashback, Sagas, X-cost, Additional Costs, and "
		  "DuelModifiers")
{
	CardCatalog catalog = make_test_catalog();

	CardDef charm;
	charm.id = "charm";
	charm.name = "Spark Charm";
	charm.cost = parse_mana_cost("1R");
	charm.type = CardType::instant;
	charm.modal_options = {
		ModalOption{"Deal 2", {SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any}}},
		ModalOption{"Draw 1",
					{SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}}},
	};
	catalog.add(charm);

	CardDef cycler = make_creature("cycler", "Wind Drifter", "3U", 2, 3, {Keyword::flying});
	cycler.cycling_cost = parse_mana_cost("1U");
	catalog.add(cycler);

	CardDef fb_ping =
		make_spell("fb_ping", "Echo Bolt", "R", CardType::sorcery, EffectKind::deal_damage, 2);
	fb_ping.flashback_cost = parse_mana_cost("2R");
	catalog.add(fb_ping);

	CardDef saga;
	saga.id = "saga_story";
	saga.name = "Heroic Tale";
	saga.cost = parse_mana_cost("1G");
	saga.type = CardType::enchantment;
	saga.saga_chapters = {
		SagaChapterDef{1,
					   "Gain 2",
					   {SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}},
		SagaChapterDef{
			2,
			"Draw 1",
			{SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}}},
		SagaChapterDef{
			3,
			"Drain 2",
			{SpellEffect{EffectKind::drain_life, 2, 0, 0, EffectTarget::default_target}}},
	};
	catalog.add(saga);

	CardDef x_blaze =
		make_spell("x_blaze", "Nova X", "R", CardType::sorcery, EffectKind::deal_damage, 0);
	x_blaze.has_x_cost = true;
	if (x_blaze.effects.empty())
		x_blaze.effects.emplace_back();
	x_blaze.effects[0].use_x = true;
	catalog.add(x_blaze);

	CardDef sac_draw =
		make_spell("sac_draw", "Ritual Draw", "1B", CardType::sorcery, EffectKind::draw_cards, 2);
	sac_draw.additional_cost = AdditionalCostDef{AdditionalCostKind::sacrifice_creature, 1};
	catalog.add(sac_draw);

	CardDef disc_drain =
		make_spell("disc_drain", "Frenzy Drain", "B", CardType::sorcery, EffectKind::drain_life, 3);
	disc_drain.additional_cost = AdditionalCostDef{AdditionalCostKind::discard_card, 1};
	catalog.add(disc_drain);

	const std::vector<std::string> deck_a = {
		"mountain", "mountain", "mountain", "mountain", "mountain", "mountain", "mountain",
		"mountain", "island",	"island",	"island",	"island",	"island",	"island",
		"island",	"island",	"runner",	"runner",	"runner",	"runner",	"knight",
		"knight",	"knight",	"knight",	"owl",		"owl",		"cycler",	"cycler",
		"cycler",	"cycler",	"charm",	"charm",	"charm",	"fb_ping",	"fb_ping",
		"fb_ping",	"x_blaze",	"x_blaze",	"draw2",	"draw2"};
	const std::vector<std::string> deck_b = {
		"swamp",	  "swamp",		"swamp",	"swamp",	"swamp",	  "swamp",
		"swamp",	  "swamp",		"forest",	"forest",	"forest",	  "forest",
		"forest",	  "forest",		"forest",	"forest",	"bear",		  "bear",
		"bear",		  "bear",		"viper",	"viper",	"viper",	  "viper",
		"giant",	  "giant",		"giant",	"giant",	"saga_story", "saga_story",
		"saga_story", "saga_story", "sac_draw", "sac_draw", "disc_drain", "disc_drain",
		"destroy",	  "destroy",	"heal",		"heal"};

	const std::array<DuelModifier, 5> mods = {
		DuelModifier::none,			DuelModifier::turbo_mana,  DuelModifier::fast_start,
		DuelModifier::emblem_power, DuelModifier::emblem_draw,
	};
	const std::array<AiDifficulty, 3> tiers = {AiDifficulty::rookie, AiDifficulty::veteran,
											   AiDifficulty::master};

	for (std::uint64_t seed = 1; seed <= 30; ++seed)
	{
		const DuelModifier mod = mods[static_cast<std::size_t>(seed % mods.size())];
		const AiDifficulty d0 = tiers[static_cast<std::size_t>(seed % 3)];
		const AiDifficulty d1 = tiers[static_cast<std::size_t>((seed / 3) % 3)];
		MatchState match = create_match_with_mulligan(deck_a, deck_b, seed * 7919,
													  static_cast<int>(seed % 2), 4, 4, mod);
		const std::size_t expected_total = total_cards_in_match(match);
		CHECK(expected_total == 80);

		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor =
					(!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0)
						? 0
						: 1;
			}
			else if (needs_scry_choice(match))
				actor = match.pending_scry()->player;
			else if (needs_forced_discard(match))
				actor = match.pending_discard()->player;
			else if (needs_forced_sacrifice(match))
				actor = match.pending_sacrifice()->player;
			else if (needs_land_fetch(match))
				actor = match.pending_land_fetch()->player;
			else if (needs_trigger_target(match))
				actor = match.pending_triggers.front().controller;
			else if (needs_attacker_declaration(match))
				actor = match.active_player;
			else if (needs_blocker_declaration(match))
				actor = 1 - match.active_player;
			else if (needs_cleanup_discard(match))
				actor = match.active_player;
			else
				actor = match.priority_player;

			const AiDifficulty diff = (actor == 0) ? d0 : d1;
			REQUIRE(step_ai(match, catalog, actor, nullptr, diff));
			CHECK(total_cards_in_match(match) == expected_total);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 200);
	}
}

TEST_CASE("wave1c AI combat identical-blocker deduplication and single-attacker path")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("menace_22", "Dread Imp", "1B", 2, 2, {Keyword::menace}));
	catalog.add(make_creature("menace_33", "Dread Stalker", "2R", 3, 3, {Keyword::menace}));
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

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{atk}));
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

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{atk}));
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

		REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{atk}));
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
		CHECK(open_dec.attackers == std::vector<int>{guard_id});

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

TEST_CASE(
	"wave1c AI targeting parity for indestructible, fetch_basic_land, sacrifice, and tap abilities")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("ind_22", "Steel Cub", "2W", 2, 2, {Keyword::indestructible}));
	CardDef x_bolt =
		make_spell("x_bolt", "X Bolt", "R", CardType::instant, EffectKind::deal_damage, 0);
	x_bolt.has_x_cost = true;
	if (x_bolt.effects.empty())
		x_bolt.effects.emplace_back();
	x_bolt.effects[0].use_x = true;
	catalog.add(x_bolt);
	catalog.add(make_spell("fetch_land", "Wild Search", "1G", CardType::sorcery,
						   EffectKind::fetch_basic_land, 1));

	SUBCASE("burn targeting excludes indestructible creatures from lethal kills")
	{
		MatchState m_both;
		m_both.phase = Phase::main_2;
		m_both.active_player = 0;
		m_both.priority_player = 0;
		m_both.players[0].library = {"plains"};
		m_both.players[1].library = {"plains"};
		add_perm(m_both, 1, "ind_22");
		const int bear_id = add_perm(m_both, 1, "bear");
		add_perm(m_both, 0, "mountain");
		m_both.players[0].hand = {"bolt"};

		const AiDecision dec_both = choose_ai_action(m_both, catalog, 0, AiDifficulty::master);
		REQUIRE(dec_both.kind == AiActionKind::cast_spell);
		CHECK(dec_both.target == Target{TargetKind::permanent, bear_id});

		MatchState m_only_ind;
		m_only_ind.phase = Phase::main_2;
		m_only_ind.active_player = 0;
		m_only_ind.priority_player = 0;
		m_only_ind.players[0].library = {"plains"};
		m_only_ind.players[1].library = {"plains"};
		const int ind_id = add_perm(m_only_ind, 1, "ind_22");
		add_perm(m_only_ind, 0, "mountain");
		m_only_ind.players[0].hand = {"bolt"};

		const AiDecision dec_only = choose_ai_action(m_only_ind, catalog, 0, AiDifficulty::master);
		if (dec_only.kind == AiActionKind::cast_spell)
		{
			CHECK(dec_only.target != Target{TargetKind::permanent, ind_id});
		}
	}

	SUBCASE("X-burn ignores indestructible creature for lethal check")
	{
		MatchState m_only_ind;
		m_only_ind.phase = Phase::main_1;
		m_only_ind.active_player = 0;
		m_only_ind.priority_player = 0;
		m_only_ind.players[0].library = {"plains"};
		m_only_ind.players[1].library = {"plains"};
		add_perm(m_only_ind, 1, "ind_22");
		for (int i = 0; i < 4; ++i)
		{
			add_perm(m_only_ind, 0, "mountain");
		}
		m_only_ind.players[0].hand = {"x_bolt"};
		const AiDecision dec_only = choose_ai_action(m_only_ind, catalog, 0, AiDifficulty::master);
		CHECK(dec_only.kind == AiActionKind::pass);

		MatchState m_both;
		m_both.phase = Phase::main_1;
		m_both.active_player = 0;
		m_both.priority_player = 0;
		m_both.players[0].library = {"plains"};
		m_both.players[1].library = {"plains"};
		add_perm(m_both, 1, "ind_22");
		const int bear_id = add_perm(m_both, 1, "bear");
		for (int i = 0; i < 4; ++i)
		{
			add_perm(m_both, 0, "mountain");
		}
		m_both.players[0].hand = {"x_bolt"};
		const AiDecision dec_both = choose_ai_action(m_both, catalog, 0, AiDifficulty::master);
		REQUIRE(dec_both.kind == AiActionKind::cast_spell);
		CHECK(dec_both.target == Target{TargetKind::permanent, bear_id});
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
		trig.effect =
			SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::friendly_creature};
		m.pending_triggers.push_back(trig);

		const AiDecision dec = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		REQUIRE(dec.kind == AiActionKind::choose_trigger_target);
		CHECK(dec.target == Target{TargetKind::permanent, ind_id});
	}

	SUBCASE("fetch_basic_land uses is_basic_land_card and ignores non-basic dual lands")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].library = {"dual_wu", "dual_rg", "dual_wu", "dual_rg"};
		m.players[1].library = {"plains"};
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		m.players[0].hand = {"fetch_land"};

		const AiDecision no_basic = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		CHECK(no_basic.kind == AiActionKind::pass);

		m.players[0].library.push_back("plains");
		const AiDecision with_basic = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		CHECK(with_basic.kind == AiActionKind::cast_spell);
	}

	SUBCASE("AI prefers token for sacrifice_creature, respects lord buff in forced sacrifice, and "
			"keeps 3+ power untapped")
	{
		CardDef sac_draw = make_spell("sac_draw", "Dark Bargain", "1B", CardType::sorcery,
									  EffectKind::draw_cards, 2);
		sac_draw.additional_cost = AdditionalCostDef{AdditionalCostKind::sacrifice_creature, 1};
		catalog.add(sac_draw);

		MatchState m_sac;
		m_sac.phase = Phase::main_1;
		m_sac.active_player = 0;
		m_sac.priority_player = 0;
		m_sac.players[0].library = {"plains", "plains", "plains", "plains", "plains", "plains"};
		m_sac.players[1].library = {"plains"};
		add_perm(m_sac, 0, "bear");
		const int tok_id = add_perm(m_sac, 0, "tok_soldier");
		find_permanent(m_sac, tok_id)->is_token = true;
		add_perm(m_sac, 0, "swamp");
		add_perm(m_sac, 0, "swamp");
		m_sac.players[0].hand = {"sac_draw"};

		const AiDecision sac_dec = choose_ai_action(m_sac, catalog, 0, AiDifficulty::master);
		REQUIRE(sac_dec.kind == AiActionKind::cast_spell);
		CHECK(sac_dec.additional_cost_perm_id == tok_id);

		CardDef knight_11 = make_creature("knight_11", "Squire", "W", 1, 1);
		knight_11.subtypes = {"knight"};
		catalog.add(knight_11);
		CardDef knight_banner;
		knight_banner.id = "knight_banner";
		knight_banner.name = "Order Banner";
		knight_banner.cost = parse_mana_cost("2W");
		knight_banner.type = CardType::enchantment;
		knight_banner.static_buffs.push_back(
			StaticBuffDef{StaticBuffScope::friendly_creatures, "knight", 3, 3, {}});
		catalog.add(knight_banner);

		MatchState m_fsac;
		m_fsac.phase = Phase::main_1;
		m_fsac.active_player = 0;
		m_fsac.priority_player = 0;
		add_perm(m_fsac, 0, "knight_banner");
		add_perm(m_fsac, 0, "knight_11"); // buffed to 4/4
		const int plain_bear = add_perm(m_fsac, 0, "bear");
		m_fsac.set_pending_choice(PendingSacrifice{0, 1});

		const AiDecision fsac_dec = choose_ai_action(m_fsac, catalog, 0, AiDifficulty::master);
		REQUIRE(fsac_dec.kind == AiActionKind::forced_sacrifice);
		CHECK(fsac_dec.perm_id == plain_bear);

		CardDef tapper = make_creature("tapper_33", "Strong Tapper", "2W", 3, 3);
		ActivatedAbilityDef ping_self;
		ping_self.label = "Gain 1";
		ping_self.tap = true;
		ping_self.effects = {
			SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}};
		tapper.activated_abilities.push_back(ping_self);
		catalog.add(tapper);

		MatchState m_tap;
		m_tap.phase = Phase::main_1;
		m_tap.active_player = 0;
		m_tap.priority_player = 0;
		m_tap.players[0].library = {"plains"};
		m_tap.players[1].library = {"plains"};
		add_perm(m_tap, 0, "tapper_33");
		const AiDecision tap_dec = choose_ai_action(m_tap, catalog, 0, AiDifficulty::master);
		CHECK(tap_dec.kind != AiActionKind::activate_ability);
	}
}

TEST_CASE(
	"wave1d: MatchCommand replay parity and check_match_invariants across multi-seed AI games")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("menace_22", "Menace Imp", "1B", 2, 2, {Keyword::menace}));
	CardDef cycler = make_creature("cycle_ogre", "Cycle Ogre", "3R", 3, 2);
	cycler.cycling_cost = parse_mana_cost("1");
	catalog.add(cycler);
	CardDef fb_bolt =
		make_spell("fb_bolt", "Echo Bolt", "R", CardType::instant, EffectKind::deal_damage, 2);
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
		const ReplayResult rr =
			replay_commands(initial, catalog, std::array<MatchCommand, 1>{bad_cmd}, replayed, true);
		CHECK_FALSE(rr.ok);
		CHECK(rr.failed_index == 0);
		CHECK_FALSE(rr.error.empty());
	}

	SUBCASE(
		"multi-seed AI games preserve invariants and replay deterministically to identical states")
	{
		const std::vector<std::string> deck_a{
			"mountain", "mountain", "mountain", "mountain",	  "mountain", "mountain", "mountain",
			"mountain", "plains",	"plains",	"plains",	  "plains",	  "plains",	  "plains",
			"plains",	"runner",	"runner",	"knight",	  "knight",	  "guard",	  "guard",
			"paladin",	"paladin",	"raider",	"battle_cry", "captain",  "bolt",	  "bolt",
			"fb_bolt",	"buff",		"blade",	"cycle_ogre", "muster",	  "heal",	  "dual_rg",
			"dual_rg",	"forest",	"forest",	"bear",		  "rhino",
		};
		const std::vector<std::string> deck_b{
			"island",	  "island",	   "island",	"island",  "island",
			"island",	  "island",	   "island",	"swamp",   "swamp",
			"swamp",	  "swamp",	   "swamp",		"swamp",   "swamp",
			"owl",		  "owl",	   "courier",	"courier", "death_ping",
			"death_draw", "menace_22", "menace_22", "dual_ub", "dual_ub",
			"destroy",	  "freeze",	   "negate",	"draw2",   "banish",
			"curse",	  "wings",	   "totem",		"blade",   "instant_spirits",
			"bear",		  "giant",	   "forest",	"forest",  "viper",
		};

		const std::array<std::pair<std::uint64_t, std::pair<AiDifficulty, AiDifficulty>>, 4> cases{{
			{101u, {AiDifficulty::rookie, AiDifficulty::veteran}},
			{202u, {AiDifficulty::veteran, AiDifficulty::veteran}},
			{303u, {AiDifficulty::veteran, AiDifficulty::master}},
			{404u, {AiDifficulty::master, AiDifficulty::rookie}},
		}};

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
				CHECK(lhs.players[pi].lands_played_this_turn ==
					  rhs.players[pi].lands_played_this_turn);
				CHECK(lhs.players[pi].lost_by_empty_draw == rhs.players[pi].lost_by_empty_draw);
				CHECK(lhs.players[pi].mulligans_taken == rhs.players[pi].mulligans_taken);
				CHECK(lhs.players[pi].mulligan_kept == rhs.players[pi].mulligan_kept);
				CHECK(lhs.players[pi].bottom_cards_needed == rhs.players[pi].bottom_cards_needed);
				CHECK(lhs.player_controls[pi].phase_stops == rhs.player_controls[pi].phase_stops);
				CHECK(lhs.player_controls[pi].auto_pass_mode ==
					  rhs.player_controls[pi].auto_pass_mode);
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
				const int actor =
					needs_blocker_declaration(live)
						? (1 - live.active_player)
						: (live.pending_choice_player().has_value() &&
								   (needs_forced_discard(live) || needs_forced_sacrifice(live) ||
									needs_scry_choice(live) || needs_land_fetch(live) ||
									needs_trigger_target(live))
							   ? *live.pending_choice_player()
							   : (needs_trigger_target(live)
									  ? live.pending_triggers.front().controller
									  : (needs_attacker_declaration(live) ||
												 needs_blocker_order(live) ||
												 needs_cleanup_discard(live)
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
			const ReplayResult rr =
				replay_commands(initial, catalog, live.command_log, replayed, true);
			REQUIRE_MESSAGE(rr.ok, rr.error);
			CHECK(rr.applied_count == live.command_log.size());
			assert_full_state_equal(replayed, live);
		}
	}

	SUBCASE("replay_commands covers mulligan, undo, activate_ability, scry, forced "
			"discard/sacrifice, land fetch, phase stops, and auto-pass")
	{
		auto has_cmd_kind = [](const std::vector<MatchCommand>& cmds, CommandKind target_kind)
		{
			return std::any_of(cmds.begin(), cmds.end(),
							   [target_kind](const MatchCommand& c) noexcept
							   { return c.kind == target_kind; });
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
				CHECK(lhs.players[pi].lands_played_this_turn ==
					  rhs.players[pi].lands_played_this_turn);
				CHECK(lhs.players[pi].mulligans_taken == rhs.players[pi].mulligans_taken);
				CHECK(lhs.players[pi].mulligan_kept == rhs.players[pi].mulligan_kept);
				CHECK(lhs.players[pi].bottom_cards_needed == rhs.players[pi].bottom_cards_needed);
				CHECK(lhs.player_controls[pi].phase_stops == rhs.player_controls[pi].phase_stops);
				CHECK(lhs.player_controls[pi].auto_pass_mode ==
					  rhs.player_controls[pi].auto_pass_mode);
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
				CHECK(lhs.battlefield[bi].plus_one_counters ==
					  rhs.battlefield[bi].plus_one_counters);
				CHECK(lhs.battlefield[bi].attached_to == rhs.battlefield[bi].attached_to);
				CHECK(lhs.battlefield[bi].activated_mask_this_turn ==
					  rhs.battlefield[bi].activated_mask_this_turn);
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
		const ReplayResult rra =
			replay_commands(init_a, catalog, live_a.command_log, replayed_a, true);
		REQUIRE_MESSAGE(rra.ok, rra.error);
		CHECK(rra.applied_count == live_a.command_log.size());
		assert_replay_exact(replayed_a, live_a);

		// Part B: activate_ability, scry, forced discard, forced sacrifice, and land fetch.
		CardDef rp_elf = make_creature("rp_elf", "Replay Elf", "G", 1, 1);
		ActivatedAbilityDef rp_tap_g;
		rp_tap_g.label = "Add G";
		rp_tap_g.tap = true;
		rp_tap_g.effects = {SpellEffect{
			EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green}};
		rp_elf.activated_abilities.push_back(rp_tap_g);
		catalog.add(rp_elf);
		catalog.add(
			make_spell("rp_scry", "Replay Scry", "U", CardType::sorcery, EffectKind::scry, 1));
		catalog.add(make_spell("rp_rot", "Replay Rot", "1B", CardType::sorcery,
							   EffectKind::discard_opponent, 1));
		catalog.add(make_spell("rp_edict", "Replay Edict", "1B", CardType::sorcery,
							   EffectKind::opponent_sacrifices, 1));
		catalog.add(make_spell("rp_ramp", "Replay Ramp", "1G", CardType::sorcery,
							   EffectKind::fetch_basic_land, 1));

		MatchState init_b;
		init_b.phase = Phase::main_1;
		init_b.active_player = 0;
		init_b.priority_player = 0;
		init_b.record_log = false;
		init_b.record_commands = true;
		init_b.players[0].library = {"plains", "island", "swamp", "forest"};
		init_b.players[0].hand = {"rp_scry", "rp_rot", "rp_edict", "rp_ramp"};
		init_b.players[1].hand = {"bear", "giant"};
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
		const ReplayResult rrb =
			replay_commands(init_b, catalog, live_b.command_log, replayed_b, true);
		REQUIRE_MESSAGE(rrb.ok, rrb.error);
		CHECK(rrb.applied_count == live_b.command_log.size());
		assert_replay_exact(replayed_b, live_b);
	}
}

TEST_CASE("wave1d: AI instant timing, mana reservation, activate_equip, multi-effect valuation, "
		  "and step_ai_budgeted parity")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("master AI holds non-lethal instant burn and vanilla creatures during main_1")
	{
		MatchState m_burn;
		m_burn.phase = Phase::main_1;
		m_burn.active_player = 0;
		m_burn.priority_player = 0;
		add_perm(m_burn, 0, "mountain");
		m_burn.players[0].hand = {"bolt"};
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
		m_hold.players[0].hand = {"bear"};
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
		m.players[0].hand = {"negate", "owl"};
		m.players[1].hand = {"bear"};
		const AiDecision dec = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		CHECK(dec.kind == AiActionKind::pass);
	}

	SUBCASE("choose_ai_action selects activate_equip preferring ready attacker over summoning-sick "
			"creature")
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
		m.players[0].library = {"plains"};
		m.players[1].library = {"plains"};

		const AiDecision dec = choose_ai_action(m, catalog, 0, AiDifficulty::veteran);
		REQUIRE(dec.kind == AiActionKind::activate_equip);
		CHECK(dec.perm_id == blade_id);
		CHECK(dec.target == Target{TargetKind::permanent, ready_id});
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
			SpellEffect{
				EffectKind::add_mana, 2, 0, 0, EffectTarget::default_target, {}, ManaColor::green},
			SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target},
		};
		catalog.add(ritual);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "forest");
		m.players[0].hand = {"ritual_draw", "giant"};
		m.players[0].library = {"plains", "forest"};

		const AiDecision dec = choose_ai_action(m, catalog, 0, AiDifficulty::veteran);
		REQUIRE(dec.kind == AiActionKind::cast_spell);
		CHECK(dec.hand_index == 0);
	}

	SUBCASE("step_ai_budgeted spans multiple ticks and matches choose_ai_action exactly")
	{
		CardDef fb_draw =
			make_spell("fb_draw", "Echo Draw", "1U", CardType::sorcery, EffectKind::draw_cards, 1);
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
		base.players[0].hand = {"draw2", "giant", "owl"};
		base.players[0].graveyard = {"fb_draw"};
		base.players[0].library = {"plains", "forest", "island"};
		base.players[1].library = {"plains", "forest", "island"};

		for (const AiDifficulty diff : {AiDifficulty::veteran, AiDifficulty::master})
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
				acted =
					step_ai_budgeted(bud_state, catalog, 0, job, 1, &bud_summary, diff, &complete);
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
		CHECK_FALSE(step_ai_budgeted(stale_state, catalog, 0, job, 1, nullptr,
									 AiDifficulty::veteran, &complete));
		CHECK_FALSE(complete);
		pass_both(stale_state, catalog); // main_1 -> combat_attackers (p0 still acts)
		REQUIRE(needs_attacker_declaration(stale_state));
		std::string stale_summary;
		const AiDecision after_expected =
			choose_ai_action(stale_state, catalog, 0, AiDifficulty::veteran);
		CHECK(step_ai_budgeted(stale_state, catalog, 0, job, 1, &stale_summary,
							   AiDifficulty::veteran, &complete));
		CHECK(complete);
		CHECK(stale_summary == after_expected.summary);
	}
}

TEST_CASE("wave1b: AI main-1 burn hold via effects[], Ward/X reservation, bounded instant "
		  "lookahead, and cached posture")
{
	CardCatalog catalog = make_test_catalog();

	CardDef bolt_arr;
	bolt_arr.id = "bolt_arr";
	bolt_arr.name = "Array Bolt";
	bolt_arr.cost = parse_mana_cost("R");
	bolt_arr.type = CardType::instant;
	bolt_arr.flashback_cost = parse_mana_cost("R");
	bolt_arr.effects = {
		SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any},
	};
	catalog.add(bolt_arr);

	CardDef instant_kill = make_spell("instant_kill", "Instant Doom", "1B", CardType::instant,
									  EffectKind::destroy_creature);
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
	x_burn.effects = {SpellEffect{
		EffectKind::deal_damage, 0, 0, 0, EffectTarget::creature, {}, std::nullopt, true}};
	catalog.add(x_burn);

	CardDef x_burn_any = x_burn;
	x_burn_any.id = "x_burn_any";
	x_burn_any.name = "Flare X";
	if (x_burn_any.effects.empty())
		x_burn_any.effects.emplace_back();
	x_burn_any.effects[0].target = EffectTarget::any;
	catalog.add(x_burn_any);

	SUBCASE("master AI holds non-lethal instant burn defined via effects[] in hand and graveyard "
			"flashback")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"bolt_arr"};
		m.players[1].life = 10;
		CHECK(choose_ai_action(m, catalog, 0, AiDifficulty::master).kind == AiActionKind::pass);

		// Lethal burn defined via effects[] is cast immediately in main_1.
		m.players[1].life = 2;
		CHECK(choose_ai_action(m, catalog, 0, AiDifficulty::master).kind ==
			  AiActionKind::cast_spell);

		// Graveyard flashback non-lethal burn defined via effects[] is held in main_1.
		m.players[0].hand.clear();
		m.players[0].graveyard = {"bolt_arr"};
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
		m_ward.players[0].hand = {"instant_kill", "bear"};
		AiThinkJob job_ward;
		begin_ai_think(job_ward, m_ward, 0, AiDifficulty::master);
		(void)step_ai_think(job_ward, m_ward, catalog, 1);
		REQUIRE(job_ward.has_reserved_mana);
		CHECK(job_ward.reserved_hand_index == 0);
		CHECK(job_ward.reserved_mana.generic == 3);
		CHECK(job_ward.reserved_mana.colored[color_index(ManaColor::black)] == 1);
		CHECK(job_ward.reserved_mana.total() == 4);
		CHECK(choose_ai_action(m_ward, catalog, 0, AiDifficulty::master).kind ==
			  AiActionKind::pass);

		// With 6 lands (enough for bear AND 3B warded kill), AI casts bear.
		add_perm(m_ward, 0, "plains");
		add_perm(m_ward, 0, "plains");
		const AiDecision ward_dec_rich = choose_ai_action(m_ward, catalog, 0, AiDifficulty::master);
		CHECK(ward_dec_rich.kind == AiActionKind::cast_spell);
		CHECK(ward_dec_rich.hand_index == 1);

		// X-aware reservation: creature-targeted x_burn (XR) vs 2/2 creature needs X=2 -> 2R (3
		// total). With 3 lands in main_2, master reserves 2R and does not cast bear (1G, hand_index
		// 1).
		MatchState m_x;
		m_x.phase = Phase::main_2;
		m_x.active_player = 0;
		m_x.priority_player = 0;
		add_perm(m_x, 0, "mountain");
		add_perm(m_x, 0, "forest");
		add_perm(m_x, 0, "plains");
		add_perm(m_x, 1, "bear");
		m_x.players[0].hand = {"x_burn", "bear"};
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
		CHECK(choose_ai_action(m_x, catalog, 0, AiDifficulty::master).kind ==
			  AiActionKind::cast_spell);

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
		m_x_any.players[0].hand = {"x_burn_any", "bear"};
		AiThinkJob job_x_any;
		begin_ai_think(job_x_any, m_x_any, 0, AiDifficulty::master);
		(void)step_ai_think(job_x_any, m_x_any, catalog, 1);
		REQUIRE(job_x_any.has_reserved_mana);
		CHECK(job_x_any.reserved_mana.generic == 1);
		CHECK(job_x_any.reserved_mana.colored[color_index(ManaColor::red)] == 1);
		CHECK(job_x_any.reserved_mana.total() == 2);
	}

	SUBCASE("bounded instant/flash 1-ply lookahead caps instant_sims_executed at 6 and caches "
			"BoardPosture in AiThinkJob")
	{
		CardDef flash_bear =
			make_creature("flash_bear", "Ambush Bear", "1G", 2, 2, {Keyword::flash});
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
		add_perm(m, 1, "bear");	 // 2/2
		add_perm(m, 1, "island");
		add_perm(m, 1, "island");
		m.players[0].hand = {
			"flash_bear", "flash_bear", "flash_bear", "flash_bear", "bolt", "bolt", "heal", "heal",
		};
		m.players[0].library = {"plains", "forest"};
		m.players[1].library = {"plains", "forest"};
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

TEST_CASE("wave1a: PendingChoice variant partition and multi-seed exclusivity soak")
{
	static_assert(std::is_same_v<decltype(MatchState::config), MatchRulesConfig>);
	static_assert(std::is_same_v<decltype(MatchState::stats), MatchStats>);
	static_assert(
		std::is_same_v<decltype(MatchState::pending_choice), std::optional<PendingChoice>>);
	static_assert(std::variant_size_v<PendingChoice> == 5);
	static_assert(
		std::is_same_v<PendingChoice, std::variant<PendingScry, PendingDiscard, PendingSacrifice,
												   PendingLandFetch, PendingTriggerTarget>>);

	auto count_active_pending_choices = [](const MatchState& s) noexcept -> int
	{
		return (needs_scry_choice(s) ? 1 : 0) + (needs_forced_discard(s) ? 1 : 0) +
			   (needs_forced_sacrifice(s) ? 1 : 0) + (needs_land_fetch(s) ? 1 : 0) +
			   (needs_trigger_target(s) ? 1 : 0);
	};

	CardCatalog catalog = make_test_catalog();

	CardDef scry_draw =
		make_spell("opt_soak", "Soak Opt", "U", CardType::sorcery, EffectKind::none);
	scry_draw.effects = {
		SpellEffect{EffectKind::scry, 1, 0, 0, EffectTarget::default_target},
		SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target},
	};
	catalog.add(scry_draw);

	CardDef mind_rot = make_spell("rot_soak", "Soak Rot", "1B", CardType::sorcery,
								  EffectKind::discard_opponent, 1);
	catalog.add(mind_rot);

	CardDef double_edict = make_spell("edict2_soak", "Double Edict", "1B", CardType::sorcery,
									  EffectKind::opponent_sacrifices, 2);
	catalog.add(double_edict);

	CardDef ramp_soak = make_spell("ramp_soak", "Soak Ramp", "1G", CardType::sorcery,
								   EffectKind::fetch_basic_land, 1);
	catalog.add(ramp_soak);

	CardDef dying_ping = make_creature("dying_ping", "Death Spark", "B", 1, 1);
	dying_ping.triggers.push_back(
		TriggerDef{TriggerEvent::when_dies,
				   {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}}});
	catalog.add(dying_ping);

	CardDef etb_ping = make_creature("etb_ping", "Spark Scout", "1R", 2, 1);
	etb_ping.triggers.push_back(
		TriggerDef{TriggerEvent::when_enters,
				   {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}}});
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
		m.players[0].hand = {"edict2_soak"};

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

		REQUIRE(choose_trigger_target(m, catalog, 1, Target{TargetKind::player, 0}));
		CHECK_FALSE(m.has_pending_choice());
		CHECK(count_active_pending_choices(m) == 0);

		// check_match_invariants rejects invalid PendingTriggerTarget bounds and controller
		// mismatch.
		MatchState bad_trig_choice;
		bad_trig_choice.set_pending_choice(PendingTriggerTarget{0, 0});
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

		// PendingSacrifice clears without deadlock when sacrificing a toughness lord kills
		// remaining creatures via SBAs.
		CardDef t_lord = make_creature("sac_t_lord", "Shield Captain", "1W", 2, 2);
		t_lord.static_buffs.push_back(
			StaticBuffDef{StaticBuffScope::other_friendly_creatures, "", 0, 1, {}});
		catalog.add(t_lord);

		CardDef edict_after =
			make_spell("edict2_after", "Edict Drain", "1B", CardType::sorcery, EffectKind::none);
		edict_after.effects = {
			SpellEffect{EffectKind::opponent_sacrifices, 2, 0, 0, EffectTarget::default_target},
			SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target},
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
		m_dl.players[0].hand = {"edict2_after"};

		REQUIRE(cast_spell(m_dl, catalog, 0, 0));
		pass_both(m_dl, catalog);
		// Three creatures > 2 required sacrifices opens PendingSacrifice (<= 2 auto-sacrifices
		// all).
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
			"plains",	 "plains",	  "island",		 "island",		"island",	   "swamp",
			"swamp",	 "swamp",	  "mountain",	 "mountain",	"forest",	   "forest",
			"plains",	 "island",	  "swamp",		 "mountain",	"forest",	   "plains",
			"island",	 "swamp",	  "opt_soak",	 "opt_soak",	"opt_soak",	   "rot_soak",
			"rot_soak",	 "rot_soak",  "edict2_soak", "edict2_soak", "edict2_soak", "ramp_soak",
			"ramp_soak", "ramp_soak", "dying_ping",	 "dying_ping",	"dying_ping",  "etb_ping",
			"etb_ping",	 "etb_ping",  "bear",		 "bear",
		};
		int observed_pending_boundaries = 0;
		for (std::uint64_t seed = 1; seed <= 8; ++seed)
		{
			MatchState match = create_match_with_mulligan(deck, deck, 5000ULL + seed * 37ULL,
														  static_cast<int>(seed % 2));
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
					actor = (!match.players[0].mulligan_kept ||
							 match.players[0].bottom_cards_needed > 0)
								? 0
								: 1;
				}
				else if (const std::optional<int> cp = match.pending_choice_player();
						 cp.has_value())
				{
					actor = *cp;
				}
				else if (needs_attacker_declaration(match) || needs_blocker_order(match) ||
						 needs_cleanup_discard(match))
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

TEST_CASE("wave1c: multi-seed PendingChoice exclusivity soak across v4.0 mechanics")
{
	static_assert(std::is_same_v<std::variant_alternative_t<0, PendingChoice>, PendingScry>);
	static_assert(std::is_same_v<std::variant_alternative_t<1, PendingChoice>, PendingDiscard>);
	static_assert(std::is_same_v<std::variant_alternative_t<2, PendingChoice>, PendingSacrifice>);
	static_assert(std::is_same_v<std::variant_alternative_t<3, PendingChoice>, PendingLandFetch>);
	static_assert(
		std::is_same_v<std::variant_alternative_t<4, PendingChoice>, PendingTriggerTarget>);
	static_assert(std::variant_size_v<PendingChoice> == 5);

	auto count_active_pending_choices = [](const MatchState& s) noexcept -> int
	{
		return (needs_scry_choice(s) ? 1 : 0) + (needs_forced_discard(s) ? 1 : 0) +
			   (needs_forced_sacrifice(s) ? 1 : 0) + (needs_land_fetch(s) ? 1 : 0) +
			   (needs_trigger_target(s) ? 1 : 0);
	};

	CardCatalog catalog = make_test_catalog();
	CardDef shield_c = make_creature("v4_shield", "Aegis Monk", "1W", 2, 2, {Keyword::prowess});
	shield_c.protection_colors.add(ManaColor::red);
	shield_c.triggers.push_back(
		TriggerDef{TriggerEvent::when_leaves_battlefield,
				   {SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
	catalog.add(shield_c);

	CardDef zero_hydra = make_creature("v4_hydra", "Seed Hydra", "G", 0, 0);
	zero_hydra.replacements.push_back(
		ReplacementDef{ReplacementKind::enters_with_plus_counters, 2, true, true});
	zero_hydra.triggers.push_back(
		TriggerDef{TriggerEvent::when_cast_self,
				   {SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
	catalog.add(zero_hydra);

	CardDef warded_cat = make_creature("v4_cat", "Prism Cat", "1G", 1, 2);
	warded_cat.replacements.push_back(
		ReplacementDef{ReplacementKind::prevent_next_damage, 2, true, true});
	warded_cat.triggers.push_back(
		TriggerDef{TriggerEvent::when_cast_creature,
				   {SpellEffect{EffectKind::add_charge_counters, 1, 0, 0, EffectTarget::self}}});
	catalog.add(warded_cat);

	CardDef exiler = make_creature("v4_exiler", "Void Stalker", "1B", 2, 1);
	exiler.replacements.push_back(
		ReplacementDef{ReplacementKind::exile_instead_of_graveyard, 0, true, true});
	catalog.add(exiler);

	CardDef shield_sp = make_spell("v4_shield_sp", "Ward Burst", "W", CardType::instant,
								   EffectKind::add_shield_counters, 1);
	if (shield_sp.effects.empty())
		shield_sp.effects.emplace_back();
	shield_sp.effects[0].target = EffectTarget::friendly_creature;
	catalog.add(shield_sp);

	CardDef minus_sp = make_spell("v4_minus_sp", "Wither Drop", "B", CardType::instant,
								  EffectKind::add_minus_counters, 1);
	catalog.add(minus_sp);

	CardDef stun_sp = make_spell("v4_stun_sp", "Chill Pulse", "U", CardType::instant,
								 EffectKind::add_stun_counters, 1);
	catalog.add(stun_sp);

	CardDef kw_sp = make_spell("v4_kw_sp", "Feather Mark", "W", CardType::instant,
							   EffectKind::add_keyword_counter);
	kw_sp.effects[0].grants_keywords.add(Keyword::flying);
	catalog.add(kw_sp);

	CardDef fog_sp = make_spell("v4_fog", "Dense Fog", "G", CardType::instant,
								EffectKind::prevent_combat_damage);
	catalog.add(fog_sp);

	CardDef edict_sp = make_spell("v4_edict", "Hex Edict", "1B", CardType::sorcery,
								  EffectKind::opponent_sacrifices, 1);
	catalog.add(edict_sp);

	CardDef scry_sp = make_spell("v4_scry", "Peek", "U", CardType::sorcery, EffectKind::scry, 1);
	catalog.add(scry_sp);

	CardDef rot_sp =
		make_spell("v4_rot", "Shred", "1B", CardType::sorcery, EffectKind::discard_opponent, 1);
	catalog.add(rot_sp);

	CardDef ramp_sp = make_spell("v4_ramp", "Scout Land", "1G", CardType::sorcery,
								 EffectKind::fetch_basic_land, 1);
	catalog.add(ramp_sp);

	const std::vector<std::string> deck = {
		"plains",	   "plains",	  "plains",		"island",	  "island",		  "island",
		"swamp",	   "swamp",		  "swamp",		"mountain",	  "mountain",	  "forest",
		"forest",	   "forest",	  "v4_shield",	"v4_shield",  "v4_hydra",	  "v4_hydra",
		"v4_cat",	   "v4_cat",	  "v4_exiler",	"v4_exiler",  "v4_shield_sp", "v4_shield_sp",
		"v4_minus_sp", "v4_minus_sp", "v4_stun_sp", "v4_stun_sp", "v4_kw_sp",	  "v4_fog",
		"v4_edict",	   "v4_edict",	  "v4_scry",	"v4_rot",	  "v4_ramp",	  "bolt",
		"destroy",	   "bear",		  "bear",		"runner",
	};

	ModifierFlags mods;
	mods.add(ModifierFlag::turbo_mana);
	mods.add(ModifierFlag::emblem_power);
	MatchRuleOverrides ov;
	ov.sides[0].emblems.push_back(EmblemDef{
		"soak_emb",
		"Soak Emblem",
		{},
		{TriggerDef{TriggerEvent::at_upkeep,
					{SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}}}});

	int observed_boundaries = 0;
	for (std::uint64_t seed = 1; seed <= 8; ++seed)
	{
		MatchState m = create_match_with_mulligan(deck, deck, 9000ULL + seed * 53ULL,
												  static_cast<int>(seed % 2), 4, 4, mods, ov);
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
			REQUIRE(step_ai(m, catalog, actor, nullptr, AiDifficulty::veteran));
			++steps;
		}
		CHECK(count_active_pending_choices(m) <= 1);
	}
	CHECK(observed_boundaries > 0);
}

TEST_CASE("w6a: AI mulligan does not softlock at opening hand sizes 0, 1, or 2 (F0104)")
{
	CardCatalog catalog = make_test_catalog();
	const std::vector<std::string> zero_land_deck(20, "bear");

	for (const int hand_size : {0, 1, 2})
	{
		MatchRuleOverrides ov;
		ov.sides[0].starting_hand_size = hand_size;
		ov.sides[1].starting_hand_size = 7;

		MatchState m = create_match_with_mulligan(
			zero_land_deck, zero_land_deck, 4104ULL + static_cast<std::uint64_t>(hand_size), 0,
			default_max_creature_slots, default_max_support_slots, ModifierFlags{}, ov);

		if (hand_size == 0)
		{
			CHECK_FALSE(can_mulligan(m, 0));
		}
		else
		{
			CHECK(can_mulligan(m, 0));
		}

		for (int step = 0; step < 5 && m.phase == Phase::mulligan && !m.players[0].mulligan_kept;
			 ++step)
		{
			REQUIRE(step_ai(m, catalog, 0, nullptr, AiDifficulty::veteran));
		}
		CHECK(m.players[0].mulligan_kept);
		CHECK(m.players[0].mulligans_taken <= hand_size);
		CHECK_FALSE(can_mulligan(m, 0));
	}
}

TEST_CASE(
	"w6a: AI blocker beam breaks ties deterministically independent of battlefield order (F0136)")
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
		const std::array<int, 2> atks = {atk_a, atk_b};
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
	catalog.add(make_spell("f0080_fog", "Canopy Haze", "G", CardType::instant,
						   EffectKind::prevent_combat_damage));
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
		m.combat.attackers = {atk_id};
		m.combat.attackers_declared = true;
		m.combat.blockers_declared = true;
		m.players[1].hand = {"f0080_fog"};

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
		m.combat.attackers = {atk_id};
		m.combat.attackers_declared = true;
		m.combat.blockers_declared = true;
		m.players[1].hand = {"f0080_fog"};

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
	heal_ab.effects = {SpellEffect{EffectKind::gain_life, 2}};
	free_heal.activated_abilities.push_back(heal_ab);
	catalog.add(free_heal);

	CardDef free_scry;
	free_scry.id = "f0105_scry";
	free_scry.name = "Endless Lens";
	free_scry.cost = parse_mana_cost("1");
	free_scry.type = CardType::artifact;
	ActivatedAbilityDef scry_ab;
	scry_ab.label = "Scry 1";
	scry_ab.effects = {SpellEffect{EffectKind::scry, 1}};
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
		m.players[0].library = {"plains", "island", "swamp"};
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

TEST_CASE("d4a: AI does not self-target flashback return_from_graveyard (F0073)")
{
	CardCatalog catalog = make_test_catalog();
	CardDef reclaim = make_spell("f0073_reclaim", "Soul Reclaim", "5B", CardType::sorcery,
								 EffectKind::return_from_graveyard, 1);
	reclaim.flashback_cost = parse_mana_cost("1B");
	catalog.add(reclaim);

	const std::array<AiDifficulty, 3> diffs = {AiDifficulty::rookie, AiDifficulty::veteran,
											   AiDifficulty::master};
	for (const AiDifficulty diff : diffs)
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "swamp");
		add_perm(m, 1, "swamp");
		m.players[1].graveyard = {"plains", "f0073_reclaim"};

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
		m.players[1].graveyard = {"f0073_reclaim"};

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
	ping.effects = {SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::creature}};
	util_land.activated_abilities.push_back(ping);
	catalog.add(util_land);

	CardDef mana_util = make_land("f0074_mana_util", "Flame Basin", ManaColor::red);
	ActivatedAbilityDef add_r;
	add_r.label = "Add R";
	add_r.tap = true;
	add_r.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red}};
	mana_util.activated_abilities.push_back(add_r);
	catalog.add(mana_util);

	catalog.add(
		make_spell("f0074_burn", "Bolt", "1R", CardType::instant, EffectKind::deal_damage, 3));

	CardDef warded = make_creature("f0074_warded", "Ward Bear", "1G", 2, 2);
	warded.ward_cost = 1;
	catalog.add(warded);

	// Alone, tapping the utility land cannot also pay Ward 1.
	for (const AiDifficulty diff : {AiDifficulty::rookie, AiDifficulty::veteran})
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
		CHECK(d.target == Target{TargetKind::permanent, ward_id});
		CHECK(apply_ai_decision(m, catalog, 1, d));
	}

	// score_add_mana_unlock must not double-count tapping mana_util to unlock a 1R spell.
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "f0074_mana_util");
		m.players[1].hand = {"f0074_burn"};

		const AiDecision d = choose_ai_action(m, catalog, 1, AiDifficulty::rookie);
		CHECK(d.kind != AiActionKind::activate_ability);
	}
}

TEST_CASE(
	"d4a: AI evaluates duplicate permanents with activated fight using each instance_id (F0077)")
{
	CardCatalog catalog = make_test_catalog();
	CardDef brawler = make_creature("f0077_brawler", "Arena Brawler", "1G", 1, 1);
	ActivatedAbilityDef fight_ab;
	fight_ab.label = "Fight";
	fight_ab.mana_cost = parse_mana_cost("G");
	fight_ab.tap = true;
	fight_ab.effects = {SpellEffect{EffectKind::fight, 0}};
	brawler.activated_abilities.push_back(fight_ab);
	catalog.add(brawler);
	catalog.add(make_creature("f0077_brute", "Cave Brute", "2G", 3, 3));

	// Copy 1 (weak 1/1) precedes Copy 2 (4/4): AI must pick Copy 2.
	for (const AiDifficulty diff : {AiDifficulty::rookie, AiDifficulty::veteran})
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
		CHECK(d.target == Target{TargetKind::permanent, brute_id});
		CHECK(apply_ai_decision(m, catalog, 1, d));
	}

	// Copy 1 (4/4) is tapped/unavailable; Copy 2 (1/1) must NOT fight the 3/3.
	for (const AiDifficulty diff : {AiDifficulty::rookie, AiDifficulty::veteran})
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

TEST_CASE("d4a: is_supported_emblem_trigger_event matches watcher events and AI eval skips "
		  "unsupported (F0127)")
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
		TriggerEvent::when_enters,	  TriggerEvent::when_dies,
		TriggerEvent::when_attacks,	  TriggerEvent::when_deals_combat_damage,
		TriggerEvent::when_blocks,	  TriggerEvent::when_becomes_blocked,
		TriggerEvent::when_cast_self, TriggerEvent::when_leaves_battlefield,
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
		emb.triggers.push_back(TriggerDef{ev, {SpellEffect{EffectKind::draw_cards, 2}}});
		with_emb.config.overrides.sides[0].emblems.push_back(emb);
		CHECK(evaluate_board(with_emb, catalog, 0) == base_score);
	}

	MatchState with_upkeep = base;
	EmblemDef upkeep_emb;
	upkeep_emb.id = "f0127_upkeep";
	upkeep_emb.triggers.push_back(
		TriggerDef{TriggerEvent::at_upkeep, {SpellEffect{EffectKind::draw_cards, 2}}});
	with_upkeep.config.overrides.sides[0].emblems.push_back(upkeep_emb);
	CHECK(evaluate_board(with_upkeep, catalog, 0) > base_score);

	// Unsupported combat emblem trigger does not fire when declaring attackers.
	MatchState atk_state = base;
	EmblemDef atk_emb;
	atk_emb.id = "f0127_atk_emb";
	atk_emb.triggers.push_back(
		TriggerDef{TriggerEvent::when_attacks, {SpellEffect{EffectKind::gain_life, 5}}});
	atk_state.config.overrides.sides[0].emblems.push_back(atk_emb);
	const std::array<int, 1> atks = {atk_id};
	REQUIRE(declare_attackers(atk_state, catalog, 0, atks));
	CHECK(atk_state.stack.empty());
	CHECK(atk_state.players[0].life == 20);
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
		m.players[0].hand = {"bolt", "bear", "mountain"};
		m.players[0].library = {"plains", "forest", "island"};
		m.players[1].hand = {"negate", "giant", "destroy"};
		m.players[1].library = {"plains", "island", "swamp", "mountain", "forest", "rhino"};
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
	b.players[1].hand = {"owl", "heal", "banner"};
	std::reverse(b.players[1].library.begin(), b.players[1].library.end());
	std::swap(b.players[1].library[1], b.players[1].library[4]);

	for (const AiDifficulty diff :
		 {AiDifficulty::rookie, AiDifficulty::veteran, AiDifficulty::master})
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
	add_r.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red}};
	ActivatedAbilityDef add_u;
	add_u.label = "+U";
	add_u.tap = true;
	add_u.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::blue}};
	multi_rock.activated_abilities = {add_r, add_u};
	catalog.add(multi_rock);

	CardDef green_rock;
	green_rock.id = "m12_green_rock";
	green_rock.name = "M12 Moss Rock";
	green_rock.cost = parse_mana_cost("1");
	green_rock.type = CardType::artifact;
	ActivatedAbilityDef add_g;
	add_g.label = "+G";
	add_g.tap = true;
	add_g.effects = {SpellEffect{
		EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::green}};
	green_rock.activated_abilities = {add_g};
	catalog.add(green_rock);

	CardDef combo_wrath = make_spell("m12_combo_wrath", "M12 Bad Wrath", "2RG", CardType::sorcery,
									 EffectKind::destroy_all_creatures);
	catalog.add(combo_wrath);

	CardDef combo_beater =
		make_creature("m12_combo_beater", "M12 Hydra", "2RG", 4, 4, {Keyword::trample});
	catalog.add(combo_beater);

	CardDef combo_modal;
	combo_modal.id = "m12_combo_modal";
	combo_modal.name = "M12 Choice";
	combo_modal.cost = parse_mana_cost("2RG");
	combo_modal.type = CardType::sorcery;
	combo_modal.modal_options = {
		ModalOption{"Burn", {SpellEffect{EffectKind::deal_damage, 3, 0, 0, EffectTarget::any}}},
		ModalOption{
			"Grow",
			{SpellEffect{EffectKind::add_plus_counters, 2, 0, 0, EffectTarget::friendly_creature}}},
	};
	catalog.add(combo_modal);

	MatchState m;
	m.phase = Phase::main_1;
	m.active_player = 0;
	m.priority_player = 0;
	m.players[0].life = 20;
	m.players[1].life = 20;
	m.players[0].library = {"mountain", "forest", "island", "plains"};
	m.players[0].hand = {"m12_combo_wrath", "m12_combo_modal", "m12_combo_beater"};
	add_perm(m, 0, "plains");
	add_perm(m, 0, "plains");
	add_perm(m, 0, "m12_multi_rock");
	add_perm(m, 0, "m12_green_rock");
	add_perm(m, 0, "giant");
	add_perm(m, 0, "bear");

	for (const AiDifficulty diff : {AiDifficulty::veteran, AiDifficulty::master})
	{
		const AiDecision expected = choose_ai_action(m, catalog, 0, diff);
		CHECK(expected.kind == AiActionKind::activate_ability);
		for (const int budget : {1, 2, 3})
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

TEST_CASE("AiProfile personality, mulligan bounds, honest tells, and lookahead toggle")
{
	SUBCASE("from_difficulty and clamp_to_valid_ranges enforce bounds")
	{
		AiProfile rookie = AiProfile::from_difficulty(AiDifficulty::rookie);
		AiProfile master = AiProfile::from_difficulty(AiDifficulty::master);
		CHECK_FALSE(rookie.use_lookahead);
		CHECK(master.use_lookahead);

		AiProfile wild;
		wild.aggression = 99.0f;
		wild.patience = -5.0f;
		wild.mulligan_min_lands = 8;
		wild.mulligan_max_lands = 1;
		wild.max_mulligans = 99;
		wild.max_instant_lookahead_sims = -3;
		wild.clamp_to_valid_ranges();
		CHECK(wild.aggression <= 2.0f);
		CHECK(wild.patience >= 0.0f);
		CHECK(wild.mulligan_min_lands <= wild.mulligan_max_lands);
		CHECK(wild.max_mulligans <= 4);
		CHECK(wild.max_instant_lookahead_sims >= 0);
	}

	SUBCASE("aggro vs control mulligan and honest mulligan tells")
	{
		const CardCatalog catalog = make_test_catalog();
		MatchState m;
		m.phase = Phase::mulligan;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].mulligan_kept = false;
		m.players[0].mulligans_taken = 0;
		m.players[0].hand = {"mountain", "mountain", "mountain", "mountain",
							 "mountain", "knight",	 "bear"};
		m.players[0].library = {"runner", "bolt", "mountain", "plains"};
		m.players[1].mulligan_kept = true;

		AiProfile aggro = AiProfile::from_difficulty(AiDifficulty::veteran);
		aggro.aggression = 1.8f;
		aggro.mulligan_min_lands = 2;
		aggro.mulligan_max_lands = 3;
		aggro.mulligan_curve_cap = 3;
		const AiDecision d_aggro = choose_ai_action(m, catalog, 0, AiDifficulty::veteran, &aggro);
		CHECK(d_aggro.kind == AiActionKind::mulligan);
		CHECK(d_aggro.tell_kind == AiTellKind::mulligan_aggro);

		AiProfile control = AiProfile::from_difficulty(AiDifficulty::veteran);
		control.patience = 1.7f;
		control.mulligan_min_lands = 3;
		control.mulligan_max_lands = 5;
		control.mulligan_curve_cap = 0;
		const AiDecision d_ctrl = choose_ai_action(m, catalog, 0, AiDifficulty::veteran, &control);
		CHECK(d_ctrl.kind == AiActionKind::keep);
		CHECK(d_ctrl.tell_kind == AiTellKind::mulligan_keep);
	}

	SUBCASE("all_in_attack honest tell and use_lookahead toggle")
	{
		const CardCatalog catalog = make_test_catalog();
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 6;
		add_perm(m, 0, "knight");
		add_perm(m, 0, "runner");
		add_perm(m, 0, "bear");

		AiProfile aggro = AiProfile::from_difficulty(AiDifficulty::master);
		aggro.aggression = 1.8f;
		aggro.risk_tolerance = 1.6f;
		const AiDecision d_all_in = choose_ai_action(m, catalog, 0, AiDifficulty::master, &aggro);
		CHECK(d_all_in.kind == AiActionKind::declare_attackers);
		CHECK(d_all_in.attackers.size() == 3u);
		CHECK(d_all_in.tell_kind == AiTellKind::all_in_attack);

		AiProfile no_lookahead = aggro;
		no_lookahead.use_lookahead = false;
		const AiDecision d_fast =
			choose_ai_action(m, catalog, 0, AiDifficulty::master, &no_lookahead);
		CHECK(d_fast.kind == AiActionKind::declare_attackers);
		CHECK(d_fast.attackers.size() == 3u);
	}

	SUBCASE("holding_mana honest tell when reserving mana for instant")
	{
		const CardCatalog catalog = make_test_catalog();
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].hand = {"bolt"};
		add_perm(m, 0, "mountain");
		add_perm(m, 1, "bear");

		AiProfile patient = AiProfile::from_difficulty(AiDifficulty::master);
		patient.patience = 2.0f;
		patient.aggression = 0.5f;
		AiThinkJob job;
		begin_ai_think(job, m, 0, AiDifficulty::master, &patient);
		while (!job.ready)
		{
			(void)step_ai_think(job, m, catalog, 8, &patient);
		}
		if (job.best_decision.kind == AiActionKind::pass && job.has_reserved_mana)
		{
			CHECK(job.best_decision.tell_kind == AiTellKind::holding_mana);
		}
		else
		{
			CHECK(job.best_decision.tell_kind != AiTellKind::all_in_attack);
		}
	}
}

TEST_CASE("M13 fair determinized ISMCTS zero-leak invariance, budget compliance, and invariants")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("AiProfile beam defaults and clamping")
	{
		const AiProfile rookie = AiProfile::from_difficulty(AiDifficulty::rookie);
		const AiProfile veteran = AiProfile::from_difficulty(AiDifficulty::veteran);
		const AiProfile master = AiProfile::from_difficulty(AiDifficulty::master);
		CHECK(rookie.search_beam_width == 0);
		CHECK(rookie.ismcts_determinizations == 0);
		CHECK(veteran.search_beam_width == 3);
		CHECK(veteran.ismcts_determinizations == 1);
		CHECK(master.search_beam_width == 5);
		CHECK(master.ismcts_determinizations == 3);

		AiProfile wild;
		wild.search_beam_width = 999;
		wild.ismcts_determinizations = -4;
		wild.clamp_to_valid_ranges();
		CHECK(wild.search_beam_width == 12);
		CHECK(wild.ismcts_determinizations == 0);
	}

	SUBCASE("sample_determinization obeys invariants and never leaks opponent hidden cards")
	{
		MatchState a;
		a.phase = Phase::main_1;
		a.active_player = 0;
		a.priority_player = 0;
		a.players[0].life = 20;
		a.players[1].life = 20;
		a.players[0].mulligan_kept = true;
		a.players[1].mulligan_kept = true;
		a.players[0].hand = {"bolt", "bear"};
		a.players[0].library = {"mountain", "forest", "runner", "knight"};
		a.players[1].hand = {"giant", "destroy"};
		a.players[1].library = {"swamp", "swamp", "viper", "bear"};
		add_perm(a, 0, "mountain");
		add_perm(a, 0, "forest");
		add_perm(a, 0, "forest");
		add_perm(a, 1, "swamp");
		add_perm(a, 1, "forest");
		a.players[1].graveyard = {"viper"};

		MatchState b = a;
		// Completely replace/permute opponent's hidden hand & library.
		b.players[1].hand = {"heal", "plains"};
		b.players[1].library = {"island", "owl", "draw2", "guard"};

		const std::vector<std::string> prior = {"swamp", "swamp", "forest", "forest",
												"viper", "viper", "bear",	"giant",
												"destroy"};

		const PlayerMatchView view_a = make_player_view(a, 0, &catalog);
		const PlayerMatchView view_b = make_player_view(b, 0, &catalog);

		MatchState det_a;
		MatchState det_b;
		sample_determinization(view_a, catalog, prior, 424242ULL, det_a);
		sample_determinization(view_b, catalog, prior, 424242ULL, det_b);

		std::string err_a;
		std::string err_b;
		CHECK_MESSAGE(check_match_invariants(det_a, catalog, &err_a), err_a);
		CHECK_MESSAGE(check_match_invariants(det_b, catalog, &err_b), err_b);
		CHECK(det_a.players[1].hand == det_b.players[1].hand);
		CHECK(det_a.players[1].library == det_b.players[1].library);
		CHECK(det_a.players[0].hand == a.players[0].hand);
		CHECK(det_a.players[0].library.size() == a.players[0].library.size());
		CHECK(det_a.players[1].hand.size() == a.players[1].hand.size());
		CHECK(det_a.players[1].library.size() == a.players[1].library.size());

		// Also verify drawing without replacement respected the revealed graveyard viper.
		int viper_count_hidden = 0;
		for (const std::string& cid : det_a.players[1].hand)
		{
			if (cid == "viper")
				++viper_count_hidden;
		}
		for (const std::string& cid : det_a.players[1].library)
		{
			if (cid == "viper")
				++viper_count_hidden;
		}
		CHECK(viper_count_hidden <= 1);

		// Empty prior pool fallback (revealed opponent colors only).
		MatchState det_fallback;
		sample_determinization(view_a, catalog, {}, 99999ULL, det_fallback);
		std::string err_fb;
		CHECK_MESSAGE(check_match_invariants(det_fallback, catalog, &err_fb), err_fb);
		CHECK(det_fallback.players[1].hand.size() == a.players[1].hand.size());
		CHECK(det_fallback.players[1].library.size() == a.players[1].library.size());
	}

	SUBCASE("choose_ai_action and ISMCTS beam are invariant under hidden hand/library permutation")
	{
		MatchState a;
		a.phase = Phase::main_1;
		a.active_player = 0;
		a.priority_player = 0;
		a.players[0].life = 18;
		a.players[1].life = 12;
		a.players[0].mulligan_kept = true;
		a.players[1].mulligan_kept = true;
		a.players[0].hand = {"bolt", "bear", "runner"};
		a.players[0].library = {"mountain", "forest", "knight", "guard"};
		a.players[1].hand = {"destroy", "giant", "swamp"};
		a.players[1].library = {"viper", "forest", "bear", "swamp"};
		add_perm(a, 0, "mountain");
		add_perm(a, 0, "forest");
		add_perm(a, 0, "forest");
		add_perm(a, 1, "swamp");
		add_perm(a, 1, "forest");
		add_perm(a, 1, "bear");

		MatchState b = a;
		b.players[1].hand = {"heal", "negate", "island"};
		b.players[1].library = {"owl", "plains", "draw2", "paladin"};

		AiProfile master = AiProfile::from_difficulty(AiDifficulty::master);
		master.search_beam_width = 4;
		master.ismcts_determinizations = 3;

		const AiDecision dec_a = choose_ai_action(a, catalog, 0, AiDifficulty::master, &master);
		const AiDecision dec_b = choose_ai_action(b, catalog, 0, AiDifficulty::master, &master);
		CHECK(dec_a.kind == dec_b.kind);
		CHECK(dec_a.hand_index == dec_b.hand_index);
		CHECK(dec_a.target == dec_b.target);
		CHECK(dec_a.chosen_mode == dec_b.chosen_mode);
		CHECK(dec_a.chosen_x == dec_b.chosen_x);
		CHECK(dec_a.perm_id == dec_b.perm_id);
		CHECK(dec_a.ability_index == dec_b.ability_index);
	}

	SUBCASE("step_ai_think strictly honors max_sims_per_tick during ismcts_beam")
	{
		MatchState m;
		m.phase = Phase::main_2;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 14;
		m.players[0].mulligan_kept = true;
		m.players[1].mulligan_kept = true;
		m.players[0].hand = {"bolt", "bear", "runner", "knight"};
		m.players[0].library = {"mountain", "forest", "plains", "guard"};
		m.players[1].hand = {"viper", "destroy"};
		m.players[1].library = {"swamp", "forest", "bear"};
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "forest");
		add_perm(m, 1, "swamp");
		add_perm(m, 1, "forest");
		add_perm(m, 1, "viper");

		AiProfile master = AiProfile::from_difficulty(AiDifficulty::master);
		master.search_beam_width = 4;
		master.ismcts_determinizations = 2;

		AiThinkJob job;
		begin_ai_think(job, m, 0, AiDifficulty::master, &master);
		bool saw_beam_stage = false;
		int ticks = 0;
		constexpr int per_tick_budget = 1;
		while (!job.ready && ticks < 200)
		{
			const int before_sims = job.sims_executed;
			const bool done = step_ai_think(job, m, catalog, per_tick_budget, &master);
			const int delta = job.sims_executed - before_sims;
			CHECK(delta <= per_tick_budget);
			if (job.stage == AiThinkStage::ismcts_beam)
			{
				saw_beam_stage = true;
			}
			++ticks;
			if (done)
			{
				break;
			}
		}
		CHECK(job.ready);
		CHECK(saw_beam_stage);
		CHECK(job.top_candidates.size() >= 2u);
		CHECK(job.top_candidates.size() <= static_cast<std::size_t>(master.search_beam_width));
		CHECK(job.sims_executed > 0);
	}
}

TEST_CASE("M13 Zero-LLM Blunder Coach detects seeded missed-lethal blunders")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("missed lethal via passing with lethal burn in hand")
	{
		MatchState init;
		init.phase = Phase::main_1;
		init.active_player = 0;
		init.priority_player = 0;
		init.players[0].life = 15;
		init.players[1].life = 2; // bolt deals 2 damage in make_test_catalog()
		init.players[0].mulligan_kept = true;
		init.players[1].mulligan_kept = true;
		init.players[0].hand = {"bolt"};
		init.players[0].library = {"mountain", "mountain"};
		init.players[1].hand = {"plains"};
		init.players[1].library = {"plains", "plains"};
		add_perm(init, 0, "mountain");
		add_perm(init, 1, "plains");

		MatchCommand pass_cmd;
		pass_cmd.turn_number = 1;
		pass_cmd.phase = Phase::main_1;
		pass_cmd.kind = CommandKind::pass_priority;
		pass_cmd.player = 0;

		const std::vector<MatchCommand> cmds = {pass_cmd};
		const std::vector<BlunderMoment> blunders =
			analyze_match_blunders(init, cmds, catalog, 0, 5, 120);
		REQUIRE(blunders.size() == 1u);
		CHECK(blunders[0].command_index == 0u);
		CHECK(blunders[0].turn_number == 1);
		CHECK(blunders[0].phase == Phase::main_1);
		CHECK(blunders[0].category == "MISSED LETHAL");
		CHECK(blunders[0].best_alt_eval >= 9000);
		CHECK(blunders[0].eval_after < 9000);
		CHECK(blunders[0].swing >= 120);
		CHECK_FALSE(blunders[0].played_summary.empty());
		CHECK_FALSE(blunders[0].recommended_summary.empty());

		// Playing the lethal burn itself should report zero blunders.
		MatchCommand bolt_cmd;
		bolt_cmd.turn_number = 1;
		bolt_cmd.phase = Phase::main_1;
		bolt_cmd.kind = CommandKind::cast_spell;
		bolt_cmd.player = 0;
		bolt_cmd.zone_index = 0;
		bolt_cmd.cast_options.target = Target{TargetKind::player, 1};
		const std::vector<MatchCommand> good_cmds = {bolt_cmd};
		const std::vector<BlunderMoment> no_blunders =
			analyze_match_blunders(init, good_cmds, catalog, 0, 5, 120);
		CHECK(no_blunders.empty());
	}

	SUBCASE("missed lethal via declaring no attackers with unblocked lethal on board")
	{
		MatchState init;
		init.phase = Phase::combat_attackers;
		init.active_player = 0;
		init.priority_player = 0;
		init.players[0].life = 10;
		init.players[1].life = 3;
		init.players[0].mulligan_kept = true;
		init.players[1].mulligan_kept = true;
		init.players[0].library = {"forest", "forest"};
		init.players[1].library = {"plains", "plains"};
		add_perm(init, 0, "giant");

		MatchCommand skip_atk;
		skip_atk.turn_number = 1;
		skip_atk.phase = Phase::combat_attackers;
		skip_atk.kind = CommandKind::declare_attackers;
		skip_atk.player = 0;

		const std::vector<MatchCommand> cmds = {skip_atk};
		const std::vector<BlunderMoment> blunders =
			analyze_match_blunders(init, cmds, catalog, 0, 5, 120);
		REQUIRE(blunders.size() == 1u);
		CHECK(blunders[0].category == "MISSED LETHAL");
		CHECK(blunders[0].swing >= 9000);
	}
}

namespace
{
	CardCatalog make_v5_ai_test_catalog()
	{
		CardCatalog catalog = make_test_catalog();

		// Delve creature (expensive generic cost, reduced by exiling graveyard cards)
		CardDef delve_cr = make_creature("v5_delve_angler", "Grave Angler", "5B", 4, 4);
		delve_cr.has_delve = true;
		catalog.add(delve_cr);

		// Escape creature
		CardDef escape_cr = make_creature("v5_escape_hound", "Cinder Hound", "1R", 2, 1, {Keyword::haste});
		escape_cr.escape_cost = parse_mana_cost("2R");
		escape_cr.escape_exile_count = 2;
		catalog.add(escape_cr);

		// Convoke creature
		CardDef convoke_cr = make_creature("v5_convoke_beater", "Banner Guard", "3W", 3, 4, {Keyword::vigilance});
		convoke_cr.has_convoke = true;
		catalog.add(convoke_cr);

		// Kicker creature (+1/+1 counters and bonus damage when kicked)
		CardDef kicker_cr = make_creature("v5_kicker_knight", "Storm Lancer", "1G", 2, 2);
		kicker_cr.kicker_cost = parse_mana_cost("2G");
		kicker_cr.kicked_plus_counters = 2;
		kicker_cr.kicked_effects = {
			SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target},
		};
		catalog.add(kicker_cr);

		// Loyalty Ally with +1 draw/life, -2 bolt, and -5 emblem ultimate
		CardDef ally;
		ally.id = "v5_ally_sage";
		ally.name = "Aether Sage";
		ally.cost = parse_mana_cost("2U");
		ally.type = CardType::ally;
		ally.starting_loyalty = 3;
		LoyaltyAbilityDef lab_plus;
		lab_plus.label = "+1: Gain 2 life";
		lab_plus.loyalty_delta = 1;
		lab_plus.effects = {
			SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target},
		};
		LoyaltyAbilityDef lab_minus;
		lab_minus.label = "-2: Deal 2";
		lab_minus.loyalty_delta = -2;
		lab_minus.effects = {
			SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any},
		};
		LoyaltyAbilityDef lab_ult;
		lab_ult.label = "-5: Emblem +1/+1";
		lab_ult.loyalty_delta = -5;
		EmblemDef emb;
		emb.id = "v5_sage_emblem";
		emb.label = "Sage Blessing";
		StaticBuffDef sb;
		sb.scope = StaticBuffScope::friendly_creatures;
		sb.power_delta = 1;
		sb.toughness_delta = 1;
		emb.static_buffs.push_back(sb);
		lab_ult.creates_emblem = emb;
		ally.loyalty_abilities = {lab_plus, lab_minus, lab_ult};
		catalog.add(ally);

		// Adventure card (creature front face + instant burn back face)
		CardDef adv = make_creature("v5_adv_rider", "Spark Rider", "2R", 2, 2, {Keyword::haste});
		adv.multi_face_kind = MultiFaceKind::adventure;
		CardFaceDef adv_face;
		adv_face.name = "Flare Shot";
		adv_face.cost = parse_mana_cost("R");
		adv_face.type = CardType::instant;
		adv_face.effects = {
			SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any},
		};
		adv.back_face = adv_face;
		catalog.add(adv);

		// Transform DFC (small creature that transforms into a strong flyer)
		CardDef tdfc = make_creature("v5_tdfc_cub", "Dawn Cub", "1W", 1, 1);
		tdfc.multi_face_kind = MultiFaceKind::transform_dfc;
		ActivatedAbilityDef flip_ab;
		flip_ab.label = "Transform";
		flip_ab.mana_cost = parse_mana_cost("1W");
		flip_ab.effects = {
			SpellEffect{EffectKind::transform_permanent, 0, 0, 0, EffectTarget::self},
		};
		tdfc.activated_abilities.push_back(flip_ab);
		CardFaceDef tdfc_back;
		tdfc_back.name = "Sun Griffin";
		tdfc_back.type = CardType::creature;
		tdfc_back.power = 3;
		tdfc_back.toughness = 3;
		tdfc_back.keywords.add(Keyword::flying);
		tdfc_back.keywords.add(Keyword::vigilance);
		tdfc.back_face = tdfc_back;
		catalog.add(tdfc);

		// Modal DFC (spell front face / land back face)
		CardDef mdfc_land =
			make_spell("v5_mdfc_grove", "Grove Strike", "2G", CardType::sorcery,
					   EffectKind::add_plus_counters, 2);
		mdfc_land.effects[0].target = EffectTarget::friendly_creature;
		mdfc_land.multi_face_kind = MultiFaceKind::modal_dfc;
		CardFaceDef mdfc_back_land;
		mdfc_back_land.name = "Hidden Grove";
		mdfc_back_land.type = CardType::land;
		mdfc_back_land.produces_colors = {ManaColor::green};
		mdfc_back_land.enters_tapped = true;
		mdfc_land.back_face = mdfc_back_land;
		catalog.add(mdfc_land);

		// Modal DFC (creature front face / spell back face)
		CardDef mdfc_spell = make_creature("v5_mdfc_mage", "Tide Scholar", "2U", 2, 2);
		mdfc_spell.multi_face_kind = MultiFaceKind::modal_dfc;
		CardFaceDef mdfc_back_spell;
		mdfc_back_spell.name = "Tide Study";
		mdfc_back_spell.cost = parse_mana_cost("1U");
		mdfc_back_spell.type = CardType::instant;
		mdfc_back_spell.effects = {
			SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target},
		};
		mdfc_spell.back_face = mdfc_back_spell;
		catalog.add(mdfc_spell);

		return catalog;
	}
} // namespace

TEST_CASE("M13 v5 AI awareness: loyalty allies, delve, escape, convoke, kicker, adventure, DFCs")
{
	const CardCatalog catalog = make_v5_ai_test_catalog();

	SUBCASE("AI activates Ally emblem ultimate when affordable and ticks up otherwise")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].mulligan_kept = true;
		m.players[1].mulligan_kept = true;
		m.players[0].library = {"island", "island", "island"};
		m.players[1].library = {"plains", "plains", "plains"};
		const int ally_id = add_perm(m, 0, "v5_ally_sage");
		find_permanent(m, ally_id)->loyalty_counters = 5;

		const AiDecision ult_dec = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		CHECK(ult_dec.kind == AiActionKind::activate_ability);
		CHECK(ult_dec.perm_id == ally_id);
		CHECK(ult_dec.ability_index == 2u);
		REQUIRE(apply_ai_decision(m, catalog, 0, ult_dec));
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		// Now test ticking up toward ultimate when loyalty < 5.
		MatchState m2;
		m2.phase = Phase::main_1;
		m2.active_player = 0;
		m2.priority_player = 0;
		m2.players[0].life = 20;
		m2.players[1].life = 20;
		m2.players[0].mulligan_kept = true;
		m2.players[1].mulligan_kept = true;
		m2.players[0].library = {"island", "island", "island"};
		m2.players[1].library = {"plains", "plains", "plains"};
		const int ally2_id = add_perm(m2, 0, "v5_ally_sage");
		find_permanent(m2, ally2_id)->loyalty_counters = 3;

		const AiDecision up_dec = choose_ai_action(m2, catalog, 0, AiDifficulty::master);
		CHECK(up_dec.kind == AiActionKind::activate_ability);
		CHECK(up_dec.perm_id == ally2_id);
		CHECK(up_dec.ability_index == 0u);
		REQUIRE(apply_ai_decision(m2, catalog, 0, up_dec));
		CHECK_MESSAGE(check_match_invariants(m2, catalog, &err), err);
	}

	SUBCASE("AI attacks opponent Loyalty Ally when lethal and targets Ally with EffectTarget::any burn")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].mulligan_kept = true;
		m.players[1].mulligan_kept = true;
		const int giant_id = add_perm(m, 0, "giant");
		const int opp_ally_id = add_perm(m, 1, "v5_ally_sage");
		find_permanent(m, opp_ally_id)->loyalty_counters = 3;

		const AiDecision atk_dec = choose_ai_action(m, catalog, 0, AiDifficulty::master);
		CHECK(atk_dec.kind == AiActionKind::declare_attackers);
		REQUIRE(atk_dec.attackers.size() == 1u);
		CHECK(atk_dec.attackers[0] == giant_id);
		REQUIRE(apply_ai_decision(m, catalog, 0, atk_dec));
		CHECK(attacker_target_ally(m.combat, giant_id) == opp_ally_id);

		// Burn spell targets lethal opponent Loyalty Ally in Main 2.
		MatchState m_burn;
		m_burn.phase = Phase::main_2;
		m_burn.active_player = 0;
		m_burn.priority_player = 0;
		m_burn.players[0].life = 20;
		m_burn.players[1].life = 20;
		m_burn.players[0].mulligan_kept = true;
		m_burn.players[1].mulligan_kept = true;
		m_burn.players[0].hand = {"bolt"};
		add_perm(m_burn, 0, "mountain");
		const int low_ally_id = add_perm(m_burn, 1, "v5_ally_sage");
		find_permanent(m_burn, low_ally_id)->loyalty_counters = 2;

		const AiDecision burn_dec = choose_ai_action(m_burn, catalog, 0, AiDifficulty::master);
		CHECK(burn_dec.kind == AiActionKind::cast_spell);
		CHECK(burn_dec.target == Target{TargetKind::permanent, low_ally_id});
		REQUIRE(apply_ai_decision(m_burn, catalog, 0, burn_dec));
	}

	SUBCASE("AI uses Delve, Escape, Convoke, Kicker, Adventure exile, and MDFC land back face")
	{
		// Delve: 5B creature castable with 1 Swamp + 5 cards in graveyard
		MatchState m_delve;
		m_delve.phase = Phase::main_1;
		m_delve.active_player = 0;
		m_delve.priority_player = 0;
		m_delve.players[0].life = 20;
		m_delve.players[1].life = 20;
		m_delve.players[0].mulligan_kept = true;
		m_delve.players[1].mulligan_kept = true;
		m_delve.players[0].hand = {"v5_delve_angler"};
		m_delve.players[0].graveyard = {"plains", "plains", "plains", "plains", "plains"};
		add_perm(m_delve, 0, "swamp");
		const AiDecision d_delve = choose_ai_action(m_delve, catalog, 0, AiDifficulty::veteran);
		CHECK(d_delve.kind == AiActionKind::cast_spell);
		REQUIRE(apply_ai_decision(m_delve, catalog, 0, d_delve));
		CHECK(m_delve.stack.size() == 1u);

		// Convoke: 3W creature castable with 1 Plains + 3 summoning-sick tokens/creatures
		MatchState m_convoke;
		m_convoke.phase = Phase::main_2;
		m_convoke.active_player = 0;
		m_convoke.priority_player = 0;
		m_convoke.players[0].life = 20;
		m_convoke.players[1].life = 20;
		m_convoke.players[0].mulligan_kept = true;
		m_convoke.players[1].mulligan_kept = true;
		m_convoke.players[0].hand = {"v5_convoke_beater"};
		add_perm(m_convoke, 0, "plains");
		const int c1_id = add_perm(m_convoke, 0, "guard");
		find_permanent(m_convoke, c1_id)->summoning_sick = true;
		const int c2_id = add_perm(m_convoke, 0, "guard");
		find_permanent(m_convoke, c2_id)->summoning_sick = true;
		const int c3_id = add_perm(m_convoke, 0, "guard");
		find_permanent(m_convoke, c3_id)->summoning_sick = true;
		const AiDecision d_conv = choose_ai_action(m_convoke, catalog, 0, AiDifficulty::veteran);
		CHECK(d_conv.kind == AiActionKind::cast_spell);
		REQUIRE(apply_ai_decision(m_convoke, catalog, 0, d_conv));
		CHECK(m_convoke.stack.size() == 1u);

		// Kicker: prefers kicking Storm Lancer when 5 mana is open
		MatchState m_kick;
		m_kick.phase = Phase::main_2;
		m_kick.active_player = 0;
		m_kick.priority_player = 0;
		m_kick.players[0].life = 20;
		m_kick.players[1].life = 20;
		m_kick.players[0].mulligan_kept = true;
		m_kick.players[1].mulligan_kept = true;
		m_kick.players[0].hand = {"v5_kicker_knight"};
		m_kick.players[0].library = {"forest", "forest", "forest"};
		for (int i = 0; i < 5; ++i)
			add_perm(m_kick, 0, "forest");
		const AiDecision d_kick = choose_ai_action(m_kick, catalog, 0, AiDifficulty::master);
		CHECK(d_kick.kind == AiActionKind::cast_spell);
		CHECK(d_kick.scry_put_on_bottom);
		REQUIRE(apply_ai_decision(m_kick, catalog, 0, d_kick));
		REQUIRE(m_kick.stack.size() == 1u);
		CHECK(m_kick.stack[0].was_kicked);

		// Escape: casts Cinder Hound from graveyard when fuel is available
		MatchState m_esc;
		m_esc.phase = Phase::main_2;
		m_esc.active_player = 0;
		m_esc.priority_player = 0;
		m_esc.players[0].life = 20;
		m_esc.players[1].life = 20;
		m_esc.players[0].mulligan_kept = true;
		m_esc.players[1].mulligan_kept = true;
		m_esc.players[0].graveyard = {"mountain", "mountain", "v5_escape_hound"};
		for (int i = 0; i < 3; ++i)
			add_perm(m_esc, 0, "mountain");
		const AiDecision d_esc = choose_ai_action(m_esc, catalog, 0, AiDifficulty::veteran);
		CHECK(d_esc.kind == AiActionKind::cast_flashback);
		REQUIRE(apply_ai_decision(m_esc, catalog, 0, d_esc));
		REQUIRE(m_esc.stack.size() == 1u);
		CHECK(m_esc.stack[0].from_escape);

		// Adventure exile: casts creature front face from adventure_exile
		MatchState m_adv;
		m_adv.phase = Phase::main_2;
		m_adv.active_player = 0;
		m_adv.priority_player = 0;
		m_adv.players[0].life = 20;
		m_adv.players[1].life = 20;
		m_adv.players[0].mulligan_kept = true;
		m_adv.players[1].mulligan_kept = true;
		m_adv.players[0].adventure_exile = {"v5_adv_rider"};
		for (int i = 0; i < 3; ++i)
			add_perm(m_adv, 0, "mountain");
		const AiDecision d_adv = choose_ai_action(m_adv, catalog, 0, AiDifficulty::veteran);
		CHECK(d_adv.kind == AiActionKind::cast_spell);
		REQUIRE(apply_ai_decision(m_adv, catalog, 0, d_adv));
		CHECK(m_adv.stack.size() == 1u);

		// Modal DFC land back face: plays land face when land-light
		MatchState m_mdfc;
		m_mdfc.phase = Phase::main_1;
		m_mdfc.active_player = 0;
		m_mdfc.priority_player = 0;
		m_mdfc.players[0].life = 20;
		m_mdfc.players[1].life = 20;
		m_mdfc.players[0].mulligan_kept = true;
		m_mdfc.players[1].mulligan_kept = true;
		m_mdfc.players[0].hand = {"v5_mdfc_grove"};
		add_perm(m_mdfc, 0, "mountain");
		const AiDecision d_mdfc = choose_ai_action(m_mdfc, catalog, 0, AiDifficulty::veteran);
		CHECK(d_mdfc.kind == AiActionKind::play_land);
		CHECK(d_mdfc.scry_put_on_bottom);
		REQUIRE(apply_ai_decision(m_mdfc, catalog, 0, d_mdfc));
		int mdfc_lands = 0;
		for (const Permanent& bp : m_mdfc.battlefield)
		{
			if (bp.controller == 0 && effective_card_def(bp, catalog).type == CardType::land)
			{
				++mdfc_lands;
			}
		}
		CHECK(mdfc_lands == 2);

		// Zero-leak invariance with v5 deck & ISMCTS beam
		MatchState leak_a;
		leak_a.phase = Phase::main_2;
		leak_a.active_player = 0;
		leak_a.priority_player = 0;
		leak_a.players[0].life = 20;
		leak_a.players[1].life = 15;
		leak_a.players[0].mulligan_kept = true;
		leak_a.players[1].mulligan_kept = true;
		leak_a.players[0].hand = {"v5_kicker_knight", "v5_adv_rider", "v5_mdfc_mage"};
		leak_a.players[0].adventure_exile = {"v5_adv_rider"};
		leak_a.players[0].graveyard = {"mountain", "forest", "v5_escape_hound"};
		leak_a.players[0].library = {"forest", "mountain", "island", "plains"};
		leak_a.players[1].hand = {"destroy", "v5_delve_angler"};
		leak_a.players[1].library = {"swamp", "forest", "bear", "viper"};
		add_perm(leak_a, 0, "forest");
		add_perm(leak_a, 0, "forest");
		add_perm(leak_a, 0, "mountain");
		add_perm(leak_a, 0, "island");
		add_perm(leak_a, 1, "swamp");
		const int leak_ally_id = add_perm(leak_a, 1, "v5_ally_sage");
		find_permanent(leak_a, leak_ally_id)->loyalty_counters = 3;

		MatchState leak_b = leak_a;
		leak_b.players[1].hand = {"heal", "plains"};
		leak_b.players[1].library = {"owl", "draw2", "guard", "v5_convoke_beater"};

		AiProfile master = AiProfile::from_difficulty(AiDifficulty::master);
		master.search_beam_width = 4;
		master.ismcts_determinizations = 2;
		const AiDecision dec_a = choose_ai_action(leak_a, catalog, 0, AiDifficulty::master, &master);
		const AiDecision dec_b = choose_ai_action(leak_b, catalog, 0, AiDifficulty::master, &master);
		CHECK(dec_a.kind == dec_b.kind);
		CHECK(dec_a.hand_index == dec_b.hand_index);
		CHECK(dec_a.graveyard_index == dec_b.graveyard_index);
		CHECK(dec_a.perm_id == dec_b.perm_id);
		CHECK(dec_a.ability_index == dec_b.ability_index);
		CHECK(dec_a.scry_put_on_bottom == dec_b.scry_put_on_bottom);
		CHECK(dec_a.target == dec_b.target);
	}
}

TEST_CASE("deterministic 100-seed v5 AI-vs-AI soak test passes check_match_invariants every step")
{
	const CardCatalog catalog = make_v5_ai_test_catalog();

	const std::vector<std::string> deck_v5_a = {
		"plains",		  "plains",			 "plains",			"plains",
		"plains",		  "plains",			 "island",			"island",
		"island",		  "island",			 "island",			"island",
		"forest",		  "forest",			 "forest",			"forest",
		"v5_ally_sage",	  "v5_ally_sage",	 "v5_convoke_beater", "v5_convoke_beater",
		"v5_kicker_knight", "v5_kicker_knight", "v5_tdfc_cub",		"v5_tdfc_cub",
		"v5_tdfc_cub",	  "v5_mdfc_grove",	 "v5_mdfc_grove",	"v5_mdfc_mage",
		"v5_mdfc_mage",	  "guard",			 "guard",			"guard",
		"knight",		  "knight",			 "owl",				"owl",
		"bear",			  "bear",			 "heal",			"heal",
	};
	const std::vector<std::string> deck_v5_b = {
		"swamp",		   "swamp",			 "swamp",		   "swamp",
		"swamp",		   "swamp",			 "mountain",	   "mountain",
		"mountain",		   "mountain",		 "mountain",	   "mountain",
		"mountain",		   "island",		 "island",		   "island",
		"v5_delve_angler", "v5_delve_angler", "v5_delve_angler", "v5_escape_hound",
		"v5_escape_hound", "v5_escape_hound", "v5_adv_rider",   "v5_adv_rider",
		"v5_adv_rider",	   "v5_ally_sage",	 "v5_ally_sage",   "v5_mdfc_mage",
		"v5_mdfc_mage",	   "bolt",			 "bolt",		   "bolt",
		"destroy",		   "destroy",		 "runner",		   "runner",
		"viper",		   "viper",			 "giant",		   "giant",
	};

	const std::array<AiDifficulty, 3> tiers = {AiDifficulty::rookie, AiDifficulty::veteran,
											   AiDifficulty::master};

	for (std::uint64_t seed = 1; seed <= 100; ++seed)
	{
		const AiDifficulty d0 = tiers[static_cast<std::size_t>(seed % 3)];
		const AiDifficulty d1 = tiers[static_cast<std::size_t>((seed / 3) % 3)];
		MatchState match = create_match_with_mulligan(deck_v5_a, deck_v5_b, seed * 6151,
													  static_cast<int>(seed % 2), 4, 4);
		int steps = 0;
		while (!match_over(match) && steps < 5000 && match.turn_number <= 200)
		{
			int actor = -1;
			if (match.phase == Phase::mulligan)
			{
				actor =
					(!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0)
						? 0
						: 1;
			}
			else if (needs_scry_choice(match))
				actor = match.pending_scry()->player;
			else if (needs_forced_discard(match))
				actor = match.pending_discard()->player;
			else if (needs_forced_sacrifice(match, catalog))
				actor = match.pending_sacrifice()->player;
			else if (needs_land_fetch(match))
				actor = match.pending_land_fetch()->player;
			else if (needs_trigger_target(match))
				actor = match.pending_triggers.front().controller;
			else if (needs_attacker_declaration(match))
				actor = match.active_player;
			else if (needs_blocker_declaration(match))
				actor = 1 - match.active_player;
			else if (needs_blocker_order(match))
				actor = match.active_player;
			else if (needs_cleanup_discard(match))
				actor = match.active_player;
			else
				actor = match.priority_player;

			const AiDifficulty diff = (actor == 0) ? d0 : d1;
			REQUIRE(step_ai(match, catalog, actor, nullptr, diff));
			std::string inv_err;
			REQUIRE_MESSAGE(check_match_invariants(match, catalog, &inv_err), inv_err);
			CHECK(occupied_ally_slots(match, catalog, 0) <= match.config.max_ally_slots);
			CHECK(occupied_ally_slots(match, catalog, 1) <= match.config.max_ally_slots);
			++steps;
		}
		CHECK(match_over(match));
		CHECK(match.turn_number <= 200);
	}
}

TEST_CASE("M13 fix-rules-ai regression tests: tokens, beam, budget, v5 dispatch, ally combat, coach")
{
	SUBCASE("sample_determinization never deals is_token cards into hidden zones")
	{
		CardCatalog catalog;
		catalog.add(make_land("plains", "Plains", ManaColor::white));
		catalog.add(make_creature("bear", "Bear", "1W", 2, 2));

		CardDef token_soldier = make_creature("tok_soldier", "Soldier Token", "W", 1, 1);
		token_soldier.is_token = true;
		catalog.add(token_soldier);

		CardDef token_colorless;
		token_colorless.id = "tok_gem";
		token_colorless.name = "Gem Token";
		token_colorless.type = CardType::artifact;
		token_colorless.is_token = true;
		catalog.add(token_colorless);

		MatchState state;
		state.phase = Phase::main_1;
		state.active_player = 0;
		state.priority_player = 0;
		state.players[0].life = 20;
		state.players[1].life = 20;
		state.players[0].mulligan_kept = true;
		state.players[1].mulligan_kept = true;
		state.players[0].hand = {"bear"};
		state.players[0].library.assign(12, "plains");
		state.players[1].hand = {"bear", "bear", "bear"};
		state.players[1].library.assign(12, "plains");
		add_perm(state, 0, "plains");
		add_perm(state, 1, "plains");

		const PlayerMatchView view = make_player_view(state, 0, &catalog);
		MatchState det;
		for (std::uint64_t seed = 1; seed <= 20; ++seed)
		{
			sample_determinization(view, catalog, {}, seed * 977, det);
			for (const std::string& cid : det.players[1].hand)
			{
				const CardDef* def = catalog.find(cid);
				REQUIRE(def != nullptr);
				CHECK_FALSE(def->is_token);
			}
			for (const std::string& cid : det.players[1].library)
			{
				const CardDef* def = catalog.find(cid);
				REQUIRE(def != nullptr);
				CHECK_FALSE(def->is_token);
			}
			for (const std::string& cid : det.players[0].library)
			{
				const CardDef* def = catalog.find(cid);
				REQUIRE(def != nullptr);
				CHECK_FALSE(def->is_token);
			}
		}
	}

	SUBCASE("step_ismcts_beam skips eval_cnt == 0 candidates even with high base_score")
	{
		const CardCatalog catalog = make_v5_ai_test_catalog();
		MatchState state;
		state.phase = Phase::main_1;
		state.active_player = 0;
		state.priority_player = 0;
		state.players[0].life = 20;
		state.players[1].life = 20;
		state.players[0].mulligan_kept = true;
		state.players[1].mulligan_kept = true;
		state.players[0].hand = {"guard"};
		state.players[0].library = {"plains", "plains"};
		state.players[1].hand = {"bear"};
		state.players[1].library = {"forest", "forest"};
		add_perm(state, 0, "plains");
		add_perm(state, 0, "plains");
		add_perm(state, 1, "forest");

		AiProfile profile = AiProfile::from_difficulty(AiDifficulty::master);
		profile.use_lookahead = true;
		profile.search_beam_width = 4;
		profile.ismcts_determinizations = 2;

		AiThinkJob job;
		begin_ai_think(job, state, 0, AiDifficulty::master, &profile);
		job.base_board_score = evaluate_board(state, catalog, 0, &profile);

		AiDecision illegal;
		illegal.kind = AiActionKind::cast_spell;
		illegal.hand_index = 99; // guaranteed invalid -> eval_cnt == 0
		illegal.summary = "Illegal high score";

		AiDecision legal;
		legal.kind = AiActionKind::pass;
		legal.summary = "Legal pass";

		record_beam_candidate(job, illegal, 9999);
		record_beam_candidate(job, legal, 1);

		int sims_this_tick = 0;
		REQUIRE(step_ismcts_beam(job, state, catalog, profile, 16, sims_this_tick));
		REQUIRE(job.has_best_decision);
		CHECK(job.best_decision.kind == AiActionKind::pass);
	}

	SUBCASE("step_ai_think strictly enforces max_sims_per_tick across all stages")
	{
		CardCatalog catalog = make_v5_ai_test_catalog();
		CardDef rock;
		rock.id = "mana_rock";
		rock.name = "Mana Rock";
		rock.type = CardType::artifact;
		rock.cost = parse_mana_cost("1");
		ActivatedAbilityDef tap_ab;
		tap_ab.tap = true;
		tap_ab.effects.push_back(
			SpellEffect{EffectKind::add_mana, 1, 0, 0, EffectTarget::default_target, {}, ManaColor::red});
		rock.activated_abilities.push_back(tap_ab);
		catalog.add(rock);

		CardDef modal_bolt;
		modal_bolt.id = "modal_bolt";
		modal_bolt.name = "Modal Bolt";
		modal_bolt.type = CardType::instant;
		modal_bolt.cost = parse_mana_cost("1R");
		ModalOption m0;
		m0.label = "Bolt";
		m0.effects.push_back(SpellEffect{EffectKind::deal_damage, 3, 0, 0, EffectTarget::any});
		ModalOption m1;
		m1.label = "Shock";
		m1.effects.push_back(SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any});
		modal_bolt.modal_options = {m0, m1};
		catalog.add(modal_bolt);

		MatchState state;
		state.phase = Phase::main_1;
		state.active_player = 0;
		state.priority_player = 0;
		state.players[0].life = 20;
		state.players[1].life = 10;
		state.players[0].mulligan_kept = true;
		state.players[1].mulligan_kept = true;
		state.players[0].hand = {"modal_bolt", "bolt", "v5_kicker_knight"};
		state.players[0].library = {"mountain", "mountain", "plains"};
		state.players[1].hand = {"guard"};
		state.players[1].library = {"plains", "plains"};
		add_perm(state, 0, "mountain");
		add_perm(state, 0, "mana_rock");
		add_perm(state, 0, "mana_rock");
		add_perm(state, 1, "plains");

		AiProfile profile = AiProfile::from_difficulty(AiDifficulty::master);
		profile.use_lookahead = true;
		profile.search_beam_width = 4;
		profile.ismcts_determinizations = 2;

		for (const int budget : {1, 2})
		{
			AiThinkJob job;
			begin_ai_think(job, state, 0, AiDifficulty::master, &profile);
			int ticks = 0;
			while (!job.ready && ticks < 200)
			{
				const int before = job.sims_executed;
				(void)step_ai_think(job, state, catalog, budget, &profile);
				const int used = job.sims_executed - before;
				CHECK(used <= budget);
				++ticks;
			}
			CHECK(job.ready);
		}
	}

	SUBCASE("convoke spell already affordable with lands leaves summoning-sick creatures untapped")
	{
		const CardCatalog catalog = make_v5_ai_test_catalog();
		MatchState state;
		state.phase = Phase::main_2;
		state.active_player = 0;
		state.priority_player = 0;
		state.players[0].life = 20;
		state.players[1].life = 20;
		state.players[0].mulligan_kept = true;
		state.players[1].mulligan_kept = true;
		state.players[0].hand = {"v5_convoke_beater"};
		state.players[0].library = {"forest", "forest"};
		state.players[1].library = {"forest", "forest"};
		add_perm(state, 0, "plains");
		for (int i = 0; i < 4; ++i)
		{
			add_perm(state, 0, "forest");
		}
		const int sick_id = add_perm(state, 0, "bear");
		find_permanent(state, sick_id)->summoning_sick = true;

		const AiDecision dec = choose_ai_action(state, catalog, 0, AiDifficulty::veteran);
		REQUIRE(dec.kind == AiActionKind::cast_spell);
		REQUIRE(apply_ai_decision(state, catalog, 0, dec));
		const Permanent* sick_after = find_permanent(state, sick_id);
		REQUIRE(sick_after != nullptr);
		CHECK_FALSE(sick_after->tapped);
	}

	SUBCASE("ally with both activated and loyalty abilities dispatches without index collision")
	{
		CardCatalog catalog = make_v5_ai_test_catalog();
		CardDef dual_ally;
		dual_ally.id = "dual_ally";
		dual_ally.name = "Dual Ally";
		dual_ally.type = CardType::ally;
		dual_ally.cost = parse_mana_cost("1W");
		dual_ally.starting_loyalty = 3;
		ActivatedAbilityDef ping_ab;
		ping_ab.tap = true;
		ping_ab.effects.push_back(
			SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target});
		dual_ally.activated_abilities.push_back(ping_ab);
		LoyaltyAbilityDef loyal_up;
		loyal_up.loyalty_delta = 2;
		loyal_up.effects.push_back(
			SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target});
		dual_ally.loyalty_abilities.push_back(loyal_up);
		catalog.add(dual_ally);

		MatchState state;
		state.phase = Phase::main_1;
		state.active_player = 0;
		state.priority_player = 0;
		state.players[0].life = 20;
		state.players[1].life = 20;
		state.players[0].mulligan_kept = true;
		state.players[1].mulligan_kept = true;
		state.players[0].library = {"plains", "plains"};
		state.players[1].library = {"plains", "plains"};
		const int ally_id = add_perm(state, 0, "dual_ally");
		find_permanent(state, ally_id)->loyalty_counters = 3;

		const AiDecision dec = choose_ai_action(state, catalog, 0, AiDifficulty::veteran);
		REQUIRE(dec.kind == AiActionKind::activate_ability);
		REQUIRE(dec.perm_id == ally_id);
		REQUIRE(apply_ai_decision(state, catalog, 0, dec));
		CHECK(find_permanent(state, ally_id)->loyalty_activated_this_turn);
		CHECK(find_permanent(state, ally_id)->loyalty_counters == 5);
		CHECK_FALSE(find_permanent(state, ally_id)->tapped);
	}

	SUBCASE("attacker ally evaluation skips protected ally and blocker beam caps overkill")
	{
		CardCatalog catalog = make_v5_ai_test_catalog();
		CardDef prot_ally;
		prot_ally.id = "prot_ally";
		prot_ally.name = "Protected Ally";
		prot_ally.type = CardType::ally;
		prot_ally.cost = parse_mana_cost("2W");
		prot_ally.starting_loyalty = 2;
		prot_ally.protection_colors.add(ManaColor::red);
		LoyaltyAbilityDef ult;
		ult.loyalty_delta = -1;
		ult.effects.push_back(
			SpellEffect{EffectKind::draw_cards, 3, 0, 0, EffectTarget::default_target});
		prot_ally.loyalty_abilities.push_back(ult);
		catalog.add(prot_ally);

		CardDef red_beater = make_creature("red_beater", "Red Beater", "2R", 3, 3);
		catalog.add(red_beater);

		MatchState state;
		state.phase = Phase::combat_attackers;
		state.active_player = 0;
		state.priority_player = 0;
		state.players[0].life = 20;
		state.players[1].life = 20;
		state.players[0].mulligan_kept = true;
		state.players[1].mulligan_kept = true;
		state.players[0].library = {"mountain"};
		state.players[1].library = {"plains"};
		const int atk_id = add_perm(state, 0, "red_beater");
		const int prot_id = add_perm(state, 1, "prot_ally");
		find_permanent(state, prot_id)->loyalty_counters = 2;
		const int vuln_id = add_perm(state, 1, "v5_ally_sage");
		find_permanent(state, vuln_id)->loyalty_counters = 3;

		const AiDecision dec = choose_ai_action(state, catalog, 0, AiDifficulty::master);
		REQUIRE(dec.kind == AiActionKind::declare_attackers);
		REQUIRE(dec.attackers.size() == 1);
		CHECK(dec.attackers[0] == atk_id);
		for (const BlockAssignment& ba : dec.blocks)
		{
			CHECK(ba.blocker_id != prot_id);
		}

		// Two attackers targeting the same low-loyalty ally: defender must prefer
		// chumping/stopping the lethal hit with its 2/2 rather than double-counting
		// overkill past the ally's value.
		MatchState blk_state;
		blk_state.phase = Phase::combat_blockers;
		blk_state.active_player = 0;
		blk_state.priority_player = 1;
		blk_state.players[0].life = 20;
		blk_state.players[1].life = 20;
		blk_state.players[0].mulligan_kept = true;
		blk_state.players[1].mulligan_kept = true;
		blk_state.players[0].library = {"mountain"};
		blk_state.players[1].library = {"plains"};
		const int a1 = add_perm(blk_state, 0, "red_beater");
		const int a2 = add_perm(blk_state, 0, "red_beater");
		(void)add_perm(blk_state, 1, "bear");
		const int ally_t = add_perm(blk_state, 1, "v5_ally_sage");
		find_permanent(blk_state, ally_t)->loyalty_counters = 2;
		blk_state.combat.attackers_declared = true;
		blk_state.combat.attackers = {a1, a2};
		blk_state.combat.attacker_ally_targets = {AttackerTarget{a1, ally_t},
												  AttackerTarget{a2, ally_t}};
		const AiDecision blk_dec = choose_ai_action(blk_state, catalog, 1, AiDifficulty::master);
		REQUIRE(blk_dec.kind == AiActionKind::declare_blockers);
		// Blocker b1 dies either way; because overkill is capped, blocking a1
		// does NOT save the 2-loyalty ally from a2's 3 damage, so b1 should not
		// be wasted on a pointless chump block.
		CHECK(blk_dec.blocks.empty());
	}

	SUBCASE("Blunder Coach caps non-terminal evals below lethal threshold and flags divergence")
	{
		const CardCatalog catalog = make_v5_ai_test_catalog();

		MatchState win_board;
		win_board.phase = Phase::main_1;
		win_board.active_player = 0;
		win_board.priority_player = 0;
		win_board.players[0].life = 40;
		win_board.players[1].life = 20;
		win_board.players[0].mulligan_kept = true;
		win_board.players[1].mulligan_kept = true;
		win_board.players[0].hand = {"draw2", "bolt"};
		win_board.players[0].library = {"mountain", "island", "mountain", "island"};
		win_board.players[1].library = {"plains", "plains", "plains"};
		for (int i = 0; i < 6; ++i)
		{
			add_perm(win_board, 0, "mountain");
			add_perm(win_board, 0, "island");
			add_perm(win_board, 0, "giant");
		}
		MatchCommand pass_cmd;
		pass_cmd.kind = CommandKind::pass_priority;
		pass_cmd.player = 0;

		const std::vector<BlunderMoment> nonterm_moments = analyze_match_blunders(
			win_board, std::span<const MatchCommand>(&pass_cmd, 1), catalog, 0, 5, 1);
		for (const BlunderMoment& m : nonterm_moments)
		{
			CHECK(m.eval_before <= 8000);
			CHECK(m.eval_before >= -8000);
			CHECK(m.eval_after <= 8000);
			CHECK(m.eval_after >= -8000);
			CHECK(m.best_alt_eval <= 8000);
			CHECK(m.best_alt_eval >= -8000);
			CHECK(m.category != "MISSED LETHAL");
		}

		MatchCommand bad_cmd;
		bad_cmd.kind = CommandKind::cast_spell;
		bad_cmd.player = 0;
		bad_cmd.zone_index = 42;
		const std::vector<BlunderMoment> div_moments = analyze_match_blunders(
			win_board, std::span<const MatchCommand>(&bad_cmd, 1), catalog, 0, 5, 120);
		REQUIRE(div_moments.size() == 1);
		CHECK(div_moments[0].category == "REPLAY DIVERGENCE");
	}
}
