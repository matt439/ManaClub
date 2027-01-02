#include "tests/pack_loader_test_helpers.h"

using namespace manaclub;
using namespace manaclub::pack_loader_test;

TEST_CASE("built-in demo pack covers all v1-v1.4 keywords and effects and finishes AI duel")
{
	const std::filesystem::path demo_dir(MANACLUB_DEMO_PACK_DIR);
	check_pack_and_starters(demo_dir);

	const world::PackData pack = game::load_pack_from_directory(demo_dir.string());
	rules::KeywordFlags seen_keywords;
	bool has_damage = false;
	bool has_destroy = false;
	bool has_tap = false;
	bool has_buff = false;
	bool has_draw = false;
	bool has_gain_life = false;
	bool has_create_tokens = false;
	bool has_exile = false;
	bool has_counter = false;
	bool has_equipment = false;
	bool has_aura = false;
	bool has_dual_land = false;
	bool has_when_attacks = false;
	CHECK(pack.max_creature_slots == 4);
	CHECK(pack.max_support_slots == 4);
	for (const world::DeckDef& deck : pack.decks)
	{
		CHECK(world::expand_deck(deck).size() == 40);
	}
	for (const rules::CardDef& card : pack.cards)
	{
		seen_keywords.bits |= card.keywords.bits;
		if (card.is_equipment)
			has_equipment = true;
		if (card.is_aura)
			has_aura = true;
		if (card.type == rules::CardType::land && card.produces_colors.size() >= 2 &&
			card.enters_tapped)
		{
			has_dual_land = true;
		}
		for (const rules::TriggerDef& trig : card.triggers)
		{
			if (trig.event == rules::TriggerEvent::when_attacks)
				has_when_attacks = true;
		}
		if (!card.effects.empty())
			switch (card.effects.front().kind)
			{
			case rules::EffectKind::deal_damage:
				has_damage = true;
				break;
			case rules::EffectKind::destroy_creature:
				has_destroy = true;
				break;
			case rules::EffectKind::tap_creature:
				has_tap = true;
				break;
			case rules::EffectKind::buff_until_eot:
				has_buff = true;
				break;
			case rules::EffectKind::draw_cards:
				has_draw = true;
				break;
			case rules::EffectKind::gain_life:
				has_gain_life = true;
				break;
			case rules::EffectKind::create_tokens:
				has_create_tokens = true;
				break;
			case rules::EffectKind::exile_creature:
				has_exile = true;
				break;
			case rules::EffectKind::counter_spell:
				has_counter = true;
				break;
			case rules::EffectKind::add_plus_counters:
			case rules::EffectKind::deal_damage_all:
			case rules::EffectKind::destroy_all_creatures:
			case rules::EffectKind::bounce_creature:
			case rules::EffectKind::destroy_support:
			case rules::EffectKind::scry:
			case rules::EffectKind::mill:
			case rules::EffectKind::discard_opponent:
			case rules::EffectKind::reanimate_creature:
			case rules::EffectKind::return_from_graveyard:
			case rules::EffectKind::add_mana:
			case rules::EffectKind::fight:
			case rules::EffectKind::opponent_sacrifices:
			case rules::EffectKind::drain_life:
			case rules::EffectKind::fetch_basic_land:
			case rules::EffectKind::create_token_copy:
			case rules::EffectKind::prevent_combat_damage:
			case rules::EffectKind::add_shield_counters:
			case rules::EffectKind::add_minus_counters:
			case rules::EffectKind::add_keyword_counter:
			case rules::EffectKind::add_stun_counters:
			case rules::EffectKind::add_charge_counters:
			case rules::EffectKind::transform_permanent:
			case rules::EffectKind::none:
				break;
			}
	}
	CHECK(seen_keywords.has(rules::Keyword::flying));
	CHECK(seen_keywords.has(rules::Keyword::haste));
	CHECK(seen_keywords.has(rules::Keyword::first_strike));
	CHECK(seen_keywords.has(rules::Keyword::vigilance));
	CHECK(seen_keywords.has(rules::Keyword::deathtouch));
	CHECK(seen_keywords.has(rules::Keyword::trample));
	CHECK(seen_keywords.has(rules::Keyword::lifelink));
	CHECK(seen_keywords.has(rules::Keyword::reach));
	CHECK(has_damage);
	CHECK(has_destroy);
	CHECK(has_tap);
	CHECK(has_buff);
	CHECK(has_draw);
	CHECK(has_gain_life);
	CHECK(has_create_tokens);
	CHECK(has_exile);
	CHECK(has_counter);
	CHECK(has_equipment);
	CHECK(has_aura);
	CHECK(has_dual_land);
	CHECK(has_when_attacks);
}

TEST_CASE("synthetic v1 pack without boosters.json synthesizes default core booster")
{
	TempPackDir dir("v1");
	write_base_v1_pack(dir);

	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	CHECK(pack.id == "synth_v1");
	CHECK(pack.max_creature_slots == 4);
	CHECK(pack.audio.club_bgm.empty());
	CHECK(pack.audio.duel_bgm.empty());
	CHECK(pack.art_sheets.card_art.empty());
	CHECK(pack.duplicate_refund.common == 2);
	CHECK(pack.duplicate_refund.uncommon == 4);
	CHECK(pack.duplicate_refund.rare == 8);
	REQUIRE(pack.boosters.size() == 1);
	CHECK(pack.boosters[0].id == "core_booster");
	CHECK(pack.clubs[0].required_badges == 0);
	CHECK_FALSE(pack.clubs[0].is_champion);
	CHECK(pack.clubs[0].npcs[0].role == world::NpcRole::member);
}

TEST_CASE("synthetic v2 pack loads all additive fields and boosters.json")
{
	TempPackDir dir("v2");
	write_base_v2_pack(dir);

	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	CHECK(pack.id == "synth_v2");
	CHECK(pack.audio.club_bgm == "club_bgm");
	CHECK(pack.audio.duel_bgm == "duel_bgm");
	CHECK(pack.art_sheets.card_art == "card_art");
	CHECK(pack.art_sheets.portraits == "portraits");
	CHECK(pack.art_sheets.badges == "badges");
	CHECK(pack.duplicate_refund.common == 12);
	CHECK(pack.duplicate_refund.uncommon == 30);
	CHECK(pack.duplicate_refund.rare == 60);

	const rules::CardDef* common_card = world::find_card(pack, "unit_common");
	REQUIRE(common_card != nullptr);
	CHECK(common_card->rarity == rules::CardRarity::common);
	CHECK(common_card->art == "unit_common");
	REQUIRE(common_card->triggers.size() == 1);
	CHECK(common_card->triggers[0].event == rules::TriggerEvent::when_enters);
	CHECK(common_card->triggers[0].effects[0].kind == rules::EffectKind::add_plus_counters);
	CHECK(common_card->triggers[0].effects[0].amount == 1);
	CHECK(common_card->triggers[0].effects[0].target == rules::EffectTarget::self);

	const rules::CardDef* uncommon_card = world::find_card(pack, "unit_uncommon");
	REQUIRE(uncommon_card != nullptr);
	CHECK(uncommon_card->rarity == rules::CardRarity::uncommon);
	REQUIRE(uncommon_card->triggers.size() == 1);
	CHECK(uncommon_card->triggers[0].event == rules::TriggerEvent::when_dies);
	CHECK(uncommon_card->triggers[0].effects[0].target == rules::EffectTarget::any);

	const rules::CardDef* rare_card = world::find_card(pack, "spell_rare");
	REQUIRE(rare_card != nullptr);
	CHECK(rare_card->rarity == rules::CardRarity::rare);
	CHECK(rare_card->effects[0].target == rules::EffectTarget::friendly_creature);

	REQUIRE(pack.boosters.size() == 1);
	CHECK(pack.boosters[0].id == "starter_pack");
	CHECK(pack.boosters[0].price == 130);
	REQUIRE(pack.boosters[0].slots.size() == 3);
	CHECK(pack.boosters[0].slots[0].colors.size() == 1);
	CHECK(pack.boosters[0].slots[0].colors[0] == rules::ManaColor::white);
	CHECK(pack.boosters[0].slots[1].colors.size() == 1);
	CHECK(pack.boosters[0].slots[1].colors[0] == rules::ManaColor::red);
	CHECK(pack.boosters[0].slots[2].colors.empty());

	REQUIRE(pack.clubs.size() == 2);
	CHECK(pack.clubs[0].badge_art == "badge_sun");
	CHECK(pack.clubs[0].npcs[0].role == world::NpcRole::member);
	CHECK(pack.clubs[0].npcs[0].portrait == "npc_alden");
	CHECK(pack.clubs[0].npcs[0].reward_booster_id == "starter_pack");
	CHECK(pack.clubs[0].npcs[0].victory_line == "Well played.");
	CHECK(pack.clubs[0].npcs[0].defeat_line == "I will train harder.");
	CHECK(pack.clubs[1].required_badges == 1);
	CHECK(pack.clubs[1].is_champion);
	CHECK(pack.clubs[1].npcs[0].role == world::NpcRole::champion);
}

TEST_CASE("pack loader rejects unknown keys in all v2 nested objects")
{
	SUBCASE("audio")
	{
		TempPackDir dir("bad_audio");
		write_base_v2_pack(dir);
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v2",
  "display_name": "Synthetic V2",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_v2"],
  "audio": { "club_bgm": "club_bgm", "extra_track": "x" }
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}

	SUBCASE("art_sheets")
	{
		TempPackDir dir("bad_art_sheets");
		write_base_v2_pack(dir);
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v2",
  "display_name": "Synthetic V2",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_v2"],
  "art_sheets": { "card_art": "card_art", "unknown_sheet": "x" }
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}

	SUBCASE("duplicate_refund")
	{
		TempPackDir dir("bad_refund");
		write_base_v2_pack(dir);
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v2",
  "display_name": "Synthetic V2",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_v2"],
  "duplicate_refund": { "common": 10, "mythic": 100 }
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}

	SUBCASE("trigger")
	{
		TempPackDir dir("bad_trigger");
		write_base_v2_pack(dir);
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Plain", "cost": "0", "type": "land", "produces": "W" },
    {
      "id": "unit_common",
      "name": "Bad Trigger Unit",
      "cost": "W",
      "type": "creature",
      "power": 1,
      "toughness": 1,
      "triggers": [
        { "event": "when_enters", "effect": { "kind": "gain_life", "amount": 1 }, "extra": true }
      ]
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}

	SUBCASE("effect")
	{
		TempPackDir dir("bad_effect");
		write_base_v2_pack(dir);
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Plain", "cost": "0", "type": "land", "produces": "W" },
    {
      "id": "unit_common",
      "name": "Bad Effect Spell",
      "cost": "W",
      "type": "sorcery",
      "effect": { "kind": "gain_life", "amount": 1, "extra_field": 2 }
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}

	SUBCASE("booster")
	{
		TempPackDir dir("bad_booster");
		write_base_v2_pack(dir);
		dir.write_file("boosters.json", R"({
  "boosters": [
    {
      "id": "starter_pack",
      "name": "Starter Pack",
      "price": 90,
      "extra": true,
      "slots": [ { "rarity": "common", "count": 1 } ]
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}

	SUBCASE("booster slot")
	{
		TempPackDir dir("bad_slot");
		write_base_v2_pack(dir);
		dir.write_file("boosters.json", R"({
  "boosters": [
    {
      "id": "starter_pack",
      "name": "Starter Pack",
      "price": 90,
      "slots": [ { "rarity": "common", "count": 1, "foil": true } ]
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}

	SUBCASE("club v2 fields")
	{
		TempPackDir dir("bad_club");
		write_base_v2_pack(dir);
		dir.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "hall_v2",
      "name": "Hall V2",
      "badge_name": "Sun Crest",
      "unknown_club_field": 1,
      "npcs": [
        {
          "id": "npc_member",
          "name": "Alden",
          "title": "Apprentice",
          "deck_id": "starter_v2",
          "greeting": "Hi",
          "reward_currency": 10
        }
      ]
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}

	SUBCASE("npc v2 fields")
	{
		TempPackDir dir("bad_npc");
		write_base_v2_pack(dir);
		dir.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "hall_v2",
      "name": "Hall V2",
      "badge_name": "Sun Crest",
      "npcs": [
        {
          "id": "npc_member",
          "name": "Alden",
          "title": "Apprentice",
          "deck_id": "starter_v2",
          "greeting": "Hi",
          "reward_currency": 10,
          "unknown_npc_field": "oops"
        }
      ]
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}
}

TEST_CASE("configured external packs load and validate when present")
{
	const std::string extra_dir_text(MANACLUB_EXTRA_PACKS_DIR);
	if (extra_dir_text.empty())
	{
		return;
	}

	const std::filesystem::path extra_dir(extra_dir_text);
	REQUIRE(std::filesystem::exists(extra_dir));
	REQUIRE(std::filesystem::is_directory(extra_dir));

	int validated_count = 0;
	for (const std::filesystem::directory_entry& entry :
		 std::filesystem::directory_iterator(extra_dir))
	{
		if (!entry.is_directory())
		{
			continue;
		}
		const std::string folder_name = entry.path().filename().string();
		if (!folder_name.empty() && folder_name[0] == '.')
		{
			continue;
		}
		if (std::filesystem::exists(entry.path() / "pack.json"))
		{
			MESSAGE("Validating external pack: ", folder_name);
			check_pack_and_starters(entry.path());
			++validated_count;
		}
	}
	CHECK(validated_count > 0);
}

TEST_CASE("pack loader loads max_creature_slots, tokens, color, and create_tokens")
{
	TempPackDir dir("tokens_ok");
	write_base_v1_pack(dir);
	dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_tokens",
  "display_name": "Synthetic Tokens",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "max_creature_slots": 3,
  "starter_decks": ["starter_one"]
})");
	dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "0", "type": "land", "produces": "W" },
    {
      "id": "spawn_w",
      "name": "Call Guard",
      "cost": "1W",
      "type": "sorcery",
      "effect": { "kind": "create_tokens", "amount": 2, "token_id": "tok_guard" }
    },
    {
      "id": "tok_guard",
      "name": "Guard Token",
      "cost": "",
      "color": "W",
      "type": "creature",
      "is_token": true,
      "power": 1,
      "toughness": 1
    }
  ]
})");
	dir.write_file("decks.json", R"({
  "decks": [
    {
      "id": "starter_one",
      "name": "Starter One",
      "cards": [
        { "card_id": "land_w", "count": 2 },
        { "card_id": "spawn_w", "count": 2 }
      ]
    }
  ]
})");

	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	CHECK(pack.max_creature_slots == 3);
	const rules::CardDef* tok = world::find_card(pack, "tok_guard");
	REQUIRE(tok != nullptr);
	CHECK(tok->is_token);
	REQUIRE(tok->color.has_value());
	CHECK(*tok->color == rules::ManaColor::white);
	const rules::CardDef* spawn = world::find_card(pack, "spawn_w");
	REQUIRE(spawn != nullptr);
	CHECK(spawn->effects[0].kind == rules::EffectKind::create_tokens);
	CHECK(spawn->effects[0].amount == 2);
	CHECK(spawn->effects[0].token_card_id == "tok_guard");

	// Reject unknown key in effect/token field.
	TempPackDir bad_dir("tokens_bad");
	write_base_v1_pack(bad_dir);
	bad_dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "Test Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2, "extra_tok": true }
  ]
})");
	CHECK_THROWS_AS(game::load_pack_from_directory(bad_dir.path().string()), std::runtime_error);
}

TEST_CASE("pack loader round-trips v1.2-v1.4 fields and rejects unknown keys")
{
	TempPackDir dir("v14_ok");
	write_base_v1_pack(dir);
	dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v14",
  "display_name": "Synthetic V1.4",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "max_creature_slots": 4,
  "max_support_slots": 3,
  "starter_decks": ["starter_one"]
})");
	dir.write_file("cards.json", R"({
  "cards": [
    {
      "id": "dual_ug",
      "name": "Misty Glade",
      "cost": "",
      "type": "land",
      "rarity": "uncommon",
      "produces_colors": ["U", "G"],
      "enters_tapped": true
    },
    {
      "id": "eq_sword",
      "name": "Bronze Sword",
      "cost": "2",
      "type": "artifact",
      "is_equipment": true,
      "equip_cost": "1",
      "grants_power": 2,
      "grants_toughness": 1,
      "grants_keywords": ["trample"]
    },
    {
      "id": "aura_glow",
      "name": "Dawn Aura",
      "cost": "1W",
      "type": "enchantment",
      "is_aura": true,
      "grants_power": 1,
      "grants_toughness": 2,
      "grants_keywords": ["lifelink"]
    },
    {
      "id": "banish",
      "name": "Banish",
      "cost": "2W",
      "type": "instant",
      "effect": { "kind": "exile_creature", "target": "creature" }
    },
    {
      "id": "halt",
      "name": "Halt",
      "cost": "1U",
      "type": "instant",
      "effect": { "kind": "counter_spell" }
    },
    {
      "id": "striker",
      "name": "Dawn Striker",
      "cost": "2R",
      "type": "creature",
      "power": 2,
      "toughness": 2,
      "keywords": ["reach", "lifelink"],
      "triggers": [
        { "event": "when_attacks", "effect": { "kind": "add_plus_counters", "amount": 1, "target": "self" } }
      ]
    }
  ]
})");
	dir.write_file("decks.json", R"({
  "decks": [
    {
      "id": "starter_one",
      "name": "Starter One",
      "cards": [
        { "card_id": "dual_ug", "count": 2 },
        { "card_id": "striker", "count": 2 }
      ]
    }
  ]
})");

	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	CHECK(pack.max_support_slots == 3);

	const rules::CardDef* dual = world::find_card(pack, "dual_ug");
	REQUIRE(dual != nullptr);
	REQUIRE(dual->produces_colors.size() == 2);
	CHECK(dual->produces_colors[0] == rules::ManaColor::blue);
	CHECK(dual->produces_colors[1] == rules::ManaColor::green);
	CHECK(dual->enters_tapped);
	CHECK_FALSE(world::is_unlimited_land(*dual));

	const rules::CardDef* eq = world::find_card(pack, "eq_sword");
	REQUIRE(eq != nullptr);
	CHECK(eq->type == rules::CardType::artifact);
	CHECK(eq->is_equipment);
	CHECK(rules::format_mana_cost(eq->equip_cost) == "1");
	CHECK(eq->grants_power == 2);
	CHECK(eq->grants_toughness == 1);
	CHECK(eq->grants_keywords.has(rules::Keyword::trample));

	const rules::CardDef* aura = world::find_card(pack, "aura_glow");
	REQUIRE(aura != nullptr);
	CHECK(aura->type == rules::CardType::enchantment);
	CHECK(aura->is_aura);
	CHECK(aura->grants_power == 1);
	CHECK(aura->grants_toughness == 2);
	CHECK(aura->grants_keywords.has(rules::Keyword::lifelink));

	const rules::CardDef* banish = world::find_card(pack, "banish");
	REQUIRE(banish != nullptr);
	CHECK(banish->effects[0].kind == rules::EffectKind::exile_creature);
	CHECK(banish->effects[0].target == rules::EffectTarget::creature);

	const rules::CardDef* halt = world::find_card(pack, "halt");
	REQUIRE(halt != nullptr);
	CHECK(halt->effects[0].kind == rules::EffectKind::counter_spell);
	CHECK(halt->effects[0].target == rules::EffectTarget::default_target);

	const rules::CardDef* striker = world::find_card(pack, "striker");
	REQUIRE(striker != nullptr);
	CHECK(striker->keywords.has(rules::Keyword::reach));
	CHECK(striker->keywords.has(rules::Keyword::lifelink));
	REQUIRE(striker->triggers.size() == 1);
	CHECK(striker->triggers[0].event == rules::TriggerEvent::when_attacks);
	CHECK(striker->triggers[0].effects[0].target == rules::EffectTarget::self);

	// Unknown key rejected on card.
	TempPackDir bad_dir("v14_bad");
	write_base_v1_pack(bad_dir);
	bad_dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "Test Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2, "extra_v14": 1 }
  ]
})");
	CHECK_THROWS_AS(game::load_pack_from_directory(bad_dir.path().string()), std::runtime_error);
}

TEST_CASE("pack loader round-trips v2.0 fields and save v2->v3 migration")
{
	TempPackDir dir("v20_ok");
	write_base_v1_pack(dir);
	dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v20",
  "display_name": "Synthetic V2.0",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_one"],
  "audio": { "club_bgm": "c", "duel_bgm": "d", "boss_bgm": "b" },
  "art_sheets": { "card_art": "ca", "portraits": "p", "badges": "bg", "overworld": "ow" }
})");
	dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "", "type": "land", "produces": "W" },
    {
      "id": "unit_lord",
      "name": "Lord Unit",
      "cost": "1W",
      "type": "creature",
      "subtypes": ["knight"],
      "power": 2,
      "toughness": 2,
      "keywords": ["menace", "hexproof", "indestructible", "defender", "flash"],
      "static_buffs": [
        { "scope": "other_friendly_creatures", "subtype": "knight", "power_delta": 1, "toughness_delta": 1, "keywords": ["vigilance"] }
      ],
      "activated_abilities": [
        { "label": "+W", "tap": true, "effect": { "kind": "add_mana", "amount": 1, "mana_color": "W" } }
      ]
    },
    {
      "id": "opt_sp",
      "name": "Opt Spell",
      "cost": "1",
      "type": "instant",
      "effects": [
        { "kind": "scry", "amount": 2 },
        { "kind": "draw_cards", "amount": 1 }
      ]
    }
  ]
})");
	dir.write_file("decks.json", R"({
  "decks": [
    {
      "id": "starter_one",
      "name": "Starter One",
      "cards": [
        { "card_id": "land_w", "count": 2 },
        { "card_id": "unit_lord", "count": 2 }
      ]
    },
    {
      "id": "rematch_one",
      "name": "Rematch One",
      "cards": [
        { "card_id": "land_w", "count": 2 },
        { "card_id": "opt_sp", "count": 2 }
      ]
    }
  ]
})");
	dir.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "c1",
      "name": "Hall",
      "badge_name": "Crest",
      "npcs": [
        {
          "id": "lead1",
          "name": "Lead",
          "title": "Captain",
          "role": "leader",
          "deck_id": "starter_one",
          "rematch_deck_id": "rematch_one",
          "ai_tier": "master",
          "greeting": "Hi",
          "rematch_greeting": "Round two!",
          "reward_currency": 50
        }
      ]
    }
  ]
})");

	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	CHECK(pack.audio.boss_bgm == "b");
	CHECK(pack.art_sheets.overworld == "ow");
	const rules::CardDef* lord = world::find_card(pack, "unit_lord");
	REQUIRE(lord != nullptr);
	CHECK(lord->keywords.has(rules::Keyword::menace));
	CHECK(lord->keywords.has(rules::Keyword::indestructible));
	REQUIRE(lord->static_buffs.size() == 1);
	CHECK(lord->static_buffs[0].subtype == "knight");
	REQUIRE(lord->activated_abilities.size() == 1);
	CHECK(lord->activated_abilities[0].effects[0].mana_color == rules::ManaColor::white);
	CHECK(pack.clubs[0].npcs[0].rematch_deck_id == "rematch_one");
	CHECK(pack.clubs[0].npcs[0].ai_tier == rules::AiDifficulty::master);
	CHECK(pack.clubs[0].npcs[0].rematch_greeting == "Round two!");

	// v2 -> v3 save migration
	const std::string v2_json = R"({
  "schema_version": 2,
  "pack_id": "synth_v20",
  "selected_deck_id": "starter_one",
  "currency": 200,
  "wins": 5,
  "losses": 1,
  "draws": 0,
  "defeated_npc_ids": ["lead1"],
  "earned_badge_club_ids": ["c1"],
  "collection": { "unit_lord": 2 },
  "custom_decks": [],
  "active_deck_slot": 0,
  "pending_bonus_boosters": [],
  "champion_defeated": false,
  "sfx_volume": 0.7,
  "music_volume": 0.5,
  "muted": false
})";
	world::CampaignSave migrated = game::parse_campaign_save(v2_json, "legacy_v2.json");
	CHECK(migrated.schema_version == 2);
	world::sanitize_save(migrated, pack);
	CHECK(migrated.schema_version == world::current_save_schema_version);
	CHECK(migrated.display_filter == world::DisplayFilter::off);
	CHECK(migrated.ai_speed == world::AiSpeed::normal);
	CHECK(migrated.currency == 200);
	CHECK(migrated.wins == 5);
}

TEST_CASE("pack loader parses ward_cost, puzzles.json strictly, and discovers staged packs")
{
	SUBCASE("ward_cost and valid puzzles.json")
	{
		TempPackDir dir("v25_puzzles");
		write_base_v1_pack(dir);
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "Warded Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2, "ward_cost": 2 }
  ]
})");
		dir.write_file("puzzles.json", R"({
  "puzzles": [
    {
      "id": "pz_one",
      "title": "Ward Puzzle",
      "difficulty": "medium",
      "description": "Win this turn.",
      "hint": "Attack!",
      "reward_currency": 35,
      "turn_limit": 1,
      "starting_phase": "main_1",
      "opponent_ai_tier": "master",
      "player": {
        "life": 10,
        "hand": ["unit_w"],
        "battlefield": [
          { "card_id": "land_w", "tapped": false, "summoning_sick": false }
        ],
        "graveyard": [],
        "library": []
      },
      "opponent": {
        "life": 2,
        "battlefield": [
          { "card_id": "unit_w", "plus_one_counters": 1, "damage": 1 }
        ]
      }
    }
  ]
})");
		const world::PackData pack = game::load_pack_from_directory(dir.path().string());
		const rules::CardDef* u = world::find_card(pack, "unit_w");
		REQUIRE(u != nullptr);
		CHECK(u->ward_cost == 2);
		REQUIRE(pack.puzzles.size() == 1);
		CHECK(pack.puzzles[0].id == "pz_one");
		CHECK(pack.puzzles[0].difficulty == world::PuzzleDifficulty::medium);
		CHECK(pack.puzzles[0].reward_currency == 35);
		REQUIRE(pack.puzzles[0].opponent.battlefield.size() == 1);
		CHECK(pack.puzzles[0].opponent.battlefield[0].plus_one_counters == 1);
		CHECK(pack.puzzles[0].opponent.battlefield[0].damage == 1);
	}

	SUBCASE("negative ward_cost and unknown puzzle keys are rejected")
	{
		TempPackDir neg_dir("neg_ward");
		write_base_v1_pack(neg_dir);
		neg_dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "Bad Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2, "ward_cost": -1 }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(neg_dir.path().string()),
						std::runtime_error);

		TempPackDir bad_puz("bad_puz_key");
		write_base_v1_pack(bad_puz);
		bad_puz.write_file("puzzles.json", R"({
  "puzzles": [
    {
      "id": "pz_bad",
      "title": "Bad",
      "difficulty": "easy",
      "extra_field": 1,
      "player": { "life": 10 },
      "opponent": { "life": 10 }
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_puz.path().string()),
						std::runtime_error);

		TempPackDir bad_perm("bad_puz_perm");
		write_base_v1_pack(bad_perm);
		bad_perm.write_file("puzzles.json", R"({
  "puzzles": [
    {
      "id": "pz_bad_perm",
      "title": "Bad Perm",
      "difficulty": "easy",
      "player": {
        "life": 10,
        "battlefield": [ { "card_id": "land_w", "bogus": true } ]
      },
      "opponent": { "life": 10 }
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_perm.path().string()),
						std::runtime_error);
	}

	SUBCASE("discover_staged_packs finds valid packs sorted by id")
	{
		TempPackDir root("discover_root");
		root.write_file("packs/zeta/pack.json", R"({
  "schema_version": 1,
  "id": "zeta",
  "display_name": "Zeta Pack",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["s"]
})");
		root.write_file("packs/alpha/pack.json", R"({
  "schema_version": 1,
  "id": "alpha",
  "display_name": "Alpha Pack",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["s"]
})");
		root.write_file("packs/.hidden/pack.json", R"({
  "schema_version": 1,
  "id": "hidden",
  "display_name": "Hidden",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["s"]
})");
		root.write_file("packs/not_a_pack/readme.txt", "ignore me");

		const auto packs = game::discover_staged_packs(root.path().string(), "", false);
		REQUIRE(packs.size() == 2);
		CHECK(packs[0].id == "alpha");
		CHECK(packs[0].display_name == "Alpha Pack");
		CHECK(packs[1].id == "zeta");
		CHECK(packs[1].display_name == "Zeta Pack");
	}
}

TEST_CASE("All 46 demo decks complete headless veteran AI-vs-AI soak cleanly")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	REQUIRE(pack.decks.size() == 50);
	const rules::CardCatalog catalog(pack.cards);

	auto count_non_token_cards = [&catalog](const rules::MatchState& m) -> int
	{
		int total = 0;
		for (int p = 0; p < 2; ++p)
		{
			const auto& ps = m.players[static_cast<std::size_t>(p)];
			for (const auto& cid : ps.library)
			{
				const auto* def = catalog.find(cid);
				if (def != nullptr && !def->is_token)
					++total;
			}
			for (const auto& cid : ps.hand)
			{
				const auto* def = catalog.find(cid);
				if (def != nullptr && !def->is_token)
					++total;
			}
			for (const auto& cid : ps.graveyard)
			{
				const auto* def = catalog.find(cid);
				if (def != nullptr && !def->is_token)
					++total;
			}
			for (const auto& cid : ps.exile)
			{
				const auto* def = catalog.find(cid);
				if (def != nullptr && !def->is_token)
					++total;
			}
		}
		for (const auto& perm : m.battlefield)
		{
			const auto* def = catalog.find(perm.card_id);
			if (def != nullptr && !def->is_token)
				++total;
		}
		for (const auto& item : m.stack)
		{
			if (item.kind == rules::StackItemKind::spell)
			{
				const auto* def = catalog.find(item.card_id);
				if (def != nullptr && !def->is_token)
					++total;
			}
		}
		auto count_deferred = [&catalog, &total](const auto* choice)
		{
			if (choice != nullptr && choice->defer_spell_move &&
				!choice->deferred_spell_card_id.empty())
			{
				const auto* def = catalog.find(choice->deferred_spell_card_id);
				if (def != nullptr && !def->is_token)
					++total;
			}
		};
		if (const rules::PendingScry* scry = m.pending_scry(); scry != nullptr)
		{
			for (const auto& cid : scry->cards)
			{
				const auto* def = catalog.find(cid);
				if (def != nullptr && !def->is_token)
					++total;
			}
			count_deferred(scry);
		}
		else if (const rules::PendingDiscard* disc = m.pending_discard(); disc != nullptr)
		{
			count_deferred(disc);
		}
		else if (const rules::PendingSacrifice* sac = m.pending_sacrifice(); sac != nullptr)
		{
			count_deferred(sac);
		}
		else if (const rules::PendingLandFetch* fetch = m.pending_land_fetch(); fetch != nullptr)
		{
			count_deferred(fetch);
		}
		return total;
	};

	for (std::size_t i = 0; i < pack.decks.size(); ++i)
	{
		const std::size_t j = (i + 1) % pack.decks.size();
		const auto d0 = world::expand_deck(pack.decks[i]);
		const auto d1 = world::expand_deck(pack.decks[j]);
		const int expected_total = static_cast<int>(d0.size() + d1.size());
		rules::MatchState match = rules::create_match_with_mulligan(
			d0, d1, 10000ULL + static_cast<std::uint64_t>(i * 97), static_cast<int>(i % 2),
			pack.max_creature_slots, pack.max_support_slots);

		int steps = 0;
		constexpr int max_steps = 4000;
		while (!rules::match_over(match) && steps < max_steps)
		{
			const int actor = pending_actor(match);
			REQUIRE(rules::step_ai(match, catalog, actor, nullptr, rules::AiDifficulty::veteran));
			CHECK(count_non_token_cards(match) == expected_total);
			++steps;
		}
		INFO("Deck pair " << pack.decks[i].id << " vs " << pack.decks[j].id);
		CHECK(rules::match_over(match));
		CHECK(steps < max_steps);
	}
}

TEST_CASE("demo pack covers all v2.5, v3.0, M10, and v4.0 showcase mechanics and all 32 puzzles "
		  "solve against master AI")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const rules::CardCatalog catalog(pack.cards);

	// 1) Verify every v2.5 trigger, keyword, ward_cost, and effect appears in demo pack.
	rules::KeywordFlags kw_seen;
	bool has_ward = false;
	bool has_combat_dmg_trig = false;
	bool has_upkeep_trig = false;
	bool has_end_step_trig = false;
	bool has_cast_noncreature_trig = false;
	bool has_gains_life_trig = false;
	bool has_any_dies_trig = false;
	bool has_fight_spell = false;
	bool has_fight_creature = false;
	bool has_edict = false;
	bool has_drain = false;
	bool has_fetch = false;

	for (const rules::CardDef& card : pack.cards)
	{
		kw_seen.bits |= card.keywords.bits;
		kw_seen.bits |= card.grants_keywords.bits;
		if (card.ward_cost > 0)
			has_ward = true;

		if ((card.type == rules::CardType::instant || card.type == rules::CardType::sorcery) &&
			!card.effects.empty() && card.effects[0].kind == rules::EffectKind::fight)
		{
			has_fight_spell = true;
		}
		if (!card.effects.empty() && card.effects[0].kind == rules::EffectKind::opponent_sacrifices)
			has_edict = true;
		if (!card.effects.empty() && card.effects[0].kind == rules::EffectKind::drain_life)
			has_drain = true;
		if (!card.effects.empty() && card.effects[0].kind == rules::EffectKind::fetch_basic_land)
			has_fetch = true;

		for (const rules::TriggerDef& trig : card.triggers)
		{
			switch (trig.event)
			{
			case rules::TriggerEvent::when_deals_combat_damage:
				has_combat_dmg_trig = true;
				break;
			case rules::TriggerEvent::at_upkeep:
				has_upkeep_trig = true;
				break;
			case rules::TriggerEvent::at_end_step:
				has_end_step_trig = true;
				break;
			case rules::TriggerEvent::when_cast_noncreature:
				has_cast_noncreature_trig = true;
				break;
			case rules::TriggerEvent::when_gains_life:
				has_gains_life_trig = true;
				break;
			case rules::TriggerEvent::when_any_creature_dies:
				has_any_dies_trig = true;
				break;
			default:
				break;
			}
			if (card.type == rules::CardType::creature && !trig.effects.empty() &&
				trig.effects[0].kind == rules::EffectKind::fight)
			{
				has_fight_creature = true;
			}
			if (!trig.effects.empty() && trig.effects[0].kind == rules::EffectKind::drain_life)
				has_drain = true;
			if (!trig.effects.empty() &&
				trig.effects[0].kind == rules::EffectKind::fetch_basic_land)
				has_fetch = true;
		}
	}

	CHECK(kw_seen.has(rules::Keyword::double_strike));
	CHECK(kw_seen.has(rules::Keyword::prowess));
	CHECK(kw_seen.has(rules::Keyword::cant_attack));
	CHECK(kw_seen.has(rules::Keyword::cant_block));
	CHECK(has_ward);
	CHECK(has_combat_dmg_trig);
	CHECK(has_upkeep_trig);
	CHECK(has_end_step_trig);
	CHECK(has_cast_noncreature_trig);
	CHECK(has_gains_life_trig);
	CHECK(has_any_dies_trig);
	CHECK(has_fight_spell);
	CHECK(has_fight_creature);
	CHECK(has_edict);
	CHECK(has_drain);
	CHECK(has_fetch);

	// 2) Verify all 32 demo puzzles (10 easy, 11 medium, 11 hard, incl. 3 survive puzzles) with
	// progressive hints and par_actions.
	REQUIRE(pack.puzzles.size() == 35);
	int easy_count = 0;
	int medium_count = 0;
	int hard_count = 0;
	int survive_count = 0;
	for (const world::PuzzleDef& p : pack.puzzles)
	{
		if (p.difficulty == world::PuzzleDifficulty::easy)
			++easy_count;
		else if (p.difficulty == world::PuzzleDifficulty::medium)
			++medium_count;
		else if (p.difficulty == world::PuzzleDifficulty::hard)
			++hard_count;
		if (p.goal == rules::PuzzleGoal::survive)
			++survive_count;
		CHECK(p.opponent_ai_tier == rules::AiDifficulty::master);
		CHECK(p.reward_currency >= 0);
		CHECK(p.turn_limit >= 1);
		CHECK(p.turn_limit <= 3);
		CHECK_FALSE(p.description.empty());
		CHECK_FALSE(p.hint.empty());
		CHECK_FALSE(p.hints.empty());
		CHECK(p.par_actions >= 1);
	}
	CHECK(easy_count == 10);
	CHECK(medium_count == 14);
	CHECK(hard_count == 11);
	CHECK(survive_count == 3);

	// Helper lambdas for replaying exact legal human moves vs master AI.
	auto find_hand_idx = [](const rules::MatchState& m, int player,
							std::string_view card_id) -> std::size_t
	{
		const auto& hand = m.players[static_cast<std::size_t>(player)].hand;
		for (std::size_t i = 0; i < hand.size(); ++i)
		{
			if (hand[i] == card_id)
				return i;
		}
		FAIL("Card not found in hand: " << card_id);
		return 0;
	};

	auto find_perm_id = [](const rules::MatchState& m, int controller,
						   std::string_view card_id) -> int
	{
		for (const auto& perm : m.battlefield)
		{
			if (perm.controller == controller && perm.card_id == card_id)
			{
				return perm.instance_id;
			}
		}
		FAIL("Permanent not found on battlefield: " << card_id);
		return -1;
	};

	auto drain_opponent_ai = [&catalog](rules::MatchState& m, rules::AiDifficulty tier)
	{
		int guard = 0;
		while (!rules::match_over(m) && guard < 200)
		{
			if (rules::needs_scry_choice(m))
			{
				if (m.pending_scry()->player == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				break;
			}
			if (rules::needs_forced_discard(m))
			{
				if (m.pending_discard()->player == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				break;
			}
			if (rules::needs_forced_sacrifice(m))
			{
				if (m.pending_sacrifice()->player == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				break;
			}
			if (rules::needs_land_fetch(m))
			{
				if (m.pending_land_fetch()->player == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				break;
			}
			if (rules::needs_trigger_target(m))
			{
				if (m.pending_triggers.front().controller == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				break;
			}
			if (rules::needs_blocker_declaration(m))
			{
				if (1 - m.active_player == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				break;
			}
			if (rules::needs_attacker_declaration(m))
			{
				if (m.active_player == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				break;
			}
			if (m.priority_player == 1)
			{
				REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
				++guard;
				continue;
			}
			break;
		}
		REQUIRE(guard < 200);
	};

	int actions_taken = 0;
	const rules::MatchState* tracked_puzzle_match = nullptr;
	auto record_action = [&](const rules::MatchState& m)
	{
		if (&m == tracked_puzzle_match)
		{
			++actions_taken;
		}
	};

	auto resolve_stack = [&](rules::MatchState& m, rules::AiDifficulty tier,
							 rules::Target default_player_trigger_target = {})
	{
		int guard = 0;
		while (!rules::match_over(m) &&
			   (!m.stack.empty() || rules::needs_trigger_target(m) ||
				rules::needs_forced_sacrifice(m) || rules::needs_forced_discard(m) ||
				rules::needs_scry_choice(m) || rules::needs_land_fetch(m)) &&
			   guard < 200)
		{
			drain_opponent_ai(m, tier);
			if (rules::match_over(m))
				break;
			if (rules::needs_trigger_target(m) && m.pending_triggers.front().controller == 0)
			{
				if (default_player_trigger_target.kind != rules::TargetKind::none)
				{
					REQUIRE(
						rules::choose_trigger_target(m, catalog, 0, default_player_trigger_target));
					record_action(m);
					++guard;
					continue;
				}
				FAIL("Unexpected player trigger target choice in resolve_stack");
			}
			if (rules::needs_scry_choice(m) && m.pending_scry()->player == 0)
			{
				REQUIRE(rules::resolve_scry_choice(m, catalog, 0, false));
				record_action(m);
			}
			else if (rules::needs_land_fetch(m) && m.pending_land_fetch()->player == 0)
			{
				REQUIRE(rules::resolve_land_fetch(
					m, catalog, 0, m.pending_land_fetch()->available_colors.front()));
				// Matches DuelState::handle_land_fetch_tap(), which calls
				// record_puzzle_action_snapshot() after resolve_land_fetch().
				// Note: pz_hard_fetch_prowess and pz_hard_landfall_cascade only
				// hold one basic land (demo_plains) in player.library, so
				// rules/match_effects.cpp auto-fetches it without opening a
				// PendingLandFetch prompt.
				record_action(m);
			}
			else if (!m.stack.empty() && m.priority_player == 0)
			{
				REQUIRE(rules::pass_priority(m, catalog, 0));
			}
			++guard;
		}
		REQUIRE(guard < 200);
	};

	auto pass_to_phase =
		[&](rules::MatchState& m, rules::Phase target_phase, rules::AiDifficulty tier)
	{
		int guard = 0;
		while (!rules::match_over(m) && m.phase != target_phase && guard < 200)
		{
			drain_opponent_ai(m, tier);
			if (rules::match_over(m) || m.phase == target_phase)
				break;
			REQUIRE(m.priority_player == 0);
			REQUIRE(rules::pass_priority(m, catalog, 0));
			++guard;
		}
		REQUIRE(guard < 200);
	};

	auto attack_with_all = [&](rules::MatchState& m, rules::AiDifficulty tier)
	{
		pass_to_phase(m, rules::Phase::combat_attackers, tier);
		if (rules::match_over(m))
			return;
		std::vector<int> attackers;
		for (const auto& perm : m.battlefield)
		{
			if (rules::can_attack(m, perm, catalog))
			{
				attackers.push_back(perm.instance_id);
			}
		}
		REQUIRE_FALSE(attackers.empty());
		REQUIRE(rules::declare_attackers(m, catalog, 0, attackers));
		record_action(m);
		drain_opponent_ai(m, tier);
	};

	auto cast_and_resolve = [&](rules::MatchState& m, std::string_view card_id,
								rules::Target primary, rules::Target secondary,
								rules::AiDifficulty tier,
								rules::Target default_player_trigger_target = {})
	{
		drain_opponent_ai(m, tier);
		INFO("Casting " << card_id << " phase=" << rules::to_string(m.phase)
						<< " prio=" << m.priority_player << " stack=" << m.stack.size() << " trig="
						<< m.pending_triggers.size() << " fetch=" << rules::needs_land_fetch(m)
						<< " scry=" << rules::needs_scry_choice(m));
		const std::size_t idx = find_hand_idx(m, 0, card_id);
		REQUIRE(rules::can_cast_card(m, catalog, 0, idx));
		REQUIRE(rules::cast_spell(m, catalog, 0, idx, primary, secondary));
		record_action(m);
		resolve_stack(m, tier, default_player_trigger_target);
	};

	auto finish_combat_and_settle = [&](rules::MatchState& m, rules::AiDifficulty tier)
	{
		int guard = 0;
		while (!rules::match_over(m) &&
			   (m.phase == rules::Phase::combat_attackers ||
				m.phase == rules::Phase::combat_blockers ||
				m.phase == rules::Phase::combat_first_strike_damage ||
				m.phase == rules::Phase::combat_damage) &&
			   guard < 200)
		{
			drain_opponent_ai(m, tier);
			if (rules::match_over(m))
				break;
			if (m.priority_player == 0)
			{
				REQUIRE(rules::pass_priority(m, catalog, 0));
			}
			++guard;
		}
		REQUIRE(guard < 200);
	};

	int solved_count = 0;
	for (const world::PuzzleDef& p : pack.puzzles)
	{
		INFO("Puzzle: " << p.id << " (" << p.title << ")");
		rules::MatchState m = rules::create_puzzle_match(world::to_rules_puzzle_spec(p));
		actions_taken = 0;
		tracked_puzzle_match = &m;
		const rules::AiDifficulty tier = p.opponent_ai_tier;

		if (p.id == "pz_easy_double_strike")
		{
			const int duelist = find_perm_id(m, 0, "demo_sun_duelist");
			cast_and_resolve(m, "demo_rally_guard", {rules::TargetKind::permanent, duelist}, {},
							 tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_easy_pacify_lane")
		{
			const int golem = find_perm_id(m, 1, "demo_iron_golem");
			cast_and_resolve(m, "demo_pacify_shackles", {rules::TargetKind::permanent, golem}, {},
							 tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_easy_drain_finish")
		{
			cast_and_resolve(m, "demo_siphon_touch", {}, {}, tier);
		}
		else if (p.id == "pz_easy_edict_break")
		{
			cast_and_resolve(m, "demo_dusk_edict", {}, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_med_prowess_rush")
		{
			const int scholar = find_perm_id(m, 0, "demo_spark_scholar");
			const rules::Target face{rules::TargetKind::player, 1};
			cast_and_resolve(m, "demo_cinder_bolt", face, {}, tier, face);
			cast_and_resolve(m, "demo_rally_guard", {rules::TargetKind::permanent, scholar}, {},
							 tier, face);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_med_fight_break")
		{
			const int viper = find_perm_id(m, 0, "demo_thorn_viper");
			const int behemoth = find_perm_id(m, 1, "demo_elder_behemoth");
			cast_and_resolve(m, "demo_grove_ambush", {rules::TargetKind::permanent, viper},
							 {rules::TargetKind::permanent, behemoth}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_med_death_drain")
		{
			cast_and_resolve(m, "demo_dawn_wrath", {}, {}, tier);
		}
		else if (p.id == "pz_med_ward_tax")
		{
			const int reaper = find_perm_id(m, 1, "demo_vault_reaper");
			cast_and_resolve(m, "demo_shadow_sever", {rules::TargetKind::permanent, reaper}, {},
							 tier);
			cast_and_resolve(m, "demo_cinder_bolt", {rules::TargetKind::player, 1}, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_hard_fight_trigger")
		{
			const int ward_guard = find_perm_id(m, 1, "demo_ward_guard");
			const int charger = find_perm_id(m, 0, "demo_moss_charger");
			const std::size_t hunter_idx = find_hand_idx(m, 0, "demo_briar_hunter");
			REQUIRE(rules::can_cast_card(m, catalog, 0, hunter_idx));
			REQUIRE(rules::cast_spell(m, catalog, 0, hunter_idx));
			record_action(m);
			// Resolve hunter onto battlefield, then choose Ward Guard for its ETB fight trigger.
			int guard = 0;
			while (!rules::needs_trigger_target(m) && !rules::match_over(m) && guard < 100)
			{
				drain_opponent_ai(m, tier);
				if (rules::needs_trigger_target(m))
					break;
				REQUIRE(rules::pass_priority(m, catalog, 0));
				++guard;
			}
			REQUIRE(rules::needs_trigger_target(m));
			REQUIRE(rules::choose_trigger_target(m, catalog, 0,
												 {rules::TargetKind::permanent, ward_guard}));
			record_action(m);
			resolve_stack(m, tier);
			cast_and_resolve(m, "demo_briar_surge", {rules::TargetKind::permanent, charger}, {},
							 tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_hard_lifegain_chain")
		{
			const int wall = find_perm_id(m, 1, "demo_bastion_wall");
			const int duelist = find_perm_id(m, 0, "demo_sun_duelist");
			cast_and_resolve(m, "demo_sun_mending", {}, {}, tier);
			cast_and_resolve(m, "demo_pacify_shackles", {rules::TargetKind::permanent, wall}, {},
							 tier);
			cast_and_resolve(m, "demo_rally_guard", {rules::TargetKind::permanent, duelist}, {},
							 tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_hard_fetch_prowess")
		{
			CHECK(find_perm_id(m, 0, "demo_cinderfall_scout") >= 0);
			const rules::Target face{rules::TargetKind::player, 1};
			cast_and_resolve(m, "demo_wild_compass", {}, {}, tier, face);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
			REQUIRE(m.phase == rules::Phase::main_2);
			cast_and_resolve(m, "demo_cinder_bolt", face, {}, tier, face);
		}
		else if (p.id == "pz_hard_endstep_drain")
		{
			cast_and_resolve(m, "demo_dusk_edict", {}, {}, tier);
			cast_and_resolve(m, "demo_cinder_bolt", {rules::TargetKind::player, 1}, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
			// Pass through Main 2 into End Step so Vault Reaper drains the last 2 life.
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number <= p.turn_limit && guard < 100)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m))
					break;
				REQUIRE(rules::pass_priority(m, catalog, 0));
				++guard;
			}
			REQUIRE(guard < 100);
		}
		else if (p.id == "pz_easy_modal_choice")
		{
			const int wall = find_perm_id(m, 1, "demo_bastion_wall");
			const std::size_t idx = find_hand_idx(m, 0, "demo_dawn_decree");
			REQUIRE(rules::can_cast_card(m, catalog, 0, idx));
			rules::CastOptions opts;
			opts.chosen_mode = 2; // Tap Threat
			opts.target = {rules::TargetKind::permanent, wall};
			REQUIRE(rules::cast_spell(m, catalog, 0, idx, opts));
			record_action(m);
			resolve_stack(m, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_easy_flashback_finish")
		{
			const rules::Target face{rules::TargetKind::player, 1};
			cast_and_resolve(m, "demo_cinder_bolt", face, {}, tier);
			REQUIRE_FALSE(m.players[0].graveyard.empty());
			std::size_t gy_idx = 0;
			bool found = false;
			for (std::size_t i = 0; i < m.players[0].graveyard.size(); ++i)
			{
				if (m.players[0].graveyard[i] == "demo_ember_reprise")
				{
					gy_idx = i;
					found = true;
					break;
				}
			}
			REQUIRE(found);
			REQUIRE(rules::can_cast_flashback(m, catalog, 0, gy_idx));
			rules::CastOptions opts;
			opts.target = face;
			REQUIRE(rules::cast_flashback(m, catalog, 0, gy_idx, opts));
			record_action(m);
			resolve_stack(m, tier);
			// Flashback invariant: card must be exiled, not left in graveyard.
			CHECK(std::find(m.players[0].exile.begin(), m.players[0].exile.end(),
							"demo_ember_reprise") != m.players[0].exile.end());
		}
		else if (p.id == "pz_med_cycle_lethal")
		{
			const std::size_t cyc_idx = find_hand_idx(m, 0, "demo_spark_cyclist");
			REQUIRE(rules::can_cycle_card(m, catalog, 0, cyc_idx));
			REQUIRE(rules::cycle_card(m, catalog, 0, cyc_idx));
			record_action(m);
			cast_and_resolve(m, "demo_cinder_bolt", {rules::TargetKind::player, 1}, {}, tier);
		}
		else if (p.id == "pz_med_x_burn")
		{
			const rules::Target face{rules::TargetKind::player, 1};
			cast_and_resolve(m, "demo_cinder_bolt", face, {}, tier, face);
			const std::size_t burst_idx = find_hand_idx(m, 0, "demo_cinder_burst");
			REQUIRE(rules::can_cast_card(m, catalog, 0, burst_idx));
			REQUIRE(rules::max_affordable_x(m, catalog, 0, burst_idx, face) == 3);
			rules::CastOptions opts;
			opts.chosen_x = 3;
			opts.target = face;
			REQUIRE(rules::cast_spell(m, catalog, 0, burst_idx, opts));
			record_action(m);
			resolve_stack(m, tier, face);
		}
		else if (p.id == "pz_hard_sacrifice_chain")
		{
			const int imp = find_perm_id(m, 0, "demo_ash_imp");
			const rules::Target face{rules::TargetKind::player, 1};
			const std::size_t bargain_idx = find_hand_idx(m, 0, "demo_dusk_bargain");
			REQUIRE(rules::can_cast_card(m, catalog, 0, bargain_idx));
			rules::CastOptions b_opts;
			b_opts.additional_cost_perm_id = imp;
			REQUIRE(rules::cast_spell(m, catalog, 0, bargain_idx, b_opts));
			record_action(m);
			resolve_stack(m, tier, face);
			const std::size_t gamble_idx = find_hand_idx(m, 0, "demo_wild_gamble");
			REQUIRE(rules::can_cast_card(m, catalog, 0, gamble_idx));
			const std::size_t disc_idx = (gamble_idx == 0) ? 1 : 0;
			rules::CastOptions g_opts;
			g_opts.target = face;
			g_opts.additional_cost_hand_index = disc_idx;
			REQUIRE(rules::cast_spell(m, catalog, 0, gamble_idx, g_opts));
			record_action(m);
			resolve_stack(m, tier, face);
		}
		else if (p.id == "pz_hard_saga_finish")
		{
			cast_and_resolve(m, "demo_ledger_of_ash", {}, {}, tier);
			// Pass Turn 1 without attacking so Grove Stag stays safe against Iron Golem.
			pass_to_phase(m, rules::Phase::combat_attackers, tier);
			REQUIRE(rules::declare_attackers(m, catalog, 0, {}));
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number < 3 && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m) || m.turn_number >= 3)
					break;
				if (rules::needs_blocker_declaration(m))
				{
					REQUIRE(rules::declare_blockers(m, catalog, 0, {}));
					++guard;
					continue;
				}
				if (m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(guard < 200);
			REQUIRE(m.turn_number == 3);
			// Advance to Main 1 so Chapter II resolves and sacrifices Iron Golem.
			pass_to_phase(m, rules::Phase::main_1, tier);
			resolve_stack(m, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_easy_equip_swap")
		{
			const int guard_id = find_perm_id(m, 0, "demo_ward_guard");
			const int blade_id = find_perm_id(m, 0, "demo_iron_blade");
			const int cloak_id = find_perm_id(m, 0, "demo_wind_cloak");
			REQUIRE(rules::can_activate_equip(m, catalog, 0, blade_id, guard_id));
			REQUIRE(rules::activate_equip(m, catalog, 0, blade_id, guard_id));
			record_action(m);
			resolve_stack(m, tier);
			REQUIRE(rules::can_activate_equip(m, catalog, 0, cloak_id, guard_id));
			REQUIRE(rules::activate_equip(m, catalog, 0, cloak_id, guard_id));
			record_action(m);
			resolve_stack(m, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_easy_damaged_counters")
		{
			const int opp_guard = find_perm_id(m, 1, "demo_ward_guard");
			const int stag = find_perm_id(m, 0, "demo_grove_stag");
			cast_and_resolve(m, "demo_cinder_bolt", {rules::TargetKind::permanent, opp_guard}, {},
							 tier);
			cast_and_resolve(m, "demo_briar_surge", {rules::TargetKind::permanent, stag}, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_med_anthem_math")
		{
			cast_and_resolve(m, "demo_radiant_anthem", {}, {}, tier);
			cast_and_resolve(m, "demo_banner_knight", {}, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_med_scry_mill_lethal")
		{
			const std::size_t opt_idx = find_hand_idx(m, 0, "demo_aether_opt");
			REQUIRE(rules::can_cast_card(m, catalog, 0, opt_idx));
			REQUIRE(rules::cast_spell(m, catalog, 0, opt_idx));
			record_action(m);
			int guard = 0;
			while (!rules::needs_scry_choice(m) && !rules::match_over(m) && guard < 100)
			{
				drain_opponent_ai(m, tier);
				if (rules::needs_scry_choice(m))
					break;
				if (!m.stack.empty() && m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(rules::needs_scry_choice(m));
			// Scry Island to bottom (true), keep Tome Erosion on top (false).
			bool kept_mill = false;
			while (rules::needs_scry_choice(m) && m.pending_scry()->player == 0)
			{
				const bool is_mill = (!m.pending_scry()->cards.empty() &&
									  m.pending_scry()->cards.back() == "demo_chronicle_mill");
				if (is_mill)
					kept_mill = true;
				REQUIRE(rules::resolve_scry_choice(m, catalog, 0, !is_mill));
				record_action(m);
			}
			REQUIRE(kept_mill);
			resolve_stack(m, tier);
			cast_and_resolve(m, "demo_chronicle_mill", {}, {}, tier);
			cast_and_resolve(m, "demo_chronicle_mill", {}, {}, tier);
			CHECK(m.players[1].library.empty());
			// Pass turn so opponent loses attempting to draw on Turn 2.
			guard = 0;
			while (!rules::match_over(m) && m.turn_number <= p.turn_limit && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m))
					break;
				if (rules::needs_attacker_declaration(m) && m.active_player == 0)
				{
					REQUIRE(rules::declare_attackers(m, catalog, 0, {}));
					++guard;
					continue;
				}
				if (m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(guard < 200);
		}
		else if (p.id == "pz_med_support_tempo")
		{
			const int anthem = find_perm_id(m, 1, "demo_radiant_anthem");
			const int opp_guard = find_perm_id(m, 1, "demo_ward_guard");
			cast_and_resolve(m, "demo_slag_crush", {rules::TargetKind::permanent, anthem}, {},
							 tier);
			cast_and_resolve(m, "demo_gale_return", {rules::TargetKind::permanent, opp_guard}, {},
							 tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_hard_graveyard_reclaim")
		{
			int banish_gy_id = -1;
			for (std::size_t i = 0; i < m.players[0].graveyard.size(); ++i)
			{
				if (m.players[0].graveyard[i] == "demo_banish_light")
				{
					banish_gy_id = (i < m.players[0].graveyard_ids.size())
									   ? m.players[0].graveyard_ids[i]
									   : static_cast<int>(i);
					break;
				}
			}
			REQUIRE(banish_gy_id >= 0);
			cast_and_resolve(m, "demo_dusk_reclaim",
							 {rules::TargetKind::graveyard_card, banish_gy_id}, {}, tier);
			const int golem = find_perm_id(m, 1, "demo_iron_golem");
			cast_and_resolve(m, "demo_banish_light", {rules::TargetKind::permanent, golem}, {},
							 tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_hard_counter_combat")
		{
			REQUIRE(m.phase == rules::Phase::combat_attackers);
			std::vector<int> attackers;
			for (const auto& perm : m.battlefield)
			{
				if (rules::can_attack(m, perm, catalog))
				{
					attackers.push_back(perm.instance_id);
				}
			}
			REQUIRE(attackers.size() == 2);
			REQUIRE(rules::declare_attackers(m, catalog, 0, attackers));
			record_action(m);
			int guard = 0;
			bool countered = false;
			while (!rules::match_over(m) && guard < 200)
			{
				if (rules::needs_blocker_declaration(m))
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				if (m.priority_player == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				if (!countered && !m.stack.empty() && m.stack.back().controller == 1 &&
					m.stack.back().kind == rules::StackItemKind::spell)
				{
					const int spell_id = m.stack.back().stack_id;
					const std::size_t halt_idx = find_hand_idx(m, 0, "demo_arcane_halt");
					REQUIRE(rules::can_cast_card(m, catalog, 0, halt_idx));
					REQUIRE(
						rules::cast_spell(m, catalog, 0, halt_idx,
										  rules::Target{rules::TargetKind::stack_item, spell_id}));
					record_action(m);
					countered = true;
					++guard;
					continue;
				}
				if (m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(guard < 200);
			CHECK(countered);
		}
		else if (p.id == "pz_hard_main2_flashback")
		{
			REQUIRE(m.phase == rules::Phase::main_2);
			const std::size_t cyc_idx = find_hand_idx(m, 0, "demo_spark_cyclist");
			REQUIRE(rules::can_cycle_card(m, catalog, 0, cyc_idx));
			REQUIRE(rules::cycle_card(m, catalog, 0, cyc_idx));
			record_action(m);
			const rules::Target face{rules::TargetKind::player, 1};
			const std::size_t bolt_idx = find_hand_idx(m, 0, "demo_cinder_bolt");
			REQUIRE(rules::can_cast_card(m, catalog, 0, bolt_idx));
			REQUIRE(rules::cast_spell(m, catalog, 0, bolt_idx, face));
			record_action(m);
			bool countered = false;
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number < 3 && guard < 200)
			{
				if (rules::needs_attacker_declaration(m) && m.active_player == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				if (rules::needs_blocker_declaration(m))
				{
					REQUIRE(rules::declare_blockers(m, catalog, 0, {}));
					++guard;
					continue;
				}
				if (m.priority_player == 1)
				{
					REQUIRE(rules::step_ai(m, catalog, 1, nullptr, tier));
					++guard;
					continue;
				}
				if (!countered && !m.stack.empty() && m.stack.back().controller == 1 &&
					m.stack.back().kind == rules::StackItemKind::spell)
				{
					const int spell_id = m.stack.back().stack_id;
					const std::size_t choice_idx = find_hand_idx(m, 0, "demo_tide_choice");
					REQUIRE(rules::can_cast_card(m, catalog, 0, choice_idx));
					rules::CastOptions opts;
					opts.chosen_mode = 2; // Counter spell
					opts.target = {rules::TargetKind::stack_item, spell_id};
					REQUIRE(rules::cast_spell(m, catalog, 0, choice_idx, opts));
					record_action(m);
					countered = true;
					++guard;
					continue;
				}
				if (m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(guard < 200);
			REQUIRE(m.turn_number == 3);
			CHECK(countered);
			CHECK(m.players[1].life == 2);
			pass_to_phase(m, rules::Phase::main_1, tier);
			std::size_t gy_idx = 0;
			bool found = false;
			for (std::size_t i = 0; i < m.players[0].graveyard.size(); ++i)
			{
				if (m.players[0].graveyard[i] == "demo_ember_reprise")
				{
					gy_idx = i;
					found = true;
					break;
				}
			}
			REQUIRE(found);
			REQUIRE(rules::can_cast_flashback(m, catalog, 0, gy_idx));
			rules::CastOptions fb_opts;
			fb_opts.target = face;
			REQUIRE(rules::cast_flashback(m, catalog, 0, gy_idx, fb_opts));
			record_action(m);
			resolve_stack(m, tier);
		}
		else if (p.id == "pz_easy_blockers_tempo")
		{
			REQUIRE(m.phase == rules::Phase::main_2);
			const rules::Target face{rules::TargetKind::player, 1};
			cast_and_resolve(m, "demo_cinder_bolt", face, {}, tier);
			const int golem = find_perm_id(m, 1, "demo_iron_golem");
			cast_and_resolve(m, "demo_pacify_shackles", {rules::TargetKind::permanent, golem}, {},
							 tier);
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number < 3 && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m) || m.turn_number >= 3)
					break;
				if (rules::needs_blocker_declaration(m))
				{
					REQUIRE(rules::declare_blockers(m, catalog, 0, {}));
					++guard;
					continue;
				}
				if (m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(guard < 200);
			REQUIRE(m.turn_number == 3);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_med_upkeep_ally")
		{
			const rules::Target face{rules::TargetKind::player, 1};
			cast_and_resolve(m, "demo_muster_banner", {}, {}, tier, face);
			const int herald_id = find_perm_id(m, 0, "demo_grove_herald");
			bool grew_herald = false;
			for (const auto& perm : m.battlefield)
			{
				if (perm.instance_id == herald_id && perm.plus_one_counters >= 1)
				{
					grew_herald = true;
					break;
				}
			}
			CHECK(grew_herald);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number < 3 && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m) || m.turn_number >= 3)
					break;
				if (rules::needs_blocker_declaration(m))
				{
					REQUIRE(rules::declare_blockers(m, catalog, 0, {}));
					++guard;
					continue;
				}
				if (m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(guard < 200);
			REQUIRE(m.turn_number == 3);
			// Resolve Cinder Warden's upkeep trigger at face, then swing wide for lethal.
			resolve_stack(m, tier, face);
			pass_to_phase(m, rules::Phase::main_1, tier);
			resolve_stack(m, tier, face);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_hard_landfall_cascade")
		{
			const rules::Target face{rules::TargetKind::player, 1};
			const std::size_t land_idx = find_hand_idx(m, 0, "demo_mountain");
			const rules::CardDef* mountain_def = world::find_card(pack, "demo_mountain");
			REQUIRE(mountain_def != nullptr);
			REQUIRE(rules::can_play_land(m, catalog, 0, land_idx));
			REQUIRE(rules::play_land(m, catalog, 0, land_idx, *mountain_def));
			record_action(m);
			resolve_stack(m, tier, face);
			cast_and_resolve(m, "demo_wild_compass", {}, {}, tier, face);
			cast_and_resolve(m, "demo_cinder_bolt", face, {}, tier, face);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_survive_stack_bolt")
		{
			REQUIRE(p.goal == rules::PuzzleGoal::survive);
			REQUIRE(p.starting_active_player == 1);
			REQUIRE(m.stack.size() == 1);
			REQUIRE(p.player.exile == std::vector<std::string>{"demo_sun_mending"});

			// Negative check: failing to respond to Cinder Bolt on the stack is lethal.
			rules::MatchState pass_m =
				rules::create_puzzle_match(world::to_rules_puzzle_spec(p), catalog);
			int neg_guard = 0;
			while (!rules::match_over(pass_m) && pass_m.turn_number <= p.turn_limit &&
				   neg_guard < 100)
			{
				drain_opponent_ai(pass_m, tier);
				if (rules::match_over(pass_m) || pass_m.turn_number > p.turn_limit)
					break;
				if (rules::needs_blocker_declaration(pass_m))
				{
					REQUIRE(rules::declare_blockers(pass_m, catalog, 0, {}));
				}
				else if (pass_m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(pass_m, catalog, 0));
				}
				++neg_guard;
			}
			CHECK(rules::match_over(pass_m));
			CHECK(pass_m.winner == 1);

			// Positive solution: respond with Sunward Buckler targeting Ward Guard.
			drain_opponent_ai(m, tier);
			REQUIRE(m.stack.size() == 1);
			const int guard_id = find_perm_id(m, 0, "demo_ward_guard");
			cast_and_resolve(m, "demo_sunward_buckler", {rules::TargetKind::permanent, guard_id},
							 {}, tier);
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number <= p.turn_limit && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m) || m.turn_number > p.turn_limit)
					break;
				if (rules::needs_blocker_declaration(m))
				{
					REQUIRE(rules::declare_blockers(m, catalog, 0, {}));
				}
				else if (m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(guard < 200);
		}
		else if (p.id == "pz_survive_fog_charge")
		{
			REQUIRE(p.goal == rules::PuzzleGoal::survive);
			REQUIRE(p.starting_active_player == 1);
			REQUIRE(m.phase == rules::Phase::combat_attackers);

			// Negative check: even optimal single blocking leaves lethal damage through.
			rules::MatchState pass_m =
				rules::create_puzzle_match(world::to_rules_puzzle_spec(p), catalog);
			int neg_guard = 0;
			while (!rules::match_over(pass_m) && pass_m.turn_number <= p.turn_limit &&
				   neg_guard < 100)
			{
				drain_opponent_ai(pass_m, tier);
				if (rules::match_over(pass_m) || pass_m.turn_number > p.turn_limit)
					break;
				if (rules::needs_blocker_declaration(pass_m))
				{
					const int sent = find_perm_id(pass_m, 0, "demo_aegis_sentinel");
					const int brawler = find_perm_id(pass_m, 1, "demo_ember_brawler");
					const std::array<rules::BlockAssignment, 1> blocks = {{{sent, brawler}}};
					REQUIRE(rules::declare_blockers(pass_m, catalog, 0, blocks));
				}
				else if (pass_m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(pass_m, catalog, 0));
				}
				++neg_guard;
			}
			CHECK(rules::match_over(pass_m));
			CHECK(pass_m.winner == 1);

			// Positive solution: cast Canopy Haze during opponent's combat to prevent all combat
			// damage.
			drain_opponent_ai(m, tier);
			if (rules::needs_blocker_declaration(m))
			{
				REQUIRE(rules::declare_blockers(m, catalog, 0, {}));
			}
			cast_and_resolve(m, "demo_canopy_haze", {}, {}, tier);
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number <= p.turn_limit && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m) || m.turn_number > p.turn_limit)
					break;
				if (rules::needs_blocker_declaration(m))
				{
					REQUIRE(rules::declare_blockers(m, catalog, 0, {}));
				}
				else if (m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(guard < 200);
		}
		else if (p.id == "pz_survive_saga_minus")
		{
			REQUIRE(p.goal == rules::PuzzleGoal::survive);
			REQUIRE(p.starting_active_player == 1);
			REQUIRE(m.stack.size() == 1);
			REQUIRE(p.player.exile == std::vector<std::string>{"demo_ember_reprise"});
			bool saw_saga_lore = false;
			for (const auto& perm : m.battlefield)
			{
				if (perm.card_id == "demo_chronicle_of_dawn" && perm.saga_lore_counters == 1)
				{
					saw_saga_lore = true;
				}
			}
			REQUIRE(saw_saga_lore);

			// Negative check: answering only the bolt still loses to Mist Drake in the air.
			rules::MatchState partial_m =
				rules::create_puzzle_match(world::to_rules_puzzle_spec(p), catalog);
			drain_opponent_ai(partial_m, tier);
			const int p_guard_id = find_perm_id(partial_m, 0, "demo_ward_guard");
			cast_and_resolve(partial_m, "demo_sunward_buckler",
							 {rules::TargetKind::permanent, p_guard_id}, {}, tier);
			int neg_guard = 0;
			while (!rules::match_over(partial_m) && partial_m.turn_number <= p.turn_limit &&
				   neg_guard < 100)
			{
				drain_opponent_ai(partial_m, tier);
				if (rules::match_over(partial_m) || partial_m.turn_number > p.turn_limit)
					break;
				if (rules::needs_blocker_declaration(partial_m))
				{
					REQUIRE(rules::declare_blockers(partial_m, catalog, 0, {}));
				}
				else if (partial_m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(partial_m, catalog, 0));
				}
				++neg_guard;
			}
			CHECK(rules::match_over(partial_m));
			CHECK(partial_m.winner == 1);

			// Positive solution: Sunward Buckler survives bolt AND Blight Mark finishes damaged
			// Mist Drake.
			drain_opponent_ai(m, tier);
			const int guard_id = find_perm_id(m, 0, "demo_ward_guard");
			const int drake_id = find_perm_id(m, 1, "demo_mist_drake");
			cast_and_resolve(m, "demo_sunward_buckler", {rules::TargetKind::permanent, guard_id},
							 {}, tier);
			cast_and_resolve(m, "demo_blight_mark", {rules::TargetKind::permanent, drake_id}, {},
							 tier);
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number <= p.turn_limit && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m) || m.turn_number > p.turn_limit)
					break;
				if (rules::needs_blocker_declaration(m))
				{
					REQUIRE(rules::declare_blockers(m, catalog, 0, {}));
				}
				else if (m.priority_player == 0)
				{
					REQUIRE(rules::pass_priority(m, catalog, 0));
				}
				++guard;
			}
			REQUIRE(guard < 200);
		}
		else if (p.id == "pz_v5_kicker_convoke_lethal")
		{
			cast_and_resolve(m, "v5_kicker_bolt", {rules::TargetKind::player, 1}, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_v5_delve_escape_lethal")
		{
			cast_and_resolve(m, "v5_delve_archive", {}, {}, tier);
			cast_and_resolve(m, "demo_cinder_bolt", {rules::TargetKind::player, 1}, {}, tier);
		}
		else if (p.id == "pz_v5_mdfc_adv_lethal")
		{
			const int duelist_id = find_perm_id(m, 0, "demo_sun_duelist");
			cast_and_resolve(m, "v5_mdfc_grove", {rules::TargetKind::permanent, duelist_id}, {},
							 tier);
			cast_and_resolve(m, "v5_mdfc_spark", {rules::TargetKind::player, 1}, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else
		{
			FAIL("Unhandled puzzle id: " << p.id);
		}

		if (p.goal == rules::PuzzleGoal::survive)
		{
			CHECK_FALSE(rules::match_over(m));
			CHECK(m.turn_number > p.turn_limit);
			CHECK(m.players[0].life > 0);
		}
		else
		{
			CHECK(rules::match_over(m));
			CHECK(m.winner.has_value());
			if (m.winner.has_value())
			{
				CHECK(*m.winner == 0);
			}
			CHECK(m.turn_number <= p.turn_limit);
		}
		CAPTURE(actions_taken);
		CAPTURE(p.par_actions);
		CHECK(actions_taken > 0);
		CHECK(actions_taken <= p.par_actions);
		tracked_puzzle_match = nullptr;
		++solved_count;
	}

	CHECK(solved_count == 35);
}

TEST_CASE("demo pack v4.0 showcase cards, clubs, props, secret challengers, and champion emblem")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	CHECK(pack.cards.size() == 208);
	CHECK(pack.decks.size() == 50);

	bool has_enters_plus = false;
	bool has_prevent_next = false;
	bool has_fog = false;
	bool has_shield = false;
	bool has_prot = false;
	bool has_grants_prot = false;
	bool has_minus = false;
	bool has_stun = false;
	bool has_charge_add = false;
	bool has_charge_cost = false;
	bool has_kw_counter = false;
	bool has_leaves_trig = false;
	bool has_cast_self = false;
	bool has_cast_creature = false;
	for (const rules::CardDef& card : pack.cards)
	{
		if (!card.protection_colors.empty())
			has_prot = true;
		if (!card.grants_protection_colors.empty())
			has_grants_prot = true;
		for (const auto& rep : card.replacements)
		{
			if (rep.kind == rules::ReplacementKind::enters_with_plus_counters)
				has_enters_plus = true;
			if (rep.kind == rules::ReplacementKind::prevent_next_damage)
				has_prevent_next = true;
		}
		auto scan_eff = [&](const rules::SpellEffect& eff)
		{
			if (eff.kind == rules::EffectKind::prevent_combat_damage)
				has_fog = true;
			if (eff.kind == rules::EffectKind::add_shield_counters)
				has_shield = true;
			if (eff.kind == rules::EffectKind::add_minus_counters)
				has_minus = true;
			if (eff.kind == rules::EffectKind::add_stun_counters)
				has_stun = true;
			if (eff.kind == rules::EffectKind::add_charge_counters)
				has_charge_add = true;
			if (eff.kind == rules::EffectKind::add_keyword_counter)
				has_kw_counter = true;
		};
		for (const auto& eff : card.effects)
			scan_eff(eff);
		for (const auto& ab : card.activated_abilities)
		{
			if (ab.charge_cost > 0)
				has_charge_cost = true;
			for (const auto& eff : ab.effects)
				scan_eff(eff);
		}
		for (const auto& trig : card.triggers)
		{
			if (trig.event == rules::TriggerEvent::when_leaves_battlefield)
				has_leaves_trig = true;
			if (trig.event == rules::TriggerEvent::when_cast_self)
				has_cast_self = true;
			if (trig.event == rules::TriggerEvent::when_cast_creature)
				has_cast_creature = true;
			for (const auto& eff : trig.effects)
				scan_eff(eff);
		}
	}
	CHECK(has_enters_plus);
	CHECK(has_prevent_next);
	CHECK(has_fog);
	CHECK(has_shield);
	CHECK(has_prot);
	CHECK(has_grants_prot);
	CHECK(has_minus);
	CHECK(has_stun);
	CHECK(has_charge_add);
	CHECK(has_charge_cost);
	CHECK(has_kw_counter);
	CHECK(has_leaves_trig);
	CHECK(has_cast_self);
	CHECK(has_cast_creature);

	int secret_count = 0;
	int regular_with_rematch = 0;
	int total_props = 0;
	bool champion_has_emblem = false;
	for (const world::ClubDef& club : pack.clubs)
	{
		CHECK_FALSE(club.effective_master_modifiers().empty());
		total_props += static_cast<int>(club.props.size());
		for (const world::NpcDef& npc : club.npcs)
		{
			if (npc.unlock_condition.has_value())
			{
				++secret_count;
				CHECK(npc.secret_slot.has_value());
				CHECK(npc.unlock_condition->hidden_until_unlocked);
				CHECK_FALSE(npc.post_defeat_greeting.empty());
				CHECK_FALSE(npc.ambient_lines.empty());
			}
			else if (npc.role == world::NpcRole::member && !npc.rematch_deck_id.empty())
			{
				++regular_with_rematch;
			}
			if (npc.role == world::NpcRole::champion &&
				!npc.rule_overrides.sides[1].emblems.empty())
			{
				champion_has_emblem = true;
			}
		}
	}
	CHECK(secret_count == 2);
	CHECK(regular_with_rematch == 10);
	CHECK(total_props >= 12);
	CHECK(champion_has_emblem);
}

TEST_CASE("demo pack M10 showcase metadata, catalogs, cosmetics, cube, and cards")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	CHECK(pack.author == "ManaClub");
	CHECK(pack.version == "3.0.0");
	CHECK_FALSE(pack.description.empty());
	CHECK(pack.icon == "badge_citadel");
	CHECK(pack.crafting_shards.cost_common > pack.crafting_shards.refund_common);
	CHECK(pack.crafting_shards.cost_uncommon > pack.crafting_shards.refund_uncommon);
	CHECK(pack.crafting_shards.cost_rare > pack.crafting_shards.refund_rare);
	CHECK(pack.shop_deals.deal_count == 3);
	CHECK(pack.limited_entry_fees.keeper_draft_fee == 200);
	CHECK(pack.limited_entry_fees.keeper_sealed_fee == 250);

	CHECK(pack.cards.size() == 208);
	bool has_cost_modifier = false;
	bool has_static_rule = false;
	bool has_red_ward = false;
	bool has_white_x_cost = false;
	bool has_landfall_scout = false;
	for (const rules::CardDef& card : pack.cards)
	{
		if (!card.cost_modifiers.empty())
			has_cost_modifier = true;
		if (!card.static_rules.empty())
			has_static_rule = true;
		if (card.ward_cost > 0 && card.cost.colored[rules::color_index(rules::ManaColor::red)] > 0)
		{
			has_red_ward = true;
		}
		if (card.has_x_cost && card.cost.colored[rules::color_index(rules::ManaColor::white)] > 0)
		{
			has_white_x_cost = true;
		}
		if (card.id == "demo_cinderfall_scout")
		{
			for (const rules::TriggerDef& trig : card.triggers)
			{
				if (trig.event == rules::TriggerEvent::when_land_enters)
				{
					has_landfall_scout = true;
				}
			}
		}
	}
	CHECK(has_cost_modifier);
	CHECK(has_static_rule);
	CHECK(has_red_ward);
	CHECK(has_white_x_cost);
	CHECK(has_landfall_scout);

	const rules::CardDef* cyclist = world::find_card(pack, "demo_spark_cyclist");
	REQUIRE(cyclist != nullptr);
	CHECK(cyclist->name == "Spark Cyclist");

	REQUIRE(pack.boosters.size() == 9);
	bool has_gu_booster = false;
	bool has_br_booster = false;
	for (const world::BoosterDef& b : pack.boosters)
	{
		if (b.slots.empty())
			continue;
		const auto& colors = b.slots[0].colors;
		if (colors.size() == 2)
		{
			const bool has_g =
				std::find(colors.begin(), colors.end(), rules::ManaColor::green) != colors.end();
			const bool has_u =
				std::find(colors.begin(), colors.end(), rules::ManaColor::blue) != colors.end();
			const bool has_b =
				std::find(colors.begin(), colors.end(), rules::ManaColor::black) != colors.end();
			const bool has_r =
				std::find(colors.begin(), colors.end(), rules::ManaColor::red) != colors.end();
			if (has_g && has_u)
				has_gu_booster = true;
			if (has_b && has_r)
				has_br_booster = true;
		}
	}
	CHECK(has_gu_booster);
	CHECK(has_br_booster);

	REQUIRE(pack.cosmetics.size() == 13);
	int playmats = 0;
	int card_backs = 0;
	int avatars = 0;
	int foils = 0;
	for (const world::CosmeticDef& cos : pack.cosmetics)
	{
		switch (cos.kind)
		{
		case world::CosmeticKind::playmat:
			++playmats;
			break;
		case world::CosmeticKind::card_back:
			++card_backs;
			break;
		case world::CosmeticKind::avatar:
			++avatars;
			break;
		case world::CosmeticKind::foil_upgrade:
			++foils;
			break;
		}
	}
	CHECK(playmats == 4);
	CHECK(card_backs == 4);
	CHECK(avatars == 3);
	CHECK(foils == 2);

	REQUIRE(pack.limited_cubes.size() == 1);
	CHECK(pack.limited_cubes[0].singleton);
	CHECK(pack.limited_cubes[0].card_ids.size() == 120);

	CHECK(pack.pack_achievements.size() == 5);
	CHECK(pack.pack_bounties.size() == 5);
	CHECK(pack.quests.size() == 7);
	REQUIRE(pack.rival_arcs.size() == 1);
	CHECK(pack.rival_arcs[0].stages.size() == 3);

	for (const world::ClubDef& club : pack.clubs)
	{
		for (const world::NpcDef& npc : club.npcs)
		{
			if (npc.role == world::NpcRole::leader || npc.role == world::NpcRole::champion)
			{
				CHECK_FALSE(npc.dialogue_variants.empty());
			}
		}
	}
}

TEST_CASE(
	"Demo Pack 2.0 invariants: cosmetics, card usage, archetypes, NPCs, rooms, rival, rebalances")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const rules::CardCatalog catalog(pack.cards);

	// 1. 0 Shop / Quest cosmetic overlap and quest_only flags match quest rewards.
	std::set<std::string> quest_cosmetics;
	for (const world::QuestDef& q : pack.quests)
	{
		if (!q.reward_cosmetic_id.empty())
		{
			quest_cosmetics.insert(q.reward_cosmetic_id);
		}
	}
	CHECK(quest_cosmetics.size() == 2);
	std::set<std::string> shop_cosmetics;
	for (const world::CosmeticDef& c : pack.cosmetics)
	{
		if (c.quest_only)
		{
			CHECK(quest_cosmetics.contains(c.id));
		}
		if (!c.default_unlocked && !c.quest_only && c.price > 0)
		{
			shop_cosmetics.insert(c.id);
		}
	}
	for (const std::string& qid : quest_cosmetics)
	{
		CHECK_FALSE(shop_cosmetics.contains(qid));
		const world::CosmeticDef* cdef = world::find_cosmetic(pack, qid);
		REQUIRE(cdef != nullptr);
		CHECK(cdef->quest_only);
	}

	// 2. 0 unused collectible cards across decks, cubes, puzzles, and tutorial.
	std::set<std::string> used_card_ids;
	for (const world::DeckDef& deck : pack.decks)
	{
		for (const world::DeckEntry& e : deck.entries)
		{
			used_card_ids.insert(e.card_id);
		}
	}
	for (const world::LimitedCubeDef& cube : pack.limited_cubes)
	{
		for (const std::string& cid : cube.card_ids)
		{
			used_card_ids.insert(cid);
		}
	}
	auto mark_puzzle_side = [&](const world::PuzzleSideSetup& side)
	{
		for (const std::string& cid : side.hand)
			used_card_ids.insert(cid);
		for (const std::string& cid : side.library)
			used_card_ids.insert(cid);
		for (const std::string& cid : side.graveyard)
			used_card_ids.insert(cid);
		for (const auto& perm : side.battlefield)
			used_card_ids.insert(perm.card_id);
	};
	for (const world::PuzzleDef& p : pack.puzzles)
	{
		mark_puzzle_side(p.player);
		mark_puzzle_side(p.opponent);
	}
	if (pack.has_tutorial)
	{
		mark_puzzle_side(pack.tutorial.player);
		mark_puzzle_side(pack.tutorial.opponent);
	}
	std::vector<std::string> unused_collectible;
	for (const rules::CardDef& card : pack.cards)
	{
		if (!card.is_token && !used_card_ids.contains(card.id))
		{
			unused_collectible.push_back(card.id);
		}
	}
	INFO("Unused collectible cards: " << (unused_collectible.empty() ? std::string("none")
																	 : unused_collectible.front()));
	CHECK(unused_collectible.empty());

	// 3. All 5 mono + all 10 dual-color archetypes covered across pack.decks.
	std::set<std::string> deck_color_identities;
	for (const world::DeckDef& deck : pack.decks)
	{
		std::array<bool, rules::mana_color_count> present{};
		for (const world::DeckEntry& e : deck.entries)
		{
			const rules::CardDef* def = catalog.find(e.card_id);
			if (def == nullptr || def->type == rules::CardType::land)
			{
				continue;
			}
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				if (def->cost.colored[i] > 0)
				{
					present[i] = true;
				}
			}
		}
		std::string key;
		constexpr std::array<char, 5> symbols = {'W', 'U', 'B', 'R', 'G'};
		for (std::size_t i = 0; i < 5; ++i)
		{
			if (present[i])
			{
				key.push_back(symbols[i]);
			}
		}
		if (!key.empty())
		{
			deck_color_identities.insert(std::move(key));
		}
	}
	const std::array<std::string_view, 15> required_archetypes = {
		"W", "U", "B", "R", "G", "WU", "WB", "WR", "WG", "UB", "UR", "UG", "BR", "BG", "RG",
	};
	for (const std::string_view arch : required_archetypes)
	{
		INFO("Missing archetype: " << arch);
		CHECK(deck_color_identities.contains(std::string(arch)));
	}

	// 4. 18/18 NPCs have dialogue_variants.
	int total_npcs = 0;
	int npcs_with_variants = 0;
	for (const world::ClubDef& club : pack.clubs)
	{
		for (const world::NpcDef& npc : club.npcs)
		{
			++total_npcs;
			if (!npc.dialogue_variants.empty())
			{
				++npcs_with_variants;
			}
		}
	}
	CHECK(total_npcs == 18);
	CHECK(npcs_with_variants == 18);

	// 5. All 6 clubs have bespoke (distinct) 9x8 room grids.
	REQUIRE(pack.clubs.size() == 6);
	std::set<std::vector<std::string>> unique_grids;
	for (const world::ClubDef& club : pack.clubs)
	{
		REQUIRE(club.room.has_value());
		REQUIRE(static_cast<int>(club.room->grid.size()) == world::room_grid_height);
		for (const std::string& row : club.room->grid)
		{
			CHECK(static_cast<int>(row.size()) == world::room_grid_width);
		}
		unique_grids.insert(club.room->grid);
	}
	CHECK(unique_grids.size() == 6);

	// 6. Rival Talia has 3 unique decks.
	const world::RivalArcDef* talia = world::find_rival_arc(pack, "rival_talia");
	REQUIRE(talia != nullptr);
	REQUIRE(talia->stages.size() == 3);
	std::set<std::string> talia_decks;
	for (const world::RivalStageDef& stage : talia->stages)
	{
		CHECK_FALSE(stage.deck_id.empty());
		talia_decks.insert(stage.deck_id);
	}
	CHECK(talia_decks.size() == 3);

	// 7. Rebalanced card costs and types.
	const rules::CardDef* dawn_striker = catalog.find("demo_dawn_striker");
	REQUIRE(dawn_striker != nullptr);
	CHECK(rules::format_mana_cost(dawn_striker->cost) == "2W");

	const rules::CardDef* dusk_reclaim = catalog.find("demo_dusk_reclaim");
	REQUIRE(dusk_reclaim != nullptr);
	CHECK(rules::format_mana_cost(dusk_reclaim->cost) == "1B");
	CHECK(dusk_reclaim->type == rules::CardType::sorcery);

	const rules::CardDef* bloom_regrowth = catalog.find("demo_bloom_regrowth");
	REQUIRE(bloom_regrowth != nullptr);
	CHECK(rules::format_mana_cost(bloom_regrowth->cost) == "1G");
	CHECK(bloom_regrowth->type == rules::CardType::instant);

	// 8. Tutorial hint count.
	REQUIRE(pack.has_tutorial);
	CHECK(pack.tutorial.hints.size() == 12);
}

TEST_CASE("pack loader parses v3.0 cards and club modifier strictly")
{
	SUBCASE("valid v3.0 cards and club modifier")
	{
		TempPackDir dir("v3_valid");
		write_base_v1_pack(dir);
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "Test Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2, "cycling_cost": "" },
    {
      "id": "modal_w",
      "name": "Dawn Choice",
      "cost": "1W",
      "type": "instant",
      "cycling_cost": "2",
      "flashback_cost": "3W",
      "modal_options": [
        { "label": "Heal", "effect": { "kind": "gain_life", "amount": 3 } },
        { "label": "Draw", "effects": [ { "kind": "draw_cards", "amount": 1 } ] }
      ]
    },
    {
      "id": "x_spell",
      "name": "Radiance X",
      "cost": "W",
      "type": "sorcery",
      "has_x_cost": true,
      "effect": { "kind": "gain_life", "use_x": true }
    },
    {
      "id": "sac_spell",
      "name": "Tribute Draw",
      "cost": "W",
      "type": "sorcery",
      "additional_cost": { "kind": "sacrifice_creature", "count": 1 },
      "effect": { "kind": "draw_cards", "amount": 2 }
    },
    {
      "id": "saga_w",
      "name": "Chronicle",
      "cost": "2W",
      "type": "enchantment",
      "saga_chapters": [
        { "chapter": 1, "label": "Start", "effect": { "kind": "gain_life", "amount": 2 } },
        { "chapter": 2, "label": "End", "effects": [ { "kind": "draw_cards", "amount": 1 } ] }
      ]
    }
  ]
})");
		dir.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "hall_one",
      "name": "Hall One",
      "badge_name": "First Crest",
      "modifier": "pauper",
      "npcs": [
        {
          "id": "npc_one",
          "name": "Rowan",
          "title": "Host",
          "deck_id": "starter_one",
          "greeting": "Ready?",
          "reward_currency": 25
        }
      ]
    }
  ]
})");
		const world::PackData pack = game::load_pack_from_directory(dir.path().string());
		const auto* unit = world::find_card(pack, "unit_w");
		REQUIRE(unit != nullptr);
		CHECK_FALSE(unit->cycling_cost.has_value());

		const auto* modal = world::find_card(pack, "modal_w");
		REQUIRE(modal != nullptr);
		REQUIRE(modal->cycling_cost.has_value());
		CHECK(modal->cycling_cost->generic == 2);
		REQUIRE(modal->flashback_cost.has_value());
		CHECK(modal->flashback_cost->generic == 3);
		REQUIRE(modal->modal_options.size() == 2);

		const auto* x_card = world::find_card(pack, "x_spell");
		REQUIRE(x_card != nullptr);
		CHECK(x_card->has_x_cost);
		CHECK(x_card->effects[0].use_x);

		const auto* sac_card = world::find_card(pack, "sac_spell");
		REQUIRE(sac_card != nullptr);
		CHECK(sac_card->additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature);
		CHECK(sac_card->additional_cost.count == 1);

		const auto* saga = world::find_card(pack, "saga_w");
		REQUIRE(saga != nullptr);
		REQUIRE(saga->saga_chapters.size() == 2);
		CHECK(pack.clubs[0].modifier == rules::DuelModifier::pauper);
	}

	SUBCASE("unknown keys in v3.0 objects rejected")
	{
		TempPackDir bad_modal("v3_bad_modal");
		write_base_v1_pack(bad_modal);
		bad_modal.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "P", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "G", "cost": "W", "type": "creature", "power": 1, "toughness": 1 },
    {
      "id": "m", "name": "M", "cost": "W", "type": "instant",
      "modal_options": [
        { "label": "A", "effect": { "kind": "draw_cards", "amount": 1 }, "extra": 1 },
        { "label": "B", "effect": { "kind": "gain_life", "amount": 1 } }
      ]
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_modal.path().string()),
						std::runtime_error);

		TempPackDir bad_add("v3_bad_add");
		write_base_v1_pack(bad_add);
		bad_add.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "P", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "G", "cost": "W", "type": "creature", "power": 1, "toughness": 1 },
    {
      "id": "a", "name": "A", "cost": "W", "type": "sorcery",
      "additional_cost": { "kind": "discard_card", "count": 1, "bogus": true },
      "effect": { "kind": "draw_cards", "amount": 1 }
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_add.path().string()),
						std::runtime_error);

		TempPackDir bad_saga("v3_bad_saga");
		write_base_v1_pack(bad_saga);
		bad_saga.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "P", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "G", "cost": "W", "type": "creature", "power": 1, "toughness": 1 },
    {
      "id": "s", "name": "S", "cost": "W", "type": "enchantment",
      "saga_chapters": [
        { "chapter": 1, "label": "I", "effect": { "kind": "draw_cards", "amount": 1 }, "unknown": 2 }
      ]
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_saga.path().string()),
						std::runtime_error);

		TempPackDir bad_mod("v3_bad_mod");
		write_base_v1_pack(bad_mod);
		bad_mod.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "hall_one", "name": "Hall One", "badge_name": "Crest",
      "modifier": "bogus_mod",
      "npcs": [
        { "id": "npc_one", "name": "Rowan", "title": "Host", "deck_id": "starter_one", "greeting": "Hi", "reward_currency": 10 }
      ]
    }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_mod.path().string()),
						std::runtime_error);
	}
}

TEST_CASE("pack loader parses additive cup_bgm, puzzle_bgm, and victory_bgm audio keys")
{
	TempPackDir dir("m8_audio");
	write_base_v1_pack(dir);
	dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v1",
  "display_name": "Synthetic M8 Audio",
  "currency_name": "Tokens",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_one"],
  "audio": {
    "club_bgm": "club_bgm",
    "duel_bgm": "duel_bgm",
    "boss_bgm": "boss_bgm",
    "cup_bgm": "cup_bgm",
    "puzzle_bgm": "puzzle_bgm",
    "victory_bgm": "victory_bgm"
  }
})");
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	CHECK(pack.audio.club_bgm == "club_bgm");
	CHECK(pack.audio.duel_bgm == "duel_bgm");
	CHECK(pack.audio.boss_bgm == "boss_bgm");
	CHECK(pack.audio.cup_bgm == "cup_bgm");
	CHECK(pack.audio.puzzle_bgm == "puzzle_bgm");
	CHECK(pack.audio.victory_bgm == "victory_bgm");

	TempPackDir omitted("m8_audio_omitted");
	write_base_v1_pack(omitted);
	const world::PackData omitted_pack = game::load_pack_from_directory(omitted.path().string());
	CHECK(omitted_pack.audio.cup_bgm.empty());
	CHECK(omitted_pack.audio.puzzle_bgm.empty());
	CHECK(omitted_pack.audio.victory_bgm.empty());
}

TEST_CASE("demo booster coverage covers all 14 colorless cards and 10 dual lands with no arbitrage")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	CHECK(pack.singles_pricing.common == 40);
	CHECK(pack.singles_pricing.uncommon == 100);
	CHECK(pack.singles_pricing.rare == 220);

	const auto diags = world::lint_pack(pack);
	for (const auto& d : diags)
	{
		CAPTURE(d.file);
		CAPTURE(d.entity_id);
		CAPTURE(d.field);
		CAPTURE(d.message);
		CHECK(d.severity != world::PackDiagnosticSeverity::error);
		CHECK(d.message.find("does not match any booster slot") == std::string::npos);
	}

	int colorless_count = 0;
	int dual_count = 0;
	int basic_count = 0;
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.is_token)
		{
			continue;
		}
		bool matches_any = false;
		for (const world::BoosterDef& booster : pack.boosters)
		{
			for (const world::BoosterSlot& slot : booster.slots)
			{
				if (world::card_matches_booster_slot(card, slot))
				{
					matches_any = true;
					break;
				}
			}
			if (matches_any)
				break;
		}

		if (card.type == rules::CardType::land)
		{
			if (card.produces_colors.size() >= 2)
			{
				++dual_count;
				CAPTURE(card.id);
				CHECK(matches_any);
			}
			else
			{
				++basic_count;
				CAPTURE(card.id);
				CHECK_FALSE(matches_any);
			}
		}
		else
		{
			bool colorless = true;
			for (const int pip : card.cost.colored)
			{
				if (pip > 0)
					colorless = false;
			}
			if (colorless)
			{
				++colorless_count;
				CAPTURE(card.id);
				CHECK(matches_any);
			}
		}
	}
	CHECK(colorless_count == 15);
	CHECK(dual_count == 10);
	CHECK(basic_count == 5);

	REQUIRE_FALSE(pack.boosters.empty());
	bool found_ember = false;
	for (const world::BoosterDef& b : pack.boosters)
	{
		int max_refund = 0;
		for (const world::BoosterSlot& s : b.slots)
		{
			const int unit =
				(s.rarity == rules::CardRarity::common)
					? pack.duplicate_refund.common
					: (s.rarity == rules::CardRarity::uncommon ? pack.duplicate_refund.uncommon
															   : pack.duplicate_refund.rare);
			max_refund += s.count * unit;
		}
		CAPTURE(b.id);
		CHECK(max_refund < b.price);
		CHECK(max_refund * 5 < world::booster_bulk_price(b, 5));
		if (b.id == "ember_pack")
		{
			found_ember = true;
		}
	}
	CHECK(found_ember);
}

TEST_CASE("discover_staged_packs quarantines malformed packs and loader parses Wave 2A schema keys")
{
	TempPackDir root("quarantine_root");
	root.write_file("active_pack.json", R"({"active_pack":"../bad"})");
	CHECK_THROWS_AS(game::read_active_pack_id(root.path().string()), std::runtime_error);

	root.write_file("packs/good_pack/pack.json", R"({
  "schema_version": 1,
  "id": "good_pack",
  "display_name": "Good Pack",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["s1"]
})");
	root.write_file("packs/bad_json/pack.json", "{ broken manifest");
	root.write_file("packs/id_mismatch/pack.json", R"({
  "schema_version": 1,
  "id": "different_id",
  "display_name": "Mismatch",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["s1"]
})");
	root.write_file("packs/BadSlug/pack.json", R"({
  "schema_version": 1,
  "id": "BadSlug",
  "display_name": "Bad Slug",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["s1"]
})");
	root.write_file("packs/bad_audio_slug/pack.json", R"({
  "schema_version": 1,
  "id": "bad_audio_slug",
  "display_name": "Bad Audio",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["s1"],
  "audio": { "club_bgm": "../escape" }
})");

	const auto discovered = game::discover_staged_packs(root.path().string(), "", false);
	REQUIRE(discovered.size() == 5);
	for (const auto& info : discovered)
	{
		CAPTURE(info.id);
		if (info.id == "good_pack")
		{
			CHECK(info.valid);
			CHECK(info.error_summary.empty());
		}
		else
		{
			CHECK_FALSE(info.valid);
			CHECK_FALSE(info.error_summary.empty());
		}
	}

	// Wave 2A optional JSON fields in pack_loader.
	TempPackDir w2("wave2a_fields");
	write_base_v1_pack(w2);
	w2.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v1",
  "display_name": "Wave 2A",
  "currency_name": "Tokens",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_one"],
  "singles_pricing": { "common": 25, "uncommon": 75, "rare": 180 }
})");
	w2.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "Test Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2, "single_price": 50, "purchasable_single": false }
  ]
})");
	w2.write_file("boosters.json", R"({
  "boosters": [
    {
      "id": "b1",
      "name": "B1",
      "price": 100,
      "slots": [
        { "rarity": "common", "count": 1, "colors": ["W"], "allow_colorless": true, "allow_dual_lands": true }
      ]
    }
  ]
})");
	const world::PackData w2_pack = game::load_pack_from_directory(w2.path().string());
	CHECK(w2_pack.singles_pricing.common == 25);
	CHECK(w2_pack.singles_pricing.uncommon == 75);
	CHECK(w2_pack.singles_pricing.rare == 180);
	const auto* unit = world::find_card(w2_pack, "unit_w");
	REQUIRE(unit != nullptr);
	CHECK(unit->single_price == 50);
	CHECK_FALSE(unit->purchasable_single);
	REQUIRE(w2_pack.boosters.size() == 1);
	CHECK(w2_pack.boosters[0].slots[0].allow_colorless);
	CHECK(w2_pack.boosters[0].slots[0].allow_dual_lands);

	// Negative single_price rejected in JSON.
	w2.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "Test Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2, "single_price": -1 }
  ]
})");
	CHECK_THROWS_AS(game::load_pack_from_directory(w2.path().string()), std::runtime_error);
}

TEST_CASE("Wave 2B full pack_loader Wave 2A/1A parsing, negative errors, and multi-root discovery")
{
	SUBCASE("parses all Wave 2A catalogs, room layout, rival arcs, quests, and Wave 1A card fields")
	{
		TempPackDir dir("full_w2a");
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "full_w2a",
  "display_name": "Full Wave 2A",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["s1"],
  "author": "Test Author",
  "version": "1.2.3",
  "description": "Integration pack",
  "icon": "pack_icon",
  "art_sheets": { "card_back": "backs", "card_frames": "frames" },
  "crafting_shards": { "refund_common": 6, "refund_uncommon": 16, "refund_rare": 45, "cost_common": 25, "cost_uncommon": 65, "cost_rare": 175 },
  "shop_deals": { "deal_count": 2, "discount_percent": 20, "refresh_interval_duels": 2, "reroll_cost": 15 },
  "foil_pricing": { "common": 80, "uncommon": 180, "rare": 400 },
  "limited_entry_fees": { "keeper_draft_fee": 150, "keeper_sealed_fee": 200 },
  "cosmetics": [
    { "id": "mat_one", "name": "Mat One", "kind": "playmat", "price": 50, "default_unlocked": true, "primary_hex": "112233" }
  ],
  "limited_cubes": [
    { "id": "cube_one", "name": "Cube One", "singleton": true, "pack_count": 2, "pack_size": 2, "sealed_pool_size": 2, "card_ids": ["unit_w", "copy_u"] }
  ]
})");
		dir.write_file("palette.json", R"({
  "name": "Pal", "max_colors": 16, "bg_hex": "101018", "panel_hex": "202030",
  "border_hex": "404060", "accent_hex": "d0a040", "text_hex": "f0f0f8"
})");
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Plains", "cost": "0", "type": "land", "produces": "W" },
    {
      "id": "unit_w", "name": "Lord", "cost": "1W", "type": "creature", "power": 2, "toughness": 2,
      "static_buffs": [ { "scope": "friendly_creatures", "power_delta": 1, "ward_delta": 1 } ],
      "cost_modifiers": [ { "scope": "controller_spells", "generic_delta": -1, "noncreature_only": true } ],
      "static_rules": [ { "enters_tapped_scope": "opponent_creatures", "prevent_opponent_lifegain": true } ],
      "triggers": [ { "event": "when_attacks", "effects": [ { "kind": "gain_life", "amount": 1 }, { "kind": "draw_cards", "amount": 1 } ] } ]
    },
    {
      "id": "copy_u", "name": "Echo", "cost": "2U", "type": "instant",
      "effect": { "kind": "create_token_copy", "amount": 1, "target": "creature", "enters_tapped": true, "haste": true, "sacrifice_at_end_step": true }
    },
    {
      "id": "equip_w", "name": "Blade", "cost": "1", "type": "artifact", "is_equipment": true,
      "equip_cost": "1", "grants_power": 1, "grants_toughness": 1, "grants_ward_cost": 2
    },
    {
      "id": "buff_w", "name": "Shout", "cost": "W", "type": "instant",
      "effect": { "kind": "buff_until_eot", "power_delta": 2, "toughness_delta": 0, "target": "creature", "grants_keywords": ["flying"] }
    }
  ]
})");
		dir.write_file("decks.json", R"({
  "decks": [
    {
      "id": "s1", "name": "Starter",
      "archetype_tag": "aggro", "difficulty_tag": "easy", "summary": "Fast start",
      "cards": [ { "card_id": "land_w", "count": 2 }, { "card_id": "unit_w", "count": 2 } ]
    }
  ]
})");
		dir.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "hall_1", "name": "Hall", "badge_name": "Crest",
      "room_bgm": "room_theme", "duel_bgm": "duel_theme",
      "room": {
        "theme_hex": "112233", "carpet_hex": "223344", "felt_hex": "334455",
        "floor_tile_key": "tile_floor", "table_tile_key": "tile_table",
        "grid": [
          "#########",
          "#..N....#",
          "#..C....#",
          "#..C....#",
          "#..C....#",
          "#..C....#",
          "#..C....#",
          "####D####"
        ],
        "npc_slots": [ { "x": 3, "y": 1, "facing": "down" } ]
      },
      "npcs": [
        {
          "id": "npc_1", "name": "Riva", "title": "Rival", "role": "rival",
          "deck_id": "s1", "greeting": "Hi", "reward_currency": 20, "duel_bgm": "riva_bgm",
          "dialogue_variants": [ { "trigger": "after_loss", "line": "Rematch?" } ]
        }
      ]
    }
  ]
})");
		dir.write_file("puzzles.json", R"({
  "puzzles": [
    {
      "id": "puz_1", "title": "P1", "difficulty": "easy",
      "hints": ["First clue", "Second clue"], "par_actions": 3,
      "player": { "life": 10 }, "opponent": { "life": 10 }
    }
  ]
})");
		dir.write_file("achievements.json", R"({
  "achievements": [
    { "id": "ach_1", "name": "Custom", "reward_currency": 30, "predicate": { "metric": "defeat_npc", "min_value": 1, "npc_id": "npc_1" } }
  ]
})");
		dir.write_file("bounties.json", R"({
  "bounties": [
    { "id": "bty_1", "kind": "win_duels", "label": "Win!", "target_value": 1, "reward_currency": 50, "predicate": { "metric": "win_with_color", "min_value": 1, "color": "W" } }
  ]
})");
		dir.write_file("quests.json", R"({
  "quests": [
    {
      "id": "q_1", "title": "Q1", "club_id": "hall_1", "reward_cosmetic_id": "mat_one", "unlocks_npc_id": "npc_1",
      "objective": { "metric": "win_duel", "min_value": 1, "club_id": "hall_1" }
    }
  ]
})");
		dir.write_file("rivals.json", R"({
  "rivals": [
    {
      "id": "rev_1", "name": "Vex", "title": "Rival",
      "stages": [
        { "id": "rev_s0", "club_id": "hall_1", "deck_id": "s1", "greeting": "Let's go!", "duel_bgm": "rev_bgm" }
      ]
    }
  ]
})");

		const world::PackData pack = game::load_pack_from_directory(dir.path().string());
		CHECK(pack.author == "Test Author");
		CHECK(pack.version == "1.2.3");
		CHECK(pack.icon == "pack_icon");
		CHECK(pack.art_sheets.card_back == "backs");
		CHECK(pack.art_sheets.card_frames == "frames");
		CHECK(pack.crafting_shards.cost_rare == 175);
		CHECK(pack.shop_deals.reroll_cost == 15);
		CHECK(pack.foil_pricing.rare == 400);
		CHECK(pack.limited_entry_fees.keeper_draft_fee == 150);
		REQUIRE(pack.cosmetics.size() == 1);
		CHECK(pack.cosmetics[0].id == "mat_one");
		CHECK(pack.cosmetics[0].name == "Mat One");
		CHECK(pack.cosmetics[0].kind == world::CosmeticKind::playmat);
		CHECK(pack.cosmetics[0].price == 50);
		CHECK(pack.cosmetics[0].default_unlocked);
		CHECK(pack.cosmetics[0].primary_hex == "112233");
		REQUIRE(pack.limited_cubes.size() == 1);
		CHECK(pack.limited_cubes[0].id == "cube_one");
		CHECK(pack.limited_cubes[0].name == "Cube One");
		CHECK(pack.limited_cubes[0].singleton);
		CHECK(pack.limited_cubes[0].pack_count == 2);
		CHECK(pack.limited_cubes[0].pack_size == 2);
		CHECK(pack.limited_cubes[0].sealed_pool_size == 2);
		CHECK(pack.limited_cubes[0].card_ids == std::vector<std::string>{"unit_w", "copy_u"});
		CHECK(pack.decks[0].archetype_tag == "aggro");
		CHECK(pack.decks[0].difficulty_tag == "easy");
		CHECK(pack.decks[0].summary == "Fast start");
		REQUIRE(pack.clubs[0].room.has_value());
		CHECK(pack.clubs[0].room->theme_hex == "112233");
		CHECK(pack.clubs[0].room->carpet_hex == "223344");
		CHECK(pack.clubs[0].room->felt_hex == "334455");
		CHECK(pack.clubs[0].room->floor_tile_key == "tile_floor");
		CHECK(pack.clubs[0].room->table_tile_key == "tile_table");
		REQUIRE(pack.clubs[0].room->npc_slots.size() == 1);
		CHECK(pack.clubs[0].room->npc_slots[0].x == 3);
		CHECK(pack.clubs[0].room->npc_slots[0].y == 1);
		CHECK(pack.clubs[0].room->npc_slots[0].facing == world::FacingDirection::down);
		CHECK(pack.clubs[0].room_bgm == "room_theme");
		CHECK(pack.clubs[0].duel_bgm == "duel_theme");
		CHECK(pack.clubs[0].npcs[0].role == world::NpcRole::rival);
		CHECK(pack.clubs[0].npcs[0].duel_bgm == "riva_bgm");
		REQUIRE(pack.clubs[0].npcs[0].dialogue_variants.size() == 1);
		CHECK(pack.clubs[0].npcs[0].dialogue_variants[0].trigger ==
			  world::DialogueTrigger::after_loss);
		CHECK(pack.clubs[0].npcs[0].dialogue_variants[0].line == "Rematch?");
		REQUIRE(pack.puzzles[0].hints.size() == 2);
		CHECK(pack.puzzles[0].hints[0] == "First clue");
		CHECK(pack.puzzles[0].hints[1] == "Second clue");
		CHECK(pack.puzzles[0].par_actions == 3);
		REQUIRE(pack.pack_achievements.size() == 1);
		CHECK(pack.pack_achievements[0].id == "ach_1");
		CHECK(pack.pack_achievements[0].name == "Custom");
		CHECK(pack.pack_achievements[0].reward_currency == 30);
		REQUIRE(pack.pack_achievements[0].predicate.has_value());
		CHECK(pack.pack_achievements[0].predicate->metric == world::PredicateMetric::defeat_npc);
		CHECK(pack.pack_achievements[0].predicate->min_value == 1);
		CHECK(pack.pack_achievements[0].predicate->npc_id == "npc_1");
		REQUIRE(pack.pack_bounties.size() == 1);
		CHECK(pack.pack_bounties[0].id == "bty_1");
		CHECK(pack.pack_bounties[0].kind == world::BountyKind::win_duels);
		CHECK(pack.pack_bounties[0].label == "Win!");
		CHECK(pack.pack_bounties[0].target_value == 1);
		CHECK(pack.pack_bounties[0].reward_currency == 50);
		REQUIRE(pack.pack_bounties[0].predicate.has_value());
		CHECK(pack.pack_bounties[0].predicate->metric == world::PredicateMetric::win_with_color);
		CHECK(pack.pack_bounties[0].predicate->color == rules::ManaColor::white);
		REQUIRE(pack.quests.size() == 1);
		CHECK(pack.quests[0].id == "q_1");
		CHECK(pack.quests[0].title == "Q1");
		CHECK(pack.quests[0].club_id == "hall_1");
		CHECK(pack.quests[0].reward_cosmetic_id == "mat_one");
		CHECK(pack.quests[0].unlocks_npc_id == "npc_1");
		CHECK(pack.quests[0].objective.metric == world::PredicateMetric::win_duel);
		CHECK(pack.quests[0].objective.min_value == 1);
		CHECK(pack.quests[0].objective.club_id == "hall_1");
		REQUIRE(pack.rival_arcs.size() == 1);
		CHECK(pack.rival_arcs[0].id == "rev_1");
		CHECK(pack.rival_arcs[0].name == "Vex");
		CHECK(pack.rival_arcs[0].title == "Rival");
		REQUIRE(pack.rival_arcs[0].stages.size() == 1);
		CHECK(pack.rival_arcs[0].stages[0].id == "rev_s0");
		CHECK(pack.rival_arcs[0].stages[0].club_id == "hall_1");
		CHECK(pack.rival_arcs[0].stages[0].deck_id == "s1");
		CHECK(pack.rival_arcs[0].stages[0].greeting == "Let's go!");
		CHECK(pack.rival_arcs[0].stages[0].duel_bgm == "rev_bgm");
		const auto* unit = world::find_card(pack, "unit_w");
		REQUIRE(unit != nullptr);
		CHECK(unit->static_buffs[0].ward_delta == 1);
		CHECK(unit->cost_modifiers[0].generic_delta == -1);
		CHECK(unit->cost_modifiers[0].noncreature_only);
		CHECK(unit->static_rules[0].enters_tapped_scope ==
			  rules::PermanentScope::opponent_creatures);
		CHECK(unit->static_rules[0].prevent_opponent_lifegain);
		CHECK(unit->triggers[0].effects.size() == 2);
		const auto* copy = world::find_card(pack, "copy_u");
		REQUIRE(copy != nullptr);
		CHECK(copy->effects[0].kind == rules::EffectKind::create_token_copy);
		CHECK(copy->effects[0].amount == 1);
		CHECK(copy->effects[0].target == rules::EffectTarget::creature);
		CHECK(copy->effects[0].enters_tapped);
		CHECK(copy->effects[0].haste);
		CHECK(copy->effects[0].sacrifice_at_end_step);
		const auto* equip = world::find_card(pack, "equip_w");
		REQUIRE(equip != nullptr);
		CHECK(equip->grants_ward_cost == 2);
		const auto* buff = world::find_card(pack, "buff_w");
		REQUIRE(buff != nullptr);
		CHECK(buff->effects[0].kind == rules::EffectKind::buff_until_eot);
		CHECK(buff->effects[0].power_delta == 2);
		CHECK(buff->effects[0].toughness_delta == 0);
		CHECK(buff->effects[0].target == rules::EffectTarget::creature);
		CHECK(buff->effects[0].grants_keywords.has(rules::Keyword::flying));
	}

	SUBCASE("negative load_pack_from_directory rejects bad files, multi-error aggregation, and bad "
			"Wave 2A keys")
	{
		TempPackDir missing("missing_dir");
		CHECK_THROWS_AS(game::load_pack_from_directory((missing.path() / "nope").string()),
						std::runtime_error);

		TempPackDir bad("bad_w2a");
		write_base_v1_pack(bad);
		bad.write_file(
			"achievements.json",
			R"({"achievements":[{"id":"a1","name":"A","extra":1,"predicate":{"metric":"wins","min_value":1}}]})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad.path().string()), std::runtime_error);

		bad.write_file(
			"achievements.json",
			R"({"achievements":[{"id":"a1","name":"A","predicate":{"metric":"wins","min_value":1}}]})");
		bad.write_file("pack.json", R"({
  "schema_version": 1, "id": "synth_v1", "display_name": "Bad", "currency_name": "T",
  "min_deck_size": 4, "max_copies_per_card": 4, "starter_decks": ["starter_one"],
  "shop_deals": { "deal_count": 99, "bogus": 1 }
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad.path().string()), std::runtime_error);

		// Multi-error aggregation lists multiple diagnostics when unvalidated loads cleanly.
		TempPackDir multi("multi_err");
		write_base_v1_pack(multi);
		multi.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "P", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "G", "cost": "W", "type": "creature", "power": -1, "toughness": 0 }
  ]
})");
		multi.write_file("quests.json", R"({
  "quests": [
    { "id": "q_bad", "title": "Bad", "club_id": "missing_club", "objective": { "metric": "wins", "min_value": 0 } }
  ]
})");
		CHECK_NOTHROW(game::load_pack_from_directory_unvalidated(multi.path().string()));
		bool threw_multi = false;
		try
		{
			(void)game::load_pack_from_directory(multi.path().string());
		}
		catch (const std::runtime_error& ex)
		{
			const std::string msg = ex.what();
			CAPTURE(msg);
			threw_multi = (msg.find("validation errors") != std::string::npos) &&
						  (msg.find("unit_w") != std::string::npos) &&
						  (msg.find("q_bad") != std::string::npos);
		}
		CHECK(threw_multi);
	}

	SUBCASE("multi-root discover_staged_packs source tags, canonical dedup, duplicate quarantine, "
			"and persisted active pack")
	{
		TempPackDir bundled("mr_bundled");
		TempPackDir extra("mr_extra");

		const auto write_manifest =
			[](const TempPackDir& root, std::string_view rel, std::string_view id)
		{
			root.write_file(rel, std::string("{\"schema_version\":1,\"id\":\"") + std::string(id) +
									 "\",\"display_name\":\"" + std::string(id) +
									 "\",\"currency_name\":\"C\",\"min_deck_size\":4,\"max_copies_"
									 "per_card\":4,\"starter_decks\":[\"s\"]}");
		};
		write_manifest(bundled, "packs/alpha_pack/pack.json", "alpha_pack");
		write_manifest(bundled, "packs/shared_id/pack.json", "shared_id");
		write_manifest(extra, "shared_id/pack.json", "shared_id");
		write_manifest(extra, "extra_only/pack.json", "extra_only");

		// Canonical dedup: passing bundled/packs as extra_packs_dir does not duplicate alpha_pack.
		const auto deduped = game::discover_staged_packs(
			bundled.path().string(), (bundled.path() / "packs").string(), false);
		CHECK(deduped.size() == 2);

		// Cross-root discovery tags source and quarantines duplicate ID.
		const auto merged =
			game::discover_staged_packs(bundled.path().string(), extra.path().string(), false);
		REQUIRE(merged.size() == 4);
		int shared_valid = 0;
		int shared_invalid = 0;
		for (const auto& info : merged)
		{
			if (info.id == "alpha_pack")
			{
				CHECK(info.valid);
				CHECK(info.source == "bundled");
			}
			else if (info.id == "extra_only")
			{
				CHECK(info.valid);
				CHECK(info.source == "extra");
			}
			else if (info.id == "shared_id")
			{
				if (info.valid)
					++shared_valid;
				else
				{
					++shared_invalid;
					CHECK(info.source == "extra");
					CHECK(info.error_summary.find("duplicate") != std::string::npos);
				}
			}
		}
		CHECK(shared_valid == 1);
		CHECK(shared_invalid == 1);

		// Isolated read_active_pack_id check with a non-default slug.
		TempPackDir active_root("active_pack_isolated");
		active_root.write_file("active_pack.json", R"({"active_pack":"custom_alpha"})");
		CHECK(game::read_active_pack_id(active_root.path().string()) == "custom_alpha");

		// Persisted active_pack.json round-trip in an isolated temp directory.
		TempPackDir persisted_dir("persisted_active_pack_isolated");
		const std::string dir_utf8 = labrador::path_to_utf8(persisted_dir.path());
		CHECK(game::persisted_active_pack_path(dir_utf8).find("active_pack.json") !=
			  std::string::npos);
		CHECK_THROWS_AS(game::write_persisted_active_pack_id("../escape", dir_utf8),
						std::runtime_error);
		game::write_persisted_active_pack_id("test_pack_alpha", dir_utf8);
		CHECK(game::read_persisted_active_pack_id(dir_utf8) == "test_pack_alpha");
		game::write_persisted_active_pack_id("test_pack_beta", dir_utf8);
		CHECK(game::read_persisted_active_pack_id(dir_utf8) == "test_pack_beta");
	}
}

TEST_CASE("Wave 2B purchased_shop_deals persistence, foil_upgrade target_card_id loading, and "
		  "non-ASCII pack quarantine")
{
	SUBCASE("save_io v9 persists optional purchased_shop_deals, v8 omits it, and v7 rejects it")
	{
		TempPackDir dir("v8_deals");
		write_base_v2_pack(dir);
		const world::PackData pack = game::load_pack_from_directory(dir.path().string());

		world::CampaignSave save = world::make_new_game_save(pack, "starter_v2");
		save.purchased_shop_deals = {
			world::shop_deal_key(world::ShopDealKind::single_card, "unit_uncommon"),
			world::shop_deal_key(world::ShopDealKind::booster, "starter_pack"),
		};
		const std::string json = game::serialize_campaign_save(save);
		CHECK(json.find("\"purchased_shop_deals\"") != std::string::npos);

		const world::CampaignSave rt = game::parse_campaign_save(json, "rt_deals.json");
		CHECK(rt.schema_version == world::current_save_schema_version);
		CHECK(rt.purchased_shop_deals == save.purchased_shop_deals);

		// Explicit v8 save JSON omitting optional purchased_shop_deals loads cleanly.
		const std::string explicit_v8_no_deals = R"({
  "schema_version": 8,
  "pack_id": "synth_v2",
  "selected_deck_id": "starter_v2",
  "currency": 0,
  "wins": 0,
  "losses": 0,
  "draws": 0,
  "defeated_npc_ids": [],
  "earned_badge_club_ids": [],
  "collection": {},
  "custom_decks": [],
  "active_deck_slot": 0,
  "pending_bonus_boosters": [],
  "champion_defeated": false,
  "sfx_volume": 0.8,
  "music_volume": 0.6,
  "muted": false,
  "display_filter": "off",
  "reduce_motion": false,
  "tournaments_won": 0,
  "best_tournament_round": 0,
  "current_win_streak": 0,
  "best_win_streak": 0,
  "total_damage_dealt": 0,
  "total_spells_cast": 0,
  "total_creatures_summoned": 0,
  "rematch_defeated_npc_ids": [],
  "ai_speed": "normal",
  "solved_puzzle_ids": [],
  "limited_runs_completed": 0,
  "limited_trophies": 0,
  "best_limited_wins": 0,
  "unlocked_achievement_ids": [],
  "active_bounties": [],
  "bounty_rotation_seed": 42,
  "bounty_reroll_available": true,
  "bounties_completed": 0,
  "skirmishes_played": 0,
  "modifier_cups_won": 0,
  "colorblind_mode": false,
  "rumble_enabled": true,
  "bounty_streak": 0,
  "pity_uncommon": 0,
  "pity_rare": 0,
  "crafting_shards": 0,
  "shop_rotation_seed": 0,
  "duels_since_shop_refresh": 0,
  "completed_quest_ids": [],
  "quest_progress": {},
  "unlocked_cosmetic_ids": [],
  "foil_card_ids": [],
  "equipped_playmat_id": "",
  "equipped_card_back_id": "",
  "equipped_avatar_id": "",
  "rival_stage_progress": {},
  "puzzle_best_actions": {},
  "sfx_muted": false,
  "music_muted": false,
  "high_contrast": false,
  "large_text": false,
  "tap_only_mode": false,
  "left_handed_hud": false,
  "casual_assist": false,
  "auto_resume_on_launch": false
})";
		const world::CampaignSave loaded_v8 =
			game::parse_campaign_save(explicit_v8_no_deals, "legacy_v8_no_deals.json");
		CHECK(loaded_v8.schema_version == 8);
		CHECK(loaded_v8.purchased_shop_deals.empty());

		// Existing v9 save JSON omitting optional purchased_shop_deals still loads cleanly.
		const std::size_t key_pos = json.find("\"purchased_shop_deals\"");
		REQUIRE(key_pos != std::string::npos);
		const std::size_t line_start = json.rfind('\n', key_pos);
		const std::size_t arr_end = json.find(']', key_pos);
		const std::size_t comma_pos = json.find(',', arr_end);
		REQUIRE(line_start != std::string::npos);
		REQUIRE(arr_end != std::string::npos);
		REQUIRE(comma_pos != std::string::npos);
		std::string legacy_v9 = json;
		legacy_v9.erase(line_start, (comma_pos + 1u) - line_start);
		REQUIRE(legacy_v9.find("purchased_shop_deals") == std::string::npos);

		const world::CampaignSave loaded_legacy =
			game::parse_campaign_save(legacy_v9, "legacy_v9_no_deals.json");
		CHECK(loaded_legacy.schema_version == world::current_save_schema_version);
		CHECK(loaded_legacy.purchased_shop_deals.empty());

		// sanitize_save filters bogus entries and deduplicates valid ones.
		world::CampaignSave dirty = rt;
		dirty.purchased_shop_deals.push_back("single_card:unit_uncommon");
		dirty.purchased_shop_deals.push_back("single_card:land_w");
		dirty.purchased_shop_deals.push_back("single_card:missing");
		dirty.purchased_shop_deals.push_back("booster:missing");
		dirty.purchased_shop_deals.push_back("bogus:entry");
		world::sanitize_save(dirty, pack);
		CHECK(dirty.purchased_shop_deals == save.purchased_shop_deals);

		// v7 JSON must reject purchased_shop_deals (min_version = 8).
		const std::string v7_bad =
			R"({"schema_version":7,"pack_id":"synth_v2","selected_deck_id":"starter_v2","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":0,"limited_trophies":0,"best_limited_wins":0,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":0,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true,"bounty_streak":0,"pity_uncommon":0,"pity_rare":0,"purchased_shop_deals":[]})";
		CHECK_THROWS_AS(game::parse_campaign_save(v7_bad, "bad_v7_deals.json"), std::runtime_error);
	}

	SUBCASE("load_cosmetics parses target_card_id and validates foil_upgrade constraints")
	{
		TempPackDir dir("cosmetic_target");
		write_base_v2_pack(dir);
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v2",
  "display_name": "Synthetic V2",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_v2"],
  "cosmetics": [
    { "id": "foil_targeted", "name": "Shiny Scout", "kind": "foil_upgrade", "price": 100, "target_card_id": "unit_uncommon" },
    { "id": "foil_untargeted", "name": "Any Foil", "kind": "foil_upgrade", "price": 120 }
  ]
})");
		const world::PackData pack = game::load_pack_from_directory(dir.path().string());
		REQUIRE(pack.cosmetics.size() == 2);
		CHECK(pack.cosmetics[0].target_card_id == "unit_uncommon");
		CHECK(pack.cosmetics[1].target_card_id.empty());

		// Non-foil_upgrade cosmetic setting target_card_id must fail validation.
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v2",
  "display_name": "Synthetic V2",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_v2"],
  "cosmetics": [
    { "id": "bad_mat", "name": "Bad Mat", "kind": "playmat", "price": 100, "target_card_id": "unit_uncommon" }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);

		// foil_upgrade targeting basic land must fail validation.
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v2",
  "display_name": "Synthetic V2",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_v2"],
  "cosmetics": [
    { "id": "bad_foil_land", "name": "Bad Foil", "kind": "foil_upgrade", "price": 100, "target_card_id": "land_w" }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);
	}

	SUBCASE("discover_staged_packs quarantines non-ASCII pack directory names without aborting "
			"discovery")
	{
		TempPackDir root("non_ascii_discover");
		root.write_file("packs/valid_pack/pack.json", R"({
  "schema_version": 1,
  "id": "valid_pack",
  "display_name": "Valid Pack",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["s"]
})");
		const std::filesystem::path non_ascii_manifest =
			root.path() / labrador::path_from_utf8("packs/caf\xC3\xA9_pack/pack.json");
		std::filesystem::create_directories(non_ascii_manifest.parent_path());
		{
			std::ofstream out(non_ascii_manifest, std::ios::binary | std::ios::trunc);
			REQUIRE(out.is_open());
			out << R"({"schema_version":1,"id":"cafe_pack","display_name":"Cafe","currency_name":"Coins","min_deck_size":4,"max_copies_per_card":4,"starter_decks":["s"]})";
			REQUIRE(out.good());
		}

		std::vector<game::StagedPackInfo> staged;
		REQUIRE_NOTHROW(staged = game::discover_staged_packs(root.path().string(), "", false));
		REQUIRE(staged.size() == 2);

		bool saw_valid = false;
		bool saw_quarantined = false;
		for (const game::StagedPackInfo& info : staged)
		{
			if (info.id == "valid_pack")
			{
				saw_valid = info.valid;
			}
			else if (!info.valid)
			{
				saw_quarantined = true;
			}
		}
		CHECK(saw_valid);
		CHECK(saw_quarantined);
	}
}

TEST_CASE("Wave 2C pack_loader parses all v4.0 fields and rejects unknown keys")
{
	SUBCASE("valid v4.0 pack parses cleanly")
	{
		TempPackDir dir("v4_full");
		write_base_v1_pack(dir);
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Plains", "cost": "0", "type": "land", "produces": "W" },
    {
      "id": "unit_w", "name": "Bastion Knight", "cost": "1W", "type": "creature",
      "power": 2, "toughness": 2,
      "protection_colors": ["R", "B"],
      "replacements": [
        { "kind": "enters_with_plus_counters", "amount": 1, "controller_only": true, "self_only": true }
      ],
      "static_buffs": [
        { "scope": "friendly_creatures", "protection_colors": ["U"] }
      ],
      "activated_abilities": [
        { "label": "Pulse", "charge_cost": 1, "effect": { "kind": "add_shield_counters", "amount": 1, "target": "friendly_creature" } }
      ],
      "triggers": [
        { "event": "when_leaves_battlefield", "effect": { "kind": "gain_life", "amount": 2 } }
      ]
    },
    {
      "id": "equip_w", "name": "Sun Shield", "cost": "1", "type": "artifact",
      "is_equipment": true, "equip_cost": "1", "grants_protection_colors": ["R"]
    },
    {
      "id": "fog_w", "name": "Safe Mist", "cost": "W", "type": "instant",
      "flashback_cost": "2W",
      "effect": { "kind": "prevent_combat_damage" }
    },
    {
      "id": "kw_sp", "name": "Sky Lesson", "cost": "W", "type": "sorcery",
      "effect": { "kind": "add_keyword_counter", "target": "friendly_creature", "grants_keywords": ["flying"] }
    },
    {
      "id": "saga_w", "name": "Old Scroll", "cost": "1W", "type": "enchantment",
      "saga_chapters": [
        { "chapter": 1, "label": "I", "effect": { "kind": "gain_life", "amount": 1 } },
        { "chapter": 2, "label": "II", "effect": { "kind": "draw_cards", "amount": 1 } }
      ]
    }
  ]
})");
		dir.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "hall_one", "name": "Hall One", "badge_name": "First Crest",
      "modifiers": ["tribal"],
      "master_modifier": "turbo_mana",
      "master_modifiers": ["fast_start"],
      "room": {
        "grid": [
          "#########",
          "#..N....#",
          "#..C....#",
          "#..C....#",
          "#..C....#",
          "#..C....#",
          "#..C....#",
          "####D####"
        ],
        "npc_slots": [ { "x": 3, "y": 1, "facing": "down" } ]
      },
      "props": [
        { "id": "sign_1", "kind": "sign", "x": 1, "y": 1, "label": "Tip", "tip_line": "Hi!", "sprite_key": "prop_sign", "solid": true }
      ],
      "npcs": [
        {
          "id": "npc_one", "name": "Rowan", "title": "Host",
          "deck_id": "starter_one", "master_deck_id": "starter_one",
          "master_ai_tier": "master",
          "greeting": "Ready?",
          "post_defeat_greeting": "Again?",
          "ambient_lines": ["Nice deck.", "Good luck."],
          "reward_currency": 25,
          "unlock_condition": { "min_badges": 0, "require_champion": false, "min_tournaments_won": 0, "min_win_streak": 0, "min_collection_pct": 10, "hidden_until_unlocked": false },
          "secret_slot": { "x": 5, "y": 2, "facing": "left" },
          "rule_overrides": {
            "sides": [
              { "starting_life": 18, "starting_hand_size": 6, "emblems": [ { "id": "emb_1", "label": "Aura", "static_buffs": [ { "scope": "friendly_creatures", "power_delta": 1 } ] } ] },
              { "starting_life": 22 }
            ]
          }
        }
      ]
    }
  ]
})");
		dir.write_file("puzzles.json", R"({
  "puzzles": [
    {
      "id": "pz_v4", "title": "Survive V4", "difficulty": "medium",
      "goal": "survive",
      "starting_active_player": 1,
      "is_lesson": true,
      "modifiers": ["fast_start"],
      "overrides": { "sides": [ { "starting_life": 5 }, { "starting_life": 10 } ] },
      "starting_stack": [
        { "card_id": "fog_w", "controller": 1, "from_flashback": true }
      ],
      "player": {
        "life": 5,
        "exile": ["kw_sp"],
        "battlefield": [
          {
            "card_id": "unit_w",
            "minus_one_counters": 1,
            "shield_counters": 2,
            "keyword_counters": ["vigilance"],
            "stun_counters": 1,
            "charge_counters": 3
          },
          {
            "card_id": "saga_w",
            "saga_lore_counters": 1
          }
        ]
      },
      "opponent": { "life": 10 }
    }
  ]
})");
		const world::PackData pack = game::load_pack_from_directory(dir.path().string());
		const auto* unit = world::find_card(pack, "unit_w");
		REQUIRE(unit != nullptr);
		CHECK(unit->protection_colors.has(rules::ManaColor::red));
		CHECK(unit->protection_colors.has(rules::ManaColor::black));
		REQUIRE(unit->replacements.size() == 1);
		CHECK(unit->replacements[0].kind == rules::ReplacementKind::enters_with_plus_counters);
		CHECK(unit->replacements[0].amount == 1);
		CHECK(unit->replacements[0].controller_only);
		CHECK(unit->replacements[0].self_only);
		REQUIRE(unit->static_buffs.size() == 1);
		CHECK(unit->static_buffs[0].scope == rules::StaticBuffScope::friendly_creatures);
		CHECK(unit->static_buffs[0].protection_colors.has(rules::ManaColor::blue));
		REQUIRE(unit->activated_abilities.size() == 1);
		CHECK(unit->activated_abilities[0].label == "Pulse");
		CHECK(unit->activated_abilities[0].charge_cost == 1);
		CHECK(unit->activated_abilities[0].effects[0].kind ==
			  rules::EffectKind::add_shield_counters);
		CHECK(unit->activated_abilities[0].effects[0].amount == 1);
		CHECK(unit->activated_abilities[0].effects[0].target ==
			  rules::EffectTarget::friendly_creature);
		REQUIRE(unit->triggers.size() == 1);
		CHECK(unit->triggers[0].event == rules::TriggerEvent::when_leaves_battlefield);
		CHECK(unit->triggers[0].effects[0].kind == rules::EffectKind::gain_life);
		CHECK(unit->triggers[0].effects[0].amount == 2);
		const auto* eq = world::find_card(pack, "equip_w");
		REQUIRE(eq != nullptr);
		CHECK(eq->is_equipment);
		CHECK(rules::format_mana_cost(eq->equip_cost) == "1");
		CHECK(eq->grants_protection_colors.has(rules::ManaColor::red));
		const auto* fog = world::find_card(pack, "fog_w");
		REQUIRE(fog != nullptr);
		REQUIRE(fog->flashback_cost.has_value());
		CHECK(rules::format_mana_cost(*fog->flashback_cost) == "2W");
		CHECK(fog->effects[0].kind == rules::EffectKind::prevent_combat_damage);
		const auto* kw_sp = world::find_card(pack, "kw_sp");
		REQUIRE(kw_sp != nullptr);
		CHECK(kw_sp->effects[0].kind == rules::EffectKind::add_keyword_counter);
		CHECK(kw_sp->effects[0].target == rules::EffectTarget::friendly_creature);
		CHECK(kw_sp->effects[0].grants_keywords.has(rules::Keyword::flying));
		const auto* saga = world::find_card(pack, "saga_w");
		REQUIRE(saga != nullptr);
		REQUIRE(saga->saga_chapters.size() == 2);
		CHECK(saga->saga_chapters[0].chapter == 1);
		CHECK(saga->saga_chapters[0].label == "I");
		CHECK(saga->saga_chapters[0].effects[0].kind == rules::EffectKind::gain_life);
		CHECK(saga->saga_chapters[0].effects[0].amount == 1);
		CHECK(saga->saga_chapters[1].chapter == 2);
		CHECK(saga->saga_chapters[1].label == "II");
		CHECK(saga->saga_chapters[1].effects[0].kind == rules::EffectKind::draw_cards);
		CHECK(saga->saga_chapters[1].effects[0].amount == 1);

		CHECK(pack.clubs[0].effective_modifiers().has(rules::ModifierFlag::tribal));
		CHECK(pack.clubs[0].effective_master_modifiers().has(rules::ModifierFlag::turbo_mana));
		CHECK(pack.clubs[0].effective_master_modifiers().has(rules::ModifierFlag::fast_start));
		REQUIRE(pack.clubs[0].props.size() == 1);
		CHECK(pack.clubs[0].props[0].kind == world::ClubPropKind::sign);

		const auto& npc = pack.clubs[0].npcs[0];
		CHECK(npc.post_defeat_greeting == "Again?");
		CHECK(npc.ambient_lines.size() == 2);
		CHECK(npc.master_deck_id == "starter_one");
		CHECK(npc.master_ai_tier == rules::AiDifficulty::master);
		REQUIRE(npc.unlock_condition.has_value());
		CHECK(npc.unlock_condition->min_collection_pct == 10);
		REQUIRE(npc.secret_slot.has_value());
		CHECK(npc.secret_slot->x == 5);
		CHECK(npc.rule_overrides.sides[0].starting_life == 18);
		CHECK(npc.rule_overrides.sides[0].starting_hand_size == 6);
		REQUIRE(npc.rule_overrides.sides[0].emblems.size() == 1);
		CHECK(npc.rule_overrides.sides[0].emblems[0].id == "emb_1");
		CHECK(npc.rule_overrides.sides[0].emblems[0].label == "Aura");
		REQUIRE(npc.rule_overrides.sides[0].emblems[0].static_buffs.size() == 1);
		CHECK(npc.rule_overrides.sides[0].emblems[0].static_buffs[0].scope ==
			  rules::StaticBuffScope::friendly_creatures);
		CHECK(npc.rule_overrides.sides[0].emblems[0].static_buffs[0].power_delta == 1);
		CHECK(npc.rule_overrides.sides[1].starting_life == 22);

		REQUIRE(pack.puzzles.size() == 1);
		const auto& pz = pack.puzzles[0];
		CHECK(pz.goal == rules::PuzzleGoal::survive);
		CHECK(pz.starting_active_player == 1);
		CHECK(pz.is_lesson);
		CHECK(pz.modifiers.has(rules::ModifierFlag::fast_start));
		CHECK(pz.overrides.sides[0].starting_life == 5);
		CHECK(pz.overrides.sides[1].starting_life == 10);
		CHECK(pz.player.exile == std::vector<std::string>{"kw_sp"});
		CHECK(pz.player.battlefield[0].minus_one_counters == 1);
		CHECK(pz.player.battlefield[0].shield_counters == 2);
		CHECK(pz.player.battlefield[0].keyword_counters.has(rules::Keyword::vigilance));
		CHECK(pz.player.battlefield[0].stun_counters == 1);
		CHECK(pz.player.battlefield[0].charge_counters == 3);
		CHECK(pz.player.battlefield[1].saga_lore_counters == 1);
		REQUIRE(pz.starting_stack.size() == 1);
		CHECK(pz.starting_stack[0].from_flashback);
	}

	SUBCASE("unknown keys and invalid rule_overrides.sides length rejected")
	{
		TempPackDir dir("v4_bad_rep");
		write_base_v1_pack(dir);
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "P", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "G", "cost": "1W", "type": "creature", "power": 1, "toughness": 1,
      "replacements": [ { "kind": "enters_with_plus_counters", "amount": 1, "bogus": true } ] }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(dir.path().string()), std::runtime_error);

		TempPackDir bad_prop("v4_bad_prop");
		write_base_v1_pack(bad_prop);
		bad_prop.write_file("clubs.json", R"({
  "clubs": [
    { "id": "hall_one", "name": "H", "badge_name": "B",
      "props": [ { "id": "s1", "kind": "sign", "x": 1, "y": 1, "extra": 1 } ],
      "npcs": [ { "id": "npc_one", "name": "R", "title": "H", "deck_id": "starter_one", "greeting": "Hi", "reward_currency": 10 } ] }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_prop.path().string()),
						std::runtime_error);

		TempPackDir bad_sides("v4_bad_sides");
		write_base_v1_pack(bad_sides);
		bad_sides.write_file("clubs.json", R"({
  "clubs": [
    { "id": "hall_one", "name": "H", "badge_name": "B",
      "npcs": [ { "id": "npc_one", "name": "R", "title": "H", "deck_id": "starter_one", "greeting": "Hi", "reward_currency": 10,
        "rule_overrides": { "sides": [ { "starting_life": 15 } ] } } ] }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_sides.path().string()),
						std::runtime_error);

		TempPackDir bad_unlock("v4_bad_unlock");
		write_base_v1_pack(bad_unlock);
		bad_unlock.write_file("clubs.json", R"({
  "clubs": [
    { "id": "hall_one", "name": "H", "badge_name": "B",
      "npcs": [ { "id": "npc_one", "name": "R", "title": "H", "deck_id": "starter_one", "greeting": "Hi", "reward_currency": 10,
        "unlock_condition": { "min_badges": 1, "extra": true } } ] }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_unlock.path().string()),
						std::runtime_error);

		TempPackDir bad_stack("v4_bad_stack");
		write_base_v1_pack(bad_stack);
		bad_stack.write_file("puzzles.json", R"({
  "puzzles": [
    { "id": "p1", "title": "P", "difficulty": "easy",
      "starting_stack": [ { "card_id": "unit_w", "bogus": 1 } ],
      "player": { "life": 10 }, "opponent": { "life": 10 } }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_stack.path().string()),
						std::runtime_error);
	}
}

TEST_CASE("P2 (3,1) declarative tutorial.json loading, strict validation, and hint matching")
{
	SUBCASE("demo pack tutorial.json loads cleanly with valid <=46-char portrait hints")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		REQUIRE(pack.has_tutorial);
		CHECK(pack.tutorial.seed == 1001u);
		CHECK(pack.tutorial.tutor_npc.id == "tutorial_coach_rowan");
		CHECK_FALSE(pack.tutorial.tutor_npc.name.empty());
		CHECK_FALSE(pack.tutorial.player.hand.empty());
		CHECK_FALSE(pack.tutorial.player.battlefield.empty());
		CHECK_FALSE(pack.tutorial.opponent.battlefield.empty());
		CHECK_FALSE(pack.tutorial.hints.empty());
		for (const world::TutorialHintRule& rule : pack.tutorial.hints)
		{
			CHECK_FALSE(rule.text.empty());
			CHECK(rule.text.size() <= world::max_tutorial_hint_length);
		}
		const auto diags = world::lint_pack(pack);
		for (const world::PackDiagnostic& diag : diags)
		{
			CHECK(diag.file != "tutorial.json");
		}
	}

	SUBCASE("pack without tutorial.json leaves has_tutorial false")
	{
		TempPackDir dir("no_tutorial");
		write_base_v1_pack(dir);
		const world::PackData pack = game::load_pack_from_directory(dir.path().string());
		CHECK_FALSE(pack.has_tutorial);
	}

	SUBCASE("unknown keys in tutorial.json objects are rejected with file and field name")
	{
		auto expect_error_contains = [](const TempPackDir& dir, std::string_view expected_file,
										std::string_view expected_field)
		{
			try
			{
				(void)game::load_pack_from_directory(dir.path().string());
				FAIL("Expected std::runtime_error for invalid tutorial.json");
			}
			catch (const std::runtime_error& err)
			{
				const std::string msg = err.what();
				CHECK(msg.find(expected_file) != std::string::npos);
				CHECK(msg.find(expected_field) != std::string::npos);
			}
		};

		TempPackDir bad_root("tut_bad_root");
		write_base_v1_pack(bad_root);
		bad_root.write_file("tutorial.json", R"({
  "extra_root": true,
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20, "hand": ["land_w"] },
  "opponent": { "life": 10 }
})");
		expect_error_contains(bad_root, "tutorial.json", "extra_root");

		TempPackDir bad_npc("tut_bad_npc");
		write_base_v1_pack(bad_npc);
		bad_npc.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach", "extra_npc": 1 },
  "player": { "life": 20 },
  "opponent": { "life": 10 }
})");
		expect_error_contains(bad_npc, "tutorial.json", "extra_npc");

		TempPackDir bad_player("tut_bad_player");
		write_base_v1_pack(bad_player);
		bad_player.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20, "extra_side": 1 },
  "opponent": { "life": 10 }
})");
		expect_error_contains(bad_player, "tutorial.json", "extra_side");

		TempPackDir bad_hint("tut_bad_hint");
		write_base_v1_pack(bad_hint);
		bad_hint.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 },
  "hints": [ { "text": "Play a land.", "bogus_pred": true } ]
})");
		expect_error_contains(bad_hint, "tutorial.json", "bogus_pred");
	}

	SUBCASE("hint length > 46, empty text, invalid card IDs, and invalid turn ranges are rejected")
	{
		TempPackDir long_hint("tut_long_hint");
		write_base_v1_pack(long_hint);
		long_hint.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20, "hand": ["land_w"] },
  "opponent": { "life": 10 },
  "hints": [ { "text": "12345678901234567890123456789012345678901234567" } ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(long_hint.path().string()),
						std::runtime_error);

		TempPackDir empty_hint("tut_empty_hint");
		write_base_v1_pack(empty_hint);
		empty_hint.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 },
  "hints": [ { "text": "" } ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(empty_hint.path().string()),
						std::runtime_error);

		TempPackDir bad_player_card("tut_bad_p_card");
		write_base_v1_pack(bad_player_card);
		bad_player_card.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20, "hand": ["nonexistent_card"] },
  "opponent": { "life": 10 }
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_player_card.path().string()),
						std::runtime_error);

		TempPackDir bad_opp_card("tut_bad_o_card");
		write_base_v1_pack(bad_opp_card);
		bad_opp_card.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10, "battlefield": [ { "card_id": "missing_opp" } ] }
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_opp_card.path().string()),
						std::runtime_error);

		TempPackDir bad_turn_range("tut_bad_turn_range");
		write_base_v1_pack(bad_turn_range);
		bad_turn_range.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 },
  "hints": [ { "min_turn": 3, "max_turn": 2, "text": "Bad range." } ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_turn_range.path().string()),
						std::runtime_error);

		TempPackDir bad_min_turn("tut_bad_min_turn");
		write_base_v1_pack(bad_min_turn);
		bad_min_turn.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 },
  "hints": [ { "min_turn": 0, "text": "Zero turn." } ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_min_turn.path().string()),
						std::runtime_error);
	}

	SUBCASE("invalid enum values, lint errors, asset slug errors, and soft-lint warnings")
	{
		auto expect_load_error = [](const TempPackDir& dir, std::string_view expected_substr)
		{
			try
			{
				(void)game::load_pack_from_directory(dir.path().string());
				FAIL("Expected std::runtime_error containing: " << expected_substr);
			}
			catch (const std::runtime_error& err)
			{
				const std::string msg = err.what();
				CAPTURE(msg);
				CHECK(msg.find(expected_substr) != std::string::npos);
			}
		};

		TempPackDir bad_role("tut_bad_role");
		write_base_v1_pack(bad_role);
		bad_role.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach", "role": "wizard" },
  "player": { "life": 20 },
  "opponent": { "life": 10 }
})");
		expect_load_error(bad_role, "role");

		TempPackDir bad_ai("tut_bad_ai");
		write_base_v1_pack(bad_ai);
		bad_ai.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach", "ai_tier": "mythic" },
  "player": { "life": 20 },
  "opponent": { "life": 10 }
})");
		expect_load_error(bad_ai, "ai_tier");

		TempPackDir bad_phase("tut_bad_phase");
		write_base_v1_pack(bad_phase);
		bad_phase.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 },
  "hints": [ { "phase": "bogus_phase", "text": "Wait." } ]
})");
		expect_load_error(bad_phase, "phase");

		TempPackDir bad_npc_id("tut_bad_npc_id");
		write_base_v1_pack(bad_npc_id);
		bad_npc_id.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "Bad Slug!", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 }
})");
		expect_load_error(bad_npc_id, "tutor_npc.id");

		TempPackDir bad_npc_name("tut_bad_npc_name");
		write_base_v1_pack(bad_npc_name);
		bad_npc_name.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "" },
  "player": { "life": 20 },
  "opponent": { "life": 10 }
})");
		expect_load_error(bad_npc_name, "tutor_npc.name");

		TempPackDir bad_portrait("tut_bad_portrait");
		write_base_v1_pack(bad_portrait);
		bad_portrait.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach", "portrait": "../escape" },
  "player": { "life": 20 },
  "opponent": { "life": 10 }
})");
		expect_load_error(bad_portrait, "tutor_npc.portrait");

		TempPackDir bad_bgm("tut_bad_bgm");
		write_base_v1_pack(bad_bgm);
		bad_bgm.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach", "duel_bgm": "../escape" },
  "player": { "life": 20 },
  "opponent": { "life": 10 }
})");
		expect_load_error(bad_bgm, "tutor_npc.duel_bgm");

		TempPackDir bad_max_turn("tut_bad_max_turn");
		write_base_v1_pack(bad_max_turn);
		bad_max_turn.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 },
  "hints": [ { "max_turn": 0, "text": "Zero max." } ]
})");
		expect_load_error(bad_max_turn, "max_turn");

		TempPackDir warn_dir("tut_soft_lint");
		write_base_v1_pack(warn_dir);
		warn_dir.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 }
})");
		const world::PackData warn_pack =
			game::load_pack_from_directory_unvalidated(warn_dir.path().string());
		const auto diags = world::lint_pack(warn_pack);
		bool saw_hints_warn = false;
		bool saw_empty_player_warn = false;
		for (const world::PackDiagnostic& d : diags)
		{
			if (d.file == "tutorial.json" && d.severity == world::PackDiagnosticSeverity::warning)
			{
				if (d.field == "hints")
					saw_hints_warn = true;
				if (d.field == "player")
					saw_empty_player_warn = true;
			}
		}
		CHECK(saw_hints_warn);
		CHECK(saw_empty_player_warn);
	}

	SUBCASE(
		"declarative hint matching selects first matching rule and returns nullopt when unmatched")
	{
		TempPackDir dir("tut_match");
		write_base_v1_pack(dir);
		dir.write_file("tutorial.json", R"({
  "seed": 777,
  "tutor_npc": { "id": "coach_one", "name": "Coach One" },
  "player": { "life": 20, "hand": ["land_w", "unit_w"], "library": ["land_w", "unit_w"] },
  "opponent": { "life": 10, "battlefield": [ { "card_id": "unit_w" } ] },
  "hints": [
    { "targeting": true, "text": "Pick a target." },
    { "stack_nonempty": true, "has_castable_spell": false, "text": "Tap RESOLVE now." },
    { "phase": "main_1", "min_turn": 1, "max_turn": 1, "has_playable_land": true, "has_selected_hand": false, "text": "Play your first land." },
    { "phase": "combat_attackers", "has_attackers": true, "text": "Swing with attackers." }
  ]
})");
		const world::PackData pack = game::load_pack_from_directory(dir.path().string());
		REQUIRE(pack.has_tutorial);
		CHECK(pack.tutorial.seed == 777u);

		// Targeting rule wins first.
		CHECK(world::match_tutorial_hint(pack.tutorial, rules::Phase::main_1, 1, true, false, false,
										 true, true, true) == "Pick a target.");
		// Stack rule matches when targeting is false.
		CHECK(world::match_tutorial_hint(pack.tutorial, rules::Phase::main_1, 2, false, false, true,
										 false, false, false) == "Tap RESOLVE now.");
		// Turn-bounded main_1 land rule matches turn 1 but not turn 2.
		CHECK(world::match_tutorial_hint(pack.tutorial, rules::Phase::main_1, 1, false, false,
										 false, true, false, false) == "Play your first land.");
		CHECK_FALSE(world::match_tutorial_hint(pack.tutorial, rules::Phase::main_1, 2, false, false,
											   false, true, false, false)
						.has_value());
		// Combat attacker rule matches when has_attackers is true.
		CHECK(world::match_tutorial_hint(pack.tutorial, rules::Phase::combat_attackers, 2, false,
										 false, false, false, false,
										 true) == "Swing with attackers.");
		// Unmatched state returns nullopt so caller falls back to tutorial_hint_for_state().
		CHECK_FALSE(world::match_tutorial_hint(pack.tutorial, rules::Phase::end, 2, false, false,
											   false, false, false, false)
						.has_value());
	}
}

TEST_CASE("codec path normalization and nofollow bounded JSON helpers")
{
	SUBCASE("trim_trailing_separators strips trailing separators and dot segments safely")
	{
		CHECK(game::codec::trim_trailing_separators("") == "");
		CHECK(game::codec::trim_trailing_separators("/") == "/");
		CHECK(game::codec::trim_trailing_separators("/.") == "/");
#if defined(_WIN32)
		CHECK(game::codec::trim_trailing_separators("//.") == "//");
#else
		CHECK(game::codec::trim_trailing_separators("//.") == "/");
#endif
		CHECK(game::codec::trim_trailing_separators("/tmp/packs/") == "/tmp/packs");
		CHECK(game::codec::trim_trailing_separators("/tmp/packs/.") == "/tmp/packs");
		CHECK(game::codec::trim_trailing_separators("/tmp/packs/./.") == "/tmp/packs");
		CHECK(game::codec::trim_trailing_separators("/tmp/packs/./") == "/tmp/packs");
		CHECK(game::codec::trim_trailing_separators("/tmp/packs/..") == "/tmp/packs/..");
		CHECK(game::codec::trim_trailing_separators(".") == ".");
		CHECK(game::codec::trim_trailing_separators("./.") == ".");
		CHECK(game::codec::trim_trailing_separators("..") == "..");
#if defined(_WIN32)
		CHECK(game::codec::trim_trailing_separators("C:\\") == "C:\\");
		CHECK(game::codec::trim_trailing_separators("C:\\.") == "C:\\");
		CHECK(game::codec::trim_trailing_separators("C:\\packs\\.\\") == "C:\\packs");
		CHECK(game::codec::trim_trailing_separators("\\\\?\\C:\\.") == "\\\\?\\C:\\");
		CHECK(game::codec::trim_trailing_separators("\\\\?\\C:\\packs\\.") == "\\\\?\\C:\\packs");
		CHECK(game::codec::trim_trailing_separators("\\\\server\\share\\.") ==
			  "\\\\server\\share\\");
		CHECK(game::codec::trim_trailing_separators("\\\\server\\share\\dir\\.") ==
			  "\\\\server\\share\\dir");
		CHECK(game::codec::trim_trailing_separators("C:.") == "C:.");
#endif
	}

	SUBCASE(
		"read_optional_json_file_bounded distinguishes missing from directory and rejects symlinks")
	{
		TempPackDir dir("codec_nofollow");
		const std::filesystem::path missing_path = dir.path() / "missing.json";
		std::string raw = "unchanged";
		const auto missing_doc = game::codec::read_optional_json_file_bounded(
			labrador::path_to_utf8(missing_path), 1024u, 8u, true, &raw);
		CHECK_FALSE(missing_doc.has_value());
		CHECK(raw == "unchanged");
		CHECK_FALSE(game::codec::is_symlink_entry(missing_path));
		CHECK_FALSE(game::codec::is_real_directory_nofollow(missing_path));
		CHECK(game::codec::is_real_directory_nofollow(dir.path()));

		CHECK_THROWS_AS(game::codec::read_json_file_bounded(labrador::path_to_utf8(dir.path()),
															1024u, 8u, true),
						std::runtime_error);
		CHECK_THROWS_AS(game::codec::read_optional_json_file_bounded(
							labrador::path_to_utf8(dir.path()), 1024u, 8u, true),
						std::runtime_error);

		dir.write_file("valid.json", R"({"ok":true})");
		const std::filesystem::path valid_path = dir.path() / "valid.json";
		CHECK_FALSE(game::codec::is_symlink_entry(valid_path));
		CHECK_FALSE(game::codec::is_real_directory_nofollow(valid_path));
		const auto valid_doc = game::codec::read_optional_json_file_bounded(
			labrador::path_to_utf8(valid_path), 1024u, 8u, true, &raw);
		REQUIRE(valid_doc.has_value());
		CHECK(valid_doc->root().boolean("ok"));
		CHECK(raw == R"({"ok":true})");

		const std::filesystem::path sym_json = dir.path() / "link.json";
		std::error_code sym_ec;
		std::filesystem::create_symlink(valid_path, sym_json, sym_ec);
		if (sym_ec)
		{
			MESSAGE("[SKIP-ENV] File symlink creation unavailable on this host: ",
					sym_ec.message());
		}
		else
		{
			CHECK(game::codec::is_symlink_entry(sym_json));
			const std::string sym_utf8 = labrador::path_to_utf8(sym_json);
			CHECK_THROWS_AS(game::codec::read_json_file_bounded(sym_utf8, 1024u, 8u, true),
							std::runtime_error);
			CHECK_THROWS_AS(game::codec::read_json_file_bounded(sym_utf8 + "/", 1024u, 8u, true),
							std::runtime_error);
			CHECK_THROWS_AS(game::codec::read_json_file_bounded(sym_utf8 + "/.", 1024u, 8u, true),
							std::runtime_error);
			CHECK_THROWS_AS(game::codec::read_optional_json_file_bounded(sym_utf8, 1024u, 8u, true),
							std::runtime_error);
		}

		const std::filesystem::path sym_dir = dir.path() / "link_dir";
		sym_ec.clear();
		std::filesystem::create_directory_symlink(dir.path(), sym_dir, sym_ec);
		if (sym_ec)
		{
			MESSAGE("[SKIP-ENV] Directory symlink creation unavailable on this host: ",
					sym_ec.message());
		}
		else
		{
			const std::string sym_dir_utf8 = labrador::path_to_utf8(sym_dir);
			CHECK(game::codec::is_symlink_entry(labrador::path_from_utf8(sym_dir_utf8 + "/")));
			CHECK(game::codec::is_symlink_entry(labrador::path_from_utf8(sym_dir_utf8 + "/.")));
			CHECK_FALSE(game::codec::is_real_directory_nofollow(
				labrador::path_from_utf8(sym_dir_utf8 + "/")));
			CHECK_FALSE(game::codec::is_real_directory_nofollow(
				labrador::path_from_utf8(sym_dir_utf8 + "/.")));
		}
	}
}

TEST_CASE("F0249 pack_loader rejects oversized arrays before reserve without bad_alloc")
{
	auto make_zero_array_json = [](std::size_t count) -> std::string
	{
		std::string json;
		json.reserve(count * 2u + 2u);
		json.push_back('[');
		for (std::size_t i = 0; i < count; ++i)
		{
			if (i > 0)
			{
				json.push_back(',');
			}
			json.push_back('0');
		}
		json.push_back(']');
		return json;
	};

	auto expect_limit_error = [](const TempPackDir& dir, std::string_view expected_label)
	{
		try
		{
			(void)game::load_pack_from_directory(dir.path().string());
			FAIL("Expected std::runtime_error for oversized array: " << expected_label);
		}
		catch (const std::runtime_error& err)
		{
			const std::string msg = err.what();
			CAPTURE(msg);
			CHECK(msg.find("exceeds limit") != std::string::npos);
			CHECK(msg.find(expected_label) != std::string::npos);
		}
	};

	SUBCASE("large cards array fails cleanly before CardDef reserve")
	{
		TempPackDir dir("f0249_cards_oom");
		write_base_v1_pack(dir);
		// ~400 KiB JSON (well under max_pack_json_bytes) that would reserve >150 MB without cap.
		dir.write_file("cards.json", "{\"cards\":" + make_zero_array_json(200000u) + "}");
		expect_limit_error(dir, "cards");
	}

	SUBCASE("card sub-arrays reject count above k_max_array_items")
	{
		const std::string oversized_arr = make_zero_array_json(game::codec::k_max_array_items + 1u);
		const std::array<std::string_view, 7> card_sub_arrays = {
			"modal_options", "saga_chapters",  "activated_abilities",
			"static_buffs",	 "cost_modifiers", "static_rules",
			"triggers",
		};
		for (const std::string_view field_name : card_sub_arrays)
		{
			CAPTURE(field_name);
			TempPackDir dir("f0249_card_sub");
			write_base_v1_pack(dir);
			dir.write_file(
				"cards.json",
				R"({"cards":[{"id":"land_w","name":"P","cost":"0","type":"land","produces":"W"},)"
				R"({"id":"unit_w","name":"G","cost":"1W","type":"creature","power":1,"toughness":1,")" +
					std::string(field_name) + "\":" + oversized_arr + "}]}");
			expect_limit_error(dir, field_name);
		}
	}

	SUBCASE("top-level and nested pack JSON arrays reject count above k_max_array_items")
	{
		const std::string oversized_arr = make_zero_array_json(game::codec::k_max_array_items + 1u);

		{
			TempPackDir dir("f0249_decks");
			write_base_v1_pack(dir);
			dir.write_file("decks.json", "{\"decks\":" + oversized_arr + "}");
			expect_limit_error(dir, "decks");
		}
		{
			TempPackDir dir("f0249_boosters");
			write_base_v1_pack(dir);
			dir.write_file("boosters.json", "{\"boosters\":" + oversized_arr + "}");
			expect_limit_error(dir, "boosters");
		}
		{
			TempPackDir dir("f0249_clubs");
			write_base_v1_pack(dir);
			dir.write_file("clubs.json", "{\"clubs\":" + oversized_arr + "}");
			expect_limit_error(dir, "clubs");
		}
		{
			TempPackDir dir("f0249_npcs");
			write_base_v1_pack(dir);
			dir.write_file("clubs.json",
						   R"({"clubs":[{"id":"hall_one","name":"H","badge_name":"B","npcs":)" +
							   oversized_arr + "}]}");
			expect_limit_error(dir, "npcs");
		}
		{
			TempPackDir dir("f0249_puzzles");
			write_base_v1_pack(dir);
			dir.write_file("puzzles.json", "{\"puzzles\":" + oversized_arr + "}");
			expect_limit_error(dir, "puzzles");
		}
		{
			TempPackDir dir("f0249_rival_stages");
			write_base_v1_pack(dir);
			dir.write_file("rivals.json",
						   R"({"rivals":[{"id":"r1","name":"R","title":"T","stages":)" +
							   oversized_arr + "}]}");
			expect_limit_error(dir, "stages");
		}
		{
			TempPackDir dir("f0249_starters");
			write_base_v1_pack(dir);
			dir.write_file(
				"pack.json",
				R"({"schema_version":1,"id":"synth_v1","display_name":"S","currency_name":"T",)"
				R"("min_deck_size":4,"max_copies_per_card":4,"starter_decks":)" +
					oversized_arr + "}");
			expect_limit_error(dir, "starter_decks");
		}
	}
}

TEST_CASE("F0924 pack_loader and lint_pack enforce booster, cube, and puzzle zone upper bounds")
{
	auto expect_load_error_contains = [](const TempPackDir& dir, std::string_view expected_substr)
	{
		try
		{
			(void)game::load_pack_from_directory(dir.path().string());
			FAIL("Expected std::runtime_error containing: " << expected_substr);
		}
		catch (const std::runtime_error& err)
		{
			const std::string msg = err.what();
			CAPTURE(msg);
			CHECK(msg.find(expected_substr) != std::string::npos);
		}
	};

	auto has_error_diag = [](const std::vector<world::PackDiagnostic>& diags, std::string_view file,
							 std::string_view substr) -> bool
	{
		for (const world::PackDiagnostic& diag : diags)
		{
			if (diag.severity == world::PackDiagnosticSeverity::error && diag.file == file &&
				diag.message.find(substr) != std::string::npos)
			{
				return true;
			}
		}
		return false;
	};

	SUBCASE("booster slot count, total cards, and slot array caps")
	{
		TempPackDir over_slot("f0924_b_count65");
		write_base_v1_pack(over_slot);
		over_slot.write_file("boosters.json", R"({
  "boosters": [
    { "id": "b1", "name": "B1", "price": 100, "slots": [ { "rarity": "common", "count": 65 } ] }
  ]
})");
		expect_load_error_contains(over_slot, "exceeds max");

		TempPackDir int_max_slot("f0924_b_intmax");
		write_base_v1_pack(int_max_slot);
		int_max_slot.write_file("boosters.json", R"({
  "boosters": [
    { "id": "b1", "name": "B1", "price": 100, "slots": [ { "rarity": "common", "count": 2147483647 } ] }
  ]
})");
		expect_load_error_contains(int_max_slot, "exceeds max");

		TempPackDir over_total("f0924_b_total");
		write_base_v1_pack(over_total);
		over_total.write_file("boosters.json", R"({
  "boosters": [
    {
      "id": "b1",
      "name": "B1",
      "price": 100,
      "slots": [
        { "rarity": "common", "count": 33 },
        { "rarity": "uncommon", "count": 33 }
      ]
    }
  ]
})");
		expect_load_error_contains(over_total, "exceeds max");

		TempPackDir over_slots_arr("f0924_b_slots");
		write_base_v1_pack(over_slots_arr);
		std::string slots_json = "[";
		for (int i = 0; i < 33; ++i)
		{
			if (i > 0)
				slots_json.push_back(',');
			slots_json += R"({"rarity":"common","count":1})";
		}
		slots_json.push_back(']');
		over_slots_arr.write_file("boosters.json",
								  R"({"boosters":[{"id":"b1","name":"B1","price":100,"slots":)" +
									  slots_json + "}]}");
		expect_load_error_contains(over_slots_arr, "exceeds limit");

		// Verify world::lint_pack independently rejects oversized boosters constructed in memory.
		TempPackDir base_dir("f0924_b_lint");
		write_base_v1_pack(base_dir);
		const world::PackData base_pack = game::load_pack_from_directory(base_dir.path().string());

		world::PackData p_slot = base_pack;
		p_slot.boosters[0].slots = {
			world::BoosterSlot{rules::CardRarity::common, 65, {}, false, false}};
		CHECK(has_error_diag(world::lint_pack(p_slot), "boosters.json", "exceeds max"));

		world::PackData p_total = base_pack;
		p_total.boosters[0].slots = {
			world::BoosterSlot{rules::CardRarity::common, 33, {}, false, false},
			world::BoosterSlot{rules::CardRarity::common, 33, {}, false, false},
		};
		CHECK(has_error_diag(world::lint_pack(p_total), "boosters.json", "exceeds max"));

		world::PackData p_slots = base_pack;
		p_slots.boosters[0].slots.assign(
			33u, world::BoosterSlot{rules::CardRarity::common, 1, {}, false, false});
		CHECK(has_error_diag(world::lint_pack(p_slots), "boosters.json", "(max 32)"));
	}

	SUBCASE("limited_cubes pack_count, pack_size, total draft cards, and sealed_pool_size caps")
	{
		auto write_cube_pack =
			[](const TempPackDir& dir, int pack_count, int pack_size, int sealed_pool_size)
		{
			write_base_v1_pack(dir);
			dir.write_file("pack.json",
						   R"({
  "schema_version": 1,
  "id": "synth_v1",
  "display_name": "Synthetic V1",
  "currency_name": "Tokens",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_one"],
  "limited_cubes": [
    {
      "id": "cube_one",
      "name": "Cube One",
      "pack_count": )" + std::to_string(pack_count) +
							   R"(,
      "pack_size": )" + std::to_string(pack_size) +
							   R"(,
      "sealed_pool_size": )" + std::to_string(sealed_pool_size) +
							   R"(,
      "card_ids": ["land_w", "unit_w"]
    }
  ]
})");
		};

		TempPackDir c_count("f0924_c_count");
		write_cube_pack(c_count, 25, 4, 10);
		expect_load_error_contains(c_count, "pack_count");

		TempPackDir c_size("f0924_c_size");
		write_cube_pack(c_size, 3, 65, 10);
		expect_load_error_contains(c_size, "pack_size");

		TempPackDir c_draft_total("f0924_c_total");
		write_cube_pack(c_draft_total, 16, 33, 10);
		expect_load_error_contains(c_draft_total, "total draft cards");

		TempPackDir c_sealed("f0924_c_sealed");
		write_cube_pack(c_sealed, 3, 4, 513);
		expect_load_error_contains(c_sealed, "sealed_pool_size");

		// Verify world::lint_pack independently enforces the same cube bounds.
		TempPackDir base_dir("f0924_c_lint");
		write_base_v1_pack(base_dir);
		const world::PackData base_pack = game::load_pack_from_directory(base_dir.path().string());

		auto make_cube = [](int pack_count, int pack_size,
							int sealed_pool_size) -> world::LimitedCubeDef
		{
			world::LimitedCubeDef cube;
			cube.id = "cube_one";
			cube.name = "Cube One";
			cube.pack_count = pack_count;
			cube.pack_size = pack_size;
			cube.sealed_pool_size = sealed_pool_size;
			cube.card_ids = {"land_w", "unit_w"};
			return cube;
		};

		world::PackData p_count = base_pack;
		p_count.limited_cubes = {make_cube(25, 4, 10)};
		CHECK(has_error_diag(world::lint_pack(p_count), "pack.json", "pack_count"));

		world::PackData p_size = base_pack;
		p_size.limited_cubes = {make_cube(3, 65, 10)};
		CHECK(has_error_diag(world::lint_pack(p_size), "pack.json", "pack_size"));

		world::PackData p_total = base_pack;
		p_total.limited_cubes = {make_cube(16, 33, 10)};
		CHECK(has_error_diag(world::lint_pack(p_total), "pack.json", "total draft cards"));

		world::PackData p_sealed = base_pack;
		p_sealed.limited_cubes = {make_cube(3, 4, 513)};
		CHECK(has_error_diag(world::lint_pack(p_sealed), "pack.json", "sealed_pool_size"));
	}

	SUBCASE("puzzle zone arrays reject more than 256 cards")
	{
		std::string cards_257 = "[";
		for (int i = 0; i < 257; ++i)
		{
			if (i > 0)
				cards_257.push_back(',');
			cards_257 += R"("land_w")";
		}
		cards_257.push_back(']');

		const std::array<std::string_view, 4> zone_keys = {
			"hand",
			"graveyard",
			"library",
			"exile",
		};
		for (const std::string_view zone : zone_keys)
		{
			CAPTURE(zone);
			TempPackDir dir("f0924_pz_zone");
			write_base_v1_pack(dir);
			dir.write_file(
				"puzzles.json",
				R"({"puzzles":[{"id":"p1","title":"P","difficulty":"easy","player":{"life":10,")" +
					std::string(zone) + "\":" + cards_257 + R"(},"opponent":{"life":10}}]})");
			expect_load_error_contains(dir, zone);
			expect_load_error_contains(dir, "exceeds limit");
		}
	}
}

TEST_CASE("load_pack_from_directory_diagnosed aggregates multiple card errors without aborting")
{
	TempPackDir dir("multi_error_cards");
	write_base_v1_pack(dir);
	dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "0", "type": "land", "produces": "W" },
    { "id": "bad_card_one", "name": "Bad One", "cost": "1W", "type": "creature", "power": 1, "toughness": 1, "bogus_key": true },
    { "id": "unit_w", "name": "Test Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2 },
    { "id": "bad_card_two", "name": "Bad Two", "cost": "2W", "type": "creature", "power": 2, "toughness": 2, "ward_cost": -2 }
  ]
})");

	const game::PackLoadResult result =
		game::load_pack_from_directory_diagnosed(dir.path().string());

	CHECK(result.pack.id == "synth_v1");
	CHECK(world::find_card(result.pack, "land_w") != nullptr);
	CHECK(world::find_card(result.pack, "unit_w") != nullptr);
	CHECK(world::find_card(result.pack, "bad_card_one") == nullptr);
	CHECK(world::find_card(result.pack, "bad_card_two") == nullptr);

	std::vector<world::PackDiagnostic> errors;
	for (const world::PackDiagnostic& diag : result.diagnostics)
	{
		if (diag.severity == world::PackDiagnosticSeverity::error)
		{
			errors.push_back(diag);
		}
	}
	REQUIRE(errors.size() >= 2);

	bool saw_bad_one = false;
	bool saw_bad_two = false;
	for (const world::PackDiagnostic& diag : errors)
	{
		if (diag.file == "cards.json" && diag.entity_id == "bad_card_one")
		{
			saw_bad_one = true;
			CHECK(diag.message.find("bogus_key") != std::string::npos);
		}
		else if (diag.file == "cards.json" && diag.entity_id == "bad_card_two")
		{
			saw_bad_two = true;
			CHECK(diag.message.find("ward_cost") != std::string::npos);
		}
	}
	CHECK(saw_bad_one);
	CHECK(saw_bad_two);
}

TEST_CASE("pack loader v5 parses cards, moods, adaptive audio, locales, beats, spire, and "
		  "branching quests")
{
	TempPackDir dir("v5_full_roundtrip");
	dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v5",
  "display_name": "Synthetic V5",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_v5"],
  "audio": {
    "club_bgm": "club_bgm",
    "duel_bgm": "duel_bgm",
    "spire_bgm": "spire_bgm",
    "adaptive_layers": {
      "duel_bgm": {
        "tension_stem": "duel_tension_stem",
        "low_life_stem": "duel_low_life_stem"
      }
    }
  },
  "locales": [
    {
      "code": "es",
      "display_name": "Espanol",
      "file": "locales/es.json",
      "font_file": "fonts/es.ttf"
    }
  ]
})");
	dir.write_file("palette.json", R"({
  "name": "Palette V5",
  "max_colors": 16,
  "bg_hex": "101018",
  "panel_hex": "202030",
  "border_hex": "404060",
  "accent_hex": "d0a040",
  "text_hex": "f0f0f8",
  "moods": [
    {
      "id": "twilight",
      "name": "Twilight",
      "strength": 0.6,
      "quantize_levels": 8,
      "dither_strength": 0.25,
      "contrast": 1.15,
      "saturation": 0.85,
      "shadow_hex": "0b0e1c",
      "mid_dark_hex": "243054",
      "mid_light_hex": "6b7db3",
      "highlight_hex": "e5e9f5",
      "accent_preserve": 0.7
    }
  ]
})");
	dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_u", "name": "Island", "cost": "0", "type": "land", "produces": "U" },
    { "id": "land_r", "name": "Mountain", "cost": "0", "type": "land", "produces": "R" },
    {
      "id": "delve_mage",
      "name": "Delve Mage",
      "cost": "4U",
      "type": "creature",
      "color": "U",
      "power": 2,
      "toughness": 3,
      "has_delve": true,
      "has_convoke": true,
      "escape_cost": "2U",
      "escape_exile_count": 3,
      "kicker_cost": "1R",
      "kicked_effects": [{ "kind": "deal_damage", "amount": 2, "target": "any" }],
      "kicked_plus_counters": 1
    },
    {
      "id": "ally_guide",
      "name": "Guiding Ally",
      "cost": "2U",
      "type": "ally",
      "color": "U",
      "starting_loyalty": 3,
      "loyalty_abilities": [
        {
          "label": "Insight",
          "loyalty_delta": 1,
          "effects": [{ "kind": "draw_cards", "amount": 1 }]
        },
        {
          "label": "Banner",
          "loyalty_delta": -4,
          "creates_emblem": {
            "id": "banner_emb",
            "label": "Creatures get +1/+1",
            "static_buffs": [{ "scope": "friendly_creatures", "power_delta": 1, "toughness_delta": 1 }],
            "triggers": [{ "event": "at_upkeep", "effects": [{ "kind": "gain_life", "amount": 1 }] }]
          }
        }
      ]
    },
    {
      "id": "adv_scout",
      "name": "Trail Scout",
      "cost": "1R",
      "type": "creature",
      "color": "R",
      "power": 2,
      "toughness": 1,
      "multi_face_kind": "adventure",
      "back_face": {
        "name": "Blaze Path",
        "cost": "R",
        "type": "sorcery",
        "color": "R",
        "effects": [{ "kind": "deal_damage", "amount": 1, "target": "any" }],
        "rules_text": "Deal 1 damage."
      }
    },
    {
      "id": "dfc_flip",
      "name": "Sleeping Spark",
      "cost": "1R",
      "type": "creature",
      "color": "R",
      "power": 1,
      "toughness": 1,
      "activated_abilities": [
        { "label": "Flip", "mana_cost": "2R", "effects": [{ "kind": "transform_permanent" }] }
      ],
      "multi_face_kind": "transform_dfc",
      "back_face": {
        "name": "Waking Flame",
        "type": "creature",
        "subtypes": ["Elemental"],
        "color": "R",
        "power": 4,
        "toughness": 3,
        "ward_cost": 1,
        "keywords": ["haste", "trample"],
        "protection_colors": ["U"],
        "replacements": [{ "kind": "enters_with_plus_counters", "amount": 1, "controller_only": true, "self_only": true }],
        "rules_text": "Haste, trample",
        "flavor_text": "Awake.",
        "art": "v5_spark"
      }
    },
    {
      "id": "mdfc_shore",
      "name": "Tidal Bolt",
      "cost": "U",
      "type": "instant",
      "color": "U",
      "effects": [{ "kind": "scry", "amount": 2 }],
      "multi_face_kind": "modal_dfc",
      "back_face": {
        "name": "Hidden Cove",
        "type": "land",
        "produces": "U",
        "produces_colors": ["U", "R"],
        "enters_tapped": true
      }
    }
  ]
})");
	dir.write_file("decks.json", R"({
  "decks": [
    {
      "id": "starter_v5",
      "name": "Starter V5",
      "cards": [
        { "card_id": "land_u", "count": 2 },
        { "card_id": "delve_mage", "count": 1 },
        { "card_id": "ally_guide", "count": 1 }
      ]
    }
  ]
})");
	dir.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "hall_v5",
      "name": "Twilight Hall",
      "badge_name": "Dusk Crest",
      "mood_id": "twilight",
      "npcs": [
        {
          "id": "npc_v5",
          "name": "Mira",
          "title": "Keeper",
          "deck_id": "starter_v5",
          "greeting": "Welcome.",
          "reward_currency": 30
        }
      ]
    }
  ]
})");
	dir.write_file("quests.json", R"({
  "quests": [
    {
      "id": "q_root",
      "title": "Root Quest",
      "club_id": "hall_v5",
      "objective": { "metric": "spire_floor_reached", "min_value": 3 },
      "choices": [
        {
          "id": "path_a",
          "label": "Take Lantern",
          "summary": "Boosts dusk path.",
          "sets_story_flag": "took_lantern",
          "next_quest_id": "q_branch",
          "reward_currency": 40
        }
      ]
    },
    {
      "id": "q_branch",
      "title": "Branch Quest",
      "club_id": "hall_v5",
      "prerequisite_quest_id": "q_root",
      "exclusive_group_id": "dusk_path",
      "requires_story_flag": "took_lantern",
      "objective": { "metric": "spire_clears", "min_value": 1 },
      "reward_currency": 80
    }
  ]
})");
	dir.write_file("achievements.json", R"({
  "achievements": [
    {
      "id": "ach_spire",
      "name": "Spire Runner",
      "predicate": { "metric": "spire_clears", "min_value": 1 }
    }
  ]
})");
	dir.write_file("bounties.json", R"({
  "bounties": [
    {
      "id": "bnt_duel",
      "kind": "win_duels",
      "label": "Win 2 Duels",
      "target_value": 2,
      "reward_currency": 25,
      "predicate": { "metric": "win_duel", "min_value": 2 }
    }
  ]
})");
	dir.write_file("beats.json", R"({
  "beats": [
    {
      "id": "beat_intro",
      "club_id": "hall_v5",
      "priority": 5,
      "repeatable": false,
      "condition": {
        "min_badges": 0,
        "max_badges": 6,
        "require_champion": false,
        "min_spire_clears": 0,
        "forbids_story_flag": "took_lantern"
      },
      "steps": [
        {
          "speaker_name": "Mira",
          "speaker_npc_id": "npc_v5",
          "line": "The lantern awaits.",
          "mood_id": "twilight",
          "choices": [
            {
              "id": "accept",
              "label": "Accept",
              "response_line": "Wise choice.",
              "sets_story_flag": "beat_seen",
              "reward_currency": 15,
              "unlocks_quest_id": "q_root"
            }
          ]
        }
      ]
    }
  ]
})");
	dir.write_file("spire.json", R"({
  "relics": [
    {
      "id": "ember_idol",
      "name": "Ember Idol",
      "description": "Draw 1 extra card.",
      "rarity": "rare",
      "icon_key": "relic_ember",
      "life_bonus": 4,
      "starting_hand_bonus": 1,
      "shop_price": 120,
      "emblem": {
        "id": "idol_emb",
        "label": "Idol Glow",
        "triggers": [{ "event": "at_upkeep", "effects": [{ "kind": "gain_life", "amount": 1 }] }]
      }
    }
  ],
  "encounters": [
    {
      "id": "spire_boss",
      "floor_min": 6,
      "floor_max": 8,
      "tier": "boss",
      "name": "Dusk Warden",
      "title": "Keeper of Ash",
      "deck_id": "starter_v5",
      "ai_tier": "master",
      "ai_profile": { "base_difficulty": "master", "aggression": 0.7 },
      "modifiers": ["fast_start"],
      "enemy_emblems": [{ "id": "warden_emb", "label": "Warden Aura", "triggers": [{ "event": "at_upkeep", "effects": [{ "kind": "gain_life", "amount": 1 }] }] }],
      "reward_currency": 90,
      "mood_id": "twilight"
    }
  ]
})");
	dir.write_file("locales/es.json", R"({
  "code": "es",
  "display_name": "Espanol",
  "ui_strings": { "title_play": "Jugar" },
  "card_names": { "land_u": "Isla" },
  "card_rules": { "mdfc_shore": "Adivina 2." },
  "card_flavors": { "dfc_flip": "Despierta." },
  "club_names": { "hall_v5": "Salon Crepusculo" },
  "npc_names": { "npc_v5": "Mira ES" },
  "npc_greetings": { "npc_v5": "Bienvenido." },
  "quest_titles": { "q_root": "Mision Raiz" },
  "quest_descriptions": { "q_root": "Alcanza piso 3." },
  "beat_lines": { "beat_intro.0": "La linterna espera." }
})");

	const world::PackData pack = game::load_pack_from_directory(dir.path().string());

	CHECK(pack.audio.spire_bgm == "spire_bgm");
	REQUIRE(pack.audio.adaptive_layers.contains("duel_bgm"));
	CHECK(pack.audio.adaptive_layers.at("duel_bgm").tension_stem == "duel_tension_stem");
	CHECK(pack.audio.adaptive_layers.at("duel_bgm").low_life_stem == "duel_low_life_stem");

	const world::MoodThemeDef* mood = world::find_mood(pack, "twilight");
	REQUIRE(mood != nullptr);
	CHECK(mood->name == "Twilight");
	CHECK(mood->quantize_levels == 8);
	CHECK(mood->shadow_hex == "0b0e1c");
	CHECK(mood->accent_preserve == doctest::Approx(0.7f));

	const world::ClubDef* club = world::find_club(pack, "hall_v5");
	REQUIRE(club != nullptr);
	CHECK(club->mood_id == "twilight");

	const rules::CardDef* delve = world::find_card(pack, "delve_mage");
	REQUIRE(delve != nullptr);
	CHECK(delve->has_delve);
	CHECK(delve->has_convoke);
	REQUIRE(delve->escape_cost.has_value());
	CHECK(delve->escape_exile_count == 3);
	REQUIRE(delve->kicker_cost.has_value());
	REQUIRE(delve->kicked_effects.size() == 1);
	CHECK(delve->kicked_plus_counters == 1);

	const rules::CardDef* ally = world::find_card(pack, "ally_guide");
	REQUIRE(ally != nullptr);
	CHECK(ally->type == rules::CardType::ally);
	CHECK(ally->starting_loyalty == 3);
	REQUIRE(ally->loyalty_abilities.size() == 2);
	REQUIRE(ally->loyalty_abilities[1].creates_emblem.has_value());
	CHECK(ally->loyalty_abilities[1].creates_emblem->id == "banner_emb");
	CHECK(ally->loyalty_abilities[1].creates_emblem->static_buffs.size() == 1);
	CHECK(ally->loyalty_abilities[1].creates_emblem->triggers.size() == 1);

	const rules::CardDef* adv = world::find_card(pack, "adv_scout");
	REQUIRE(adv != nullptr);
	CHECK(adv->multi_face_kind == rules::MultiFaceKind::adventure);
	REQUIRE(adv->back_face.has_value());
	CHECK(adv->back_face->name == "Blaze Path");
	CHECK(adv->back_face->type == rules::CardType::sorcery);

	const rules::CardDef* dfc = world::find_card(pack, "dfc_flip");
	REQUIRE(dfc != nullptr);
	CHECK(dfc->multi_face_kind == rules::MultiFaceKind::transform_dfc);
	REQUIRE(dfc->activated_abilities.size() == 1);
	CHECK(dfc->activated_abilities[0].effects[0].kind == rules::EffectKind::transform_permanent);
	REQUIRE(dfc->back_face.has_value());
	CHECK(dfc->back_face->ward_cost == 1);
	CHECK(dfc->back_face->keywords.has(rules::Keyword::haste));
	CHECK(dfc->back_face->protection_colors.has(rules::ManaColor::blue));
	CHECK(dfc->back_face->replacements.size() == 1);

	const rules::CardDef* mdfc = world::find_card(pack, "mdfc_shore");
	REQUIRE(mdfc != nullptr);
	CHECK(mdfc->multi_face_kind == rules::MultiFaceKind::modal_dfc);
	REQUIRE(mdfc->back_face.has_value());
	CHECK(mdfc->back_face->type == rules::CardType::land);
	CHECK(mdfc->back_face->enters_tapped);
	CHECK(mdfc->back_face->produces_colors.size() == 2);

	const world::QuestDef* q_root = world::find_quest(pack, "q_root");
	const world::QuestDef* q_branch = world::find_quest(pack, "q_branch");
	REQUIRE(q_root != nullptr);
	REQUIRE(q_branch != nullptr);
	REQUIRE(q_root->choices.size() == 1);
	CHECK(q_root->choices[0].sets_story_flag == "took_lantern");
	CHECK(q_root->choices[0].next_quest_id == "q_branch");
	CHECK(q_branch->prerequisite_quest_id == "q_root");
	CHECK(q_branch->exclusive_group_id == "dusk_path");
	CHECK(q_branch->requires_story_flag == "took_lantern");
	CHECK(q_branch->objective.metric == world::PredicateMetric::spire_clears);

	REQUIRE(pack.pack_achievements.size() == 1);
	REQUIRE(pack.pack_achievements[0].predicate.has_value());
	CHECK(pack.pack_achievements[0].predicate->metric == world::PredicateMetric::spire_clears);
	REQUIRE(pack.pack_bounties.size() == 1);
	REQUIRE(pack.pack_bounties[0].predicate.has_value());
	CHECK(pack.pack_bounties[0].predicate->metric == world::PredicateMetric::win_duel);

	REQUIRE(pack.beat_sheets.size() == 1);
	CHECK(pack.beat_sheets[0].id == "beat_intro");
	REQUIRE(pack.beat_sheets[0].steps.size() == 1);
	CHECK(pack.beat_sheets[0].steps[0].mood_id == "twilight");
	REQUIRE(pack.beat_sheets[0].steps[0].choices.size() == 1);
	CHECK(pack.beat_sheets[0].steps[0].choices[0].unlocks_quest_id == "q_root");

	REQUIRE(pack.spire_relics.size() == 1);
	CHECK(pack.spire_relics[0].life_bonus == 4);
	CHECK(pack.spire_relics[0].starting_hand_bonus == 1);
	CHECK(pack.spire_relics[0].emblem.id == "idol_emb");
	REQUIRE(pack.spire_encounters.size() == 1);
	CHECK(pack.spire_encounters[0].tier == "boss");
	CHECK(pack.spire_encounters[0].ai_profile.has_value());
	CHECK(pack.spire_encounters[0].modifiers.has(rules::ModifierFlag::fast_start));
	CHECK(pack.spire_encounters[0].enemy_emblems.size() == 1);

	REQUIRE(pack.locale_entries.size() == 1);
	REQUIRE(pack.locales.contains("es"));
	const world::LocaleTable& es = pack.locales.at("es");
	CHECK(es.font_file == "fonts/es.ttf");
	CHECK(es.ui_strings.at("title_play") == "Jugar");
	CHECK(es.card_names.at("land_u") == "Isla");
	CHECK(es.beat_lines.at("beat_intro.0") == "La linterna espera.");

	// codec::write_emblem_def / codec::read_emblem_def roundtrip
	labrador::JsonWriter w(false);
	game::codec::write_emblem_def(w, pack.spire_relics[0].emblem);
	const labrador::JsonDocument emb_doc = labrador::parse_json(w.finish(), "emblem_roundtrip");
	const rules::EmblemDef emb_rt = game::codec::read_emblem_def(emb_doc.root());
	CHECK(emb_rt == pack.spire_relics[0].emblem);
}

TEST_CASE("pack loader v5 rejects unknown keys, locale traversal, and aggregates multi-errors")
{
	auto has_error_diag = [](const std::vector<world::PackDiagnostic>& diags,
							 std::string_view file_substr, std::string_view msg_substr) -> bool
	{
		for (const world::PackDiagnostic& diag : diags)
		{
			if (diag.severity == world::PackDiagnosticSeverity::error &&
				diag.file.find(file_substr) != std::string::npos &&
				diag.message.find(msg_substr) != std::string::npos)
			{
				return true;
			}
		}
		return false;
	};
	auto expect_load_error_contains = [](const TempPackDir& dir, std::string_view needle)
	{
		bool threw = false;
		try
		{
			static_cast<void>(game::load_pack_from_directory(dir.path().string()));
		}
		catch (const std::exception& err)
		{
			threw = true;
			CHECK(std::string_view(err.what()).find(needle) != std::string_view::npos);
		}
		CHECK(threw);
	};

	SUBCASE("locale file traversal and absolute paths rejected")
	{
		const std::array<std::string_view, 5> bad_paths = {
			"../outside.json", "locales/../../outside.json", "/etc/passwd", "locales\\\\es.json",
			"C:es.json",
		};
		for (const std::string_view bad : bad_paths)
		{
			CAPTURE(bad);
			TempPackDir dir("v5_loc_trav");
			write_base_v1_pack(dir);
			dir.write_file("pack.json", std::string(R"({
  "schema_version": 1,
  "id": "synth_v1",
  "display_name": "Synthetic V1",
  "currency_name": "Tokens",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_one"],
  "locales": [{ "code": "es", "display_name": "ES", "file": ")") +
											std::string(bad) + R"(" }]
})");
			const game::PackLoadResult res =
				game::load_pack_from_directory_diagnosed(dir.path().string());
			const bool saw_err = has_error_diag(res.diagnostics, "es.json", "relative") ||
								 has_error_diag(res.diagnostics, "outside.json", "relative") ||
								 has_error_diag(res.diagnostics, "passwd", "relative");
			CHECK(saw_err);
		}
	}

	SUBCASE("multi-error diagnostics aggregate across moods, beats, spire, and cards")
	{
		TempPackDir dir("v5_multi_diag");
		write_base_v1_pack(dir);
		dir.write_file("palette.json", R"({
  "name": "P",
  "max_colors": 16,
  "bg_hex": "101018",
  "panel_hex": "202030",
  "border_hex": "404060",
  "accent_hex": "d0a040",
  "text_hex": "f0f0f8",
  "moods": [{ "id": "bad_mood", "name": "Bad", "unknown_mood_key": 1 }]
})");
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "0", "type": "land", "produces": "W" },
    { "id": "bad_back", "name": "Bad Back", "cost": "1W", "type": "creature", "multi_face_kind": "transform_dfc", "back_face": { "name": "X", "bogus_face_key": true } },
    { "id": "bad_esc", "name": "Bad Esc", "cost": "1W", "type": "creature", "escape_cost": "1W", "escape_exile_count": -1 }
  ]
})");
		dir.write_file("beats.json", R"({
  "beats": [{ "id": "bad_beat", "unknown_beat_key": true }]
})");
		dir.write_file("spire.json", R"({
  "relics": [{ "id": "bad_relic", "name": "Bad", "unknown_relic_key": true }],
  "encounters": [{ "id": "bad_enc", "name": "Bad", "unknown_enc_key": true }]
})");

		const game::PackLoadResult res =
			game::load_pack_from_directory_diagnosed(dir.path().string());
		CHECK(has_error_diag(res.diagnostics, "palette.json", "unknown_mood_key"));
		CHECK(has_error_diag(res.diagnostics, "cards.json", "bogus_face_key"));
		CHECK(has_error_diag(res.diagnostics, "cards.json", "escape_exile_count"));
		CHECK(has_error_diag(res.diagnostics, "beats.json", "unknown_beat_key"));
		CHECK(has_error_diag(res.diagnostics, "spire.json", "unknown_relic_key"));
		CHECK(has_error_diag(res.diagnostics, "spire.json", "unknown_enc_key"));
	}

	SUBCASE("codec rejects unknown keys in adaptive_layers and empty locale keys")
	{
		TempPackDir dir("v5_bad_adaptive");
		write_base_v1_pack(dir);
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v1",
  "display_name": "Synthetic V1",
  "currency_name": "Tokens",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_one"],
  "audio": { "adaptive_layers": { "duel_bgm": { "bogus_stem": "x" } } }
})");
		expect_load_error_contains(dir, "bogus_stem");

		const labrador::JsonDocument empty_key_doc =
			labrador::parse_json(R"({"ui_strings":{"":"bad"}})", "empty_key_test");
		CHECK_THROWS_AS(game::codec::read_string_string_map(empty_key_doc.root(), "ui_strings"),
						std::runtime_error);
	}
}

// -----------------------------------------------------------------------------
// fs-hardening / loader regression tests
// -----------------------------------------------------------------------------

namespace
{
std::string read_whole_file(const std::filesystem::path& path)
{
	std::ifstream in(path, std::ios::binary);
	return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string join_error_messages(const std::vector<world::PackDiagnostic>& diags)
{
	std::string joined;
	for (const world::PackDiagnostic& diag : diags)
	{
		if (diag.severity == world::PackDiagnosticSeverity::error)
		{
			joined += diag.file + ": " + diag.message + "\n";
		}
	}
	return joined;
}

std::string synth_manifest_with(std::string_view extra_fields)
{
	return std::string(R"({
  "schema_version": 1,
  "id": "synth_v1",
  "display_name": "Synthetic V1",
  "currency_name": "Tokens",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_one"])") +
		   std::string(extra_fields) + "\n}";
}

bool try_make_symlink(const std::filesystem::path& target, const std::filesystem::path& link,
					  bool directory)
{
	std::error_code ec;
	if (directory)
	{
		std::filesystem::create_directory_symlink(target, link, ec);
	}
	else
	{
		std::filesystem::create_symlink(target, link, ec);
	}
	if (ec)
	{
		MESSAGE("[SKIP-ENV] Symlink creation unavailable on this host: ", ec.message());
		return false;
	}
	return true;
}
} // namespace

TEST_CASE("TempPackDir gives every instance a unique process-scoped directory")
{
	TempPackDir first("uniq");
	TempPackDir second("uniq");
	CHECK(first.path() != second.path());
	CHECK(std::filesystem::is_directory(first.path()));
	CHECK(std::filesystem::is_directory(second.path()));
#if defined(_WIN32)
	const long pid = static_cast<long>(_getpid());
#else
	const long pid = static_cast<long>(::getpid());
#endif
	CHECK(first.path().filename().string().find(std::to_string(pid)) != std::string::npos);
}

TEST_CASE("is_path_contained and resolve_canonical_like fail closed")
{
	namespace fsh = game::fs_hardening;
	TempPackDir dir("contain");
	const std::filesystem::path root = dir.path() / "root";
	std::filesystem::create_directories(root / "sub");
	dir.write_file("root/sub/file.txt", "x");
	dir.write_file("root_evil/file.txt", "x");

	CHECK(fsh::resolve_canonical_like(std::filesystem::path()).empty());
	CHECK_FALSE(fsh::resolve_canonical_like(root).empty());
	CHECK_FALSE(fsh::is_path_contained(std::filesystem::path(), root / "sub"));
	CHECK_FALSE(fsh::is_path_contained(root, std::filesystem::path()));
	CHECK_FALSE(fsh::is_path_contained(std::filesystem::path(), std::filesystem::path()));

	CHECK(fsh::is_path_contained(root, root / "sub" / "file.txt"));
	CHECK(fsh::is_path_contained(root, root / "sub" / "not_yet_created.txt"));
	CHECK_FALSE(fsh::is_path_contained(root, root));
	CHECK_FALSE(fsh::is_path_contained(root, dir.path() / "root_evil" / "file.txt"));
	CHECK_FALSE(fsh::is_path_contained(root, root / ".." / "root_evil" / "file.txt"));
	CHECK_FALSE(fsh::is_path_contained(root, root / "sub" / ".." / ".." / "outside.txt"));

	const std::filesystem::path link = root / "escape_link";
	if (try_make_symlink(dir.path() / "root_evil", link, true))
	{
		CHECK_FALSE(fsh::is_path_contained(root, link / "file.txt"));
	}
}

TEST_CASE("quarantine_corrupt_file copies atomically and never follows planted symlinks")
{
	namespace fsh = game::fs_hardening;
	const auto quarantine = [](const std::filesystem::path& file, std::size_t max_bytes)
	{ return fsh::quarantine_corrupt_file(labrador::path_to_utf8(file), max_bytes); };

	SUBCASE("copy keeps the source and replaces an earlier quarantine file")
	{
		TempPackDir dir("quar_copy");
		dir.write_file("save.json", "corrupt-bytes");
		dir.write_file("save.json.corrupt", "older");
		const fsh::QuarantineResult res = quarantine(dir.path() / "save.json", 1024u);
		CHECK(res.quarantined);
		CHECK(res.error.empty());
		CHECK(read_whole_file(dir.path() / "save.json") == "corrupt-bytes");
		CHECK(read_whole_file(dir.path() / "save.json.corrupt") == "corrupt-bytes");
		for (const auto& entry : std::filesystem::directory_iterator(dir.path()))
		{
			CHECK(entry.path().filename().string().find(".tmp.") == std::string::npos);
		}
	}

	SUBCASE("oversized files are moved instead of copied")
	{
		TempPackDir dir("quar_move");
		dir.write_file("save.json", std::string(64u, 'x'));
		const fsh::QuarantineResult res = quarantine(dir.path() / "save.json", 8u);
		CHECK(res.quarantined);
		CHECK_FALSE(std::filesystem::exists(dir.path() / "save.json"));
		CHECK(read_whole_file(dir.path() / "save.json.corrupt").size() == 64u);
	}

	SUBCASE("missing source is a quiet no-op")
	{
		TempPackDir dir("quar_missing");
		const fsh::QuarantineResult res = quarantine(dir.path() / "absent.json", 1024u);
		CHECK_FALSE(res.quarantined);
		CHECK(res.error.empty());
	}

	SUBCASE("symlinked quarantine destination is refused and its target untouched")
	{
		TempPackDir dir("quar_dst_link");
		dir.write_file("victim.txt", "precious");
		dir.write_file("save.json", "corrupt-bytes");
		if (try_make_symlink(dir.path() / "victim.txt", dir.path() / "save.json.corrupt", false))
		{
			const fsh::QuarantineResult res = quarantine(dir.path() / "save.json", 1024u);
			CHECK_FALSE(res.quarantined);
			CHECK_FALSE(res.error.empty());
			CHECK(read_whole_file(dir.path() / "victim.txt") == "precious");
		}
	}

	SUBCASE("symlinked source is refused")
	{
		TempPackDir dir("quar_src_link");
		dir.write_file("victim.txt", "precious");
		if (try_make_symlink(dir.path() / "victim.txt", dir.path() / "save.json", false))
		{
			const fsh::QuarantineResult res = quarantine(dir.path() / "save.json", 1024u);
			CHECK_FALSE(res.quarantined);
			CHECK_FALSE(res.error.empty());
			CHECK(read_whole_file(dir.path() / "victim.txt") == "precious");
			CHECK_FALSE(std::filesystem::exists(dir.path() / "save.json.corrupt"));
		}
	}
}

TEST_CASE("json codec rejects embedded NULs and treats EffectKind::none consistently")
{
	SUBCASE("emblem id and static buff subtype reject NUL bytes")
	{
		const auto expect_rejected = [](std::string_view json, auto read_fn)
		{
			bool parsed = false;
			try
			{
				const labrador::JsonDocument doc = labrador::parse_json(json, "nul_test");
				parsed = true;
				read_fn(doc.root());
				FAIL("embedded NUL was accepted: " << json);
			}
			catch (const std::exception& err)
			{
				if (parsed)
				{
					const std::string_view msg = err.what();
					CAPTURE(msg);
					CHECK(msg.find("NUL") != std::string_view::npos);
				}
			}
		};
		expect_rejected(R"({"id":"em\u0000blem","label":"L"})", [](const labrador::JsonValue& node)
						{ static_cast<void>(game::codec::read_emblem_def(node)); });
		expect_rejected(R"({"scope":"friendly_creatures","subtype":"elf\u0000x"})",
						[](const labrador::JsonValue& node)
						{ static_cast<void>(game::codec::read_static_buff_def(node)); });
		const labrador::JsonDocument ok =
			labrador::parse_json(R"({"id":"emblem_ok","label":"L"})", "nul_ok");
		CHECK(game::codec::read_emblem_def(ok.root()).id == "emblem_ok");
	}

	SUBCASE("compile-time field codec checks reject bad keys, non-integral schema_version, and "
			"missing directions")
	{
		struct CustomOnly
		{
			int x = 0;
		};
		struct Sample
		{
			int schema_version = 1;
			std::string bad_version;
			CustomOnly custom;
			std::map<std::string, int> map_field;
		};
		constexpr auto dummy_read_map = [](const labrador::JsonValue&, const char*,
										   std::map<std::string, int>&, int) {};
		constexpr auto dummy_read_custom = [](const labrador::JsonValue&, const char*, CustomOnly&,
											  int) {};
		constexpr auto dummy_write_custom = [](labrador::JsonWriter&, std::string_view,
											   const CustomOnly&) {};
		static_assert(game::codec::is_field_codec_valid(
			game::codec::Field<Sample, &Sample::schema_version, 1>{"schema_version"}));
		static_assert(!game::codec::is_field_codec_valid(
			game::codec::Field<Sample, &Sample::bad_version, 1>{"schema_version"}));
		static_assert(!game::codec::is_field_codec_valid(
			game::codec::Field<Sample, &Sample::schema_version, 1>{"bad key"}));
		static_assert(!game::codec::is_field_codec_valid(
			game::codec::Field<Sample, &Sample::schema_version, 1>{"bad\"key"}));
		static_assert(!game::codec::is_field_codec_valid(
			game::codec::Field<Sample, &Sample::schema_version, 1>{""}));
		// Half-custom allowed when the other direction has a default codec.
		static_assert(
			game::codec::is_field_codec_valid(game::codec::Field<Sample, &Sample::map_field, 1>{
				"map_field", game::codec::FieldPresence::required, nullptr, dummy_read_map}));
		// Half-custom rejected when the value type has no default codec.
		static_assert(
			!game::codec::is_field_codec_valid(game::codec::Field<Sample, &Sample::custom, 1>{
				"custom", game::codec::FieldPresence::required, nullptr, dummy_read_custom}));
		static_assert(
			!game::codec::is_field_codec_valid(game::codec::Field<Sample, &Sample::custom, 1>{
				"custom", game::codec::FieldPresence::required, dummy_write_custom, nullptr}));
		static_assert(game::codec::is_field_codec_valid(
			game::codec::Field<Sample, &Sample::custom, 1>{"custom",
														   game::codec::FieldPresence::required,
														   dummy_write_custom, dummy_read_custom}));
		CHECK(true);
	}

	SUBCASE("kind none is dropped in both `effect` and `effects` forms")
	{
		const labrador::JsonDocument single = labrador::parse_json(
			R"({"event":"at_upkeep","effect":{"kind":"none"}})", "trigger_single");
		CHECK(game::codec::read_trigger_def(single.root()).effects.empty());
		const labrador::JsonDocument many = labrador::parse_json(
			R"({"event":"at_upkeep","effects":[{"kind":"none"},{"kind":"gain_life","amount":1}]})",
			"trigger_many");
		const rules::TriggerDef trigger = game::codec::read_trigger_def(many.root());
		REQUIRE(trigger.effects.size() == 1u);
		CHECK(trigger.effects.front().kind == rules::EffectKind::gain_life);
	}
}

TEST_CASE("pack.json sections are isolated so one bad section keeps pack.id")
{
	SUBCASE("malformed optional section is diagnosed without wiping pack.id")
	{
		TempPackDir dir("iso_optional");
		write_base_v1_pack(dir);
		dir.write_file("pack.json", synth_manifest_with(R"(,
  "shop_deals": { "bogus_key": 1 },
  "locales": "not-an-array")"));
		const game::PackLoadResult res =
			game::load_pack_from_directory_diagnosed(dir.path().string());
		CHECK(res.pack.id == "synth_v1");
		CHECK(res.pack.display_name == "Synthetic V1");
		const std::string errors = join_error_messages(res.diagnostics);
		CHECK(errors.find("bogus_key") != std::string::npos);
		CHECK(errors.find("locales") != std::string::npos);
		CHECK_THROWS_AS(game::load_pack_from_directory_unvalidated(dir.path().string()),
						std::runtime_error);
	}

	SUBCASE("unknown top-level key is reported but the manifest still loads")
	{
		TempPackDir dir("iso_unknown");
		write_base_v1_pack(dir);
		dir.write_file("pack.json", synth_manifest_with(R"(, "surprise": true)"));
		const game::PackLoadResult res =
			game::load_pack_from_directory_diagnosed(dir.path().string());
		CHECK(res.pack.id == "synth_v1");
		CHECK(join_error_messages(res.diagnostics).find("surprise") != std::string::npos);
	}

	SUBCASE("an invalid id is still discarded")
	{
		TempPackDir dir("iso_bad_id");
		write_base_v1_pack(dir);
		std::string manifest = synth_manifest_with("");
		manifest.replace(manifest.find("synth_v1"), 8u, "Bad Id!");
		dir.write_file("pack.json", manifest);
		const game::PackLoadResult res =
			game::load_pack_from_directory_diagnosed(dir.path().string());
		CHECK(res.pack.id.empty());
		CHECK_FALSE(join_error_messages(res.diagnostics).empty());
	}
}

TEST_CASE("locale font_file and locale path containment are validated")
{
	const auto write_locale_pack = [](const TempPackDir& dir, std::string_view locale_fields)
	{
		write_base_v1_pack(dir);
		dir.write_file("pack.json", synth_manifest_with(std::string(R"(,
  "locales": [{ "code": "es", "display_name": "ES", "file": "locales/es.json")") +
														std::string(locale_fields) + "}]"));
		dir.write_file("locales/es.json", R"({ "code": "es", "display_name": "ES",
  "ui_strings": { "title_play": "Jugar" } })");
	};

	SUBCASE("clean ttf path is accepted")
	{
		TempPackDir dir("font_ok");
		write_locale_pack(dir, R"(, "font_file": "fonts/es.TTF")");
		dir.write_file("fonts/es.TTF", "not-a-real-font");
		const game::PackLoadResult res =
			game::load_pack_from_directory_diagnosed(dir.path().string());
		CHECK(join_error_messages(res.diagnostics).empty());
		REQUIRE(res.pack.locale_entries.size() == 1u);
		CHECK(res.pack.locale_entries.front().font_file == "fonts/es.TTF");
	}

	SUBCASE("traversal, absolute, backslash, drive and bad-extension paths are rejected")
	{
		const std::array<std::string_view, 8> bad_fonts = {
			"../outside.ttf", "fonts/../../outside.ttf",
			"/etc/font.ttf",  "fonts\\\\es.ttf",
			"C:font.ttf",	  "fonts/es.png",
			"fonts/es",		  "fonts/.ttf",
		};
		for (const std::string_view bad : bad_fonts)
		{
			CAPTURE(bad);
			TempPackDir dir("font_bad");
			write_locale_pack(dir, std::string(R"(, "font_file": ")") + std::string(bad) + "\"");
			const game::PackLoadResult res =
				game::load_pack_from_directory_diagnosed(dir.path().string());
			CHECK(join_error_messages(res.diagnostics).find("font_file") != std::string::npos);
		}
	}

	SUBCASE("locale table font_file override is validated too")
	{
		TempPackDir dir("font_table");
		write_locale_pack(dir, "");
		dir.write_file("locales/es.json", R"({ "code": "es", "display_name": "ES",
  "font_file": "../escape.ttf", "ui_strings": { "title_play": "Jugar" } })");
		const game::PackLoadResult res =
			game::load_pack_from_directory_diagnosed(dir.path().string());
		CHECK(join_error_messages(res.diagnostics).find("font_file") != std::string::npos);
		CHECK_FALSE(res.pack.locales.contains("es"));
	}

	SUBCASE("symlinked font file is rejected")
	{
		TempPackDir dir("font_symlink");
		write_locale_pack(dir, R"(, "font_file": "fonts/es.ttf")");
		dir.write_file("outside/real.ttf", "x");
		std::filesystem::create_directories(dir.path() / "fonts");
		if (try_make_symlink(dir.path() / "outside" / "real.ttf", dir.path() / "fonts" / "es.ttf",
							 false))
		{
			const game::PackLoadResult res =
				game::load_pack_from_directory_diagnosed(dir.path().string());
			CHECK_FALSE(join_error_messages(res.diagnostics).empty());
			CHECK_FALSE(res.pack.locales.contains("es"));
		}
	}

	SUBCASE("intermediate directory symlink on a locale file path is rejected")
	{
		TempPackDir dir("loc_dir_link");
		write_base_v1_pack(dir);
		dir.write_file("pack.json", synth_manifest_with(R"(,
  "locales": [{ "code": "es", "display_name": "ES", "file": "linked/sub/es.json" }])"));
		dir.write_file("real/sub/es.json", R"({ "code": "es", "display_name": "ES" })");
		if (try_make_symlink(dir.path() / "real", dir.path() / "linked", true))
		{
			const game::PackLoadResult res =
				game::load_pack_from_directory_diagnosed(dir.path().string());
			CHECK_FALSE(join_error_messages(res.diagnostics).empty());
			CHECK_FALSE(res.pack.locales.contains("es"));
		}
	}
}