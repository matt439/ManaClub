#include "tests/world_test_helpers.h"

#include <doctest/doctest.h>

#include "world/achievements.h"
#include "world/bounties.h"
#include "world/campaign.h"
#include "world/deck_code.h"
#include "world/limited.h"
#include "world/modifiers.h"
#include "world/pack.h"
#include "world/puzzle.h"
#include "world/tournament.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace manaclub;
using namespace manaclub::test_helpers;

TEST_CASE("valid pack passes validation")
{
	const world::PackData pack = make_valid_pack();
	CHECK_NOTHROW(world::validate_pack(pack));
	REQUIRE(world::find_deck(pack, "starter") != nullptr);
	CHECK(world::expand_deck(*world::find_deck(pack, "starter")).size() == 4);
}

TEST_CASE("NpcRole converts to and from string")
{
	CHECK(world::to_string(world::NpcRole::member) == "member");
	CHECK(world::to_string(world::NpcRole::leader) == "leader");
	CHECK(world::to_string(world::NpcRole::champion) == "champion");
	CHECK(world::parse_npc_role("member") == world::NpcRole::member);
	CHECK(world::parse_npc_role("leader") == world::NpcRole::leader);
	CHECK(world::parse_npc_role("champion") == world::NpcRole::champion);
	CHECK_THROWS_AS(world::parse_npc_role("boss"), std::invalid_argument);
}

TEST_CASE("pack validation rejects broken references and illegal counts")
{
	SUBCASE("unknown card in deck")
	{
		world::PackData pack = make_valid_pack();
		pack.decks[0].entries.push_back({"missing_card", 1});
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

	SUBCASE("negative duplicate refund")
	{
		world::PackData pack = make_valid_pack();
		pack.duplicate_refund.uncommon = -1;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("negative club required_badges")
	{
		world::PackData pack = make_valid_pack();
		pack.clubs[0].required_badges = -1;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("unknown NPC reward_booster_id")
	{
		world::PackData pack = make_valid_pack();
		pack.clubs[0].npcs[0].reward_booster_id = "no_such_booster";
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}
}

TEST_CASE("pack validation enforces effect and trigger rules")
{
	SUBCASE("add_plus_counters requires amount >= 1")
	{
		world::PackData pack = make_valid_pack();
		pack.cards[1].triggers.push_back(
			{rules::TriggerEvent::when_enters,
			 {{rules::EffectKind::add_plus_counters, 0, 0, 0, rules::EffectTarget::self}}});
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("add_plus_counters rejects target any")
	{
		world::PackData pack = make_valid_pack();
		pack.cards[1].triggers.push_back(
			{rules::TriggerEvent::when_enters,
			 {{rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::any}}});
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("add_plus_counters allows self on when_enters")
	{
		world::PackData pack = make_valid_pack();
		pack.cards[1].triggers.push_back(
			{rules::TriggerEvent::when_enters,
			 {{rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self}}});
		CHECK_NOTHROW(world::validate_pack(pack));
	}

	SUBCASE("non-trigger spell cannot target self")
	{
		world::PackData pack = make_valid_pack();
		rules::CardDef spell;
		spell.id = "bolt";
		spell.name = "Bolt";
		spell.cost = rules::parse_mana_cost("R");
		spell.type = rules::CardType::instant;
		spell.effects = {{rules::EffectKind::gain_life, 2, 0, 0, rules::EffectTarget::self}};
		pack.cards.push_back(spell);
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("when_dies trigger cannot target self")
	{
		world::PackData pack = make_valid_pack();
		pack.cards[1].triggers.push_back(
			{rules::TriggerEvent::when_dies,
			 {{rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self}}});
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("deal_damage draw_cards gain_life require amount >= 1")
	{
		for (const auto kind : {rules::EffectKind::deal_damage, rules::EffectKind::draw_cards,
								rules::EffectKind::gain_life})
		{
			world::PackData pack = make_valid_pack();
			rules::CardDef spell;
			spell.id = "spell_bad";
			spell.name = "Bad Spell";
			spell.type = rules::CardType::sorcery;
			spell.effects = {{kind, 0, 0, 0, rules::EffectTarget::default_target}};
			pack.cards.push_back(spell);
			CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
		}
	}
}

TEST_CASE("max_creature_slots, token validation, and campaign token exclusion")
{
	SUBCASE("max_creature_slots must be >= 1")
	{
		world::PackData pack = make_valid_pack();
		pack.max_creature_slots = 0;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("forward token reference validates and excludes token from boosters and collection")
	{
		world::PackData pack = make_valid_pack();
		rules::CardDef spawner;
		spawner.id = "spawn_spell";
		spawner.name = "Call Militia";
		spawner.cost = rules::parse_mana_cost("1W");
		spawner.type = rules::CardType::sorcery;
		spawner.effects = {{rules::EffectKind::create_tokens, 2, 0, 0,
							rules::EffectTarget::default_target, "tok_militia"}};
		pack.cards.push_back(spawner);

		rules::CardDef tok;
		tok.id = "tok_militia";
		tok.name = "Militia";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.color = rules::ManaColor::white;
		tok.power = 1;
		tok.toughness = 1;
		pack.cards.push_back(tok);

		CHECK_NOTHROW(world::validate_pack(pack));
		CHECK_FALSE(world::card_matches_booster_slot(tok, {rules::CardRarity::common, 1, {}}));

		world::CampaignSave save = world::make_new_game_save(pack, "starter");
		CHECK(world::collection_total_unique(pack) ==
			  2); // imp + spawn_spell (land + token excluded)
		CHECK(world::owned_card_count(save, pack, "tok_militia") == 0);

		world::CustomDeck bad_deck{"Bad Token", {{"land_r", 2}, {"imp", 1}, {"tok_militia", 1}}};
		CHECK_FALSE(world::validate_custom_deck(bad_deck, save, pack).valid);

		save.collection["tok_militia"] = 3;
		save.custom_decks[1] = bad_deck;
		world::sanitize_save(save, pack);
		CHECK(save.collection.find("tok_militia") == save.collection.end());
		CHECK(save.custom_decks[1].entries.size() == 2);
	}

	SUBCASE("invalid token definitions and create_tokens effects are rejected")
	{
		world::PackData non_creature_tok = make_valid_pack();
		rules::CardDef bad_tok;
		bad_tok.id = "bad_tok";
		bad_tok.name = "Bad Token";
		bad_tok.type = rules::CardType::sorcery;
		bad_tok.is_token = true;
		non_creature_tok.cards.push_back(bad_tok);
		CHECK_THROWS_AS(world::validate_pack(non_creature_tok), std::runtime_error);

		world::PackData missing_tok = make_valid_pack();
		rules::CardDef s1;
		s1.id = "s1";
		s1.name = "Spawn";
		s1.type = rules::CardType::sorcery;
		s1.effects = {{rules::EffectKind::create_tokens, 1, 0, 0,
					   rules::EffectTarget::default_target, "missing"}};
		missing_tok.cards.push_back(s1);
		CHECK_THROWS_AS(world::validate_pack(missing_tok), std::runtime_error);

		world::PackData non_tok_ref = make_valid_pack();
		rules::CardDef s2;
		s2.id = "s2";
		s2.name = "Spawn";
		s2.type = rules::CardType::sorcery;
		s2.effects = {{rules::EffectKind::create_tokens, 1, 0, 0,
					   rules::EffectTarget::default_target, "imp"}};
		non_tok_ref.cards.push_back(s2);
		CHECK_THROWS_AS(world::validate_pack(non_tok_ref), std::runtime_error);

		world::PackData bad_target = make_valid_pack();
		rules::CardDef tok;
		tok.id = "tok_a";
		tok.name = "Tok";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		bad_target.cards.push_back(tok);
		rules::CardDef s3;
		s3.id = "s3";
		s3.name = "Spawn";
		s3.type = rules::CardType::sorcery;
		s3.effects = {
			{rules::EffectKind::create_tokens, 1, 0, 0, rules::EffectTarget::creature, "tok_a"}};
		bad_target.cards.push_back(s3);
		CHECK_THROWS_AS(world::validate_pack(bad_target), std::runtime_error);

		world::PackData tok_in_deck = make_valid_pack();
		tok_in_deck.cards.push_back(tok);
		tok_in_deck.decks[0].entries.push_back({"tok_a", 1});
		CHECK_THROWS_AS(world::validate_pack(tok_in_deck), std::runtime_error);

		world::PackData bad_amount = make_valid_pack();
		bad_amount.cards.push_back(tok);
		rules::CardDef s4;
		s4.id = "s4";
		s4.name = "Spawn0";
		s4.type = rules::CardType::sorcery;
		s4.effects = {{rules::EffectKind::create_tokens, 0, 0, 0,
					   rules::EffectTarget::default_target, "tok_a"}};
		bad_amount.cards.push_back(s4);
		CHECK_THROWS_AS(world::validate_pack(bad_amount), std::runtime_error);

		world::PackData extra_tok_id = make_valid_pack();
		extra_tok_id.cards.push_back(tok);
		rules::CardDef s5;
		s5.id = "s5";
		s5.name = "HealWithTok";
		s5.type = rules::CardType::instant;
		s5.effects = {
			{rules::EffectKind::gain_life, 2, 0, 0, rules::EffectTarget::default_target, "tok_a"}};
		extra_tok_id.cards.push_back(s5);
		CHECK_THROWS_AS(world::validate_pack(extra_tok_id), std::runtime_error);
	}
}

TEST_CASE("v1.2-v1.4 validation and collectible dual lands")
{
	SUBCASE("max_support_slots must be >= 1")
	{
		world::PackData pack = make_valid_pack();
		pack.max_support_slots = 0;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("equipment, aura, equip_cost, and grants rules")
	{
		world::PackData ok = make_valid_pack();
		rules::CardDef blade;
		blade.id = "blade";
		blade.name = "Blade";
		blade.cost = rules::parse_mana_cost("2");
		blade.type = rules::CardType::artifact;
		blade.is_equipment = true;
		blade.equip_cost = rules::parse_mana_cost("1");
		blade.grants_power = 2;
		blade.grants_toughness = 1;
		blade.grants_keywords.add(rules::Keyword::trample);
		ok.cards.push_back(blade);

		rules::CardDef aura;
		aura.id = "aura";
		aura.name = "Blessing";
		aura.cost = rules::parse_mana_cost("1W");
		aura.type = rules::CardType::enchantment;
		aura.is_aura = true;
		aura.grants_power = 1;
		aura.grants_toughness = 1;
		aura.grants_keywords.add(rules::Keyword::lifelink);
		ok.cards.push_back(aura);
		CHECK_NOTHROW(world::validate_pack(ok));

		world::PackData bad_eq_type = make_valid_pack();
		rules::CardDef bad_eq = blade;
		bad_eq.type = rules::CardType::enchantment;
		bad_eq_type.cards.push_back(bad_eq);
		CHECK_THROWS_AS(world::validate_pack(bad_eq_type), std::runtime_error);

		world::PackData bad_aura_type = make_valid_pack();
		rules::CardDef bad_aura = aura;
		bad_aura.type = rules::CardType::artifact;
		bad_aura_type.cards.push_back(bad_aura);
		CHECK_THROWS_AS(world::validate_pack(bad_aura_type), std::runtime_error);

		world::PackData bad_equip_cost_owner = make_valid_pack();
		rules::CardDef non_eq_cost;
		non_eq_cost.id = "non_eq";
		non_eq_cost.name = "NonEq";
		non_eq_cost.type = rules::CardType::artifact;
		non_eq_cost.equip_cost = rules::parse_mana_cost("1");
		bad_equip_cost_owner.cards.push_back(non_eq_cost);
		CHECK_THROWS_AS(world::validate_pack(bad_equip_cost_owner), std::runtime_error);

		world::PackData neg_equip_cost = make_valid_pack();
		rules::CardDef neg_eq = blade;
		neg_eq.equip_cost.generic = -1;
		neg_equip_cost.cards.push_back(neg_eq);
		CHECK_THROWS_AS(world::validate_pack(neg_equip_cost), std::runtime_error);

		world::PackData neg_equip_colored = make_valid_pack();
		rules::CardDef neg_col = blade;
		neg_col.equip_cost.colored[0] = -1;
		neg_equip_colored.cards.push_back(neg_col);
		CHECK_THROWS_AS(world::validate_pack(neg_equip_colored), std::runtime_error);

		world::PackData bad_grants = make_valid_pack();
		bad_grants.cards[1].grants_power = 1;
		CHECK_THROWS_AS(world::validate_pack(bad_grants), std::runtime_error);

		world::PackData bad_grants_kw = make_valid_pack();
		bad_grants_kw.cards[1].grants_keywords.add(rules::Keyword::reach);
		CHECK_THROWS_AS(world::validate_pack(bad_grants_kw), std::runtime_error);
	}

	SUBCASE("land produces_colors and non-land restrictions")
	{
		world::PackData empty_land = make_valid_pack();
		empty_land.cards[0].produces_colors.clear();
		CHECK_THROWS_AS(world::validate_pack(empty_land), std::runtime_error);

		world::PackData non_land_produces = make_valid_pack();
		non_land_produces.cards[1].produces_colors = {rules::ManaColor::red};
		CHECK_THROWS_AS(world::validate_pack(non_land_produces), std::runtime_error);

		world::PackData non_land_colors = make_valid_pack();
		non_land_colors.cards[1].produces_colors = {rules::ManaColor::red};
		CHECK_THROWS_AS(world::validate_pack(non_land_colors), std::runtime_error);

		world::PackData dual_pack = make_valid_pack();
		rules::CardDef dual;
		dual.id = "dual_wg";
		dual.name = "Sunlit Hollow";
		dual.type = rules::CardType::land;
		dual.rarity = rules::CardRarity::uncommon;
		dual.produces_colors = {rules::ManaColor::white, rules::ManaColor::green};
		dual.enters_tapped = true;
		dual_pack.cards.push_back(dual);
		CHECK_NOTHROW(world::validate_pack(dual_pack));

		CHECK(world::is_unlimited_land(dual_pack.cards[0]));
		CHECK_FALSE(world::is_unlimited_land(dual));
		CHECK_FALSE(world::card_matches_booster_slot(dual, {rules::CardRarity::uncommon, 1, {}}));

		world::CampaignSave save = world::make_new_game_save(dual_pack, "starter");
		CHECK(world::collection_total_unique(dual_pack) == 2); // imp + dual_wg
		CHECK(world::owned_card_count(save, dual_pack, "dual_wg") == 0);
		CHECK(world::single_card_price(dual_pack, dual) == 100);
		save.currency = 200;
		REQUIRE(world::buy_single_card(save, dual_pack, "dual_wg").has_value());
		CHECK(world::owned_card_count(save, dual_pack, "dual_wg") == 1);

		// Dual land enforces copy cap in validate_pack decks.
		dual_pack.decks[0].entries.push_back({"dual_wg", 3});
		CHECK_THROWS_AS(world::validate_pack(dual_pack), std::runtime_error);
	}

	SUBCASE("exile_creature, counter_spell, and when_attacks self trigger")
	{
		world::PackData ok = make_valid_pack();
		rules::CardDef exile_spell;
		exile_spell.id = "exile_c";
		exile_spell.name = "Banish";
		exile_spell.cost = rules::parse_mana_cost("2W");
		exile_spell.type = rules::CardType::instant;
		exile_spell.effects = {
			{rules::EffectKind::exile_creature, 0, 0, 0, rules::EffectTarget::creature}};
		ok.cards.push_back(exile_spell);

		rules::CardDef counter;
		counter.id = "halt";
		counter.name = "Halt";
		counter.cost = rules::parse_mana_cost("1U");
		counter.type = rules::CardType::instant;
		counter.effects = {
			{rules::EffectKind::counter_spell, 0, 0, 0, rules::EffectTarget::default_target}};
		ok.cards.push_back(counter);

		ok.cards[1].triggers.push_back(
			{rules::TriggerEvent::when_attacks,
			 {{rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self}}});
		CHECK_NOTHROW(world::validate_pack(ok));

		world::PackData bad_exile_any = make_valid_pack();
		rules::CardDef ex_any = exile_spell;
		ex_any.effects[0].target = rules::EffectTarget::any;
		bad_exile_any.cards.push_back(ex_any);
		CHECK_THROWS_AS(world::validate_pack(bad_exile_any), std::runtime_error);

		world::PackData bad_exile_self = make_valid_pack();
		rules::CardDef ex_self = exile_spell;
		ex_self.effects[0].target = rules::EffectTarget::self;
		bad_exile_self.cards.push_back(ex_self);
		CHECK_THROWS_AS(world::validate_pack(bad_exile_self), std::runtime_error);

		world::PackData bad_counter_target = make_valid_pack();
		rules::CardDef c_bad = counter;
		c_bad.effects[0].target = rules::EffectTarget::creature;
		bad_counter_target.cards.push_back(c_bad);
		CHECK_THROWS_AS(world::validate_pack(bad_counter_target), std::runtime_error);
	}
}

TEST_CASE("v2.5 card validation in validate_pack")
{
	SUBCASE("valid v2.5 card fields pass")
	{
		world::PackData pack = make_wave2_pack();
		rules::CardDef duel;
		duel.id = "duel_spell";
		duel.name = "Clash";
		duel.cost = rules::parse_mana_cost("1G");
		duel.type = rules::CardType::sorcery;
		duel.effects = {{rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::creature}};
		pack.cards.push_back(duel);

		rules::CardDef edict;
		edict.id = "edict";
		edict.name = "Edict";
		edict.cost = rules::parse_mana_cost("1B");
		edict.type = rules::CardType::instant;
		edict.effects = {
			{rules::EffectKind::opponent_sacrifices, 1, 0, 0, rules::EffectTarget::default_target}};
		pack.cards.push_back(edict);

		rules::CardDef drain;
		drain.id = "drain";
		drain.name = "Drain";
		drain.cost = rules::parse_mana_cost("2B");
		drain.type = rules::CardType::sorcery;
		drain.effects = {
			{rules::EffectKind::drain_life, 2, 0, 0, rules::EffectTarget::default_target}};
		pack.cards.push_back(drain);

		rules::CardDef fetch;
		fetch.id = "fetch";
		fetch.name = "Wild Search";
		fetch.cost = rules::parse_mana_cost("1G");
		fetch.type = rules::CardType::sorcery;
		fetch.effects = {
			{rules::EffectKind::fetch_basic_land, 1, 0, 0, rules::EffectTarget::default_target}};
		pack.cards.push_back(fetch);

		CHECK_NOTHROW(world::validate_pack(pack));
	}

	SUBCASE("invalid ward_cost and v2.5 effects throw")
	{
		world::PackData bad_ward = make_wave2_pack();
		bad_ward.cards[5].ward_cost = -1;
		CHECK_THROWS_AS(world::validate_pack(bad_ward), std::runtime_error);

		world::PackData bad_fight = make_wave2_pack();
		rules::CardDef f;
		f.id = "bad_f";
		f.name = "Bad Fight";
		f.type = rules::CardType::sorcery;
		f.effects = {{rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::any}};
		bad_fight.cards.push_back(f);
		CHECK_THROWS_AS(world::validate_pack(bad_fight), std::runtime_error);

		world::PackData bad_fight_self = make_wave2_pack();
		f.effects[0].target = rules::EffectTarget::self;
		bad_fight_self.cards.push_back(f);
		CHECK_THROWS_AS(world::validate_pack(bad_fight_self), std::runtime_error);

		world::PackData bad_drain = make_wave2_pack();
		rules::CardDef d;
		d.id = "bad_d";
		d.name = "Bad Drain";
		d.type = rules::CardType::sorcery;
		d.effects = {{rules::EffectKind::drain_life, 0, 0, 0, rules::EffectTarget::default_target}};
		bad_drain.cards.push_back(d);
		CHECK_THROWS_AS(world::validate_pack(bad_drain), std::runtime_error);

		world::PackData bad_edict_target = make_wave2_pack();
		rules::CardDef e;
		e.id = "bad_e";
		e.name = "Bad Edict";
		e.type = rules::CardType::sorcery;
		e.effects = {
			{rules::EffectKind::opponent_sacrifices, 1, 0, 0, rules::EffectTarget::creature}};
		bad_edict_target.cards.push_back(e);
		CHECK_THROWS_AS(world::validate_pack(bad_edict_target), std::runtime_error);

		world::PackData bad_edict_amt = make_wave2_pack();
		e.effects = {{rules::EffectKind::opponent_sacrifices, -1, 0, 0,
					  rules::EffectTarget::default_target}};
		bad_edict_amt.cards.push_back(e);
		CHECK_THROWS_AS(world::validate_pack(bad_edict_amt), std::runtime_error);

		world::PackData bad_fetch = make_wave2_pack();
		rules::CardDef fe;
		fe.id = "bad_fe";
		fe.name = "Bad Fetch";
		fe.type = rules::CardType::sorcery;
		fe.effects = {
			{rules::EffectKind::fetch_basic_land, 0, 0, 0, rules::EffectTarget::creature}};
		bad_fetch.cards.push_back(fe);
		CHECK_THROWS_AS(world::validate_pack(bad_fetch), std::runtime_error);
	}
}

TEST_CASE("pack validation enforces v3.0 card fields")
{
	const auto make_v3_base = []() { return make_valid_pack(); };

	SUBCASE("valid v3.0 cards pass validation")
	{
		world::PackData pack = make_v3_base();

		rules::CardDef modal;
		modal.id = "v3_modal";
		modal.name = "Dual Choice";
		modal.cost = rules::parse_mana_cost("1R");
		modal.type = rules::CardType::instant;
		modal.modal_options = {
			{"Burn", {{rules::EffectKind::deal_damage, 2, 0, 0, rules::EffectTarget::any}}},
			{"Draw", {{rules::EffectKind::draw_cards, 1}}},
		};
		modal.cycling_cost = rules::parse_mana_cost("2");
		modal.flashback_cost = rules::parse_mana_cost("3R");
		pack.cards.push_back(modal);

		rules::CardDef x_spell;
		x_spell.id = "v3_x";
		x_spell.name = "Variable Blaze";
		x_spell.cost = rules::parse_mana_cost("R");
		x_spell.type = rules::CardType::sorcery;
		x_spell.has_x_cost = true;
		if (x_spell.effects.empty())
			x_spell.effects.emplace_back();
		x_spell.effects[0].kind = rules::EffectKind::deal_damage;
		x_spell.effects[0].target = rules::EffectTarget::any;
		x_spell.effects[0].use_x = true;
		pack.cards.push_back(x_spell);

		rules::CardDef add_cost;
		add_cost.id = "v3_sac";
		add_cost.name = "Costly Draw";
		add_cost.cost = rules::parse_mana_cost("1");
		add_cost.type = rules::CardType::sorcery;
		add_cost.additional_cost = {rules::AdditionalCostKind::sacrifice_creature, 1};
		add_cost.effects = {{rules::EffectKind::draw_cards, 2}};
		pack.cards.push_back(add_cost);

		rules::CardDef saga;
		saga.id = "v3_saga";
		saga.name = "Ancient Tale";
		saga.cost = rules::parse_mana_cost("2R");
		saga.type = rules::CardType::enchantment;
		saga.saga_chapters = {
			{1, "Spark", {{rules::EffectKind::deal_damage, 1, 0, 0, rules::EffectTarget::any}}},
			{2, "Study", {{rules::EffectKind::draw_cards, 1}}},
		};
		pack.cards.push_back(saga);

		CHECK_NOTHROW(world::validate_pack(pack));
	}

	SUBCASE("invalid modal_options rejected")
	{
		world::PackData one_opt = make_v3_base();
		rules::CardDef c;
		c.id = "bad_modal";
		c.name = "Bad Modal";
		c.type = rules::CardType::instant;
		c.modal_options = {{"Only", {{rules::EffectKind::draw_cards, 1}}}};
		one_opt.cards.push_back(c);
		CHECK_THROWS_AS(world::validate_pack(one_opt), std::runtime_error);

		world::PackData both = make_v3_base();
		c.modal_options.push_back({"Two", {{rules::EffectKind::gain_life, 2}}});
		c.effects = {{rules::EffectKind::draw_cards, 1}};
		both.cards.push_back(c);
		CHECK_THROWS_AS(world::validate_pack(both), std::runtime_error);
	}

	SUBCASE("flashback_cost rejected on non-instant/sorcery")
	{
		world::PackData pack = make_v3_base();
		pack.cards[1].flashback_cost = rules::parse_mana_cost("2R");
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);

		world::PackData land_fb = make_v3_base();
		land_fb.cards[0].flashback_cost = rules::parse_mana_cost("1");
		CHECK_THROWS_AS(world::validate_pack(land_fb), std::runtime_error);
	}

	SUBCASE("additional_cost requires count >= 1")
	{
		world::PackData pack = make_v3_base();
		rules::CardDef c;
		c.id = "bad_add";
		c.name = "Bad Add";
		c.type = rules::CardType::sorcery;
		c.additional_cost = {rules::AdditionalCostKind::discard_card, 0};
		c.effects = {{rules::EffectKind::draw_cards, 2}};
		pack.cards.push_back(c);
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("invalid saga_chapters rejected")
	{
		world::PackData on_creature = make_v3_base();
		on_creature.cards[1].saga_chapters = {{1, "I", {{rules::EffectKind::draw_cards, 1}}}};
		CHECK_THROWS_AS(world::validate_pack(on_creature), std::runtime_error);

		world::PackData gap = make_v3_base();
		rules::CardDef s;
		s.id = "gap_saga";
		s.name = "Gap Saga";
		s.type = rules::CardType::enchantment;
		s.saga_chapters = {
			{1, "I", {{rules::EffectKind::draw_cards, 1}}},
			{3, "III", {{rules::EffectKind::gain_life, 2}}},
		};
		gap.cards.push_back(s);
		CHECK_THROWS_AS(world::validate_pack(gap), std::runtime_error);

		world::PackData on_aura = make_v3_base();
		rules::CardDef a;
		a.id = "aura_saga";
		a.name = "Aura Saga";
		a.type = rules::CardType::enchantment;
		a.is_aura = true;
		a.saga_chapters = {{1, "I", {{rules::EffectKind::draw_cards, 1}}}};
		on_aura.cards.push_back(a);
		CHECK_THROWS_AS(world::validate_pack(on_aura), std::runtime_error);
	}

	SUBCASE("effect.use_x rejected without has_x_cost")
	{
		world::PackData pack = make_v3_base();
		rules::CardDef c;
		c.id = "bad_x";
		c.name = "Bad X";
		c.type = rules::CardType::sorcery;
		c.has_x_cost = false;
		if (c.effects.empty())
			c.effects.emplace_back();
		c.effects[0].kind = rules::EffectKind::deal_damage;
		c.effects[0].target = rules::EffectTarget::any;
		c.effects[0].use_x = true;
		pack.cards.push_back(c);
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}
}

TEST_CASE(
	"negative validate_pack checks for slugs, slots, fight targeting, sagas, use_x, and token caps")
{
	SUBCASE("is_valid_slug boundaries and traversal rejection")
	{
		CHECK(world::is_valid_slug("a"));
		CHECK(world::is_valid_slug("demo_pack-09"));
		CHECK(world::is_valid_slug(std::string(world::max_slug_length, 'z')));
		CHECK_FALSE(world::is_valid_slug(""));
		CHECK_FALSE(world::is_valid_slug(std::string(world::max_slug_length + 1, 'z')));
		for (const std::string_view bad :
			 {std::string_view("."), std::string_view(".."), std::string_view("../bad"),
			  std::string_view("a/b"), std::string_view("a\\b"), std::string_view("foo:bar"),
			  std::string_view("UPPER"), std::string_view("has space"), std::string_view("a.b"),
			  std::string_view("id\0x", 4)})
		{
			CHECK_FALSE(world::is_valid_slug(bad));
		}
	}

	SUBCASE("pack.id and asset stems reject traversal slugs")
	{
		for (const char* bad_id : {"", "../bad", "foo:bar", "a\\b", "BadCap"})
		{
			world::PackData p = make_valid_pack();
			p.id = bad_id;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		world::PackData bad_audio = make_valid_pack();
		bad_audio.audio.club_bgm = "../escape";
		CHECK_THROWS_AS(world::validate_pack(bad_audio), std::runtime_error);

		world::PackData bad_sheet = make_valid_pack();
		bad_sheet.art_sheets.card_art = "foo:bar";
		CHECK_THROWS_AS(world::validate_pack(bad_sheet), std::runtime_error);

		world::PackData bad_art = make_valid_pack();
		bad_art.cards[1].art = "sub/frame";
		CHECK_THROWS_AS(world::validate_pack(bad_art), std::runtime_error);

		world::PackData bad_portrait = make_valid_pack();
		bad_portrait.clubs[0].npcs[0].portrait = "../npc";
		CHECK_THROWS_AS(world::validate_pack(bad_portrait), std::runtime_error);

		world::PackData bad_badge = make_valid_pack();
		bad_badge.clubs[0].badge_art = "badge.png";
		CHECK_THROWS_AS(world::validate_pack(bad_badge), std::runtime_error);
	}

	SUBCASE("max_creature_slots, max_support_slots, singles_pricing, and single_price bounds")
	{
		world::PackData p = make_valid_pack();
		p.max_creature_slots = 0;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.max_support_slots = 0;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.singles_pricing.common = 0;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.singles_pricing.rare = -5;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.cards[1].single_price = -2;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.cards[1].single_price = -1;
		CHECK_NOTHROW(world::validate_pack(p));
		p.cards[1].single_price = 0;
		CHECK_NOTHROW(world::validate_pack(p));
	}

	SUBCASE("EffectKind::fight rejected with invalid target or as second targeted effect in "
			"activated ability")
	{
		world::PackData p = make_wave2_pack();
		rules::CardDef fight_ab;
		fight_ab.id = "multi_fight_ab";
		fight_ab.name = "Arena";
		fight_ab.type = rules::CardType::creature;
		fight_ab.power = 2;
		fight_ab.toughness = 2;
		rules::ActivatedAbilityDef ab;
		ab.label = "Clash & Zap";
		ab.effects = {
			{rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::creature},
			{rules::EffectKind::deal_damage, 1, 0, 0, rules::EffectTarget::any},
		};
		fight_ab.activated_abilities.push_back(ab);
		p.cards.push_back(fight_ab);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		world::PackData p_single = make_wave2_pack();
		fight_ab.activated_abilities[0].effects = {
			{rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::creature},
			{rules::EffectKind::draw_cards, 1},
		};
		p_single.cards.push_back(fight_ab);
		CHECK_NOTHROW(world::validate_pack(p_single));

		world::PackData p_bad_target = make_wave2_pack();
		fight_ab.activated_abilities[0].effects = {
			{rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::self},
		};
		p_bad_target.cards.push_back(fight_ab);
		CHECK_THROWS_AS(world::validate_pack(p_bad_target), std::runtime_error);
	}

	SUBCASE("non-contiguous saga_chapters, empty static_buff, and use_x in sub-effects rejected")
	{
		world::PackData p_start2 = make_valid_pack();
		rules::CardDef saga;
		saga.id = "saga_start2";
		saga.name = "Late Saga";
		saga.type = rules::CardType::enchantment;
		saga.saga_chapters = {{2, "II", {{rules::EffectKind::draw_cards, 1}}}};
		p_start2.cards.push_back(saga);
		CHECK_THROWS_AS(world::validate_pack(p_start2), std::runtime_error);

		world::PackData p_dup = make_valid_pack();
		saga.saga_chapters = {
			{1, "I", {{rules::EffectKind::draw_cards, 1}}},
			{1, "I again", {{rules::EffectKind::gain_life, 1}}},
		};
		p_dup.cards.push_back(saga);
		CHECK_THROWS_AS(world::validate_pack(p_dup), std::runtime_error);

		world::PackData p_saga_x = make_valid_pack();
		saga.has_x_cost = true; // still forbidden inside saga chapters
		rules::SpellEffect x_eff;
		x_eff.kind = rules::EffectKind::gain_life;
		x_eff.use_x = true;
		saga.saga_chapters = {{1, "I", {x_eff}}};
		p_saga_x.cards.push_back(saga);
		CHECK_THROWS_AS(world::validate_pack(p_saga_x), std::runtime_error);

		world::PackData p_ab_x = make_valid_pack();
		rules::CardDef ab_card;
		ab_card.id = "ab_x";
		ab_card.name = "Bad Ab X";
		ab_card.type = rules::CardType::artifact;
		ab_card.has_x_cost = true;
		ab_card.activated_abilities = {{"Pump", {}, false, false, false, false, {x_eff}}};
		p_ab_x.cards.push_back(ab_card);
		CHECK_THROWS_AS(world::validate_pack(p_ab_x), std::runtime_error);

		world::PackData p_empty_buff = make_valid_pack();
		p_empty_buff.cards[1].static_buffs.push_back(rules::StaticBuffDef{});
		CHECK_THROWS_AS(world::validate_pack(p_empty_buff), std::runtime_error);
	}

	SUBCASE("create_tokens enforces max_tokens_per_effect and deck caps")
	{
		world::PackData p = make_wave2_pack();
		rules::CardDef swarm;
		swarm.id = "swarm_ok";
		swarm.name = "Swarm";
		swarm.type = rules::CardType::sorcery;
		if (swarm.effects.empty())
			swarm.effects.emplace_back();
		swarm.effects[0].kind = rules::EffectKind::create_tokens;
		swarm.effects[0].amount = world::max_tokens_per_effect;
		swarm.effects[0].token_card_id = "tok_w";
		p.cards.push_back(swarm);
		CHECK_NOTHROW(world::validate_pack(p));

		p.cards.back().effects[0].amount = world::max_tokens_per_effect + 1;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		world::PackData cap_pack = make_valid_pack();
		cap_pack.min_deck_size = 40;
		CHECK(world::max_total_deck_cards(cap_pack) == 250);
		cap_pack.min_deck_size = 100;
		CHECK(world::max_total_deck_cards(cap_pack) == 400);
		cap_pack.min_deck_size = 5000;
		CHECK(world::max_total_deck_cards(cap_pack) == 10000);

		world::DeckDef huge;
		huge.id = "huge";
		huge.name = "Huge";
		huge.entries = {{"land_r", 9999}};
		CHECK(world::expand_deck(huge).size() == 9999);
		huge.entries = {{"land_r", world::max_total_deck_cards_cap + 1}};
		CHECK(world::expand_deck(huge).size() ==
			  static_cast<std::size_t>(world::max_total_deck_cards_cap));
	}
}

TEST_CASE("lint_pack reports soft authoring warnings and asset inventory diagnostics")
{
	CHECK(world::to_string(world::PackDiagnosticSeverity::warning) == "warning");
	CHECK(world::to_string(world::PackDiagnosticSeverity::error) == "error");

	world::PackData pack = make_wave2_pack();
	pack.audio.club_bgm = "club_theme";
	pack.art_sheets.card_art = "cards_sheet";
	pack.cards[5].art = "hero_art"; // w_0
	pack.cards[5].rules_text = "Ward 2.";
	// Dead tribal lord referencing non-existent subtype "Dragon"
	rules::StaticBuffDef dead_lord;
	dead_lord.scope = rules::StaticBuffScope::friendly_creatures;
	dead_lord.subtype = "Dragon";
	dead_lord.power_delta = 1;
	pack.cards[5].static_buffs.push_back(dead_lord);

	// Live tribal lord referencing token subtype "Wisp" should NOT warn.
	pack.cards.back().subtypes.push_back("Wisp"); // tok_w
	rules::StaticBuffDef live_lord;
	live_lord.scope = rules::StaticBuffScope::friendly_creatures;
	live_lord.subtype = "Wisp";
	live_lord.toughness_delta = 1;
	pack.cards[6].static_buffs.push_back(live_lord); // u_0
	pack.cards[6].rules_text = "Wisps get +0/+1.";

	// Non-vanilla card with empty rules_text
	pack.cards[7].keywords.add(rules::Keyword::flying); // b_0
	pack.cards[7].rules_text.clear();

	// Unreachable club + empty club
	world::ClubDef unreachable;
	unreachable.id = "sky_hall";
	unreachable.name = "Sky Hall";
	unreachable.badge_name = "Sky Crest";
	unreachable.required_badges = 5;
	pack.clubs.push_back(unreachable);

	// Orphan deck
	world::DeckDef orphan;
	orphan.id = "orphan_deck";
	orphan.name = "Orphan";
	orphan.entries = {{"plains", 12}};
	pack.decks.push_back(orphan);

	// Unpopulated inventory must NOT emit missing sheet/audio warnings.
	const auto base_diags = world::lint_pack(pack);
	auto has_diag = [](const std::vector<world::PackDiagnostic>& diags,
					   world::PackDiagnosticSeverity sev, std::string_view entity_substr,
					   std::string_view msg_substr)
	{
		for (const auto& d : diags)
		{
			if (d.severity == sev && d.entity_id.find(entity_substr) != std::string::npos &&
				d.message.find(msg_substr) != std::string::npos)
			{
				return true;
			}
		}
		return false;
	};

	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "w_0", "Dragon"));
	CHECK_FALSE(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "u_0", "Wisp"));
	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "sky_hall", "no NPCs"));
	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "sky_hall", "5 badges"));
	CHECK(
		has_diag(base_diags, world::PackDiagnosticSeverity::warning, "tok_w", "never referenced"));
	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "orphan_deck", "orphaned"));
	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "b_0", "empty rules_text"));
	CHECK_FALSE(
		has_diag(base_diags, world::PackDiagnosticSeverity::warning, "cards_sheet", "not found"));
	CHECK_FALSE(
		has_diag(base_diags, world::PackDiagnosticSeverity::warning, pack.id, "club_theme"));
	CHECK_FALSE(has_diag(base_diags, world::PackDiagnosticSeverity::error, pack.id, "club_theme"));

	// Populated empty inventory emits missing sheet warning & fatal audio error.
	world::PackAssetInventory missing_inv;
	missing_inv.populated = true;
	const auto missing_diags = world::lint_pack(pack, missing_inv);
	CHECK(has_diag(missing_diags, world::PackDiagnosticSeverity::warning, "cards_sheet",
				   "not found"));
	CHECK(has_diag(missing_diags, world::PackDiagnosticSeverity::error, pack.id, "club_theme"));

	// Populated inventory with missing frame, unused frame, PNG >256 (error), PNG >palette
	// (warning).
	world::PackAssetInventory inv;
	inv.populated = true;
	inv.sprite_frames["cards_sheet"] = {"unused_frame"};
	inv.png_files = {
		{"over256", 300, true},
		{"overpal", 32, false},
		{"good_png", 12, false},
	};
	const auto inv_diags = world::lint_pack(pack, inv);
	CHECK(has_diag(inv_diags, world::PackDiagnosticSeverity::warning, "w_0", "hero_art"));
	CHECK(has_diag(inv_diags, world::PackDiagnosticSeverity::warning, "unused_frame",
				   "Unused sprite frame"));
	CHECK(has_diag(inv_diags, world::PackDiagnosticSeverity::error, "over256", "256-color"));
	CHECK(has_diag(inv_diags, world::PackDiagnosticSeverity::warning, "overpal",
				   "palette max_colors"));
	CHECK_FALSE(has_diag(inv_diags, world::PackDiagnosticSeverity::error, "good_png", ""));
	CHECK_FALSE(has_diag(inv_diags, world::PackDiagnosticSeverity::warning, "good_png", ""));
}

TEST_CASE("P1 negative validate_pack and exhaustive validate_puzzle invariants")
{
	SUBCASE("negative validate_pack rules, abilities, modal/saga, bad hex, duplicates, and Wave 2A "
			"catalogs")
	{
		// Multi-target >1 cap in effects, modal_options, saga_chapters, triggers.
		{
			world::PackData p = make_wave2_pack();
			rules::CardDef c;
			c.id = "multi_t";
			c.name = "Multi";
			c.type = rules::CardType::sorcery;
			c.effects = {
				{rules::EffectKind::deal_damage, 1, 0, 0, rules::EffectTarget::any},
				{rules::EffectKind::bounce_creature, 0, 0, 0, rules::EffectTarget::creature},
			};
			p.cards.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// modal_options > 4, empty label, both/neither effect+effects.
		{
			world::PackData p = make_wave2_pack();
			rules::CardDef m;
			m.id = "bad_modal";
			m.name = "Modal";
			m.type = rules::CardType::instant;
			for (int i = 0; i < 5; ++i)
			{
				m.modal_options.push_back({"Opt", {{rules::EffectKind::gain_life, 1}}});
			}
			p.cards.push_back(m);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			m.modal_options.resize(2);
			m.modal_options[0].label.clear();
			p.cards.back() = m;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			m.modal_options[0].label = "A";
			m.modal_options[0].effects.clear();
			p.cards.back() = m;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// saga empty label & effect+effects & neither.
		{
			world::PackData p = make_wave2_pack();
			rules::CardDef s;
			s.id = "bad_saga";
			s.name = "Saga";
			s.type = rules::CardType::enchantment;
			s.saga_chapters = {{1, "", {{rules::EffectKind::gain_life, 1}}}};
			p.cards.push_back(s);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			s.saga_chapters[0].label = "I";
			s.saga_chapters[0].effects.clear();
			p.cards.back() = s;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// activated_abilities on land, negative generic/colored cost, empty label.
		{
			world::PackData p = make_wave2_pack();
			rules::ActivatedAbilityDef ab;
			ab.label = "Tap";
			ab.effects = {{rules::EffectKind::gain_life, 1}};
			p.cards[0].activated_abilities.push_back(ab);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			ab.label.clear();
			p.cards[5].activated_abilities.push_back(ab);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			ab.label = "NegGen";
			ab.mana_cost.generic = -1;
			p.cards[5].activated_abilities.push_back(ab);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			ab.mana_cost.generic = 0;
			ab.mana_cost.colored[0] = -1;
			p.cards[5].activated_abilities.push_back(ab);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// static_buffs, cost_modifiers, static_rules restrictions.
		{
			world::PackData p = make_wave2_pack();
			rules::StaticBuffDef buff;
			buff.power_delta = 1;
			p.cards[0].static_buffs.push_back(buff); // land
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			rules::CardDef aura = *world::find_card(p, "pacify");
			aura.static_buffs.push_back(buff);
			p.cards.push_back(aura);
			p.cards.back().id = "aura_buff";
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			rules::CostModifierDef cm;
			cm.generic_delta = 0;
			p.cards[5].cost_modifiers.push_back(cm);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			cm.generic_delta = -1;
			cm.scale_per_matching_permanent = false;
			cm.scale_subtype = "Knight";
			p.cards[5].cost_modifiers.push_back(cm);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			p.cards[5].static_rules.push_back(rules::StaticRuleDef{}); // empty rule
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// missing mana_color, toughness < 1, duplicate IDs, bad hex.
		{
			world::PackData p = make_wave2_pack();
			rules::CardDef mana_sp;
			mana_sp.id = "no_col";
			mana_sp.name = "NoCol";
			mana_sp.type = rules::CardType::instant;
			mana_sp.effects = {{rules::EffectKind::add_mana, 1}};
			p.cards.push_back(mana_sp);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			p.cards[5].toughness = 0;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			p.cards.push_back(p.cards[5]); // duplicate card ID
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			for (const char* bad_hex : {"#112233", "12345", "zzzzzz"})
			{
				p = make_wave2_pack();
				p.palette.bg_hex = bad_hex;
				CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
			}
		}
		// Wave 2A room reachability, economy bounds, and catalog rejections.
		{
			world::PackData p = make_progression_pack();
			world::RoomLayoutDef room;
			room.theme_hex = "badhex";
			p.clubs[0].room = room;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			room = {};
			room.grid = {
				"#########", "#...#..N#", "#...#...#", "#...#...#",
				"#...#...#", "#...#...#", "#...#...#", "####D####",
			};
			p.clubs[0].room = room; // N is walled off from D
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			p.crafting_shards.cost_common = -1;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			p.shop_deals.deal_count = 9;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			p.shop_deals.discount_percent = 91;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			p.shop_deals.refresh_interval_duels = 0;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			world::AchievementDef built_in_collision;
			built_in_collision.id = "first_win";
			built_in_collision.name = "Dup";
			built_in_collision.predicate =
				world::ProgressionPredicate{world::PredicateMetric::wins, 1};
			p.pack_achievements.push_back(built_in_collision);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			world::AchievementDef no_pred;
			no_pred.id = "custom_no_pred";
			no_pred.name = "No Pred";
			p.pack_achievements.push_back(no_pred);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			world::LimitedCubeDef bad_cube;
			bad_cube.id = "dup_cube";
			bad_cube.name = "Dup Cube";
			bad_cube.singleton = true;
			bad_cube.card_ids = {"w_c", "w_c"};
			p.limited_cubes.push_back(bad_cube);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
	}

	SUBCASE("exhaustive negative world::validate_puzzle battlefield/token/attachment invariants")
	{
		std::vector<rules::CardDef> cards;
		rules::CardDef land;
		land.id = "p_land";
		land.name = "Land";
		land.type = rules::CardType::land;
		land.produces_colors = {rules::ManaColor::white};
		cards.push_back(land);

		rules::CardDef creature;
		creature.id = "p_crit";
		creature.name = "Crit";
		creature.type = rules::CardType::creature;
		creature.power = 2;
		creature.toughness = 2;
		cards.push_back(creature);

		rules::CardDef instant;
		instant.id = "p_inst";
		instant.name = "Inst";
		instant.type = rules::CardType::instant;
		cards.push_back(instant);

		rules::CardDef tok;
		tok.id = "p_tok";
		tok.name = "Tok";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		cards.push_back(tok);

		rules::CardDef aura;
		aura.id = "p_aura";
		aura.name = "Aura";
		aura.type = rules::CardType::enchantment;
		aura.is_aura = true;
		cards.push_back(aura);

		rules::CardDef equip;
		equip.id = "p_equip";
		equip.name = "Equip";
		equip.type = rules::CardType::artifact;
		equip.is_equipment = true;
		cards.push_back(equip);

		auto base = []()
		{
			world::PuzzleDef p;
			p.id = "puz_ok";
			p.title = "Valid";
			p.reward_currency = 25;
			p.turn_limit = 1;
			p.starting_phase = rules::Phase::main_1;
			p.player.life = 10;
			p.opponent.life = 10;
			return p;
		};
		CHECK_NOTHROW(world::validate_puzzle(base(), cards));

		auto expect_bad = [&](std::string_view label, auto mutator)
		{
			CAPTURE(label);
			world::PuzzleDef p = base();
			mutator(p);
			CHECK_THROWS_AS(world::validate_puzzle(p, cards), std::runtime_error);
		};

		expect_bad("empty_id", [](world::PuzzleDef& p) { p.id.clear(); });
		expect_bad("empty_title", [](world::PuzzleDef& p) { p.title.clear(); });
		expect_bad("neg_reward", [](world::PuzzleDef& p) { p.reward_currency = -1; });
		expect_bad("zero_turn_limit", [](world::PuzzleDef& p) { p.turn_limit = 0; });
		expect_bad("neg_par_actions", [](world::PuzzleDef& p) { p.par_actions = -1; });
		expect_bad("empty_hint_entry", [](world::PuzzleDef& p) { p.hints = {"ok", ""}; });
		expect_bad("mulligan_phase",
				   [](world::PuzzleDef& p) { p.starting_phase = rules::Phase::mulligan; });
		expect_bad("player_life_zero", [](world::PuzzleDef& p) { p.player.life = 0; });
		expect_bad("opp_life_neg", [](world::PuzzleDef& p) { p.opponent.life = -3; });
		expect_bad("token_in_hand", [](world::PuzzleDef& p) { p.player.hand = {"p_tok"}; });
		expect_bad("token_in_graveyard",
				   [](world::PuzzleDef& p) { p.opponent.graveyard = {"p_tok"}; });
		expect_bad("token_in_library", [](world::PuzzleDef& p) { p.player.library = {"p_tok"}; });
		expect_bad("unknown_in_hand", [](world::PuzzleDef& p) { p.player.hand = {"missing"}; });
		expect_bad("empty_in_hand", [](world::PuzzleDef& p) { p.player.hand = {""}; });
		expect_bad("empty_bf_id",
				   [](world::PuzzleDef& p) { p.player.battlefield.push_back({""}); });
		expect_bad("unknown_bf_id",
				   [](world::PuzzleDef& p) { p.player.battlefield.push_back({"missing"}); });
		expect_bad("instant_on_bf",
				   [](world::PuzzleDef& p) { p.player.battlefield.push_back({"p_inst"}); });
		expect_bad("neg_counters",
				   [](world::PuzzleDef& p)
				   {
					   world::PuzzlePermanentSetup s;
					   s.card_id = "p_crit";
					   s.plus_one_counters = -1;
					   p.player.battlefield = {s};
				   });
		expect_bad("neg_damage",
				   [](world::PuzzleDef& p)
				   {
					   world::PuzzlePermanentSetup s;
					   s.card_id = "p_crit";
					   s.damage = -1;
					   p.player.battlefield = {s};
				   });
		expect_bad("attach_lt_neg1",
				   [](world::PuzzleDef& p)
				   {
					   world::PuzzlePermanentSetup s;
					   s.card_id = "p_aura";
					   s.attached_to_index = -2;
					   p.player.battlefield = {s};
				   });
		expect_bad("attach_oob",
				   [](world::PuzzleDef& p)
				   {
					   world::PuzzlePermanentSetup s;
					   s.card_id = "p_aura";
					   s.attached_to_index = 1;
					   p.player.battlefield = {s};
				   });
		expect_bad("attach_self",
				   [](world::PuzzleDef& p)
				   {
					   world::PuzzlePermanentSetup s;
					   s.card_id = "p_aura";
					   s.attached_to_index = 0;
					   p.player.battlefield = {s};
				   });
		expect_bad(
			"attach_non_aura_equip", [](world::PuzzleDef& p)
			{ p.player.battlefield = {{"p_crit"}, {"p_crit", false, false, 0, 0, 0, false}}; });
		expect_bad("attach_to_attached",
				   [](world::PuzzleDef& p)
				   {
					   p.player.battlefield = {
						   {"p_crit"},
						   {"p_aura", false, false, 0, 0, 0, false},
						   {"p_equip", false, false, 0, 0, 1, false},
					   };
				   });
		expect_bad("attach_to_land",
				   [](world::PuzzleDef& p)
				   {
					   p.player.battlefield = {
						   {"p_land"},
						   {"p_equip", false, false, 0, 0, 0, false},
					   };
				   });

		// Valid aura + equip attached to creature passes and folds cleanly in to_rules_puzzle_spec.
		world::PuzzleDef good = base();
		good.player.battlefield = {
			{"p_crit"},
			{"p_aura", false, false, 0, 0, 0, false},
			{"p_equip", false, false, 0, 0, 0, false},
			{"p_tok", false, false, 0, 0, -1, true},
		};
		CHECK_NOTHROW(world::validate_puzzle(good, cards));
		const rules::PuzzleSpec spec = world::to_rules_puzzle_spec(good);
		REQUIRE(spec.player.battlefield.size() == 2);
		CHECK(spec.player.battlefield[0].attached_card_ids ==
			  std::vector<std::string>{"p_aura", "p_equip"});
		CHECK(spec.player.battlefield[1].is_token);
	}
}

TEST_CASE(
	"Wave 2C negative validate_pack checks for v4.0 cards, clubs, props, NPCs, and rule_overrides")
{
	SUBCASE("v4.0 effects, protection, replacements, charge_cost, and static_buffs")
	{
		world::PackData ok = make_v4_test_pack();
		rules::CardDef shield_sp;
		shield_sp.id = "shield_sp";
		shield_sp.name = "Aegis Burst";
		shield_sp.type = rules::CardType::instant;
		if (shield_sp.effects.empty())
			shield_sp.effects.emplace_back();
		shield_sp.effects[0].kind = rules::EffectKind::add_shield_counters;
		shield_sp.effects[0].amount = 1;
		shield_sp.effects[0].target = rules::EffectTarget::friendly_creature;
		ok.cards.push_back(shield_sp);

		rules::CardDef kw_sp;
		kw_sp.id = "kw_sp";
		kw_sp.name = "Grant Flight";
		kw_sp.type = rules::CardType::sorcery;
		if (kw_sp.effects.empty())
			kw_sp.effects.emplace_back();
		kw_sp.effects[0].kind = rules::EffectKind::add_keyword_counter;
		kw_sp.effects[0].target = rules::EffectTarget::friendly_creature;
		kw_sp.effects[0].grants_keywords.add(rules::Keyword::flying);
		ok.cards.push_back(kw_sp);

		rules::CardDef fog;
		fog.id = "fog_sp";
		fog.name = "Fog";
		fog.type = rules::CardType::instant;
		if (fog.effects.empty())
			fog.effects.emplace_back();
		fog.effects[0].kind = rules::EffectKind::prevent_combat_damage;
		ok.cards.push_back(fog);

		rules::CardDef prot_lord;
		prot_lord.id = "prot_lord";
		prot_lord.name = "Ward Lord";
		prot_lord.type = rules::CardType::creature;
		prot_lord.power = 2;
		prot_lord.toughness = 2;
		prot_lord.protection_colors.add(rules::ManaColor::black);
		rules::StaticBuffDef pbuff;
		pbuff.protection_colors.add(rules::ManaColor::red);
		prot_lord.static_buffs.push_back(pbuff);
		prot_lord.replacements.push_back(
			{rules::ReplacementKind::enters_with_plus_counters, 1, true, true});
		rules::ActivatedAbilityDef ab;
		ab.label = "Charge Ping";
		ab.charge_cost = 1;
		ab.effects = {{rules::EffectKind::gain_life, 1}};
		prot_lord.activated_abilities.push_back(ab);
		ok.cards.push_back(prot_lord);
		CHECK_NOTHROW(world::validate_pack(ok));

		// protection_colors rejected on instant/sorcery.
		world::PackData p = make_v4_test_pack();
		p.cards[0].protection_colors.clear();
		rules::CardDef bad_inst;
		bad_inst.id = "bad_prot_sp";
		bad_inst.name = "Bad";
		bad_inst.type = rules::CardType::instant;
		bad_inst.protection_colors.add(rules::ManaColor::white);
		p.cards.push_back(bad_inst);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// grants_protection_colors rejected on non-aura/non-equipment.
		p = make_v4_test_pack();
		p.cards[1].grants_protection_colors.add(rules::ManaColor::red);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// replacements rejected on instant, ReplacementKind::none rejected, amount checks.
		p = make_v4_test_pack();
		rules::CardDef bad_rep_sp;
		bad_rep_sp.id = "bad_rep_sp";
		bad_rep_sp.name = "Bad";
		bad_rep_sp.type = rules::CardType::sorcery;
		bad_rep_sp.replacements.push_back({rules::ReplacementKind::double_tokens, 0, true, false});
		p.cards.push_back(bad_rep_sp);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[1].replacements.push_back({rules::ReplacementKind::none, 0, true, true});
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[1].replacements.push_back(
			{rules::ReplacementKind::enters_with_plus_counters, 0, true, true});
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[1].replacements.push_back(
			{rules::ReplacementKind::prevent_next_damage, 0, true, true});
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// charge_cost < 0 rejected.
		p = make_v4_test_pack();
		rules::ActivatedAbilityDef bad_ab;
		bad_ab.label = "Neg Charge";
		bad_ab.charge_cost = -1;
		bad_ab.effects = {{rules::EffectKind::gain_life, 1}};
		p.cards[1].activated_abilities.push_back(bad_ab);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// EffectTarget::self rejected on when_leaves_battlefield and when_dies; when_cast_self
		// rejected on land.
		p = make_v4_test_pack();
		p.cards[1].triggers.push_back(
			{rules::TriggerEvent::when_leaves_battlefield,
			 {{rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self}}});
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[1].triggers.push_back(
			{rules::TriggerEvent::when_dies,
			 {{rules::EffectKind::add_shield_counters, 1, 0, 0, rules::EffectTarget::self}}});
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[0].triggers.push_back(
			{rules::TriggerEvent::when_cast_self, {{rules::EffectKind::gain_life, 1}}});
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
	}

	SUBCASE("ClubDef modifiers/props and NpcDef master/ambient/unlock/secret_slot/rule_overrides")
	{
		// Conflicting club modifiers and master_modifiers.
		world::PackData p = make_v4_test_pack();
		p.clubs[0].modifier = rules::DuelModifier::pauper;
		p.clubs[0].modifiers.add(rules::ModifierFlag::peasant);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].master_modifier = rules::DuelModifier::pauper;
		p.clubs[0].master_modifiers.add(rules::ModifierFlag::peasant);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// Prop checks: bad slug, dup id, dup coord, oob, blocks 'D', solid overlaps npc_slot, bad
		// sprite_key.
		p = make_v4_test_pack();
		p.clubs[0].props[0].id = "Bad/Prop";
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props.push_back(
			{"club_sign", world::ClubPropKind::desk, 2, 2, "", "", "", true});
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props.push_back(
			{"other_sign", world::ClubPropKind::desk, 1, 1, "", "", "", true});
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props[0].x = 9;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props[0].x = 4;
		p.clubs[0].props[0].y = 7; // 'D' door tile
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props[0].x = 3;
		p.clubs[0].props[0].y = 1; // overlaps npc_slots[0]
		p.clubs[0].props[0].solid = true;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		p.clubs[0].props[0].solid = false;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props[0].sprite_key = "../escape";
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// NPC checks: unknown master_deck_id, empty ambient line, unlock_condition bounds,
		// secret_slot, rule_overrides.
		p = make_v4_test_pack();
		p.clubs[0].npcs[0].master_deck_id = "missing_master_deck";
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].ambient_lines.push_back("");
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].unlock_condition = world::NpcUnlockCondition{0, false, 0, 0, 101, false};
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].secret_slot =
			world::RoomNpcSlotDef{0, 0, world::FacingDirection::down}; // '#' wall
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].rule_overrides.sides[0].starting_life = 0;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].rule_overrides.sides[0].starting_hand_size = 21;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		rules::EmblemDef bad_emb;
		bad_emb.id = "Bad Emblem";
		p.clubs[0].npcs[0].rule_overrides.sides[0].emblems.push_back(bad_emb);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		rules::EmblemDef self_emb;
		self_emb.id = "self_emb";
		self_emb.triggers.push_back(
			{rules::TriggerEvent::at_upkeep,
			 {{rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self}}});
		p.clubs[0].npcs[0].rule_overrides.sides[0].emblems.push_back(self_emb);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
	}
}

TEST_CASE("W6A default PackData economy has no Keeper Limited arbitrage and passes lint_pack "
		  "strictly (F0206)")
{
	const world::PackData defaults;
	CHECK(defaults.duplicate_refund.common == 2);
	CHECK(defaults.duplicate_refund.uncommon == 4);
	CHECK(defaults.duplicate_refund.rare == 8);
	CHECK(defaults.crafting_shards.refund_common == 1);
	CHECK(defaults.crafting_shards.refund_uncommon == 3);
	CHECK(defaults.crafting_shards.refund_rare == 8);
	CHECK(defaults.crafting_shards.cost_common == 24);
	CHECK(defaults.crafting_shards.cost_uncommon == 64);
	CHECK(defaults.crafting_shards.cost_rare == 160);
	CHECK(defaults.limited_entry_fees.keeper_draft_fee == 200);
	CHECK(defaults.limited_entry_fees.keeper_sealed_fee == 250);

	// Standard Keeper Draft (3x10 = 18C/9U/3R): 96 dup + ceil(69 * 2 / 23) = 102 EV < 200 fee.
	world::BoosterDef std_draft;
	std_draft.slots = {
		{rules::CardRarity::common, 18, {}},
		{rules::CardRarity::uncommon, 9, {}},
		{rules::CardRarity::rare, 3, {}},
	};
	const std::int64_t draft_ev = world::booster_max_total_coin_ev(defaults, std_draft);
	CHECK(draft_ev == 102);
	CHECK(draft_ev < defaults.limited_entry_fees.keeper_draft_fee);

	// Standard Keeper Sealed (3x12 = 24C/9U/3R): 108 dup + ceil(75 * 2 / 23) = 115 EV < 250 fee.
	world::BoosterDef std_sealed;
	std_sealed.slots = {
		{rules::CardRarity::common, 24, {}},
		{rules::CardRarity::uncommon, 9, {}},
		{rules::CardRarity::rare, 3, {}},
	};
	const std::int64_t sealed_ev = world::booster_max_total_coin_ev(defaults, std_sealed);
	CHECK(sealed_ev == 115);
	CHECK(sealed_ev < defaults.limited_entry_fees.keeper_sealed_fee);

	// A minimal valid pack relying on default PackData economy configs produces zero lint
	// warnings/errors.
	const world::PackData clean_pack = make_valid_pack();
	CHECK(world::lint_pack(clean_pack).empty());

	// High legacy refund defaults under the same Keeper entry fees still emit lint warnings.
	world::PackData arbitrage_pack = make_valid_pack();
	arbitrage_pack.duplicate_refund = {8, 20, 40};
	arbitrage_pack.crafting_shards = {5, 15, 40, 20, 60, 160};
	const auto diags = world::lint_pack(arbitrage_pack);
	bool warned_draft = false;
	bool warned_sealed = false;
	for (const world::PackDiagnostic& d : diags)
	{
		if (d.severity == world::PackDiagnosticSeverity::warning)
		{
			if (d.field == "limited_entry_fees.keeper_draft_fee")
			{
				warned_draft = true;
			}
			else if (d.field == "limited_entry_fees.keeper_sealed_fee")
			{
				warned_sealed = true;
			}
		}
	}
	CHECK(warned_draft);
	CHECK(warned_sealed);
}

TEST_CASE("D4A emblem trigger event validation across pack and puzzle schemas (F0127)")
{
	constexpr std::array<rules::TriggerEvent, 8> supported_events = {
		rules::TriggerEvent::at_upkeep,
		rules::TriggerEvent::at_end_step,
		rules::TriggerEvent::when_cast_noncreature,
		rules::TriggerEvent::when_cast_creature,
		rules::TriggerEvent::when_gains_life,
		rules::TriggerEvent::when_any_creature_dies,
		rules::TriggerEvent::when_land_enters,
		rules::TriggerEvent::when_other_creature_enters,
	};
	constexpr std::array<rules::TriggerEvent, 8> unsupported_events = {
		rules::TriggerEvent::when_enters,	 rules::TriggerEvent::when_dies,
		rules::TriggerEvent::when_attacks,	 rules::TriggerEvent::when_deals_combat_damage,
		rules::TriggerEvent::when_blocks,	 rules::TriggerEvent::when_becomes_blocked,
		rules::TriggerEvent::when_cast_self, rules::TriggerEvent::when_leaves_battlefield,
	};

	for (const rules::TriggerEvent ev : supported_events)
	{
		CAPTURE(std::string(rules::to_string(ev)));
		CHECK(rules::is_supported_emblem_trigger_event(ev));
	}
	for (const rules::TriggerEvent ev : unsupported_events)
	{
		CAPTURE(std::string(rules::to_string(ev)));
		CHECK_FALSE(rules::is_supported_emblem_trigger_event(ev));
	}

	const auto make_emblem = [](rules::TriggerEvent ev) -> rules::EmblemDef
	{
		rules::EmblemDef emb;
		emb.id = "test_emb";
		emb.triggers.push_back({ev, {{rules::EffectKind::gain_life, 1}}});
		return emb;
	};

	SUBCASE("validate_pack accepts supported and rejects unsupported emblem events")
	{
		for (const rules::TriggerEvent ev : supported_events)
		{
			world::PackData p = make_v4_test_pack();
			p.clubs[0].npcs[0].rule_overrides.sides[0].emblems.push_back(make_emblem(ev));
			CAPTURE(std::string(rules::to_string(ev)));
			CHECK_NOTHROW(world::validate_pack(p));
		}
		for (const rules::TriggerEvent ev : unsupported_events)
		{
			world::PackData p = make_v4_test_pack();
			p.clubs[0].npcs[0].rule_overrides.sides[0].emblems.push_back(make_emblem(ev));
			CAPTURE(std::string(rules::to_string(ev)));
			CHECK_THROWS_WITH_AS(world::validate_pack(p),
								 doctest::Contains(std::string(rules::to_string(ev)).c_str()),
								 std::runtime_error);
		}
	}

	SUBCASE("validate_puzzle accepts supported and rejects unsupported emblem events")
	{
		const world::PackData pack = make_v4_test_pack();
		auto base_puzzle = []() -> world::PuzzleDef
		{
			world::PuzzleDef pz;
			pz.id = "pz_emb_check";
			pz.title = "Emblem Check";
			pz.player.life = 10;
			pz.opponent.life = 10;
			return pz;
		};

		for (const rules::TriggerEvent ev : supported_events)
		{
			world::PuzzleDef pz = base_puzzle();
			pz.overrides.sides[0].emblems.push_back(make_emblem(ev));
			CAPTURE(std::string(rules::to_string(ev)));
			CHECK_NOTHROW(world::validate_puzzle(pz, pack.cards));
		}
		for (const rules::TriggerEvent ev : unsupported_events)
		{
			world::PuzzleDef pz = base_puzzle();
			pz.overrides.sides[0].emblems.push_back(make_emblem(ev));
			CAPTURE(std::string(rules::to_string(ev)));
			CHECK_THROWS_WITH_AS(world::validate_puzzle(pz, pack.cards),
								 doctest::Contains(std::string(rules::to_string(ev)).c_str()),
								 std::runtime_error);
		}
	}
}

TEST_CASE("closest_match Damerau-Levenshtein and lint_pack PackDiagnostic::suggestion")
{
#if !defined(__EMSCRIPTEN__)
	const std::array<std::string_view, 4> cands = {"starter", "ember_bolt", "sun_knight", "imp"};
	CHECK(world::closest_match("", cands).empty());
	CHECK(world::closest_match("statrer", cands) == "starter");
	CHECK(world::closest_match("EMBER_BLOT", cands) == "ember_bolt");
	CHECK(world::closest_match("ipm", cands) == "imp");
	CHECK(world::closest_match("sun_kngith", cands) == "sun_knight");
	CHECK(world::closest_match("zzzzzzzzzz", cands).empty());

	world::PackData pack = make_valid_pack();
	pack.decks[0].entries.push_back({"ipm", 1});
	pack.clubs[0].npcs[0].deck_id = "statrer";
	const auto diags = world::lint_pack(pack);
	bool saw_card_suggestion = false;
	bool saw_deck_suggestion = false;
	for (const world::PackDiagnostic& d : diags)
	{
		if (d.message.find("unknown card 'ipm'") != std::string::npos)
		{
			CHECK(d.suggestion == "imp");
			saw_card_suggestion = true;
		}
		if (d.message.find("unknown deck 'statrer'") != std::string::npos)
		{
			CHECK(d.suggestion == "starter");
			saw_deck_suggestion = true;
		}
	}
	CHECK(saw_card_suggestion);
	CHECK(saw_deck_suggestion);
#else
	const std::array<std::string_view, 1> cands = {"starter"};
	CHECK(world::closest_match("statrer", cands).empty());
#endif
}

TEST_CASE("M13: lint_pack and validate_pack cover moods, club mood_id, spire_bgm, adaptive_layers, "
		  "and branching quest DAG checks")
{
	SUBCASE("valid moods, club mood_id, spire_bgm, adaptive_layers, and branching quests pass")
	{
		world::PackData pack = make_valid_pack();
		pack.audio.duel_bgm = "duel_bgm";
		pack.audio.spire_bgm = "spire_bgm";
		pack.audio.adaptive_layers["duel_bgm"] = {"duel_tension_stem", "duel_low_life_stem"};

		world::MoodThemeDef mood;
		mood.id = "amber_dusk";
		mood.name = "Amber Dusk";
		mood.strength = 0.7f;
		mood.quantize_levels = 8;
		mood.dither_strength = 0.25f;
		mood.contrast = 1.1f;
		mood.saturation = 0.9f;
		mood.shadow_hex = "140C08";
		mood.mid_dark_hex = "4A2C18";
		mood.mid_light_hex = "A86B38";
		mood.highlight_hex = "F2CFA0";
		mood.accent_preserve = 0.65f;
		pack.palette.moods.push_back(mood);
		pack.clubs[0].mood_id = "amber_dusk";

		world::QuestDef q_root;
		q_root.id = "q_root";
		q_root.title = "Root";
		q_root.objective = {world::PredicateMetric::wins, 1};
		pack.quests.push_back(q_root);

		world::QuestDef q_a;
		q_a.id = "q_a";
		q_a.title = "Path A";
		q_a.prerequisite_quest_id = "q_root";
		q_a.exclusive_group_id = "choice_grp";
		q_a.requires_story_flag = "met_rival";
		q_a.objective = {world::PredicateMetric::wins, 1};
		pack.quests.push_back(q_a);

		world::QuestDef q_b;
		q_b.id = "q_b";
		q_b.title = "Path B";
		q_b.prerequisite_quest_id = "q_root";
		q_b.exclusive_group_id = "choice_grp";
		q_b.objective = {world::PredicateMetric::wins, 1};
		pack.quests.push_back(q_b);

		CHECK_NOTHROW(world::validate_pack(pack));
		REQUIRE(world::find_mood(pack, "amber_dusk") != nullptr);
		CHECK(world::find_mood(pack, "missing_mood") == nullptr);

		world::PackAssetInventory inv;
		inv.populated = true;
		inv.audio_stems = {"duel_bgm", "spire_bgm", "duel_tension_stem", "duel_low_life_stem"};
		const auto diags = world::lint_pack(pack, inv);
		for (const world::PackDiagnostic& d : diags)
		{
			CHECK(d.severity != world::PackDiagnosticSeverity::error);
			CHECK(d.message.find("Unused audio file") == std::string::npos);
		}
	}

	SUBCASE("invalid mood fields, duplicate id, partial ramp warning, and club.mood_id typo")
	{
		world::PackData pack = make_valid_pack();
		world::MoodThemeDef m;
		m.id = "amber_dusk";
		m.name = "Amber Dusk";
		m.strength = 0.5f;
		m.shadow_hex = "112233";
		pack.palette.moods.push_back(m);
		pack.clubs[0].mood_id = "ambr_dusk";

		const auto diags = world::lint_pack(pack);
		bool saw_partial_ramp_warn = false;
		bool saw_mood_typo_err = false;
		for (const world::PackDiagnostic& d : diags)
		{
			if (d.severity == world::PackDiagnosticSeverity::warning &&
				d.message.find("only 1 of 4 ramp hex") != std::string::npos)
			{
				saw_partial_ramp_warn = true;
			}
			if (d.severity == world::PackDiagnosticSeverity::error &&
				d.message.find("unknown mood_id 'ambr_dusk'") != std::string::npos)
			{
				saw_mood_typo_err = true;
#if !defined(__EMSCRIPTEN__)
				CHECK(d.suggestion == "amber_dusk");
#endif
			}
		}
		CHECK(saw_partial_ramp_warn);
		CHECK(saw_mood_typo_err);

		// Club mood_id without palette.moods allows built-in preset fallback.
		world::PackData builtin_pack = make_valid_pack();
		builtin_pack.clubs[0].mood_id = "pocket_green";
		CHECK_NOTHROW(world::validate_pack(builtin_pack));
		for (const char* builtin_id : {"neutral", "dusk_warm", "crimson_tension", "astral_spire",
									   "pocket_green", "midnight_noir"})
		{
			builtin_pack.clubs[0].mood_id = builtin_id;
			CHECK_NOTHROW(world::validate_pack(builtin_pack));
		}
		// Unknown ids are rejected even when palette.moods is empty.
		builtin_pack.clubs[0].mood_id = "gameboy_pocket";
		CHECK_THROWS_WITH_AS(world::validate_pack(builtin_pack),
							 doctest::Contains("unknown mood_id 'gameboy_pocket'"),
							 std::runtime_error);

		// Out-of-range mood parameters and invalid hex fail validation.
		world::PackData bad_mood = make_valid_pack();
		world::MoodThemeDef bm;
		bm.id = "bad";
		bm.name = "Bad";
		bm.strength = 1.5f;
		bm.quantize_levels = 1;
		bm.contrast = 0.0f;
		bm.saturation = std::numeric_limits<float>::quiet_NaN();
		bm.shadow_hex = "#123456";
		bad_mood.palette.moods.push_back(bm);
		CHECK_THROWS_AS(world::validate_pack(bad_mood), std::runtime_error);
	}

	SUBCASE("adaptive_layers typo, empty layer, and missing stem audio suggestions")
	{
		world::PackData pack = make_valid_pack();
		pack.audio.duel_bgm = "duel_bgm";
		pack.audio.adaptive_layers["duel_bmg"] = {"", ""};
		pack.audio.adaptive_layers["duel_bgm"] = {"duel_tensin_stem", "duel_low_life_stem"};

		world::PackAssetInventory inv;
		inv.populated = true;
		inv.audio_stems = {"duel_bgm", "duel_tension_stem", "duel_low_life_stem"};
		const auto diags = world::lint_pack(pack, inv);
		bool saw_base_warn = false;
		bool saw_empty_warn = false;
		bool saw_stem_warn = false;
		for (const world::PackDiagnostic& d : diags)
		{
			if (d.message.find("does not match any configured base BGM") != std::string::npos)
			{
				saw_base_warn = true;
#if !defined(__EMSCRIPTEN__)
				CHECK(d.suggestion == "duel_bgm");
#endif
			}
			if (d.message.find("neither tension_stem nor low_life_stem") != std::string::npos)
			{
				saw_empty_warn = true;
			}
			if (d.message.find("duel_tensin_stem.ogg") != std::string::npos)
			{
				saw_stem_warn = true;
#if !defined(__EMSCRIPTEN__)
				CHECK(d.suggestion == "duel_tension_stem");
#endif
			}
		}
		CHECK(saw_base_warn);
		CHECK(saw_empty_warn);
		CHECK(saw_stem_warn);

		// Invalid slug in spire_bgm or adaptive_layers fails validate_pack.
		world::PackData bad_audio = make_valid_pack();
		bad_audio.audio.spire_bgm = "../escape";
		CHECK_THROWS_AS(world::validate_pack(bad_audio), std::runtime_error);
	}

	SUBCASE("branching quest self-cycle, unknown prerequisite suggestion, same-group conflict, "
			"and multi-step cycle")
	{
		world::PackData self_cyc = make_valid_pack();
		world::QuestDef q_self;
		q_self.id = "q_self";
		q_self.title = "Self";
		q_self.prerequisite_quest_id = "q_self";
		q_self.objective = {world::PredicateMetric::wins, 1};
		self_cyc.quests.push_back(q_self);
		CHECK_THROWS_WITH_AS(world::validate_pack(self_cyc), doctest::Contains("itself"),
							 std::runtime_error);

		world::PackData typo_pack = make_valid_pack();
		world::QuestDef q_one;
		q_one.id = "quest_alpha";
		q_one.title = "Alpha";
		q_one.objective = {world::PredicateMetric::wins, 1};
		world::QuestDef q_two;
		q_two.id = "quest_beta";
		q_two.title = "Beta";
		q_two.prerequisite_quest_id = "quest_alhpa";
		q_two.objective = {world::PredicateMetric::wins, 1};
		typo_pack.quests = {q_one, q_two};
		const auto typo_diags = world::lint_pack(typo_pack);
		bool saw_prereq_suggestion = false;
		for (const world::PackDiagnostic& d : typo_diags)
		{
			if (d.message.find("unknown prerequisite_quest_id 'quest_alhpa'") != std::string::npos)
			{
				saw_prereq_suggestion = true;
#if !defined(__EMSCRIPTEN__)
				CHECK(d.suggestion == "quest_alpha");
#endif
			}
		}
		CHECK(saw_prereq_suggestion);

		world::PackData conflict_pack = make_valid_pack();
		world::QuestDef g1;
		g1.id = "g1";
		g1.title = "G1";
		g1.exclusive_group_id = "grp";
		g1.objective = {world::PredicateMetric::wins, 1};
		world::QuestDef g2;
		g2.id = "g2";
		g2.title = "G2";
		g2.exclusive_group_id = "grp";
		g2.prerequisite_quest_id = "g1";
		g2.objective = {world::PredicateMetric::wins, 1};
		conflict_pack.quests = {g1, g2};
		CHECK_THROWS_WITH_AS(world::validate_pack(conflict_pack),
							 doctest::Contains("same exclusive_group_id"), std::runtime_error);

		world::PackData cycle_pack = make_valid_pack();
		world::QuestDef c1;
		c1.id = "c1";
		c1.title = "C1";
		c1.objective = {world::PredicateMetric::wins, 1};
		world::QuestDef c2;
		c2.id = "c2";
		c2.title = "C2";
		c2.objective = {world::PredicateMetric::wins, 1};
		world::QuestDef c3;
		c3.id = "c3";
		c3.title = "C3";
		c3.objective = {world::PredicateMetric::wins, 1};
		c1.prerequisite_quest_id = "c2";
		c2.prerequisite_quest_id = "c3";
		c3.prerequisite_quest_id = "c1";
		cycle_pack.quests = {c1, c2, c3};
		CHECK_THROWS_WITH_AS(world::validate_pack(cycle_pack), doctest::Contains("cycle"),
							 std::runtime_error);
	}
}


namespace
{
bool has_pack_diag(const std::vector<world::PackDiagnostic>& diags,
				   world::PackDiagnosticSeverity severity, std::string_view needle)
{
	return std::any_of(diags.begin(), diags.end(),
					   [&](const world::PackDiagnostic& d)
					   { return d.severity == severity && d.message.find(needle) != std::string::npos; });
}

bool has_pack_error(const std::vector<world::PackDiagnostic>& diags, std::string_view needle)
{
	return has_pack_diag(diags, world::PackDiagnosticSeverity::error, needle);
}

bool has_pack_warning(const std::vector<world::PackDiagnostic>& diags, std::string_view needle)
{
	return has_pack_diag(diags, world::PackDiagnosticSeverity::warning, needle);
}

rules::CardDef make_pack_token(const std::string& id)
{
	rules::CardDef token;
	token.id = id;
	token.name = "Token " + id;
	token.type = rules::CardType::creature;
	token.is_token = true;
	token.power = 1;
	token.toughness = 1;
	return token;
}

rules::EmblemDef make_pack_emblem(const std::string& id, const std::string& token_id = {})
{
	rules::EmblemDef emb;
	emb.id = id;
	emb.label = "Emblem " + id;
	rules::SpellEffect eff;
	if (token_id.empty())
	{
		eff.kind = rules::EffectKind::gain_life;
		eff.amount = 1;
	}
	else
	{
		eff.kind = rules::EffectKind::create_tokens;
		eff.amount = 1;
		eff.token_card_id = token_id;
	}
	emb.triggers.push_back({rules::TriggerEvent::at_upkeep, {eff}});
	return emb;
}

rules::CardDef make_pack_ally(const std::string& id, std::optional<rules::EmblemDef> emblem)
{
	rules::CardDef ally;
	ally.id = id;
	ally.name = "Ally " + id;
	ally.cost = rules::parse_mana_cost("2R");
	ally.type = rules::CardType::ally;
	ally.starting_loyalty = 3;
	rules::LoyaltyAbilityDef plus;
	plus.label = "Plus";
	plus.loyalty_delta = 1;
	plus.effects = {{rules::EffectKind::gain_life, 1}};
	ally.loyalty_abilities.push_back(plus);
	if (emblem.has_value())
	{
		rules::LoyaltyAbilityDef ult;
		ult.label = "Ultimate";
		ult.loyalty_delta = -3;
		ult.creates_emblem = std::move(emblem);
		ally.loyalty_abilities.push_back(std::move(ult));
	}
	return ally;
}
} // namespace

TEST_CASE("lint_pack validates loyalty creates_emblem and avoids false unused-token warnings")
{
	SUBCASE("valid emblem ultimate passes and counts its token as referenced")
	{
		world::PackData pack = make_valid_pack();
		pack.cards.push_back(make_pack_token("emb_token"));
		pack.cards.push_back(make_pack_ally("ally_ok", make_pack_emblem("emb_ok", "emb_token")));
		CHECK_NOTHROW(world::validate_pack(pack));
		const auto diags = world::lint_pack(pack);
		CHECK_FALSE(has_pack_error(diags, ""));
		CHECK_FALSE(has_pack_warning(diags, "Token card 'emb_token'"));
	}

	SUBCASE("emblem id, label, content, buffs, events, self target and token ids are checked")
	{
		const auto lint_with = [](const rules::EmblemDef& emb)
		{
			world::PackData pack = make_valid_pack();
			pack.cards.push_back(make_pack_token("emb_token"));
			pack.cards.push_back(make_pack_ally("ally_bad", emb));
			return world::lint_pack(pack);
		};

		rules::EmblemDef bad_id = make_pack_emblem("Bad Id!");
		CHECK(has_pack_error(lint_with(bad_id), "creates_emblem.id"));

		rules::EmblemDef no_label = make_pack_emblem("emb_nolabel");
		no_label.label.clear();
		CHECK(has_pack_error(lint_with(no_label), "creates_emblem"));

		rules::EmblemDef empty_emb;
		empty_emb.id = "emb_empty";
		empty_emb.label = "Empty";
		CHECK(has_pack_error(lint_with(empty_emb), "at least one static_buff or trigger"));

		rules::EmblemDef noop_buff = make_pack_emblem("emb_noop");
		noop_buff.static_buffs.emplace_back();
		CHECK(has_pack_error(lint_with(noop_buff), "static_buffs[0]"));

		rules::EmblemDef bad_event = make_pack_emblem("emb_event");
		bad_event.triggers[0].event = rules::TriggerEvent::when_dies;
		CHECK(has_pack_error(lint_with(bad_event), "does not support event"));

		rules::EmblemDef self_target = make_pack_emblem("emb_self");
		self_target.triggers[0].effects[0].kind = rules::EffectKind::add_plus_counters;
		self_target.triggers[0].effects[0].target = rules::EffectTarget::self;
		CHECK(has_pack_error(lint_with(self_target), "cannot target 'self'"));

		rules::EmblemDef no_effect = make_pack_emblem("emb_noeffect");
		no_effect.triggers[0].effects.clear();
		CHECK(has_pack_error(lint_with(no_effect), "must define an effect"));

		rules::EmblemDef bad_token = make_pack_emblem("emb_badtoken", "missing_token");
		CHECK(has_pack_error(lint_with(bad_token), "unknown token_id 'missing_token'"));
	}

	SUBCASE("loyalty ability without effects or emblem and without label is rejected")
	{
		world::PackData pack = make_valid_pack();
		rules::CardDef ally = make_pack_ally("ally_empty", std::nullopt);
		ally.loyalty_abilities[0].effects.clear();
		ally.loyalty_abilities[0].label.clear();
		pack.cards.push_back(ally);
		const auto diags = world::lint_pack(pack);
		CHECK(has_pack_error(diags, "must define effects or creates_emblem"));
		CHECK(has_pack_error(diags, "requires non-empty 'label'"));
	}
}

TEST_CASE("lint_pack validates multi-face back_face legality, effects, tokens, and art slugs")
{
	const auto make_adventure = []()
	{
		rules::CardDef card;
		card.id = "adv_card";
		card.name = "Adventurer";
		card.cost = rules::parse_mana_cost("1R");
		card.type = rules::CardType::creature;
		card.power = 2;
		card.toughness = 2;
		card.multi_face_kind = rules::MultiFaceKind::adventure;
		rules::CardFaceDef back;
		back.name = "Side Quest";
		back.cost = rules::parse_mana_cost("R");
		back.type = rules::CardType::instant;
		back.effects = {{rules::EffectKind::gain_life, 2}};
		card.back_face = back;
		return card;
	};

	SUBCASE("valid adventure back_face passes")
	{
		world::PackData pack = make_valid_pack();
		pack.cards.push_back(make_adventure());
		CHECK_NOTHROW(world::validate_pack(pack));
	}

	SUBCASE("back_face art slug, creature stats, ward, and effect legality")
	{
		world::PackData pack = make_valid_pack();
		rules::CardDef card = make_adventure();
		card.back_face->art = "../escape";
		pack.cards.push_back(card);
		CHECK(has_pack_error(world::lint_pack(pack), "back_face.art"));

		pack = make_valid_pack();
		card = make_adventure();
		card.back_face->ward_cost = 1;
		pack.cards.push_back(card);
		CHECK(has_pack_error(world::lint_pack(pack), "cannot specify 'ward_cost'"));

		pack = make_valid_pack();
		card = make_adventure();
		card.back_face->effects.clear();
		pack.cards.push_back(card);
		CHECK(has_pack_error(world::lint_pack(pack), "spell back_face must define effects"));

		pack = make_valid_pack();
		card = make_adventure();
		card.back_face->effects[0].target = rules::EffectTarget::self;
		card.back_face->effects[0].kind = rules::EffectKind::add_plus_counters;
		card.back_face->effects[0].amount = 1;
		pack.cards.push_back(card);
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);

		pack = make_valid_pack();
		card = make_adventure();
		card.multi_face_kind = rules::MultiFaceKind::transform_dfc;
		pack.cards.push_back(card);
		CHECK(has_pack_error(world::lint_pack(pack), "must be a permanent"));

		pack = make_valid_pack();
		card = make_adventure();
		card.multi_face_kind = rules::MultiFaceKind::modal_dfc;
		card.back_face->type = rules::CardType::creature;
		card.back_face->power = -1;
		card.back_face->toughness = 0;
		card.back_face->effects.clear();
		pack.cards.push_back(card);
		CHECK(has_pack_error(world::lint_pack(pack), "power >= 0 and toughness >= 1"));
	}

	SUBCASE("transform back_face triggers, abilities, and tokens are validated and referenced")
	{
		world::PackData pack = make_valid_pack();
		pack.cards.push_back(make_pack_token("back_token"));
		rules::CardDef card = make_adventure();
		card.multi_face_kind = rules::MultiFaceKind::transform_dfc;
		card.back_face->type = rules::CardType::creature;
		card.back_face->power = 3;
		card.back_face->toughness = 3;
		card.back_face->effects.clear();
		rules::SpellEffect tok;
		tok.kind = rules::EffectKind::create_tokens;
		tok.amount = 1;
		tok.token_card_id = "back_token";
		card.back_face->triggers.push_back({rules::TriggerEvent::when_enters, {tok}});
		pack.cards.push_back(card);
		CHECK_NOTHROW(world::validate_pack(pack));
		auto diags = world::lint_pack(pack);
		CHECK_FALSE(has_pack_error(diags, ""));
		CHECK_FALSE(has_pack_warning(diags, "Token card 'back_token'"));

		// Unknown token on the back face is reported; empty trigger and bad ability too.
		card.back_face->triggers[0].effects[0].token_card_id = "nope";
		rules::ActivatedAbilityDef ab;
		card.back_face->activated_abilities.push_back(ab);
		card.back_face->triggers.push_back({rules::TriggerEvent::when_cast_self, {}});
		card.back_face->static_buffs.emplace_back();
		pack.cards.back() = card;
		diags = world::lint_pack(pack);
		CHECK(has_pack_error(diags, "unknown token_id 'nope'"));
		CHECK(has_pack_error(diags, "back_face.activated_abilities[0] requires non-empty 'label'"));
		CHECK(has_pack_error(diags, "back_face.activated_abilities[0] must define an effect"));
		CHECK(has_pack_error(diags, "back_face.triggers[1] must define an effect"));
		CHECK(has_pack_error(diags, "back_face.static_buffs[0] must modify"));
	}

	SUBCASE("ally back_face needs loyalty and validates its emblem ultimate")
	{
		world::PackData pack = make_valid_pack();
		rules::CardDef card = make_adventure();
		card.multi_face_kind = rules::MultiFaceKind::transform_dfc;
		rules::CardDef ally = make_pack_ally("tmp", make_pack_emblem("Bad Emblem"));
		card.back_face->type = rules::CardType::ally;
		card.back_face->effects.clear();
		card.back_face->starting_loyalty = 0;
		card.back_face->loyalty_abilities = ally.loyalty_abilities;
		pack.cards.push_back(card);
		const auto diags = world::lint_pack(pack);
		CHECK(has_pack_error(diags, "must have starting_loyalty >= 1"));
		CHECK(has_pack_error(diags, "back_face.loyalty_abilities[1].creates_emblem.id"));

		pack = make_valid_pack();
		card = make_adventure();
		card.back_face->starting_loyalty = 2;
		pack.cards.push_back(card);
		CHECK(has_pack_error(world::lint_pack(pack), "cannot define 'starting_loyalty'"));
	}
}

TEST_CASE("quest cycle detection includes choices[*].next_quest_id edges")
{
	const auto make_quest = [](const std::string& id)
	{
		world::QuestDef quest;
		quest.id = id;
		quest.title = id;
		quest.objective = {world::PredicateMetric::wins, 1};
		return quest;
	};
	const auto make_choice = [](const std::string& id, const std::string& next)
	{
		world::QuestChoiceDef choice;
		choice.id = id;
		choice.label = id;
		choice.next_quest_id = next;
		return choice;
	};

	SUBCASE("next_quest_id two-step cycle is rejected")
	{
		world::PackData pack = make_valid_pack();
		world::QuestDef qa = make_quest("qa");
		world::QuestDef qb = make_quest("qb");
		qa.choices.push_back(make_choice("go_b", "qb"));
		qb.choices.push_back(make_choice("go_a", "qa"));
		pack.quests = {qa, qb};
		CHECK_THROWS_WITH_AS(world::validate_pack(pack), doctest::Contains("dependency cycle"),
							 std::runtime_error);
		CHECK(has_pack_error(world::lint_pack(pack), "choices[0].next_quest_id forms a dependency cycle"));
	}

	SUBCASE("next_quest_id self edge is rejected")
	{
		world::PackData pack = make_valid_pack();
		world::QuestDef qa = make_quest("qa");
		qa.choices.push_back(make_choice("again", "qa"));
		pack.quests = {qa};
		CHECK_THROWS_WITH_AS(world::validate_pack(pack), doctest::Contains("dependency cycle"),
							 std::runtime_error);
	}

	SUBCASE("mixed prerequisite and next_quest_id cycle is rejected")
	{
		world::PackData pack = make_valid_pack();
		world::QuestDef qa = make_quest("qa");
		world::QuestDef qb = make_quest("qb");
		qa.prerequisite_quest_id = "qb";
		qb.choices.push_back(make_choice("forward", "qa"));
		// qb -> qa via choice, qb -> qa via prerequisite flow (qa requires qb): still acyclic.
		pack.quests = {qa, qb};
		CHECK_NOTHROW(world::validate_pack(pack));

		// qa requires qb, but qa's choice leads back to qb: cycle.
		qa.choices.push_back(make_choice("back", "qb"));
		pack.quests = {qa, qb};
		CHECK_THROWS_WITH_AS(world::validate_pack(pack), doctest::Contains("dependency cycle"),
							 std::runtime_error);
	}

	SUBCASE("acyclic branching via next_quest_id passes")
	{
		world::PackData pack = make_valid_pack();
		world::QuestDef root = make_quest("root");
		world::QuestDef left = make_quest("left");
		world::QuestDef right = make_quest("right");
		root.choices.push_back(make_choice("l", "left"));
		root.choices.push_back(make_choice("r", "right"));
		left.prerequisite_quest_id = "root";
		right.prerequisite_quest_id = "root";
		pack.quests = {root, left, right};
		CHECK_NOTHROW(world::validate_pack(pack));
	}
}

TEST_CASE("mood_id validation against built-in presets for clubs, spire encounters, and beats")
{
	world::PackData pack = make_valid_pack();
	world::SpireEncounterDef enc;
	enc.id = "enc_one";
	enc.name = "Encounter";
	enc.tier = "standard";
	enc.deck_id = "starter";
	enc.mood_id = "astral_spire";
	pack.spire_encounters.push_back(enc);

	world::BeatSheetDef beat;
	beat.id = "beat_one";
	beat.club_id = "hall";
	world::BeatStepDef step;
	step.speaker_name = "Host";
	step.line = "Hello.";
	step.mood_id = "midnight_noir";
	beat.steps.push_back(step);
	pack.beat_sheets.push_back(beat);

	CHECK_NOTHROW(world::validate_pack(pack));

	pack.spire_encounters[0].mood_id = "astral_sphire";
	pack.beat_sheets[0].steps[0].mood_id = "midnight_nior";
	pack.clubs[0].mood_id = "pocket_gren";
	const auto diags = world::lint_pack(pack);
	CHECK(has_pack_error(diags, "unknown mood 'astral_sphire'"));
	CHECK(has_pack_error(diags, "unknown mood 'midnight_nior'"));
	CHECK(has_pack_error(diags, "unknown mood_id 'pocket_gren'"));
#if !defined(__EMSCRIPTEN__)
	bool saw_suggestion = false;
	for (const world::PackDiagnostic& d : diags)
	{
		if (d.message.find("pocket_gren") != std::string::npos)
		{
			saw_suggestion = d.suggestion == "pocket_green";
		}
	}
	CHECK(saw_suggestion);
#endif

	// Authored palette.moods replaces the built-in set.
	pack.spire_encounters[0].mood_id = "astral_spire";
	pack.beat_sheets[0].steps[0].mood_id = "midnight_noir";
	pack.clubs[0].mood_id = "";
	world::MoodThemeDef mood;
	mood.id = "custom_mood";
	mood.name = "Custom";
	pack.palette.moods.push_back(mood);
	const auto custom_diags = world::lint_pack(pack);
	CHECK(has_pack_error(custom_diags, "unknown mood 'astral_spire'"));
	CHECK(has_pack_error(custom_diags, "unknown mood 'midnight_noir'"));
}

TEST_CASE("spire.json validation covers emblems, modifier conflicts, slugs, and portraits")
{
	const auto make_spire_pack = []()
	{
		world::PackData pack = make_valid_pack();
		pack.cards.push_back(make_pack_token("relic_token"));
		world::SpireRelicDef relic;
		relic.id = "relic_ok";
		relic.name = "Relic";
		relic.icon_key = "badge_ok";
		relic.emblem = make_pack_emblem("emb_relic", "relic_token");
		pack.spire_relics.push_back(relic);
		world::SpireEncounterDef enc;
		enc.id = "enc_ok";
		enc.name = "Encounter";
		enc.tier = "standard";
		enc.deck_id = "starter";
		enc.portrait = "npc_1";
		enc.enemy_emblems.push_back(make_pack_emblem("emb_enemy"));
		pack.spire_encounters.push_back(enc);
		return pack;
	};

	SUBCASE("valid relic and encounter pass; relic emblem token is referenced")
	{
		const world::PackData pack = make_spire_pack();
		CHECK_NOTHROW(world::validate_pack(pack));
		const auto diags = world::lint_pack(pack);
		CHECK_FALSE(has_pack_error(diags, ""));
		CHECK_FALSE(has_pack_warning(diags, "Token card 'relic_token'"));
	}

	SUBCASE("relic emblem, icon_key, and no-op relic diagnostics")
	{
		world::PackData pack = make_spire_pack();
		pack.spire_relics[0].emblem.id = "Bad Id";
		pack.spire_relics[0].icon_key = "../icon";
		auto diags = world::lint_pack(pack);
		CHECK(has_pack_error(diags, "emblem.id"));
		CHECK(has_pack_error(diags, "icon_key"));

		pack = make_spire_pack();
		pack.spire_relics[0].emblem.triggers[0].effects[0].token_card_id = "missing_token";
		CHECK(has_pack_error(world::lint_pack(pack), "unknown token_id 'missing_token'"));

		pack = make_spire_pack();
		pack.spire_relics[0].emblem = {};
		CHECK(has_pack_warning(world::lint_pack(pack), "(no effect)"));
		pack.spire_relics[0].life_bonus = 2;
		CHECK_FALSE(has_pack_warning(world::lint_pack(pack), "(no effect)"));
	}

	SUBCASE("encounter portrait, modifiers conflict, enemy emblems, and mood slug")
	{
		world::PackData pack = make_spire_pack();
		pack.spire_encounters[0].portrait = "Bad/Portrait";
		pack.spire_encounters[0].modifiers.add(rules::ModifierFlag::pauper);
		pack.spire_encounters[0].modifiers.add(rules::ModifierFlag::peasant);
		pack.spire_encounters[0].enemy_emblems[0].label.clear();
		pack.spire_encounters[0].mood_id = "Bad Mood";
		const auto diags = world::lint_pack(pack);
		CHECK(has_pack_error(diags, "portrait"));
		CHECK(has_pack_error(diags, "modifiers conflict"));
		CHECK(has_pack_error(diags, "enemy_emblems[0]"));
		CHECK(has_pack_error(diags, "mood_id"));
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}
}

TEST_CASE("beats.json validation covers story flags, portraits, choice labels, and locale maps")
{
	const auto make_beat_pack = []()
	{
		world::PackData pack = make_valid_pack();
		world::BeatSheetDef beat;
		beat.id = "beat_ok";
		beat.club_id = "hall";
		world::BeatStepDef step;
		step.speaker_name = "Host";
		step.speaker_portrait = "npc_1";
		step.line = "Choose.";
		world::BeatChoiceDef choice;
		choice.id = "yes";
		choice.label = "Yes";
		choice.sets_story_flag = "said_yes";
		step.choices.push_back(choice);
		beat.steps.push_back(step);
		pack.beat_sheets.push_back(beat);
		return pack;
	};

	SUBCASE("valid beat passes")
	{
		CHECK_NOTHROW(world::validate_pack(make_beat_pack()));
	}

	SUBCASE("story-flag slugs, same require/forbid flag, and empty line")
	{
		world::PackData pack = make_beat_pack();
		pack.beat_sheets[0].condition.requires_story_flag = "Bad Flag";
		pack.beat_sheets[0].condition.forbids_story_flag = "../forbid";
		pack.beat_sheets[0].steps[0].choices[0].sets_story_flag = "Also Bad";
		pack.beat_sheets[0].steps[0].line.clear();
		auto diags = world::lint_pack(pack);
		CHECK(has_pack_error(diags, "condition.requires_story_flag 'Bad Flag'"));
		CHECK(has_pack_error(diags, "condition.forbids_story_flag '../forbid'"));
		CHECK(has_pack_error(diags, "sets_story_flag 'Also Bad'"));
		CHECK(has_pack_error(diags, "non-empty line"));

		pack = make_beat_pack();
		pack.beat_sheets[0].condition.requires_story_flag = "flag_a";
		pack.beat_sheets[0].condition.forbids_story_flag = "flag_a";
		CHECK(has_pack_error(world::lint_pack(pack), "requires and forbids the same story flag"));
	}

	SUBCASE("speaker_portrait slug and choice label")
	{
		world::PackData pack = make_beat_pack();
		pack.beat_sheets[0].steps[0].speaker_portrait = "Bad Portrait";
		pack.beat_sheets[0].steps[0].choices[0].label.clear();
		const auto diags = world::lint_pack(pack);
		CHECK(has_pack_error(diags, "speaker_portrait"));
		CHECK(has_pack_error(diags, "choices[0] must have a non-empty label"));
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("every locale map reports unknown ids and empty translations")
	{
		world::PackData pack = make_beat_pack();
		world::LocaleTable table;
		table.code = "xx";
		table.display_name = "Test";
		table.card_names["imp"] = "Imp";
		table.card_names["ghost_card"] = "Ghost";
		table.card_rules["ghost_rules"] = "Rules";
		table.card_flavors["ghost_flavor"] = "Flavor";
		table.club_names["hall"] = "Hall";
		table.club_names["ghost_club"] = "Club";
		table.npc_names["npc_1"] = "Alex";
		table.npc_names["ghost_npc"] = "Npc";
		table.npc_greetings["ghost_greet"] = "Hi";
		table.quest_titles["ghost_quest"] = "Q";
		table.quest_descriptions["ghost_quest_d"] = "Q";
		table.beat_lines["beat_ok.step0"] = "Line";
		table.beat_lines["ghost_beat.step0"] = "Line";
		table.ui_strings["common.ok"] = "";
		pack.locales["xx"] = table;
		world::LocaleManifestEntry entry;
		entry.code = "xx";
		entry.display_name = "Test";
		entry.file = "locales/xx.json";
		pack.locale_entries.push_back(entry);

		const auto diags = world::lint_pack(pack);
		CHECK_FALSE(has_pack_error(diags, ""));
		CHECK(has_pack_warning(diags, "card_names references unknown card 'ghost_card'"));
		CHECK(has_pack_warning(diags, "card_rules references unknown card 'ghost_rules'"));
		CHECK(has_pack_warning(diags, "card_flavors references unknown card 'ghost_flavor'"));
		CHECK(has_pack_warning(diags, "club_names references unknown club 'ghost_club'"));
		CHECK(has_pack_warning(diags, "npc_names references unknown npc 'ghost_npc'"));
		CHECK(has_pack_warning(diags, "npc_greetings references unknown npc 'ghost_greet'"));
		CHECK(has_pack_warning(diags, "quest_titles references unknown quest 'ghost_quest'"));
		CHECK(has_pack_warning(diags, "quest_descriptions references unknown quest 'ghost_quest_d'"));
		CHECK(has_pack_warning(diags, "beat_lines references unknown beat 'ghost_beat.step0'"));
		CHECK(has_pack_warning(diags, "ui_strings entry 'common.ok' has an empty translation"));
		CHECK_FALSE(has_pack_warning(diags, "unknown card 'imp'"));
		CHECK_FALSE(has_pack_warning(diags, "unknown club 'hall'"));
		CHECK_FALSE(has_pack_warning(diags, "unknown beat 'beat_ok.step0'"));
	}
}