#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "game/pack_loader.h"
#include "game/save_io.h"
#include "rules/ai.h"
#include "rules/catalog.h"
#include "rules/match.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace manaclub;

namespace
{
	class TempPackDir
	{
	public:
		TempPackDir(std::string_view label)
		{
			static std::atomic<int> counter{ 0 };
			const int id = counter.fetch_add(1);
			path_ = std::filesystem::temp_directory_path() /
				("manaclub_pack_loader_test_" + std::string(label) + "_" + std::to_string(id));
			std::filesystem::remove_all(path_);
			std::filesystem::create_directories(path_);
		}

		~TempPackDir()
		{
			std::error_code ec;
			std::filesystem::remove_all(path_, ec);
		}

		TempPackDir(const TempPackDir&) = delete;
		TempPackDir& operator=(const TempPackDir&) = delete;

		const std::filesystem::path& path() const noexcept
		{
			return path_;
		}

		void write_file(std::string_view filename, std::string_view content) const
		{
			std::ofstream out(path_ / filename, std::ios::binary | std::ios::trunc);
			REQUIRE(out.is_open());
			out << content;
			REQUIRE(out.good());
		}

	private:
		std::filesystem::path path_;
	};

	void write_base_v1_pack(const TempPackDir& dir)
	{
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v1",
  "display_name": "Synthetic V1",
  "currency_name": "Tokens",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_one"]
})");
		dir.write_file("palette.json", R"({
  "name": "Test Palette",
  "max_colors": 16,
  "bg_hex": "101018",
  "panel_hex": "202030",
  "border_hex": "404060",
  "accent_hex": "d0a040",
  "text_hex": "f0f0f8"
})");
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Test Plains", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "Test Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2 }
  ]
})");
		dir.write_file("decks.json", R"({
  "decks": [
    {
      "id": "starter_one",
      "name": "Starter One",
      "cards": [
        { "card_id": "land_w", "count": 2 },
        { "card_id": "unit_w", "count": 2 }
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
      "npcs": [
        {
          "id": "npc_one",
          "name": "Rowan",
          "title": "Host",
          "deck_id": "starter_one",
          "greeting": "Ready to duel?",
          "reward_currency": 25
        }
      ]
    }
  ]
})");
	}

	void write_base_v2_pack(const TempPackDir& dir)
	{
		dir.write_file("pack.json", R"({
  "schema_version": 1,
  "id": "synth_v2",
  "display_name": "Synthetic V2",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_v2"],
  "audio": { "club_bgm": "club_bgm", "duel_bgm": "duel_bgm" },
  "art_sheets": { "card_art": "card_art", "portraits": "portraits", "badges": "badges" },
  "duplicate_refund": { "common": 12, "uncommon": 30, "rare": 60 }
})");
		dir.write_file("palette.json", R"({
  "name": "Test Palette V2",
  "max_colors": 32,
  "bg_hex": "101018",
  "panel_hex": "202030",
  "border_hex": "404060",
  "accent_hex": "d0a040",
  "text_hex": "f0f0f8"
})");
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Plain Field", "cost": "0", "type": "land", "rarity": "common", "produces": "W", "art": "land_w" },
    { "id": "land_r", "name": "Red Ridge", "cost": "0", "type": "land", "rarity": "common", "produces": "R", "art": "land_r" },
    {
      "id": "unit_common",
      "name": "Vanguard Squire",
      "cost": "W",
      "type": "creature",
      "rarity": "common",
      "power": 1,
      "toughness": 2,
      "triggers": [
        { "event": "when_enters", "effect": { "kind": "add_plus_counters", "amount": 1, "target": "self" } }
      ],
      "art": "unit_common"
    },
    {
      "id": "unit_uncommon",
      "name": "Cinder Scout",
      "cost": "1R",
      "type": "creature",
      "rarity": "uncommon",
      "power": 2,
      "toughness": 1,
      "keywords": ["haste"],
      "triggers": [
        { "event": "when_dies", "effect": { "kind": "deal_damage", "amount": 1, "target": "any" } }
      ],
      "art": "unit_uncommon"
    },
    {
      "id": "spell_rare",
      "name": "Banner Surge",
      "cost": "2W",
      "type": "sorcery",
      "rarity": "rare",
      "effect": { "kind": "add_plus_counters", "amount": 2, "target": "friendly_creature" },
      "art": "spell_rare"
    }
  ]
})");
		dir.write_file("decks.json", R"({
  "decks": [
    {
      "id": "starter_v2",
      "name": "Starter V2",
      "cards": [
        { "card_id": "land_w", "count": 2 },
        { "card_id": "unit_common", "count": 2 }
      ]
    }
  ]
})");
		dir.write_file("boosters.json", R"({
  "boosters": [
    {
      "id": "starter_pack",
      "name": "Starter Pack",
      "price": 90,
      "required_badges": 0,
      "slots": [
        { "rarity": "common", "count": 2, "colors": ["W"] },
        { "rarity": "uncommon", "count": 1, "colors": ["R"] },
        { "rarity": "rare", "count": 1 }
      ]
    }
  ]
})");
		dir.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "hall_v2",
      "name": "Hall V2",
      "badge_name": "Sun Crest",
      "required_badges": 0,
      "is_champion": false,
      "badge_art": "badge_sun",
      "npcs": [
        {
          "id": "npc_member",
          "name": "Alden",
          "title": "Apprentice",
          "role": "member",
          "portrait": "npc_alden",
          "deck_id": "starter_v2",
          "greeting": "Shall we begin?",
          "victory_line": "Well played.",
          "defeat_line": "I will train harder.",
          "reward_currency": 40,
          "reward_booster_id": "starter_pack"
        }
      ]
    },
    {
      "id": "citadel_v2",
      "name": "Citadel V2",
      "badge_name": "Crown Crest",
      "required_badges": 1,
      "is_champion": true,
      "badge_art": "badge_crown",
      "npcs": [
        {
          "id": "npc_champ",
          "name": "Sera",
          "title": "Champion",
          "role": "champion",
          "portrait": "npc_sera",
          "deck_id": "starter_v2",
          "greeting": "Face the crown.",
          "victory_line": "A worthy duel.",
          "defeat_line": "You take the crown.",
          "reward_currency": 200
        }
      ]
    }
  ]
})");
	}

	void check_pack_and_starters(const std::filesystem::path& pack_dir)
	{
		const world::PackData pack = game::load_pack_from_directory(pack_dir.string());
		CHECK_FALSE(pack.cards.empty());
		CHECK_FALSE(pack.starter_deck_ids.empty());
		CHECK_FALSE(pack.clubs.empty());

		const world::DeckDef* deck_0 = world::find_deck(pack, pack.starter_deck_ids[0]);
		const world::DeckDef* deck_1 = world::find_deck(
			pack, pack.starter_deck_ids.size() > 1
				? pack.starter_deck_ids[1]
				: pack.starter_deck_ids[0]);
		REQUIRE(deck_0 != nullptr);
		REQUIRE(deck_1 != nullptr);

		const std::vector<std::string> expanded_0 = world::expand_deck(*deck_0);
		const std::vector<std::string> expanded_1 = world::expand_deck(*deck_1);
		CHECK(static_cast<int>(expanded_0.size()) >= pack.min_deck_size);
		CHECK(static_cast<int>(expanded_1.size()) >= pack.min_deck_size);

		const rules::CardCatalog catalog(pack.cards);
		rules::MatchState match = rules::create_match_with_mulligan(
			expanded_0, expanded_1, 42, 0, pack.max_creature_slots, pack.max_support_slots);
		CHECK(match.players[0].hand.size() == 7);
		CHECK(match.players[1].hand.size() == 7);

		// Run a deterministic AI-vs-AI match on the pack's starters.
		int steps = 0;
		while (!rules::match_over(match) && steps < 4000 && match.turn_number <= 200)
		{
			int actor = 0;
			if (match.phase == rules::Phase::mulligan)
			{
				actor = (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0 : 1;
			}
			else if (rules::needs_trigger_target(match))
			{
				actor = match.pending_triggers.front().controller;
			}
			else if (rules::needs_attacker_declaration(match))
			{
				actor = match.active_player;
			}
			else if (rules::needs_blocker_declaration(match))
			{
				actor = 1 - match.active_player;
			}
			else if (rules::needs_cleanup_discard(match))
			{
				actor = match.active_player;
			}
			else
			{
				actor = match.priority_player;
			}
			REQUIRE(rules::step_ai(match, catalog, actor));
			++steps;
		}
		CHECK(rules::match_over(match));
	}
}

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
		if (card.is_equipment) has_equipment = true;
		if (card.is_aura) has_aura = true;
		if (card.type == rules::CardType::land && card.produces_colors.size() >= 2 && card.enters_tapped)
		{
			has_dual_land = true;
		}
		for (const rules::TriggerDef& trig : card.triggers)
		{
			if (trig.event == rules::TriggerEvent::when_attacks) has_when_attacks = true;
		}
		switch (card.effect.kind)
		{
		case rules::EffectKind::deal_damage: has_damage = true; break;
		case rules::EffectKind::destroy_creature: has_destroy = true; break;
		case rules::EffectKind::tap_creature: has_tap = true; break;
		case rules::EffectKind::buff_until_eot: has_buff = true; break;
		case rules::EffectKind::draw_cards: has_draw = true; break;
		case rules::EffectKind::gain_life: has_gain_life = true; break;
		case rules::EffectKind::create_tokens: has_create_tokens = true; break;
		case rules::EffectKind::exile_creature: has_exile = true; break;
		case rules::EffectKind::counter_spell: has_counter = true; break;
		case rules::EffectKind::add_plus_counters: break;
		case rules::EffectKind::none: break;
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
	CHECK(pack.duplicate_refund.common == 10);
	CHECK(pack.duplicate_refund.uncommon == 25);
	CHECK(pack.duplicate_refund.rare == 50);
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
	CHECK(common_card->triggers[0].effect.kind == rules::EffectKind::add_plus_counters);
	CHECK(common_card->triggers[0].effect.amount == 1);
	CHECK(common_card->triggers[0].effect.target == rules::EffectTarget::self);

	const rules::CardDef* uncommon_card = world::find_card(pack, "unit_uncommon");
	REQUIRE(uncommon_card != nullptr);
	CHECK(uncommon_card->rarity == rules::CardRarity::uncommon);
	REQUIRE(uncommon_card->triggers.size() == 1);
	CHECK(uncommon_card->triggers[0].event == rules::TriggerEvent::when_dies);
	CHECK(uncommon_card->triggers[0].effect.target == rules::EffectTarget::any);

	const rules::CardDef* rare_card = world::find_card(pack, "spell_rare");
	REQUIRE(rare_card != nullptr);
	CHECK(rare_card->rarity == rules::CardRarity::rare);
	CHECK(rare_card->effect.target == rules::EffectTarget::friendly_creature);

	REQUIRE(pack.boosters.size() == 1);
	CHECK(pack.boosters[0].id == "starter_pack");
	CHECK(pack.boosters[0].price == 90);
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

TEST_CASE("campaign save v2 JSON round-trips and rejects unknown keys")
{
	world::CampaignSave save;
	save.schema_version = world::current_save_schema_version;
	save.pack_id = "demo";
	save.selected_deck_id = "ember_vanguard";
	save.currency = 110;
	save.wins = 3;
	save.losses = 1;
	save.draws = 2;
	save.defeated_npc_ids = { "club_host_rowan", "club_scout_bren" };
	save.earned_badge_club_ids = { "founders_hall" };
	save.collection = { { "demo_ward_guard", 3 }, { "demo_spark_runner", 4 } };
	save.custom_decks = {
		{ "Alpha", { { "demo_plains", 20 }, { "demo_ward_guard", 3 } } },
		{ "Deck 2", {} },
		{ "Deck 3", {} },
		{ "Deck 4", {} },
	};
	save.active_deck_slot = 0;
	save.pending_bonus_boosters = { "ember_pack" };
	save.champion_defeated = true;
	save.sfx_volume = 0.75f;
	save.music_volume = 0.5f;
	save.muted = true;

	const std::string json = game::serialize_campaign_save(save);
	const world::CampaignSave loaded = game::parse_campaign_save(json, "test_save_v3.json");
	CHECK(loaded.schema_version == world::current_save_schema_version);
	CHECK(loaded.pack_id == "demo");
	CHECK(loaded.selected_deck_id == "ember_vanguard");
	CHECK(loaded.currency == 110);
	CHECK(loaded.wins == 3);
	CHECK(loaded.losses == 1);
	CHECK(loaded.draws == 2);
	CHECK(loaded.defeated_npc_ids == save.defeated_npc_ids);
	CHECK(loaded.earned_badge_club_ids == save.earned_badge_club_ids);
	CHECK(loaded.collection == save.collection);
	REQUIRE(loaded.custom_decks.size() == 4);
	CHECK(loaded.custom_decks[0].name == "Alpha");
	REQUIRE(loaded.custom_decks[0].entries.size() == 2);
	CHECK(loaded.custom_decks[0].entries[0].card_id == "demo_plains");
	CHECK(loaded.custom_decks[0].entries[0].count == 20);
	CHECK(loaded.active_deck_slot == 0);
	CHECK(loaded.pending_bonus_boosters == save.pending_bonus_boosters);
	CHECK(loaded.champion_defeated);
	CHECK(loaded.sfx_volume == doctest::Approx(0.75f));
	CHECK(loaded.music_volume == doctest::Approx(0.5f));
	CHECK(loaded.muted);

	// Unknown key in v1 save rejected.
	CHECK_THROWS_AS(
		game::parse_campaign_save(R"({"schema_version":1,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"extra":true})", "bad_v1.json"),
		std::runtime_error);

	// Unknown key in v2 save rejected.
	CHECK_THROWS_AS(
		game::parse_campaign_save(R"({"schema_version":2,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"extra":1})", "bad_v2.json"),
		std::runtime_error);

	// Unsupported schema version rejected.
	CHECK_THROWS_AS(
		game::parse_campaign_save(R"({"schema_version":4,"pack_id":"demo"})", "bad_v4.json"),
		std::runtime_error);
}

TEST_CASE("campaign save v1 parses and migrates cleanly to v2 via sanitize_save")
{
	const std::string v1_json = R"({
  "schema_version": 1,
  "pack_id": "synth_v1",
  "selected_deck_id": "starter_one",
  "currency": 75,
  "wins": 2,
  "losses": 1,
  "draws": 0,
  "defeated_npc_ids": ["npc_one"],
  "earned_badge_club_ids": ["hall_one"]
})";

	world::CampaignSave save = game::parse_campaign_save(v1_json, "legacy_v1.json");
	CHECK(save.schema_version == 1);
	CHECK(save.currency == 75);
	CHECK(save.wins == 2);

	TempPackDir dir("v1_migrate");
	write_base_v1_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());

	world::sanitize_save(save, pack);
	CHECK(save.schema_version == world::current_save_schema_version);
	CHECK(save.currency == 75);
	CHECK(save.wins == 2);
	CHECK(save.losses == 1);
	CHECK(save.defeated_npc_ids == std::vector<std::string>{ "npc_one" });
	CHECK(save.earned_badge_club_ids == std::vector<std::string>{ "hall_one" });
	CHECK(save.collection.at("unit_w") == 2);
	CHECK(save.custom_decks.size() == world::max_custom_deck_slots);
	CHECK(save.active_deck_slot == 0);
}

TEST_CASE("campaign_save_exists and delete_campaign_save manage save file lifecycle")
{
	const std::string temp_pack_id = "manaclub_unit_test_save_io_temp";
	game::delete_campaign_save(temp_pack_id);
	CHECK_FALSE(game::campaign_save_exists(temp_pack_id));

	world::CampaignSave save;
	save.pack_id = temp_pack_id;
	save.selected_deck_id = "ember_vanguard";
	save.currency = 42;
	game::save_campaign_save(save);
	CHECK(game::campaign_save_exists(temp_pack_id));

	game::delete_campaign_save(temp_pack_id);
	CHECK_FALSE(game::campaign_save_exists(temp_pack_id));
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
	CHECK(spawn->effect.kind == rules::EffectKind::create_tokens);
	CHECK(spawn->effect.amount == 2);
	CHECK(spawn->effect.token_card_id == "tok_guard");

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
	CHECK(lord->activated_abilities[0].effect.mana_color == rules::ManaColor::white);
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
	CHECK(migrated.schema_version == 3);
	CHECK(migrated.display_filter == world::DisplayFilter::off);
	CHECK(migrated.currency == 200);
	CHECK(migrated.wins == 5);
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
	CHECK_FALSE(dual->produces.has_value());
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
	CHECK(banish->effect.kind == rules::EffectKind::exile_creature);
	CHECK(banish->effect.target == rules::EffectTarget::creature);

	const rules::CardDef* halt = world::find_card(pack, "halt");
	REQUIRE(halt != nullptr);
	CHECK(halt->effect.kind == rules::EffectKind::counter_spell);
	CHECK(halt->effect.target == rules::EffectTarget::default_target);

	const rules::CardDef* striker = world::find_card(pack, "striker");
	REQUIRE(striker != nullptr);
	CHECK(striker->keywords.has(rules::Keyword::reach));
	CHECK(striker->keywords.has(rules::Keyword::lifelink));
	REQUIRE(striker->triggers.size() == 1);
	CHECK(striker->triggers[0].event == rules::TriggerEvent::when_attacks);
	CHECK(striker->triggers[0].effect.target == rules::EffectTarget::self);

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
	CHECK(lord->activated_abilities[0].effect.mana_color == rules::ManaColor::white);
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
	CHECK(migrated.schema_version == 3);
	CHECK(migrated.display_filter == world::DisplayFilter::off);
	CHECK(migrated.currency == 200);
	CHECK(migrated.wins == 5);
}
