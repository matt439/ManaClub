#pragma once

#include <doctest/doctest.h>

#include "rules/ai.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"

#include <algorithm>
#include <array>
#include <limits>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace manaclub::rules::test_helpers
{
inline CardDef make_land(const char* id, const char* name, ManaColor color)
{
	CardDef card;
	card.id = id;
	card.name = name;
	card.type = CardType::land;
	card.produces_colors = {color};
	return card;
}

inline CardDef make_creature(const char* id, const char* name, const char* cost, int power,
							 int toughness, std::initializer_list<Keyword> keywords = {})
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

inline CardDef make_spell(const char* id, const char* name, const char* cost, CardType type,
						  EffectKind kind, int amount = 0, int power_delta = 0,
						  int toughness_delta = 0)
{
	CardDef card;
	card.id = id;
	card.name = name;
	card.cost = parse_mana_cost(cost);
	card.type = type;
	card.effects = {SpellEffect{kind, amount, power_delta, toughness_delta}};
	return card;
}

inline int add_perm(MatchState& match, int controller, const char* card_id, bool sick = false)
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

inline void pass_both(MatchState& match, const CardCatalog& catalog)
{
	const int first = match.priority_player;
	REQUIRE(pass_priority(match, catalog, first));
	REQUIRE(pass_priority(match, catalog, 1 - first));
}

inline std::size_t total_cards_in_match(const MatchState& match) noexcept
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
	return match.players[0].library.size() + match.players[0].hand.size() +
		   match.players[0].graveyard.size() + match.players[0].exile.size() +
		   match.players[1].library.size() + match.players[1].hand.size() +
		   match.players[1].graveyard.size() + match.players[1].exile.size() + battlefield_cards +
		   stack_spells + scry_cards + deferred_spells;
}

inline CardCatalog make_test_catalog()
{
	CardCatalog cat;
	cat.add(make_land("plains", "Plains", ManaColor::white));
	cat.add(make_land("island", "Island", ManaColor::blue));
	cat.add(make_land("swamp", "Swamp", ManaColor::black));
	cat.add(make_land("mountain", "Mountain", ManaColor::red));
	cat.add(make_land("forest", "Forest", ManaColor::green));

	cat.add(make_creature("runner", "Runner", "R", 1, 1, {Keyword::haste}));
	cat.add(make_creature("knight", "Knight", "1R", 2, 2, {Keyword::first_strike}));
	cat.add(make_creature("owl", "Owl", "1U", 1, 2, {Keyword::flying}));
	cat.add(make_creature("guard", "Guard", "1W", 2, 3, {Keyword::vigilance}));
	cat.add(make_creature("viper", "Viper", "1G", 1, 1, {Keyword::deathtouch}));
	cat.add(make_creature("bear", "Bear", "1G", 2, 2));
	cat.add(make_creature("giant", "Giant", "2G", 3, 4));

	cat.add(make_spell("bolt", "Bolt", "R", CardType::instant, EffectKind::deal_damage, 2));
	cat.add(
		make_spell("destroy", "Destroy", "2B", CardType::sorcery, EffectKind::destroy_creature));
	cat.add(make_spell("freeze", "Freeze", "U", CardType::instant, EffectKind::tap_creature));
	cat.add(
		make_spell("buff", "Buff", "W", CardType::instant, EffectKind::buff_until_eot, 0, 1, 2));
	cat.add(make_spell("draw2", "Draw2", "1U", CardType::sorcery, EffectKind::draw_cards, 2));
	cat.add(make_spell("heal", "Heal", "1W", CardType::instant, EffectKind::gain_life, 4));

	CardDef surge =
		make_spell("surge", "Surge", "1G", CardType::instant, EffectKind::add_plus_counters, 1);
	if (surge.effects.empty())
		surge.effects.emplace_back();
	surge.effects[0].target = EffectTarget::friendly_creature;
	cat.add(surge);

	CardDef grow_self = make_creature("grow_self", "Grow Self", "1G", 1, 1);
	grow_self.triggers.push_back(
		TriggerDef{TriggerEvent::when_enters,
				   {SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self}}});
	cat.add(grow_self);

	CardDef mentor = make_creature("mentor", "Mentor", "1W", 1, 2);
	mentor.triggers.push_back(TriggerDef{
		TriggerEvent::when_enters,
		{SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::friendly_creature}}});
	cat.add(mentor);

	CardDef courier = make_creature("courier", "Courier", "1U", 1, 1, {Keyword::flying});
	courier.triggers.push_back(
		TriggerDef{TriggerEvent::when_enters,
				   {SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}}});
	cat.add(courier);

	CardDef spark_etb = make_creature("spark_etb", "Spark ETB", "1R", 1, 1);
	spark_etb.triggers.push_back(
		TriggerDef{TriggerEvent::when_enters,
				   {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}}});
	cat.add(spark_etb);

	CardDef death_ping = make_creature("death_ping", "Death Ping", "1B", 2, 1);
	death_ping.triggers.push_back(
		TriggerDef{TriggerEvent::when_dies,
				   {SpellEffect{EffectKind::deal_damage, 2, 0, 0, EffectTarget::any}}});
	cat.add(death_ping);

	CardDef death_draw = make_creature("death_draw", "Death Draw", "1U", 2, 1);
	death_draw.triggers.push_back(
		TriggerDef{TriggerEvent::when_dies,
				   {SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}}});
	cat.add(death_draw);

	CardDef death_counter = make_creature("death_counter", "Death Counter", "1G", 1, 1);
	death_counter.triggers.push_back(TriggerDef{
		TriggerEvent::when_dies,
		{SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::friendly_creature}}});
	cat.add(death_counter);

	CardDef fragile_boom = make_creature("fragile_boom", "Fragile Boom", "B", 1, 0);
	fragile_boom.triggers.push_back(
		TriggerDef{TriggerEvent::when_dies,
				   {SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target}}});
	cat.add(fragile_boom);

	CardDef death_destroy = make_creature("death_destroy", "Death Destroy", "2B", 1, 1);
	death_destroy.triggers.push_back(
		TriggerDef{TriggerEvent::when_dies,
				   {SpellEffect{EffectKind::destroy_creature, 0, 0, 0, EffectTarget::creature}}});
	cat.add(death_destroy);

	CardDef chain_a = make_creature("chain_a", "Chain A", "R", 1, 1);
	chain_a.triggers.push_back(
		TriggerDef{TriggerEvent::when_enters,
				   {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}}});
	cat.add(chain_a);

	CardDef soldier_tok = make_creature("tok_soldier", "Soldier", "", 1, 1);
	soldier_tok.is_token = true;
	soldier_tok.color = ManaColor::white;
	cat.add(soldier_tok);

	CardDef spirit_tok = make_creature("tok_spirit", "Spirit", "", 1, 1, {Keyword::flying});
	spirit_tok.is_token = true;
	spirit_tok.color = ManaColor::blue;
	cat.add(spirit_tok);

	CardDef ping_tok = make_creature("tok_ping", "Sparkling", "", 1, 1);
	ping_tok.is_token = true;
	ping_tok.color = ManaColor::red;
	ping_tok.triggers.push_back(
		TriggerDef{TriggerEvent::when_dies,
				   {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}}});
	cat.add(ping_tok);

	CardDef muster =
		make_spell("muster", "Muster", "1W", CardType::sorcery, EffectKind::create_tokens, 2);
	if (muster.effects.empty())
		muster.effects.emplace_back();
	muster.effects[0].token_card_id = "tok_soldier";
	cat.add(muster);

	CardDef instant_spirits = make_spell("instant_spirits", "Call Spirits", "1U", CardType::instant,
										 EffectKind::create_tokens, 2);
	if (instant_spirits.effects.empty())
		instant_spirits.effects.emplace_back();
	instant_spirits.effects[0].token_card_id = "tok_spirit";
	cat.add(instant_spirits);

	CardDef spark_swarm = make_spell("spark_swarm", "Spark Swarm", "1R", CardType::sorcery,
									 EffectKind::create_tokens, 2);
	if (spark_swarm.effects.empty())
		spark_swarm.effects.emplace_back();
	spark_swarm.effects[0].token_card_id = "tok_ping";
	cat.add(spark_swarm);

	CardDef captain = make_creature("captain", "Token Captain", "2W", 2, 2);
	captain.triggers.push_back(
		TriggerDef{TriggerEvent::when_enters,
				   {SpellEffect{EffectKind::create_tokens, 2, 0, 0, EffectTarget::default_target,
								"tok_soldier"}}});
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

	CardDef banish =
		make_spell("banish", "Banish", "2W", CardType::instant, EffectKind::exile_creature);
	cat.add(banish);

	CardDef negate =
		make_spell("negate", "Negate", "1U", CardType::instant, EffectKind::counter_spell);
	cat.add(negate);

	// v1.4 Dual lands, Trample/Lifelink/Reach, when_attacks
	CardDef dual_wu;
	dual_wu.id = "dual_wu";
	dual_wu.name = "Mist Harbor";
	dual_wu.type = CardType::land;
	dual_wu.produces_colors = {ManaColor::white, ManaColor::blue};
	dual_wu.enters_tapped = true;
	cat.add(dual_wu);

	CardDef dual_ub;
	dual_ub.id = "dual_ub";
	dual_ub.name = "Dusk Cove";
	dual_ub.type = CardType::land;
	dual_ub.produces_colors = {ManaColor::blue, ManaColor::black};
	dual_ub.enters_tapped = true;
	cat.add(dual_ub);

	CardDef dual_rg;
	dual_rg.id = "dual_rg";
	dual_rg.name = "Timber Ridge";
	dual_rg.type = CardType::land;
	dual_rg.produces_colors = {ManaColor::red, ManaColor::green};
	dual_rg.enters_tapped = false;
	cat.add(dual_rg);

	cat.add(make_creature("rhino", "Rhino", "2G", 5, 4, {Keyword::trample}));
	cat.add(make_creature("paladin", "Paladin", "1W", 3, 2, {Keyword::lifelink}));
	cat.add(make_creature("spider", "Spider", "1G", 1, 4, {Keyword::reach}));

	CardDef raider = make_creature("raider", "Raider", "1R", 2, 1, {Keyword::haste});
	raider.triggers.push_back(
		TriggerDef{TriggerEvent::when_attacks,
				   {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}}});
	cat.add(raider);

	CardDef battle_cry = make_creature("battle_cry", "Battle Cry", "1W", 2, 2);
	battle_cry.triggers.push_back(
		TriggerDef{TriggerEvent::when_attacks,
				   {SpellEffect{EffectKind::add_plus_counters, 1, 0, 0, EffectTarget::self}}});
	cat.add(battle_cry);

	return cat;
}

inline int count_permanents_by_id(const MatchState& match, const char* card_id,
								  int controller = -1) noexcept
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

inline int count_cards_in_zone(const std::vector<std::string>& zone, const char* card_id) noexcept
{
	return static_cast<int>(std::count(zone.begin(), zone.end(), std::string(card_id)));
}

inline int find_perm_id_by_card(const MatchState& match, const char* card_id,
								int controller = -1) noexcept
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

inline void advance_to_next_turn_of(MatchState& match, const CardCatalog& catalog, int player)
{
	const int start_turn = match.turn_number;
	int guard = 0;
	while (!match_over(match) && (match.turn_number == start_turn ||
								  match.active_player != player || match.phase != Phase::main_1))
	{
		REQUIRE(++guard < 256);
		if (needs_scry_choice(match))
		{
			REQUIRE(resolve_scry_choice(match, catalog, match.pending_scry()->player, false));
		}
		else if (needs_land_fetch(match))
		{
			REQUIRE(resolve_land_fetch(match, catalog, match.pending_land_fetch()->player,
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

inline void drain_stack_and_pending(MatchState& match, const CardCatalog& catalog,
									int max_steps = 256)
{
	int steps = 0;
	while (!match_over(match) && (!match.stack.empty() || needs_trigger_target(match) ||
								  needs_scry_choice(match) || needs_land_fetch(match)))
	{
		REQUIRE(++steps <= max_steps);
		if (needs_scry_choice(match))
		{
			REQUIRE(resolve_scry_choice(match, catalog, match.pending_scry()->player, false));
		}
		else if (needs_land_fetch(match))
		{
			REQUIRE(resolve_land_fetch(match, catalog, match.pending_land_fetch()->player,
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
} // namespace manaclub::rules::test_helpers
