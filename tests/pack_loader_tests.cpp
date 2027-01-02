#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "engine/core/file_path.h"
#include "game/json_codec.h"
#include "game/pack_loader.h"
#include "game/resume_io.h"
#include "game/save_io.h"
#include "rules/ai.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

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
			const std::filesystem::path full_path = path_ / filename;
			std::filesystem::create_directories(full_path.parent_path());
			std::ofstream out(full_path, std::ios::binary | std::ios::trunc);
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
      "price": 130,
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

	std::string make_unique_test_pack_id(std::string_view label)
	{
		static std::atomic<int> counter{ 0 };
		const int seq = counter.fetch_add(1);
#if defined(_WIN32)
		const long pid = static_cast<long>(_getpid());
#else
		const long pid = static_cast<long>(getpid());
#endif
		return "t_" + std::string(label) + "_" + std::to_string(pid) + "_" + std::to_string(seq);
	}

	void remove_file_and_sidecars(const std::string& primary_utf8)
	{
		std::error_code ec;
		std::filesystem::remove(labrador::path_from_utf8(primary_utf8), ec);
		std::filesystem::remove(labrador::path_from_utf8(primary_utf8 + ".bak"), ec);
		std::filesystem::remove(labrador::path_from_utf8(primary_utf8 + ".corrupt"), ec);
	}

	class ScopedCampaignSaveCleanup
	{
	public:
		explicit ScopedCampaignSaveCleanup(std::string pack_id)
			: pack_id_(std::move(pack_id))
			, primary_path_(game::campaign_save_path(pack_id_))
		{
			remove_file_and_sidecars(primary_path_);
		}

		~ScopedCampaignSaveCleanup()
		{
			remove_file_and_sidecars(primary_path_);
		}

		ScopedCampaignSaveCleanup(const ScopedCampaignSaveCleanup&) = delete;
		ScopedCampaignSaveCleanup& operator=(const ScopedCampaignSaveCleanup&) = delete;

		const std::string& primary_path() const noexcept { return primary_path_; }

	private:
		std::string pack_id_;
		std::string primary_path_;
	};

	class ScopedResumeSnapshotCleanup
	{
	public:
		explicit ScopedResumeSnapshotCleanup(std::string pack_id)
			: pack_id_(std::move(pack_id))
			, primary_path_(game::resume_snapshot_path(pack_id_))
		{
			remove_file_and_sidecars(primary_path_);
		}

		~ScopedResumeSnapshotCleanup()
		{
			remove_file_and_sidecars(primary_path_);
		}

		ScopedResumeSnapshotCleanup(const ScopedResumeSnapshotCleanup&) = delete;
		ScopedResumeSnapshotCleanup& operator=(const ScopedResumeSnapshotCleanup&) = delete;

		const std::string& primary_path() const noexcept { return primary_path_; }

	private:
		std::string pack_id_;
		std::string primary_path_;
	};

	int pending_actor(const rules::MatchState& match) noexcept
	{
		if (match.phase == rules::Phase::mulligan)
		{
			return (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0 : 1;
		}
		if (rules::needs_scry_choice(match))
		{
			return match.pending_scry()->player;
		}
		if (rules::needs_forced_discard(match))
		{
			return match.pending_discard()->player;
		}
		if (rules::needs_forced_sacrifice(match))
		{
			return match.pending_sacrifice()->player;
		}
		if (rules::needs_land_fetch(match))
		{
			return match.pending_land_fetch()->player;
		}
		if (rules::needs_trigger_target(match))
		{
			return match.pending_triggers.front().controller;
		}
		if (rules::needs_attacker_declaration(match))
		{
			return match.active_player;
		}
		if (rules::needs_blocker_declaration(match))
		{
			return 1 - match.active_player;
		}
		if (rules::needs_blocker_order(match))
		{
			return match.active_player;
		}
		if (rules::needs_cleanup_discard(match))
		{
			return match.active_player;
		}
		return match.priority_player;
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
			const int actor = pending_actor(match);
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
		if (!card.effects.empty())
		switch (card.effects.front().kind)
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
		game::parse_campaign_save(R"({"schema_version":10,"pack_id":"demo"})", "bad_v10.json"),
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
	const std::string temp_pack_id = make_unique_test_pack_id("save");
	ScopedCampaignSaveCleanup cleanup(temp_pack_id);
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

TEST_CASE("save v4 round-trips, v3 migrates to v4, and unknown keys rejected")
{
	world::CampaignSave save;
	save.schema_version = world::current_save_schema_version;
	save.pack_id = "demo";
	save.selected_deck_id = "ember_vanguard";
	save.ai_speed = world::AiSpeed::fast;
	save.solved_puzzle_ids = { "p1", "p2" };
	save.limited_runs_completed = 3;
	save.limited_trophies = 1;
	save.best_limited_wins = 3;

	const std::string json = game::serialize_campaign_save(save);
	const world::CampaignSave roundtrip = game::parse_campaign_save(json, "save_v5.json");
	CHECK(roundtrip.schema_version == world::current_save_schema_version);
	CHECK(roundtrip.ai_speed == world::AiSpeed::fast);
	CHECK(roundtrip.solved_puzzle_ids == save.solved_puzzle_ids);
	CHECK(roundtrip.limited_runs_completed == 3);
	CHECK(roundtrip.limited_trophies == 1);
	CHECK(roundtrip.best_limited_wins == 3);

	const std::string v3_json = R"({
  "schema_version": 3,
  "pack_id": "synth_v1",
  "selected_deck_id": "starter_one",
  "currency": 90,
  "wins": 4,
  "losses": 1,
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
  "display_filter": "lcd",
  "reduce_motion": true,
  "tournaments_won": 1,
  "best_tournament_round": 4,
  "current_win_streak": 2,
  "best_win_streak": 3,
  "total_damage_dealt": 50,
  "total_spells_cast": 12,
  "total_creatures_summoned": 8,
  "rematch_defeated_npc_ids": []
})";
	world::CampaignSave v3 = game::parse_campaign_save(v3_json, "legacy_v3.json");
	CHECK(v3.schema_version == 3);
	CHECK(v3.display_filter == world::DisplayFilter::lcd);
	CHECK(v3.tournaments_won == 1);

	TempPackDir dir("v3_migrate");
	write_base_v1_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	world::sanitize_save(v3, pack);
	CHECK(v3.schema_version == world::current_save_schema_version);
	CHECK(v3.ai_speed == world::AiSpeed::normal);
	CHECK(v3.tournaments_won == 1);

	// Unknown key in v3 rejected.
	CHECK_THROWS_AS(
		game::parse_campaign_save(R"({"schema_version":3,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"fast"})", "bad_v3.json"),
		std::runtime_error);

	// Unknown key in v4 rejected.
	CHECK_THROWS_AS(
		game::parse_campaign_save(R"({"schema_version":4,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":0,"limited_trophies":0,"best_limited_wins":0,"extra":1})", "bad_v4.json"),
		std::runtime_error);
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
		CHECK_THROWS_AS(game::load_pack_from_directory(neg_dir.path().string()), std::runtime_error);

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
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_puz.path().string()), std::runtime_error);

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
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_perm.path().string()), std::runtime_error);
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
	REQUIRE(pack.decks.size() == 46);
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
				if (def != nullptr && !def->is_token) ++total;
			}
			for (const auto& cid : ps.hand)
			{
				const auto* def = catalog.find(cid);
				if (def != nullptr && !def->is_token) ++total;
			}
			for (const auto& cid : ps.graveyard)
			{
				const auto* def = catalog.find(cid);
				if (def != nullptr && !def->is_token) ++total;
			}
			for (const auto& cid : ps.exile)
			{
				const auto* def = catalog.find(cid);
				if (def != nullptr && !def->is_token) ++total;
			}
		}
		for (const auto& perm : m.battlefield)
		{
			const auto* def = catalog.find(perm.card_id);
			if (def != nullptr && !def->is_token) ++total;
		}
		for (const auto& item : m.stack)
		{
			if (item.kind == rules::StackItemKind::spell)
			{
				const auto* def = catalog.find(item.card_id);
				if (def != nullptr && !def->is_token) ++total;
			}
		}
		auto count_deferred = [&catalog, &total](const auto* choice)
		{
			if (choice != nullptr && choice->defer_spell_move && !choice->deferred_spell_card_id.empty())
			{
				const auto* def = catalog.find(choice->deferred_spell_card_id);
				if (def != nullptr && !def->is_token) ++total;
			}
		};
		if (const rules::PendingScry* scry = m.pending_scry(); scry != nullptr)
		{
			for (const auto& cid : scry->cards)
			{
				const auto* def = catalog.find(cid);
				if (def != nullptr && !def->is_token) ++total;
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
			d0, d1, 10000ULL + static_cast<std::uint64_t>(i * 97),
			static_cast<int>(i % 2),
			pack.max_creature_slots,
			pack.max_support_slots);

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

TEST_CASE("demo pack covers all v2.5, v3.0, M10, and v4.0 showcase mechanics and all 32 puzzles solve against master AI")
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
		if (card.ward_cost > 0) has_ward = true;

		if ((card.type == rules::CardType::instant || card.type == rules::CardType::sorcery) &&
			!card.effects.empty() && card.effects[0].kind == rules::EffectKind::fight)
		{
			has_fight_spell = true;
		}
		if (!card.effects.empty() && card.effects[0].kind == rules::EffectKind::opponent_sacrifices) has_edict = true;
		if (!card.effects.empty() && card.effects[0].kind == rules::EffectKind::drain_life) has_drain = true;
		if (!card.effects.empty() && card.effects[0].kind == rules::EffectKind::fetch_basic_land) has_fetch = true;

		for (const rules::TriggerDef& trig : card.triggers)
		{
			switch (trig.event)
			{
			case rules::TriggerEvent::when_deals_combat_damage: has_combat_dmg_trig = true; break;
			case rules::TriggerEvent::at_upkeep: has_upkeep_trig = true; break;
			case rules::TriggerEvent::at_end_step: has_end_step_trig = true; break;
			case rules::TriggerEvent::when_cast_noncreature: has_cast_noncreature_trig = true; break;
			case rules::TriggerEvent::when_gains_life: has_gains_life_trig = true; break;
			case rules::TriggerEvent::when_any_creature_dies: has_any_dies_trig = true; break;
			default: break;
			}
			if (card.type == rules::CardType::creature && !trig.effects.empty() && trig.effects[0].kind == rules::EffectKind::fight)
			{
				has_fight_creature = true;
			}
			if (!trig.effects.empty() && trig.effects[0].kind == rules::EffectKind::drain_life) has_drain = true;
			if (!trig.effects.empty() && trig.effects[0].kind == rules::EffectKind::fetch_basic_land) has_fetch = true;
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

	// 2) Verify all 32 demo puzzles (10 easy, 11 medium, 11 hard, incl. 3 survive puzzles) with progressive hints and par_actions.
	REQUIRE(pack.puzzles.size() == 32);
	int easy_count = 0;
	int medium_count = 0;
	int hard_count = 0;
	int survive_count = 0;
	for (const world::PuzzleDef& p : pack.puzzles)
	{
		if (p.difficulty == world::PuzzleDifficulty::easy) ++easy_count;
		else if (p.difficulty == world::PuzzleDifficulty::medium) ++medium_count;
		else if (p.difficulty == world::PuzzleDifficulty::hard) ++hard_count;
		if (p.goal == rules::PuzzleGoal::survive) ++survive_count;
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
	CHECK(medium_count == 11);
	CHECK(hard_count == 11);
	CHECK(survive_count == 3);

	// Helper lambdas for replaying exact legal human moves vs master AI.
	auto find_hand_idx = [](const rules::MatchState& m, int player, std::string_view card_id) -> std::size_t
	{
		const auto& hand = m.players[static_cast<std::size_t>(player)].hand;
		for (std::size_t i = 0; i < hand.size(); ++i)
		{
			if (hand[i] == card_id) return i;
		}
		FAIL("Card not found in hand: " << card_id);
		return 0;
	};

	auto find_perm_id = [](const rules::MatchState& m, int controller, std::string_view card_id) -> int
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
			if (rules::match_over(m)) break;
			if (rules::needs_trigger_target(m) && m.pending_triggers.front().controller == 0)
			{
				if (default_player_trigger_target.kind != rules::TargetKind::none)
				{
					REQUIRE(rules::choose_trigger_target(m, catalog, 0, default_player_trigger_target));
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
				REQUIRE(rules::resolve_land_fetch(m, catalog, 0, m.pending_land_fetch()->available_colors.front()));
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

	auto pass_to_phase = [&](rules::MatchState& m, rules::Phase target_phase, rules::AiDifficulty tier)
	{
		int guard = 0;
		while (!rules::match_over(m) && m.phase != target_phase && guard < 200)
		{
			drain_opponent_ai(m, tier);
			if (rules::match_over(m) || m.phase == target_phase) break;
			REQUIRE(m.priority_player == 0);
			REQUIRE(rules::pass_priority(m, catalog, 0));
			++guard;
		}
		REQUIRE(guard < 200);
	};

	auto attack_with_all = [&](rules::MatchState& m, rules::AiDifficulty tier)
	{
		pass_to_phase(m, rules::Phase::combat_attackers, tier);
		if (rules::match_over(m)) return;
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
		rules::Target primary, rules::Target secondary, rules::AiDifficulty tier,
		rules::Target default_player_trigger_target = {})
	{
		drain_opponent_ai(m, tier);
		INFO("Casting " << card_id << " phase=" << rules::to_string(m.phase)
			<< " prio=" << m.priority_player
			<< " stack=" << m.stack.size()
			<< " trig=" << m.pending_triggers.size()
			<< " fetch=" << rules::needs_land_fetch(m)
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
			if (rules::match_over(m)) break;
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
			cast_and_resolve(m, "demo_rally_guard", { rules::TargetKind::permanent, duelist }, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_easy_pacify_lane")
		{
			const int golem = find_perm_id(m, 1, "demo_iron_golem");
			cast_and_resolve(m, "demo_pacify_shackles", { rules::TargetKind::permanent, golem }, {}, tier);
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
			const rules::Target face{ rules::TargetKind::player, 1 };
			cast_and_resolve(m, "demo_cinder_bolt", face, {}, tier, face);
			cast_and_resolve(m, "demo_rally_guard", { rules::TargetKind::permanent, scholar }, {}, tier, face);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_med_fight_break")
		{
			const int viper = find_perm_id(m, 0, "demo_thorn_viper");
			const int behemoth = find_perm_id(m, 1, "demo_elder_behemoth");
			cast_and_resolve(
				m, "demo_grove_ambush",
				{ rules::TargetKind::permanent, viper },
				{ rules::TargetKind::permanent, behemoth },
				tier);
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
			cast_and_resolve(m, "demo_shadow_sever", { rules::TargetKind::permanent, reaper }, {}, tier);
			cast_and_resolve(m, "demo_cinder_bolt", { rules::TargetKind::player, 1 }, {}, tier);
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
				if (rules::needs_trigger_target(m)) break;
				REQUIRE(rules::pass_priority(m, catalog, 0));
				++guard;
			}
			REQUIRE(rules::needs_trigger_target(m));
			REQUIRE(rules::choose_trigger_target(m, catalog, 0, { rules::TargetKind::permanent, ward_guard }));
			record_action(m);
			resolve_stack(m, tier);
			cast_and_resolve(m, "demo_briar_surge", { rules::TargetKind::permanent, charger }, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_hard_lifegain_chain")
		{
			const int wall = find_perm_id(m, 1, "demo_bastion_wall");
			const int duelist = find_perm_id(m, 0, "demo_sun_duelist");
			cast_and_resolve(m, "demo_sun_mending", {}, {}, tier);
			cast_and_resolve(m, "demo_pacify_shackles", { rules::TargetKind::permanent, wall }, {}, tier);
			cast_and_resolve(m, "demo_rally_guard", { rules::TargetKind::permanent, duelist }, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_hard_fetch_prowess")
		{
			CHECK(find_perm_id(m, 0, "demo_cinderfall_scout") >= 0);
			const rules::Target face{ rules::TargetKind::player, 1 };
			cast_and_resolve(m, "demo_wild_compass", {}, {}, tier, face);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
			REQUIRE(m.phase == rules::Phase::main_2);
			cast_and_resolve(m, "demo_cinder_bolt", face, {}, tier, face);
		}
		else if (p.id == "pz_hard_endstep_drain")
		{
			cast_and_resolve(m, "demo_dusk_edict", {}, {}, tier);
			cast_and_resolve(m, "demo_cinder_bolt", { rules::TargetKind::player, 1 }, {}, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
			// Pass through Main 2 into End Step so Vault Reaper drains the last 2 life.
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number <= p.turn_limit && guard < 100)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m)) break;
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
			opts.target = { rules::TargetKind::permanent, wall };
			REQUIRE(rules::cast_spell(m, catalog, 0, idx, opts));
			record_action(m);
			resolve_stack(m, tier);
			attack_with_all(m, tier);
			finish_combat_and_settle(m, tier);
		}
		else if (p.id == "pz_easy_flashback_finish")
		{
			const rules::Target face{ rules::TargetKind::player, 1 };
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
			CHECK(std::find(m.players[0].exile.begin(), m.players[0].exile.end(), "demo_ember_reprise") != m.players[0].exile.end());
		}
		else if (p.id == "pz_med_cycle_lethal")
		{
			const std::size_t cyc_idx = find_hand_idx(m, 0, "demo_spark_cyclist");
			REQUIRE(rules::can_cycle_card(m, catalog, 0, cyc_idx));
			REQUIRE(rules::cycle_card(m, catalog, 0, cyc_idx));
			record_action(m);
			cast_and_resolve(m, "demo_cinder_bolt", { rules::TargetKind::player, 1 }, {}, tier);
		}
		else if (p.id == "pz_med_x_burn")
		{
			const rules::Target face{ rules::TargetKind::player, 1 };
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
			const rules::Target face{ rules::TargetKind::player, 1 };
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
				if (rules::match_over(m) || m.turn_number >= 3) break;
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
			cast_and_resolve(m, "demo_cinder_bolt", { rules::TargetKind::permanent, opp_guard }, {}, tier);
			cast_and_resolve(m, "demo_briar_surge", { rules::TargetKind::permanent, stag }, {}, tier);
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
				if (rules::needs_scry_choice(m)) break;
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
				if (is_mill) kept_mill = true;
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
				if (rules::match_over(m)) break;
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
			cast_and_resolve(m, "demo_slag_crush", { rules::TargetKind::permanent, anthem }, {}, tier);
			cast_and_resolve(m, "demo_gale_return", { rules::TargetKind::permanent, opp_guard }, {}, tier);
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
			cast_and_resolve(m, "demo_dusk_reclaim", { rules::TargetKind::graveyard_card, banish_gy_id }, {}, tier);
			const int golem = find_perm_id(m, 1, "demo_iron_golem");
			cast_and_resolve(m, "demo_banish_light", { rules::TargetKind::permanent, golem }, {}, tier);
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
					REQUIRE(rules::cast_spell(m, catalog, 0, halt_idx, rules::Target{ rules::TargetKind::stack_item, spell_id }));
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
			const rules::Target face{ rules::TargetKind::player, 1 };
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
					opts.target = { rules::TargetKind::stack_item, spell_id };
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
			const rules::Target face{ rules::TargetKind::player, 1 };
			cast_and_resolve(m, "demo_cinder_bolt", face, {}, tier);
			const int golem = find_perm_id(m, 1, "demo_iron_golem");
			cast_and_resolve(m, "demo_pacify_shackles", { rules::TargetKind::permanent, golem }, {}, tier);
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number < 3 && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m) || m.turn_number >= 3) break;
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
			const rules::Target face{ rules::TargetKind::player, 1 };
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
				if (rules::match_over(m) || m.turn_number >= 3) break;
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
			const rules::Target face{ rules::TargetKind::player, 1 };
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
			REQUIRE(p.player.exile == std::vector<std::string>{ "demo_sun_mending" });

			// Negative check: failing to respond to Cinder Bolt on the stack is lethal.
			rules::MatchState pass_m = rules::create_puzzle_match(world::to_rules_puzzle_spec(p), catalog);
			int neg_guard = 0;
			while (!rules::match_over(pass_m) && pass_m.turn_number <= p.turn_limit && neg_guard < 100)
			{
				drain_opponent_ai(pass_m, tier);
				if (rules::match_over(pass_m) || pass_m.turn_number > p.turn_limit) break;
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
			cast_and_resolve(m, "demo_sunward_buckler", { rules::TargetKind::permanent, guard_id }, {}, tier);
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number <= p.turn_limit && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m) || m.turn_number > p.turn_limit) break;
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
			rules::MatchState pass_m = rules::create_puzzle_match(world::to_rules_puzzle_spec(p), catalog);
			int neg_guard = 0;
			while (!rules::match_over(pass_m) && pass_m.turn_number <= p.turn_limit && neg_guard < 100)
			{
				drain_opponent_ai(pass_m, tier);
				if (rules::match_over(pass_m) || pass_m.turn_number > p.turn_limit) break;
				if (rules::needs_blocker_declaration(pass_m))
				{
					const int sent = find_perm_id(pass_m, 0, "demo_aegis_sentinel");
					const int brawler = find_perm_id(pass_m, 1, "demo_ember_brawler");
					const std::array<rules::BlockAssignment, 1> blocks = { { { sent, brawler } } };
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

			// Positive solution: cast Canopy Haze during opponent's combat to prevent all combat damage.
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
				if (rules::match_over(m) || m.turn_number > p.turn_limit) break;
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
			REQUIRE(p.player.exile == std::vector<std::string>{ "demo_ember_reprise" });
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
			rules::MatchState partial_m = rules::create_puzzle_match(world::to_rules_puzzle_spec(p), catalog);
			drain_opponent_ai(partial_m, tier);
			const int p_guard_id = find_perm_id(partial_m, 0, "demo_ward_guard");
			cast_and_resolve(partial_m, "demo_sunward_buckler", { rules::TargetKind::permanent, p_guard_id }, {}, tier);
			int neg_guard = 0;
			while (!rules::match_over(partial_m) && partial_m.turn_number <= p.turn_limit && neg_guard < 100)
			{
				drain_opponent_ai(partial_m, tier);
				if (rules::match_over(partial_m) || partial_m.turn_number > p.turn_limit) break;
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

			// Positive solution: Sunward Buckler survives bolt AND Blight Mark finishes damaged Mist Drake.
			drain_opponent_ai(m, tier);
			const int guard_id = find_perm_id(m, 0, "demo_ward_guard");
			const int drake_id = find_perm_id(m, 1, "demo_mist_drake");
			cast_and_resolve(m, "demo_sunward_buckler", { rules::TargetKind::permanent, guard_id }, {}, tier);
			cast_and_resolve(m, "demo_blight_mark", { rules::TargetKind::permanent, drake_id }, {}, tier);
			int guard = 0;
			while (!rules::match_over(m) && m.turn_number <= p.turn_limit && guard < 200)
			{
				drain_opponent_ai(m, tier);
				if (rules::match_over(m) || m.turn_number > p.turn_limit) break;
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

	CHECK(solved_count == 32);
}

TEST_CASE("demo pack v4.0 showcase cards, clubs, props, secret challengers, and champion emblem")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	CHECK(pack.cards.size() == 192);
	CHECK(pack.decks.size() == 46);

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
		if (!card.protection_colors.empty()) has_prot = true;
		if (!card.grants_protection_colors.empty()) has_grants_prot = true;
		for (const auto& rep : card.replacements)
		{
			if (rep.kind == rules::ReplacementKind::enters_with_plus_counters) has_enters_plus = true;
			if (rep.kind == rules::ReplacementKind::prevent_next_damage) has_prevent_next = true;
		}
		auto scan_eff = [&](const rules::SpellEffect& eff)
		{
			if (eff.kind == rules::EffectKind::prevent_combat_damage) has_fog = true;
			if (eff.kind == rules::EffectKind::add_shield_counters) has_shield = true;
			if (eff.kind == rules::EffectKind::add_minus_counters) has_minus = true;
			if (eff.kind == rules::EffectKind::add_stun_counters) has_stun = true;
			if (eff.kind == rules::EffectKind::add_charge_counters) has_charge_add = true;
			if (eff.kind == rules::EffectKind::add_keyword_counter) has_kw_counter = true;
		};
		for (const auto& eff : card.effects) scan_eff(eff);
		for (const auto& ab : card.activated_abilities)
		{
			if (ab.charge_cost > 0) has_charge_cost = true;
			for (const auto& eff : ab.effects) scan_eff(eff);
		}
		for (const auto& trig : card.triggers)
		{
			if (trig.event == rules::TriggerEvent::when_leaves_battlefield) has_leaves_trig = true;
			if (trig.event == rules::TriggerEvent::when_cast_self) has_cast_self = true;
			if (trig.event == rules::TriggerEvent::when_cast_creature) has_cast_creature = true;
			for (const auto& eff : trig.effects) scan_eff(eff);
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
	CHECK(pack.version == "2.0.0");
	CHECK_FALSE(pack.description.empty());
	CHECK(pack.icon == "badge_citadel");
	CHECK(pack.crafting_shards.cost_common > pack.crafting_shards.refund_common);
	CHECK(pack.crafting_shards.cost_uncommon > pack.crafting_shards.refund_uncommon);
	CHECK(pack.crafting_shards.cost_rare > pack.crafting_shards.refund_rare);
	CHECK(pack.shop_deals.deal_count == 3);
	CHECK(pack.limited_entry_fees.keeper_draft_fee == 200);
	CHECK(pack.limited_entry_fees.keeper_sealed_fee == 250);

	CHECK(pack.cards.size() == 192);
	bool has_cost_modifier = false;
	bool has_static_rule = false;
	bool has_red_ward = false;
	bool has_white_x_cost = false;
	bool has_landfall_scout = false;
	for (const rules::CardDef& card : pack.cards)
	{
		if (!card.cost_modifiers.empty()) has_cost_modifier = true;
		if (!card.static_rules.empty()) has_static_rule = true;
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
		if (b.slots.empty()) continue;
		const auto& colors = b.slots[0].colors;
		if (colors.size() == 2)
		{
			const bool has_g = std::find(colors.begin(), colors.end(), rules::ManaColor::green) != colors.end();
			const bool has_u = std::find(colors.begin(), colors.end(), rules::ManaColor::blue) != colors.end();
			const bool has_b = std::find(colors.begin(), colors.end(), rules::ManaColor::black) != colors.end();
			const bool has_r = std::find(colors.begin(), colors.end(), rules::ManaColor::red) != colors.end();
			if (has_g && has_u) has_gu_booster = true;
			if (has_b && has_r) has_br_booster = true;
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
		case world::CosmeticKind::playmat: ++playmats; break;
		case world::CosmeticKind::card_back: ++card_backs; break;
		case world::CosmeticKind::avatar: ++avatars; break;
		case world::CosmeticKind::foil_upgrade: ++foils; break;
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
	CHECK(pack.quests.size() == 5);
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

TEST_CASE("Demo Pack 2.0 invariants: cosmetics, card usage, archetypes, NPCs, rooms, rival, rebalances")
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
		for (const std::string& cid : side.hand) used_card_ids.insert(cid);
		for (const std::string& cid : side.library) used_card_ids.insert(cid);
		for (const std::string& cid : side.graveyard) used_card_ids.insert(cid);
		for (const auto& perm : side.battlefield) used_card_ids.insert(perm.card_id);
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
	INFO("Unused collectible cards: " << (unused_collectible.empty() ? std::string("none") : unused_collectible.front()));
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
		constexpr std::array<char, 5> symbols = { 'W', 'U', 'B', 'R', 'G' };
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
		"W", "U", "B", "R", "G",
		"WU", "WB", "WR", "WG", "UB", "UR", "UG", "BR", "BG", "RG",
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

TEST_CASE("resume_io round-trips mid-combat, pending prompts, secondary_target, and LimitedRunState losslessly")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	REQUIRE(pack.cards.size() >= 6);

	const std::string c_plains = "demo_plains";
	const std::string c_island = "demo_island";
	const std::string c_guard = "demo_ward_guard";
	const std::string c_bolt = "demo_cinder_bolt";
	REQUIRE(world::find_card(pack, c_plains) != nullptr);
	REQUIRE(world::find_card(pack, c_island) != nullptr);
	REQUIRE(world::find_card(pack, c_guard) != nullptr);
	REQUIRE(world::find_card(pack, c_bolt) != nullptr);

	game::ResumeSnapshot snap;
	snap.schema_version = game::current_resume_schema_version;
	snap.pack_id = pack.id;

	game::DuelResumeContext ctx;
	ctx.kind = game::DuelResumeKind::limited;
	ctx.club_id = "";
	ctx.npc.id = "lim_opp_1";
	ctx.npc.name = "Draft Rival";
	ctx.npc.title = "Drafter";
	ctx.npc.deck_id = "starter";
	ctx.npc.greeting = "Good luck!";
	ctx.npc.reward_currency = 50;
	ctx.npc.ai_tier = rules::AiDifficulty::master;
	ctx.seed = 987654321ULL;
	ctx.ai_tier = rules::AiDifficulty::master;
	ctx.boss_bgm = true;
	ctx.rematch_mode = false;
	ctx.round_index = 2;
	ctx.player_deck_name = "Draft Deck";
	ctx.player_deck_cards = { c_plains, c_guard };
	ctx.opp_deck_cards = { c_island, c_bolt };
	snap.duel_context = ctx;

	rules::MatchState m;
	m.active_player = 0;
	m.priority_player = 1;
	m.starting_player = 0;
	m.turn_number = 4;
	m.phase = rules::Phase::combat_blockers;
	m.rng_state = 123456789ULL;
	m.next_instance_id = 10;
	m.next_stack_id = 5;
	m.players[0].life = 17;
	m.players[0].library = { c_plains, c_island };
	m.players[0].hand = { c_bolt };
	m.players[0].graveyard = { c_guard };
	m.players[0].mana_pool.colored[0] = 2;
	m.players[0].mana_pool.colorless = 1;
	m.players[1].life = 12;
	m.players[1].library = { c_island };
	m.players[1].hand = { c_guard };

	rules::Permanent p1;
	p1.instance_id = 1;
	p1.card_id = c_guard;
	p1.controller = 0;
	p1.tapped = true;
	p1.summoning_sick = false;
	p1.plus_one_counters = 2;
	p1.damage = 1;
	m.battlefield.push_back(p1);

	rules::Permanent p2;
	p2.instance_id = 2;
	p2.card_id = c_guard;
	p2.controller = 1;
	p2.summoning_sick = false;
	m.battlefield.push_back(p2);

	m.combat.attackers = { 1 };
	m.combat.blocks = { rules::BlockAssignment{ 2, 1 } };
	m.combat.blocked_attackers = { 1 };
	m.combat.dealt_first_strike = { 1 };
	m.combat.attackers_declared = true;
	m.combat.blockers_declared = false;

	rules::StackItem item;
	item.stack_id = 4;
	item.card_id = c_bolt;
	item.controller = 0;
	item.target = rules::Target{ rules::TargetKind::permanent, 1 };
	item.secondary_target = rules::Target{ rules::TargetKind::permanent, 2 };
	item.kind = rules::StackItemKind::spell;
	m.stack.push_back(item);

	rules::PendingScry scry;
	scry.player = 0;
	scry.cards = { c_plains };
	scry.after_target = rules::Target{ rules::TargetKind::permanent, 1 };
	scry.after_secondary_target = rules::Target{ rules::TargetKind::permanent, 2 };
	m.set_pending_choice(scry);
	m.action_log = { "T4 combat" };
	snap.match_state = m;

	world::LimitedRunState run;
	run.format = world::LimitedFormat::draft;
	run.stage = world::LimitedStage::gauntlet;
	run.seed = 777ULL;
	run.player_pool = { c_plains, c_guard };
	run.pack_index = 2;
	run.pick_index = 3;
	run.seat_pools[0] = { c_plains };
	run.seat_pools[1] = { c_island };
	run.current_packs[0] = { c_bolt };
	run.player_deck = { world::DeckEntry{ c_plains, 8 }, world::DeckEntry{ c_guard, 2 } };
	world::LimitedMatchup round;
	round.round_index = 0;
	round.opponent_name = "Seat 2";
	round.deck = { c_island, c_bolt };
	round.ai_tier = rules::AiDifficulty::veteran;
	round.reward_currency = 40;
	round.completed = true;
	round.won = true;
	run.rounds.push_back(round);
	world::LimitedMatchup round2;
	round2.round_index = 1;
	round2.opponent_name = "Seat 3";
	round2.deck = { c_plains, c_guard };
	round2.ai_tier = rules::AiDifficulty::master;
	round2.reward_currency = 60;
	run.rounds.push_back(round2);
	run.current_round = 1;
	run.wins = 1;
	snap.limited_run = run;

	const std::string json = game::serialize_resume_snapshot(snap);
	const game::ResumeSnapshot loaded = game::parse_resume_snapshot(json, "test_resume.json");
	CHECK_NOTHROW(game::validate_resume_snapshot(loaded, pack));

	REQUIRE(loaded.duel_context.has_value());
	CHECK(loaded.duel_context->kind == game::DuelResumeKind::limited);
	CHECK(loaded.duel_context->round_index == 2);
	CHECK(loaded.duel_context->seed == 987654321ULL);
	CHECK(loaded.duel_context->boss_bgm);

	REQUIRE(loaded.match_state.has_value());
	const rules::MatchState& lm = *loaded.match_state;
	CHECK(lm.phase == rules::Phase::combat_blockers);
	CHECK(lm.combat.attackers == std::vector<int>{ 1 });
	REQUIRE(lm.combat.blocks.size() == 1);
	CHECK(lm.combat.blocks[0].blocker_id == 2);
	CHECK(lm.combat.blocks[0].attacker_id == 1);
	CHECK(lm.combat.blocked_attackers == std::vector<int>{ 1 });
	CHECK(lm.combat.dealt_first_strike == std::vector<int>{ 1 });
	REQUIRE(lm.stack.size() == 1);
	CHECK(lm.stack[0].target == rules::Target{ rules::TargetKind::permanent, 1 });
	CHECK(lm.stack[0].secondary_target == rules::Target{ rules::TargetKind::permanent, 2 });
	const rules::PendingScry* rt_scry = lm.pending_scry();
	REQUIRE(rt_scry != nullptr);
	CHECK(rt_scry->after_secondary_target == rules::Target{ rules::TargetKind::permanent, 2 });

	// Round-trip each remaining PendingChoice variant individually (exclusive std::variant).
	{
		game::ResumeSnapshot disc_snap = snap;
		rules::PendingDiscard disc;
		disc.player = 1;
		disc.remaining = 2;
		rules::SpellEffect disc_after_eff;
		disc_after_eff.kind = rules::EffectKind::draw_cards;
		disc_after_eff.amount = 1;
		disc.after_effects = { disc_after_eff };
		disc.after_target = rules::Target{ rules::TargetKind::permanent, 1 };
		disc.after_secondary_target = rules::Target{ rules::TargetKind::permanent, 2 };
		disc.after_source_permanent_id = 1;
		disc.after_source_label = "Test Discard";
		disc.after_target_card_id = c_guard;
		disc_snap.match_state->set_pending_choice(disc);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(
			game::serialize_resume_snapshot(disc_snap), "test_resume_disc.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
		const rules::PendingDiscard* rt_disc = rt.match_state->pending_discard();
		REQUIRE(rt_disc != nullptr);
		CHECK(rt_disc->player == 1);
		CHECK(rt_disc->remaining == 2);
		REQUIRE(rt_disc->after_effects.size() == 1);
		CHECK(rt_disc->after_effects[0].kind == rules::EffectKind::draw_cards);
		CHECK(rt_disc->after_effects[0].amount == 1);
		CHECK(rt_disc->after_target == rules::Target{ rules::TargetKind::permanent, 1 });
		CHECK(rt_disc->after_secondary_target == rules::Target{ rules::TargetKind::permanent, 2 });
		CHECK(rt_disc->after_source_permanent_id == 1);
		CHECK(rt_disc->after_source_label == "Test Discard");
		CHECK(rt_disc->after_target_card_id == c_guard);
	}
	{
		game::ResumeSnapshot sac_snap = snap;
		rules::PendingSacrifice sac;
		sac.player = 1;
		sac.remaining = 2;
		rules::SpellEffect sac_after_eff;
		sac_after_eff.kind = rules::EffectKind::gain_life;
		sac_after_eff.amount = 3;
		sac.after_effects = { sac_after_eff };
		sac.after_target = rules::Target{ rules::TargetKind::permanent, 1 };
		sac.after_secondary_target = rules::Target{ rules::TargetKind::permanent, 2 };
		sac.after_source_permanent_id = 1;
		sac.after_source_label = "Test Sacrifice";
		sac.after_target_card_id = c_guard;
		sac_snap.match_state->set_pending_choice(sac);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(
			game::serialize_resume_snapshot(sac_snap), "test_resume_sac.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
		const rules::PendingSacrifice* rt_sac = rt.match_state->pending_sacrifice();
		REQUIRE(rt_sac != nullptr);
		CHECK(rt_sac->player == 1);
		CHECK(rt_sac->remaining == 2);
		REQUIRE(rt_sac->after_effects.size() == 1);
		CHECK(rt_sac->after_effects[0].kind == rules::EffectKind::gain_life);
		CHECK(rt_sac->after_effects[0].amount == 3);
		CHECK(rt_sac->after_target == rules::Target{ rules::TargetKind::permanent, 1 });
		CHECK(rt_sac->after_secondary_target == rules::Target{ rules::TargetKind::permanent, 2 });
		CHECK(rt_sac->after_source_permanent_id == 1);
		CHECK(rt_sac->after_source_label == "Test Sacrifice");
		CHECK(rt_sac->after_target_card_id == c_guard);
	}
	{
		game::ResumeSnapshot surv_snap = snap;
		surv_snap.match_state->config.survive_turn_limit = 2;
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(
			game::serialize_resume_snapshot(surv_snap), "test_resume_survive.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
		CHECK(rt.match_state->config.survive_turn_limit == 2);
	}
	{
		game::ResumeSnapshot fetch_snap = snap;
		rules::PendingLandFetch fetch;
		fetch.player = 0;
		fetch.available_colors = { rules::ManaColor::white, rules::ManaColor::blue };
		rules::SpellEffect after_eff;
		after_eff.kind = rules::EffectKind::draw_cards;
		after_eff.amount = 1;
		fetch.after_effects = { after_eff };
		fetch.after_target = rules::Target{ rules::TargetKind::permanent, 1 };
		fetch.after_secondary_target = rules::Target{ rules::TargetKind::permanent, 2 };
		fetch.after_source_permanent_id = 1;
		fetch.after_source_label = "Test Fetch";
		fetch.after_target_card_id = c_guard;
		fetch_snap.match_state->set_pending_choice(fetch);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(
			game::serialize_resume_snapshot(fetch_snap), "test_resume_fetch.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
		const rules::PendingLandFetch* rt_fetch = rt.match_state->pending_land_fetch();
		REQUIRE(rt_fetch != nullptr);
		CHECK(rt_fetch->player == 0);
		CHECK(rt_fetch->available_colors ==
			std::vector<rules::ManaColor>{ rules::ManaColor::white, rules::ManaColor::blue });
		REQUIRE(rt_fetch->after_effects.size() == 1);
		CHECK(rt_fetch->after_effects[0].kind == rules::EffectKind::draw_cards);
		CHECK(rt_fetch->after_effects[0].amount == 1);
		CHECK(rt_fetch->after_target == rules::Target{ rules::TargetKind::permanent, 1 });
		CHECK(rt_fetch->after_secondary_target == rules::Target{ rules::TargetKind::permanent, 2 });
		CHECK(rt_fetch->after_source_permanent_id == 1);
		CHECK(rt_fetch->after_source_label == "Test Fetch");
		CHECK(rt_fetch->after_target_card_id == c_guard);
	}
	{
		game::ResumeSnapshot trig_snap = snap;
		rules::PendingTrigger pt;
		pt.controller = 0;
		pt.source_card_id = c_guard;
		pt.source_permanent_id = 1;
		trig_snap.match_state->pending_triggers = { pt };
		trig_snap.match_state->set_pending_choice(rules::PendingTriggerTarget{ 0, 0 });
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(
			game::serialize_resume_snapshot(trig_snap), "test_resume_trig.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
		const rules::PendingTriggerTarget* rt_trig = rt.match_state->pending_trigger_target();
		REQUIRE(rt_trig != nullptr);
		CHECK(rt_trig->player == 0);
		CHECK(rt_trig->trigger_index == 0u);
	}
	// Conflicting simultaneous pending_* JSON keys must be rejected on parse.
	{
		std::string bad_json = json;
		const std::string needle = "\"pending_scry\":";
		const std::size_t pos = bad_json.find(needle);
		REQUIRE(pos != std::string::npos);
		bad_json.insert(pos, "\"pending_discard\":{\"player\":0,\"remaining\":1},");
		CHECK_THROWS_AS(
			game::parse_resume_snapshot(bad_json, "test_resume_conflict.json"),
			std::runtime_error);
	}

	REQUIRE(loaded.limited_run.has_value());
	CHECK(loaded.limited_run->format == world::LimitedFormat::draft);
	CHECK(loaded.limited_run->stage == world::LimitedStage::gauntlet);
	CHECK(loaded.limited_run->wins == 1);
	REQUIRE(loaded.limited_run->player_deck.size() == 2);
	CHECK(loaded.limited_run->player_deck[0].card_id == c_plains);
	CHECK(loaded.limited_run->player_deck[0].count == 8);
}

TEST_CASE("resume_io safely rejects corrupt JSON, mismatched pack_id, and unknown keys/cards")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);

	CHECK_THROWS_AS(
		game::parse_resume_snapshot("{ not valid json", "corrupt.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_resume_snapshot(R"({"schema_version":2,"pack_id":"demo","bogus":1})", "extra_key.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_resume_snapshot(R"({"schema_version":99,"pack_id":"demo"})", "bad_ver.json"),
		std::runtime_error);

	game::ResumeSnapshot wrong_pack;
	wrong_pack.pack_id = "other_pack_id";
	CHECK_THROWS_AS(game::validate_resume_snapshot(wrong_pack, pack), std::runtime_error);

	game::ResumeSnapshot bad_card;
	bad_card.pack_id = pack.id;
	rules::MatchState m;
	m.players[0].hand.push_back("nonexistent_card_xyz");
	bad_card.match_state = m;
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad_card, pack), std::runtime_error);

	// File-based safe discard via load_resume_snapshot on corrupt contents.
	const std::string temp_id = make_unique_test_pack_id("rcor");
	ScopedResumeSnapshotCleanup res_cleanup(temp_id);
	{
		std::ofstream out(labrador::path_from_utf8(res_cleanup.primary_path()),
			std::ios::binary | std::ios::trunc);
		REQUIRE(out.is_open());
		out << "{ broken resume json !!!";
	}
	world::PackData temp_pack = pack;
	temp_pack.id = temp_id;
	std::string err;
	const auto loaded = game::load_resume_snapshot(temp_pack, &err);
	CHECK_FALSE(loaded.has_value());
	CHECK_FALSE(err.empty());
	game::clear_resume_snapshot(temp_id);
	CHECK_FALSE(game::resume_snapshot_exists(temp_id));
}

TEST_CASE("resume_io v4 round-trips v3.0 and v3 fields and safely discards legacy v1 snapshot")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string c_plains = "demo_plains";
	const std::string c_guard = "demo_ward_guard";
	const std::string c_bolt = "demo_cinder_bolt";
	REQUIRE(world::find_card(pack, c_plains) != nullptr);
	REQUIRE(world::find_card(pack, c_guard) != nullptr);
	REQUIRE(world::find_card(pack, c_bolt) != nullptr);

	game::ResumeSnapshot snap;
	snap.schema_version = game::current_resume_schema_version;
	REQUIRE(game::current_resume_schema_version == 4);
	snap.pack_id = pack.id;

	rules::MatchState m;
	m.config.modifier = rules::DuelModifier::turbo_mana;
	m.stats.total_cyclings = { 3, 1 };
	m.stats.total_flashbacks = { 2, 0 };
	m.stats.total_saga_chapters = { 4, 2 };
	m.players[0].library = { c_plains };
	m.players[1].library = { c_plains };

	rules::Permanent saga_perm;
	saga_perm.instance_id = 11;
	saga_perm.card_id = c_guard;
	saga_perm.controller = 0;
	saga_perm.saga_lore_counters = 2;
	saga_perm.saga_final_chapter_queued = true;
	m.battlefield.push_back(saga_perm);
	m.next_instance_id = 12;

	rules::StackItem item;
	item.stack_id = 7;
	m.next_stack_id = 8;
	item.card_id = c_bolt;
	item.controller = 0;
	item.kind = rules::StackItemKind::spell;
	item.chosen_x = 5;
	item.chosen_mode = 1;
	item.from_flashback = true;
	item.saga_chapter = 3;
	item.trigger_effect.kind = rules::EffectKind::deal_damage;
	item.trigger_effect.use_x = true;
	m.stack.push_back(item);

	rules::PendingTrigger trig;
	trig.controller = 0;
	trig.source_card_id = c_guard;
	trig.source_permanent_id = 11;
	trig.event = rules::TriggerEvent::when_enters;
	trig.saga_chapter = 2;
	trig.effect.kind = rules::EffectKind::draw_cards;
	trig.effect.amount = 1;
	trig.effect.use_x = false;
	rules::SpellEffect extra;
	extra.kind = rules::EffectKind::gain_life;
	extra.amount = 2;
	extra.use_x = true;
	trig.extra_effects.push_back(extra);
	m.pending_triggers.push_back(trig);

	snap.match_state = m;

	const std::string json = game::serialize_resume_snapshot(snap);
	const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "resume_v3_rt.json");
	CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
	CHECK(rt.schema_version == 4);
	REQUIRE(rt.match_state.has_value());
	const rules::MatchState& rm = *rt.match_state;
	CHECK(rm.config.modifier == rules::DuelModifier::turbo_mana);
	CHECK(rm.stats.total_cyclings == std::array<int, 2>{ 3, 1 });
	CHECK(rm.stats.total_flashbacks == std::array<int, 2>{ 2, 0 });
	CHECK(rm.stats.total_saga_chapters == std::array<int, 2>{ 4, 2 });
	REQUIRE(rm.battlefield.size() == 1);
	CHECK(rm.battlefield[0].saga_lore_counters == 2);
	CHECK(rm.battlefield[0].saga_final_chapter_queued);
	REQUIRE(rm.stack.size() == 1);
	CHECK(rm.stack[0].chosen_x == 5);
	CHECK(rm.stack[0].chosen_mode == 1);
	CHECK(rm.stack[0].from_flashback);
	CHECK(rm.stack[0].saga_chapter == 3);
	CHECK(rm.stack[0].trigger_effect.use_x);
	REQUIRE(rm.pending_triggers.size() == 1);
	CHECK(rm.pending_triggers[0].saga_chapter == 2);
	REQUIRE(rm.pending_triggers[0].extra_effects.size() == 1);
	CHECK(rm.pending_triggers[0].extra_effects[0].use_x);

	// Legacy v1 resume snapshot must be safely discarded without touching save_<pack_id>.json.
	const std::string temp_id = make_unique_test_pack_id("rv1");
	ScopedCampaignSaveCleanup save_cleanup(temp_id);
	ScopedResumeSnapshotCleanup res_cleanup(temp_id);
	const std::filesystem::path save_path = labrador::path_from_utf8(save_cleanup.primary_path());
	const std::string sentinel = R"({"sentinel":"intact"})";
	{
		std::ofstream save_out(save_path, std::ios::binary | std::ios::trunc);
		REQUIRE(save_out.is_open());
		save_out << sentinel;
	}
	{
		const std::filesystem::path res_path = labrador::path_from_utf8(res_cleanup.primary_path());
		std::ofstream res_out(res_path, std::ios::binary | std::ios::trunc);
		REQUIRE(res_out.is_open());
		res_out << std::string(R"({"schema_version":1,"pack_id":")") + temp_id + R"("})";
	}
	REQUIRE(game::resume_snapshot_exists(temp_id));

	world::PackData temp_pack = pack;
	temp_pack.id = temp_id;
	std::string err;
	const auto loaded = game::load_resume_snapshot(temp_pack, &err);
	CHECK_FALSE(loaded.has_value());
	CHECK(err.find("v1") != std::string::npos);
	CHECK_FALSE(game::resume_snapshot_exists(temp_id));

	// Campaign save file must remain completely untouched.
	{
		std::ifstream save_in(save_path, std::ios::binary);
		REQUIRE(save_in.is_open());
		std::string contents(
			(std::istreambuf_iterator<char>(save_in)),
			std::istreambuf_iterator<char>());
		CHECK(contents == sentinel);
	}
}

TEST_CASE("save v5 round-trips uint64 seed and bounties, migrates v4 -> v5, rejects unknown keys")
{
	world::CampaignSave save;
	save.schema_version = world::current_save_schema_version;
	save.pack_id = "demo";
	save.selected_deck_id = "ember_vanguard";
	save.unlocked_achievement_ids = { "first_win", "v3_tactician" };
	save.active_bounties = {
		{ "b_1", world::BountyKind::win_duels, "Win 2 duels", 2, 1, 60, false },
		{ "b_2", world::BountyKind::cast_spells, "Cast 5 spells", 5, 3, 35, false },
		{ "b_3", world::BountyKind::play_skirmish, "Play 1 skirmish", 1, 1, 35, true },
	};
	save.bounty_rotation_seed = 0xFEDCBA9876543210ULL; // > INT64_MAX
	save.bounty_reroll_available = false;
	save.bounties_completed = 7;
	save.skirmishes_played = 4;
	save.modifier_cups_won = 2;

	const std::string json = game::serialize_campaign_save(save);
	const world::CampaignSave rt = game::parse_campaign_save(json, "save_v5_rt.json");
	CHECK(rt.schema_version == world::current_save_schema_version);
	CHECK(rt.unlocked_achievement_ids == save.unlocked_achievement_ids);
	REQUIRE(rt.active_bounties.size() == 3);
	CHECK(rt.active_bounties[0].id == "b_1");
	CHECK(rt.active_bounties[0].kind == world::BountyKind::win_duels);
	CHECK(rt.active_bounties[0].progress == 1);
	CHECK(rt.active_bounties[2].completed);
	CHECK(rt.bounty_rotation_seed == 0xFEDCBA9876543210ULL);
	CHECK_FALSE(rt.bounty_reroll_available);
	CHECK(rt.bounties_completed == 7);
	CHECK(rt.skirmishes_played == 4);
	CHECK(rt.modifier_cups_won == 2);

	const std::string v4_json = R"({
  "schema_version": 4,
  "pack_id": "synth_v1",
  "selected_deck_id": "starter_one",
  "currency": 55,
  "wins": 2,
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
  "ai_speed": "fast",
  "solved_puzzle_ids": [],
  "limited_runs_completed": 1,
  "limited_trophies": 0,
  "best_limited_wins": 2
})";
	world::CampaignSave v4 = game::parse_campaign_save(v4_json, "legacy_v4.json");
	CHECK(v4.schema_version == 4);
	TempPackDir dir("v4_migrate");
	write_base_v1_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	world::sanitize_save(v4, pack);
	CHECK(v4.schema_version == world::current_save_schema_version);
	CHECK(v4.currency == 55);
	CHECK(v4.ai_speed == world::AiSpeed::fast);
	CHECK(v4.active_bounties.size() == world::active_bounty_count);

	CHECK_THROWS_AS(
		game::parse_campaign_save(R"({"schema_version":5,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":0,"limited_trophies":0,"best_limited_wins":0,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":1,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":0,"modifier_cups_won":0,"unknown_v5":1})", "bad_v5_key.json"),
		std::runtime_error);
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
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_modal.path().string()), std::runtime_error);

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
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_add.path().string()), std::runtime_error);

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
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_saga.path().string()), std::runtime_error);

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
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_mod.path().string()), std::runtime_error);
	}
}

TEST_CASE("save v6 round-trips accessibility fields, migrates v5 -> v6, and rejects unknown keys")
{
	world::CampaignSave save;
	save.schema_version = world::current_save_schema_version;
	save.pack_id = "demo";
	save.selected_deck_id = "ember_vanguard";
	save.colorblind_mode = true;
	save.rumble_enabled = false;
	save.reduce_motion = true;

	const std::string json = game::serialize_campaign_save(save);
	CHECK(json.find("\"schema_version\": 9") != std::string::npos);
	CHECK(json.find("\"colorblind_mode\": true") != std::string::npos);
	CHECK(json.find("\"rumble_enabled\": false") != std::string::npos);

	const world::CampaignSave rt = game::parse_campaign_save(json, "save_v9_rt.json");
	CHECK(rt.schema_version == 9);
	CHECK(rt.colorblind_mode);
	CHECK_FALSE(rt.rumble_enabled);
	CHECK(rt.reduce_motion);

	const std::string v5_json = R"({
  "schema_version": 5,
  "pack_id": "synth_v1",
  "selected_deck_id": "starter_one",
  "currency": 88,
  "wins": 3,
  "losses": 1,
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
  "display_filter": "lcd",
  "reduce_motion": true,
  "tournaments_won": 0,
  "best_tournament_round": 0,
  "current_win_streak": 0,
  "best_win_streak": 0,
  "total_damage_dealt": 0,
  "total_spells_cast": 0,
  "total_creatures_summoned": 0,
  "rematch_defeated_npc_ids": [],
  "ai_speed": "fast",
  "solved_puzzle_ids": [],
  "limited_runs_completed": 0,
  "limited_trophies": 0,
  "best_limited_wins": 0,
  "unlocked_achievement_ids": [],
  "active_bounties": [],
  "bounty_rotation_seed": 7,
  "bounty_reroll_available": true,
  "bounties_completed": 2,
  "skirmishes_played": 1,
  "modifier_cups_won": 0
})";
	world::CampaignSave v5 = game::parse_campaign_save(v5_json, "legacy_v5.json");
	CHECK(v5.schema_version == 5);
	CHECK(v5.reduce_motion);
	CHECK_FALSE(v5.colorblind_mode);
	CHECK(v5.rumble_enabled);

	TempPackDir dir("v5_migrate");
	write_base_v1_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	world::sanitize_save(v5, pack);
	CHECK(v5.schema_version == 9);
	CHECK(v5.currency == 88);
	CHECK(v5.reduce_motion);
	CHECK_FALSE(v5.colorblind_mode);
	CHECK(v5.rumble_enabled);

	CHECK_THROWS_AS(
		game::parse_campaign_save(R"({"schema_version":6,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":0,"limited_trophies":0,"best_limited_wins":0,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":1,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":0,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true,"unknown_v6":1})", "bad_v6_key.json"),
		std::runtime_error);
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
			if (matches_any) break;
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
				if (pip > 0) colorless = false;
			}
			if (colorless)
			{
				++colorless_count;
				CAPTURE(card.id);
				CHECK(matches_any);
			}
		}
	}
	CHECK(colorless_count == 14);
	CHECK(dual_count == 10);
	CHECK(basic_count == 5);

	REQUIRE_FALSE(pack.boosters.empty());
	bool found_ember = false;
	for (const world::BoosterDef& b : pack.boosters)
	{
		int max_refund = 0;
		for (const world::BoosterSlot& s : b.slots)
		{
			const int unit = (s.rarity == rules::CardRarity::common) ? pack.duplicate_refund.common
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

TEST_CASE("adversarial parse_campaign_save, v7 round-trip, pack_id mismatch, and .bak recovery")
{
	CHECK_THROWS_AS(game::campaign_save_path("../escape"), std::runtime_error);
	CHECK_THROWS_AS(game::campaign_save_path("foo:bar"), std::runtime_error);

	const std::vector<std::string> bad_jsons = {
		"",
		"{",
		"not json",
		R"({"schema_version":7)",
		R"({"schema_version":0,"pack_id":"demo"})",
		R"({"schema_version":-1,"pack_id":"demo"})",
		R"({"schema_version":10,"pack_id":"demo"})",
		R"({"schema_version":"7","pack_id":"demo"})",
		std::string(game::max_save_json_nesting_depth + 2, '{') + std::string(game::max_save_json_nesting_depth + 2, '}'),
	};
	for (const std::string& raw : bad_jsons)
	{
		CAPTURE(raw);
		CHECK_THROWS_AS(game::parse_campaign_save(raw, "fuzz_save.json"), std::runtime_error);
	}

	world::CampaignSave valid;
	valid.schema_version = world::current_save_schema_version;
	valid.pack_id = "demo";
	valid.selected_deck_id = "ember_vanguard";
	valid.bounty_streak = 7;
	valid.pity_uncommon = 3;
	valid.pity_rare = 4;
	const std::string v7_json = game::serialize_campaign_save(valid);
	const world::CampaignSave v7_rt = game::parse_campaign_save(v7_json, "v9_rt.json");
	CHECK(v7_rt.schema_version == 9);
	CHECK(v7_rt.bounty_streak == 7);
	CHECK(v7_rt.pity_uncommon == 3);
	CHECK(v7_rt.pity_rare == 4);

	auto replace_once = [](std::string text, std::string_view from, std::string_view to)
	{
		const std::size_t pos = text.find(from);
		REQUIRE(pos != std::string::npos);
		text.replace(pos, from.size(), to);
		return text;
	};

	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"currency\": 0", "\"currency\": \"lots\""), "bad_curr.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"muted\": false", "\"muted\": 1"), "bad_muted.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"collection\": {}", "\"collection\": []"), "bad_coll_type.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"custom_decks\": []", "\"custom_decks\": {}"), "bad_decks_type.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"display_filter\": \"off\"", "\"display_filter\": \"vhs\""), "bad_filter.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"ai_speed\": \"normal\"", "\"ai_speed\": \"turbo\""), "bad_ai.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"active_bounties\": []",
			R"("active_bounties": [{"id":"b","kind":"destroy_moon","label":"","target_value":1,"progress":0,"reward_currency":1,"completed":false}])"), "bad_bounty.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"collection\": {}", R"("collection": {"": 1})"), "empty_key.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"collection\": {}", R"("collection": {"a\u0000b": 1})"), "nul_key.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"pity_rare\": 4", "\"pity_rare\": 4, \"extra_v7\": true"), "extra_v7.json"),
		std::runtime_error);

	// Size cap check.
	CHECK_THROWS_AS(
		game::parse_campaign_save(std::string(game::max_save_json_bytes + 1, ' '), "oversize_save.json"),
		std::runtime_error);

	// Real v6 -> v7 migration.
	const std::string v6_json = R"({
  "schema_version": 6,
  "pack_id": "synth_v1",
  "selected_deck_id": "starter_one",
  "currency": 123,
  "wins": 4,
  "losses": 1,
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
  "display_filter": "crt",
  "reduce_motion": true,
  "tournaments_won": 0,
  "best_tournament_round": 0,
  "current_win_streak": 0,
  "best_win_streak": 0,
  "total_damage_dealt": 0,
  "total_spells_cast": 0,
  "total_creatures_summoned": 0,
  "rematch_defeated_npc_ids": [],
  "ai_speed": "fast",
  "solved_puzzle_ids": [],
  "limited_runs_completed": 0,
  "limited_trophies": 0,
  "best_limited_wins": 0,
  "unlocked_achievement_ids": [],
  "active_bounties": [],
  "bounty_rotation_seed": 9,
  "bounty_reroll_available": true,
  "bounties_completed": 2,
  "skirmishes_played": 1,
  "modifier_cups_won": 0,
  "colorblind_mode": true,
  "rumble_enabled": false
})";
	TempPackDir v6_dir("v6_migrate_dir");
	write_base_v1_pack(v6_dir);
	const world::PackData synth = game::load_pack_from_directory(v6_dir.path().string());
	world::CampaignSave v6 = game::parse_campaign_save(v6_json, "legacy_v6.json");
	CHECK(v6.schema_version == 6);
	world::sanitize_save(v6, synth);
	CHECK(v6.schema_version == 9);
	CHECK(v6.currency == 123);
	CHECK(v6.colorblind_mode);
	CHECK_FALSE(v6.rumble_enabled);
	CHECK(v6.bounty_streak == 0);
	CHECK(v6.pity_uncommon == 0);
	CHECK(v6.pity_rare == 0);

	// File lifecycle: pack_id mismatch & .bak recovery with out_warning.
	const std::string temp_id = make_unique_test_pack_id("sbak");
	ScopedCampaignSaveCleanup save_cleanup(temp_id);
	world::PackData temp_pack = synth;
	temp_pack.id = temp_id;
	const std::filesystem::path primary_path = labrador::path_from_utf8(save_cleanup.primary_path());
	const std::filesystem::path bak_path = labrador::path_from_utf8(save_cleanup.primary_path() + ".bak");

	world::CampaignSave s1 = world::make_default_save(temp_pack);
	s1.currency = 111;
	game::save_campaign_save(s1);
	world::CampaignSave s2 = s1;
	s2.currency = 222;
	game::save_campaign_save(s2); // rotates s1 (111) into .bak

	// Corrupt primary -> recovers .bak with warning.
	{
		std::ofstream out(primary_path, std::ios::binary | std::ios::trunc);
		REQUIRE(out.is_open());
		out << "{ broken primary json";
	}
	std::string warning;
	const world::CampaignSave rec_corrupt = game::load_campaign_save(temp_pack, &warning);
	CHECK(rec_corrupt.currency == 111);
	CHECK_FALSE(warning.empty());

	// Overwriting corrupt primary must NOT clobber valid .bak.
	world::CampaignSave s3 = s1;
	s3.currency = 333;
	game::save_campaign_save(s3);
	{
		std::ofstream out(primary_path, std::ios::binary | std::ios::trunc);
		REQUIRE(out.is_open());
		out << "{ broken again";
	}
	const world::CampaignSave rec_preserved = game::load_campaign_save(temp_pack, &warning);
	CHECK(rec_preserved.currency == 111);
	CHECK_FALSE(warning.empty());

	// Missing primary with valid .bak -> recovers .bak with warning.
	std::filesystem::remove(primary_path);
	const world::CampaignSave rec_missing = game::load_campaign_save(temp_pack, &warning);
	CHECK(rec_missing.currency == 111);
	CHECK_FALSE(warning.empty());

	// Primary pack_id mismatch without valid .bak -> fresh default save + warning.
	std::filesystem::remove(bak_path);
	world::CampaignSave mismatch = world::make_default_save(synth);
	mismatch.pack_id = "other_pack";
	mismatch.currency = 999;
	{
		std::ofstream out(primary_path, std::ios::binary | std::ios::trunc);
		REQUIRE(out.is_open());
		out << game::serialize_campaign_save(mismatch);
	}
	const world::CampaignSave rec_mismatch = game::load_campaign_save(temp_pack, &warning);
	CHECK(rec_mismatch.pack_id == temp_id);
	CHECK(rec_mismatch.currency == 0);
	CHECK_FALSE(warning.empty());

	// Primary + .bak both corrupt -> fresh default save + warning.
	{
		std::ofstream out(bak_path, std::ios::binary | std::ios::trunc);
		REQUIRE(out.is_open());
		out << "{ broken bak";
	}
	const world::CampaignSave rec_both = game::load_campaign_save(temp_pack, &warning);
	CHECK(rec_both.pack_id == temp_id);
	CHECK(rec_both.currency == 0);
	CHECK_FALSE(warning.empty());

	game::delete_campaign_save(temp_id);
	CHECK_FALSE(game::campaign_save_exists(temp_id));
}

TEST_CASE("validate_resume_snapshot exhaustively rejects invalid invariants and round-trips tournament")
{
	CHECK_THROWS_AS(game::resume_snapshot_path("../bad"), std::runtime_error);
	CHECK(game::to_string(game::DuelResumeKind::tournament) == "tournament");
	CHECK(game::parse_duel_resume_kind("tournament") == game::DuelResumeKind::tournament);
	CHECK_THROWS_AS(game::parse_duel_resume_kind("invalid_kind"), std::invalid_argument);

	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string c_plains = "demo_plains";
	const std::string c_guard = "demo_ward_guard";
	const std::string c_bolt = "demo_cinder_bolt";
	std::string c_dual;
	for (const auto& c : pack.cards)
	{
		if (c.type == rules::CardType::land && c.produces_colors.size() >= 2)
		{
			c_dual = c.id;
			break;
		}
	}
	REQUIRE_FALSE(c_dual.empty());

	auto make_valid_snap = [&]()
	{
		game::ResumeSnapshot s;
		s.schema_version = game::current_resume_schema_version;
		s.pack_id = pack.id;
		rules::MatchState m;
		m.players[0].library = { c_plains };
		m.players[1].library = { c_plains };
		rules::Permanent p1;
		p1.instance_id = 1;
		p1.card_id = c_guard;
		p1.controller = 0;
		rules::Permanent p2;
		p2.instance_id = 2;
		p2.card_id = c_guard;
		p2.controller = 1;
		m.battlefield = { p1, p2 };
		m.next_instance_id = 3;
		s.match_state = m;
		return s;
	};

	// Tournament bracket round-trip.
	{
		game::ResumeSnapshot tsnap = make_valid_snap();
		tsnap.tournament = world::generate_tournament_bracket(pack, 2027ULL);
		tsnap.cup_modifier = rules::DuelModifier::pauper;
		game::DuelResumeContext ctx;
		ctx.kind = game::DuelResumeKind::tournament;
		ctx.club_id = tsnap.tournament->rounds[0].club_id;
		ctx.npc.id = tsnap.tournament->rounds[0].npc_id;
		ctx.npc.name = tsnap.tournament->rounds[0].npc_name;
		ctx.npc.title = tsnap.tournament->rounds[0].npc_title;
		ctx.npc.deck_id = tsnap.tournament->rounds[0].deck_id;
		ctx.npc.greeting = "Cup round!";
		ctx.round_index = tsnap.tournament->current_round;
		ctx.player_deck_cards = { c_plains, c_guard };
		ctx.opp_deck_cards = { c_plains, c_bolt };
		tsnap.duel_context = ctx;

		const std::string json = game::serialize_resume_snapshot(tsnap);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "tourney_rt.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
		REQUIRE(rt.duel_context.has_value());
		CHECK(rt.duel_context->kind == game::DuelResumeKind::tournament);
		CHECK(rt.cup_modifier == rules::DuelModifier::pauper);
		REQUIRE(rt.tournament.has_value());
		CHECK(rt.tournament->seed == 2027ULL);
		CHECK(rt.tournament->rounds.size() == tsnap.tournament->rounds.size());
	}

	auto expect_reject = [&](std::string_view label, auto mutator, std::string_view expected_substr = "")
	{
		CAPTURE(label);
		game::ResumeSnapshot s = make_valid_snap();
		mutator(s);
		try
		{
			game::validate_resume_snapshot(s, pack);
			FAIL("Expected std::runtime_error for " << label);
		}
		catch (const std::runtime_error& ex)
		{
			if (!expected_substr.empty())
			{
				const std::string msg = ex.what();
				CAPTURE(msg);
				CHECK(msg.find(expected_substr) != std::string::npos);
			}
		}
	};

	expect_reject("schema_version_bad", [](game::ResumeSnapshot& s) { s.schema_version = 1; });
	expect_reject("active_player_oob", [](game::ResumeSnapshot& s) { s.match_state->active_player = 2; });
	expect_reject("priority_player_neg", [](game::ResumeSnapshot& s) { s.match_state->priority_player = -1; });
	expect_reject("starting_player_oob", [](game::ResumeSnapshot& s) { s.match_state->starting_player = 3; });
	expect_reject("winner_oob", [](game::ResumeSnapshot& s) { s.match_state->winner = 2; });
	expect_reject("turn_number_zero", [](game::ResumeSnapshot& s) { s.match_state->turn_number = 0; });
	expect_reject("max_creature_slots_zero", [](game::ResumeSnapshot& s) { s.match_state->config.max_creature_slots = 0; });
	expect_reject("max_support_slots_zero", [](game::ResumeSnapshot& s) { s.match_state->config.max_support_slots = 0; });
	expect_reject("perm_controller_oob", [](game::ResumeSnapshot& s) { s.match_state->battlefield[0].controller = 2; });
	expect_reject("perm_instance_id_zero", [](game::ResumeSnapshot& s) { s.match_state->battlefield[0].instance_id = 0; });
	expect_reject("perm_duplicate_id", [](game::ResumeSnapshot& s) { s.match_state->battlefield[1].instance_id = 1; });
	expect_reject("perm_attached_self", [](game::ResumeSnapshot& s) { s.match_state->battlefield[0].attached_to = 1; });
	expect_reject("perm_attached_missing", [](game::ResumeSnapshot& s) { s.match_state->battlefield[0].attached_to = 999; });
	expect_reject("creature_slots_overflow", [](game::ResumeSnapshot& s) {
		s.match_state->config.max_creature_slots = 1;
		rules::Permanent extra = s.match_state->battlefield[0];
		extra.instance_id = 3;
		s.match_state->battlefield.push_back(extra);
		s.match_state->next_instance_id = 4;
	}, "creature slots");
	expect_reject("combat_unknown_attacker", [](game::ResumeSnapshot& s) { s.match_state->combat.attackers = { 999 }; });
	expect_reject("combat_dup_attacker", [](game::ResumeSnapshot& s) { s.match_state->combat.attackers = { 1, 1 }; });
	expect_reject("combat_blocked_non_attacker", [](game::ResumeSnapshot& s) {
		s.match_state->combat.attackers = { 1 };
		s.match_state->combat.blocked_attackers = { 2 };
	});
	expect_reject("combat_first_strike_unknown", [](game::ResumeSnapshot& s) { s.match_state->combat.dealt_first_strike = { 999 }; });
	expect_reject("combat_block_wrong_controller", [](game::ResumeSnapshot& s) {
		s.match_state->combat.attackers = { 1 };
		s.match_state->combat.blocked_attackers = { 1 };
		s.match_state->combat.blocks = { { 1, 1 } };
	}, "not controlled by defending player");
	expect_reject("combat_block_self", [](game::ResumeSnapshot& s) {
		s.match_state->battlefield.clear();
		s.match_state->next_instance_id = 3;
		s.match_state->combat.attackers = { 1 };
		s.match_state->combat.blocked_attackers = { 1 };
		s.match_state->combat.blocks = { { 1, 1 } };
	}, "as blocker and attacker");
	expect_reject("stack_controller_oob", [&](game::ResumeSnapshot& s) {
		rules::StackItem item; item.stack_id = 1; item.controller = 2; item.card_id = c_bolt;
		s.match_state->stack.push_back(item);
	});
	expect_reject("stack_id_zero", [&](game::ResumeSnapshot& s) {
		rules::StackItem item; item.stack_id = 0; item.controller = 0; item.card_id = c_bolt;
		s.match_state->stack.push_back(item);
	});
	expect_reject("stack_dup_id", [&](game::ResumeSnapshot& s) {
		rules::StackItem item; item.stack_id = 1; item.controller = 0; item.card_id = c_bolt;
		s.match_state->stack = { item, item };
	});
	expect_reject("stack_unknown_token", [&](game::ResumeSnapshot& s) {
		rules::StackItem item; item.stack_id = 1; item.controller = 0; item.trigger_effect.token_card_id = "ghost_tok";
		s.match_state->stack.push_back(item);
	});
	expect_reject("trigger_controller_oob", [&](game::ResumeSnapshot& s) {
		rules::PendingTrigger t; t.controller = -1; t.source_card_id = c_guard;
		s.match_state->pending_triggers.push_back(t);
	});
	expect_reject("scry_player_oob", [&](game::ResumeSnapshot& s) {
		rules::PendingScry sc; sc.player = 2; sc.cards = { c_plains };
		s.match_state->set_pending_choice(sc);
	});
	expect_reject("scry_unknown_card", [&](game::ResumeSnapshot& s) {
		rules::PendingScry sc; sc.player = 0; sc.cards = { "ghost_card" };
		s.match_state->set_pending_choice(sc);
	});
	expect_reject("discard_remaining_zero", [](game::ResumeSnapshot& s) {
		s.match_state->set_pending_choice(rules::PendingDiscard{ 0, 0 });
	});
	expect_reject("discard_player_oob", [](game::ResumeSnapshot& s) {
		s.match_state->set_pending_choice(rules::PendingDiscard{ 2, 1 });
	});
	expect_reject("discard_bad_after_source_id", [](game::ResumeSnapshot& s) {
		rules::PendingDiscard d; d.player = 0; d.remaining = 1; d.after_source_permanent_id = -1;
		s.match_state->set_pending_choice(d);
	});
	expect_reject("discard_unknown_after_target_card", [](game::ResumeSnapshot& s) {
		rules::PendingDiscard d; d.player = 0; d.remaining = 1; d.after_target_card_id = "ghost_card";
		s.match_state->set_pending_choice(d);
	});
	expect_reject("sacrifice_remaining_zero", [](game::ResumeSnapshot& s) {
		s.match_state->set_pending_choice(rules::PendingSacrifice{ 0, 0 });
	});
	expect_reject("sacrifice_player_oob", [](game::ResumeSnapshot& s) {
		s.match_state->set_pending_choice(rules::PendingSacrifice{ -1, 1 });
	});
	expect_reject("sacrifice_bad_after_source_id", [](game::ResumeSnapshot& s) {
		rules::PendingSacrifice sc; sc.player = 0; sc.remaining = 1; sc.after_source_permanent_id = -1;
		s.match_state->set_pending_choice(sc);
	});
	expect_reject("sacrifice_unknown_after_target_card", [](game::ResumeSnapshot& s) {
		rules::PendingSacrifice sc; sc.player = 0; sc.remaining = 1; sc.after_target_card_id = "ghost_card";
		s.match_state->set_pending_choice(sc);
	});
	expect_reject("negative_survive_turn_limit", [](game::ResumeSnapshot& s) {
		s.match_state->config.survive_turn_limit = -1;
	});
	expect_reject("land_fetch_empty_colors", [](game::ResumeSnapshot& s) {
		s.match_state->set_pending_choice(rules::PendingLandFetch{ 0, {} });
	});
	expect_reject("land_fetch_missing_basic_in_lib", [&](game::ResumeSnapshot& s) {
		s.match_state->players[0].library = { c_dual }; // nonbasic dual must NOT satisfy basic fetch
		s.match_state->set_pending_choice(rules::PendingLandFetch{ 0, { rules::ManaColor::white } });
	});
	expect_reject("land_fetch_color_not_in_lib", [](game::ResumeSnapshot& s) {
		s.match_state->set_pending_choice(rules::PendingLandFetch{ 0, { rules::ManaColor::blue } });
	});
	expect_reject("trigger_target_oob", [](game::ResumeSnapshot& s) {
		s.match_state->set_pending_choice(rules::PendingTriggerTarget{ 0, 0 });
	});
	expect_reject("limited_unknown_pool_card", [](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::deck_building;
		run.player_pool = { "ghost_card" };
		s.limited_run = run;
	});
	expect_reject("limited_draft_bad_pack_index", [&](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::drafting;
		run.pack_index = world::draft_pack_count; run.pick_index = 0;
		for (auto& p : run.current_packs) p = { c_plains };
		s.limited_run = run;
	});
	expect_reject("limited_draft_seat_mismatch", [&](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::drafting;
		run.current_packs[0] = { c_plains };
		s.limited_run = run;
	});
	expect_reject("limited_gauntlet_empty_rounds", [](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::gauntlet;
		s.limited_run = run;
	});
	expect_reject("limited_gauntlet_round_oob", [&](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::gauntlet;
		world::LimitedMatchup r; r.deck = { c_plains }; run.rounds = { r }; run.current_round = 1;
		s.limited_run = run;
	});
	expect_reject("tournament_empty_rounds", [](game::ResumeSnapshot& s) {
		s.tournament = world::TournamentBracket{};
	});
	expect_reject("tournament_bad_round_index", [&](game::ResumeSnapshot& s) {
		auto b = world::generate_tournament_bracket(pack, 1ULL);
		b.rounds[0].round_index = 5;
		s.tournament = b;
	});
	expect_reject("tournament_unknown_deck", [&](game::ResumeSnapshot& s) {
		auto b = world::generate_tournament_bracket(pack, 1ULL);
		b.rounds[0].deck_id = "ghost_deck";
		s.tournament = b;
	});
	expect_reject("tournament_unknown_club", [&](game::ResumeSnapshot& s) {
		auto b = world::generate_tournament_bracket(pack, 1ULL);
		b.rounds[0].club_id = "ghost_club";
		s.tournament = b;
	});
	expect_reject("tournament_ctx_round_mismatch", [&](game::ResumeSnapshot& s) {
		auto b = world::generate_tournament_bracket(pack, 1ULL);
		b.current_round = 0;
		s.tournament = b;
		game::DuelResumeContext ctx;
		ctx.kind = game::DuelResumeKind::tournament;
		ctx.round_index = 2;
		s.duel_context = ctx;
	});
	expect_reject("cup_modifier_invalid", [](game::ResumeSnapshot& s) {
		s.cup_modifier = static_cast<rules::DuelModifier>(255);
	});
	expect_reject("duel_ctx_ai_tier_invalid", [](game::ResumeSnapshot& s) {
		game::DuelResumeContext ctx;
		ctx.ai_tier = static_cast<rules::AiDifficulty>(255);
		s.duel_context = ctx;
	});
	expect_reject("duel_ctx_unknown_player_card", [](game::ResumeSnapshot& s) {
		game::DuelResumeContext ctx;
		ctx.player_deck_cards = { "ghost_card" };
		s.duel_context = ctx;
	});
	expect_reject("duel_ctx_unknown_opp_card", [](game::ResumeSnapshot& s) {
		game::DuelResumeContext ctx;
		ctx.opp_deck_cards = { "ghost_card" };
		s.duel_context = ctx;
	});
	expect_reject("battlefield_over_max", [&](game::ResumeSnapshot& s) {
		s.match_state->battlefield.clear();
		for (int i = 1; i <= rules::max_total_battlefield_permanents + 1; ++i)
		{
			rules::Permanent p; p.instance_id = i; p.card_id = c_plains; p.controller = i % 2;
			s.match_state->battlefield.push_back(p);
		}
	});
	expect_reject("match_modifier_invalid", [](game::ResumeSnapshot& s) {
		s.match_state->config.modifier = static_cast<rules::DuelModifier>(255);
	});
	expect_reject("support_slots_overflow", [&](game::ResumeSnapshot& s) {
		std::string c_support;
		for (const auto& c : pack.cards)
		{
			if ((c.type == rules::CardType::artifact || c.type == rules::CardType::enchantment) &&
				!c.is_token && !c.is_aura && !c.is_equipment)
			{
				c_support = c.id;
				break;
			}
		}
		REQUIRE_FALSE(c_support.empty());
		s.match_state->config.max_support_slots = 1;
		rules::Permanent a; a.instance_id = 10; a.card_id = c_support; a.controller = 0;
		rules::Permanent b; b.instance_id = 11; b.card_id = c_support; b.controller = 0;
		s.match_state->battlefield = { a, b };
		s.match_state->next_instance_id = 12;
	}, "support slots");
	expect_reject("combat_block_unknown_blocker", [](game::ResumeSnapshot& s) {
		s.match_state->combat.attackers = { 1 };
		s.match_state->combat.blocks = { { 999, 1 } };
	});
	expect_reject("combat_block_non_attacker", [](game::ResumeSnapshot& s) {
		s.match_state->combat.attackers = { 1 };
		s.match_state->combat.blocked_attackers = { 1 };
		s.match_state->combat.blocks = { { 2, 2 } };
	}, "missing from blocked_attackers");
	expect_reject("stack_unknown_card_id", [](game::ResumeSnapshot& s) {
		rules::StackItem item; item.stack_id = 1; item.controller = 0; item.card_id = "ghost_card";
		s.match_state->stack.push_back(item);
	});
	expect_reject("stack_unknown_target_card_id", [](game::ResumeSnapshot& s) {
		rules::StackItem item; item.stack_id = 1; item.controller = 0; item.target_card_id = "ghost_card";
		s.match_state->stack.push_back(item);
	});
	expect_reject("stack_unknown_extra_token", [](game::ResumeSnapshot& s) {
		rules::StackItem item; item.stack_id = 1; item.controller = 0;
		rules::SpellEffect eff; eff.token_card_id = "ghost_tok";
		item.extra_effects.push_back(eff);
		s.match_state->stack.push_back(item);
	});
	expect_reject("trigger_unknown_source", [](game::ResumeSnapshot& s) {
		rules::PendingTrigger t; t.controller = 0; t.source_card_id = "ghost_card";
		s.match_state->pending_triggers.push_back(t);
	});
	expect_reject("trigger_unknown_token", [](game::ResumeSnapshot& s) {
		rules::PendingTrigger t; t.controller = 0; t.effect.token_card_id = "ghost_tok";
		s.match_state->pending_triggers.push_back(t);
	});
	expect_reject("trigger_unknown_extra_token", [](game::ResumeSnapshot& s) {
		rules::PendingTrigger t; t.controller = 0;
		rules::SpellEffect eff; eff.token_card_id = "ghost_tok";
		t.extra_effects.push_back(eff);
		s.match_state->pending_triggers.push_back(t);
	});
	expect_reject("scry_unknown_after_target_card", [&](game::ResumeSnapshot& s) {
		rules::PendingScry sc; sc.player = 0; sc.cards = { c_plains }; sc.after_target_card_id = "ghost_card";
		s.match_state->set_pending_choice(sc);
	});
	expect_reject("scry_unknown_after_extra_token", [&](game::ResumeSnapshot& s) {
		rules::PendingScry sc; sc.player = 0; sc.cards = { c_plains };
		rules::SpellEffect eff; eff.token_card_id = "ghost_tok";
		sc.after_effects.push_back(eff);
		s.match_state->set_pending_choice(sc);
	});
	expect_reject("limited_unknown_seat_pool", [](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::deck_building;
		run.seat_pools[1] = { "ghost_card" };
		s.limited_run = run;
	});
	expect_reject("limited_unknown_pack_card", [](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::deck_building;
		run.current_packs[2] = { "ghost_card" };
		s.limited_run = run;
	});
	expect_reject("limited_unknown_player_deck_card", [](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::deck_building;
		run.player_deck = { { "ghost_card", 1 } };
		s.limited_run = run;
	});
	expect_reject("limited_unknown_round_deck_card", [](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::deck_building;
		world::LimitedMatchup r; r.deck = { "ghost_card" };
		run.rounds = { r };
		s.limited_run = run;
	});
	expect_reject("limited_draft_bad_pick_index", [&](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::drafting;
		run.pack_index = 0; run.pick_index = world::draft_pack_size;
		for (auto& p : run.current_packs) p = { c_plains };
		s.limited_run = run;
	});
	expect_reject("limited_draft_empty_pack", [](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::drafting;
		s.limited_run = run;
	});
	expect_reject("limited_draft_oversized_pack", [&](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::drafting;
		std::vector<std::string> big(static_cast<std::size_t>(world::draft_pack_size) + 1u, c_plains);
		for (auto& p : run.current_packs) p = big;
		s.limited_run = run;
	});
	expect_reject("limited_finished_round_oob", [&](game::ResumeSnapshot& s) {
		world::LimitedRunState run; run.stage = world::LimitedStage::finished;
		world::LimitedMatchup r; r.deck = { c_plains };
		run.rounds = { r }; run.current_round = 2;
		s.limited_run = run;
	});
	expect_reject("tournament_negative_round", [&](game::ResumeSnapshot& s) {
		auto b = world::generate_tournament_bracket(pack, 1ULL);
		b.current_round = -1;
		s.tournament = b;
	});
	expect_reject("tournament_unfinished_round_oob", [&](game::ResumeSnapshot& s) {
		auto b = world::generate_tournament_bracket(pack, 1ULL);
		b.finished = false;
		b.current_round = static_cast<int>(b.rounds.size());
		s.tournament = b;
	});
	expect_reject("tournament_finished_round_oob", [&](game::ResumeSnapshot& s) {
		auto b = world::generate_tournament_bracket(pack, 1ULL);
		b.finished = true;
		b.current_round = static_cast<int>(b.rounds.size()) + 1;
		s.tournament = b;
	});
	expect_reject("tournament_negative_reward", [&](game::ResumeSnapshot& s) {
		auto b = world::generate_tournament_bracket(pack, 1ULL);
		b.rounds[0].reward_currency = -10;
		s.tournament = b;
	});
	expect_reject("tournament_invalid_ai_tier", [&](game::ResumeSnapshot& s) {
		auto b = world::generate_tournament_bracket(pack, 1ULL);
		b.rounds[0].ai_tier = static_cast<rules::AiDifficulty>(255);
		s.tournament = b;
	});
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

TEST_CASE("Wave 2B save v7 -> v8 legacy mute migration, v8 full round-trip, and strict versioned keys")
{
	const std::string v7_muted_json = R"({
  "schema_version": 7,
  "pack_id": "synth_v1",
  "selected_deck_id": "starter_one",
  "currency": 210,
  "wins": 5,
  "losses": 1,
  "draws": 0,
  "defeated_npc_ids": [],
  "earned_badge_club_ids": [],
  "collection": {},
  "custom_decks": [
    { "name": "Old Deck", "cards": [ { "card_id": "land_w", "count": 4 } ] }
  ],
  "active_deck_slot": 0,
  "pending_bonus_boosters": [],
  "champion_defeated": false,
  "sfx_volume": 0.7,
  "music_volume": 0.5,
  "muted": true,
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
  "bounty_streak": 2,
  "pity_uncommon": 1,
  "pity_rare": 3
})";
	world::CampaignSave v7 = game::parse_campaign_save(v7_muted_json, "legacy_v7.json");
	CHECK(v7.schema_version == 7);
	CHECK(v7.muted);
	CHECK(v7.sfx_muted);
	CHECK(v7.music_muted);
	CHECK(v7.bounty_streak == 2);
	REQUIRE(v7.custom_decks.size() == 1);
	CHECK(v7.custom_decks[0].sideboard.empty());

	// v7 rejects v8-only keys.
	std::string v7_with_v8_key = v7_muted_json;
	const std::size_t pos = v7_with_v8_key.find("\"pity_rare\": 3");
	REQUIRE(pos != std::string::npos);
	v7_with_v8_key.replace(pos, 14, "\"pity_rare\": 3, \"crafting_shards\": 10");
	CHECK_THROWS_AS(game::parse_campaign_save(v7_with_v8_key, "bad_v7_v8key.json"), std::runtime_error);

	// Full v9 round-trip of all Wave 2A/v8 fields, sideboard, predicate bounty, and RivalProgress.
	world::CampaignSave s8;
	s8.schema_version = world::current_save_schema_version;
	s8.pack_id = "demo";
	s8.selected_deck_id = "ember_vanguard";
	s8.crafting_shards = 345;
	s8.shop_rotation_seed = 0xCAFEBABE12345678ULL;
	s8.duels_since_shop_refresh = 2;
	s8.completed_quest_ids = { "q_one" };
	s8.quest_progress = { { "q_two", 3 } };
	s8.unlocked_cosmetic_ids = { "mat_1" };
	s8.foil_card_ids = { "demo_ward_guard" };
	s8.equipped_playmat_id = "mat_1";
	s8.equipped_card_back_id = "back_1";
	s8.equipped_avatar_id = "av_1";
	s8.rival_stage_progress["rival_1"] = { 1, 2, 1, 0, true };
	s8.puzzle_best_actions = { { "puz_1", 4 } };
	s8.sfx_muted = true;
	s8.music_muted = false;
	s8.muted = false;
	s8.high_contrast = true;
	s8.large_text = true;
	s8.tap_only_mode = true;
	s8.left_handed_hud = true;
	s8.casual_assist = true;
	s8.auto_resume_on_launch = true;

	world::CustomDeck cd;
	cd.name = "Sideboarded";
	cd.entries = { { "demo_plains", 4 } };
	cd.sideboard = { { "demo_ward_guard", 2 } };
	s8.custom_decks = { cd };

	world::ActiveBounty pb;
	pb.id = "pb_1";
	pb.kind = world::BountyKind::win_duels;
	pb.label = "Custom";
	pb.target_value = 2;
	pb.progress = 1;
	pb.reward_currency = 80;
	pb.completed = false;
	pb.template_id = "tpl_custom";
	pb.predicate = world::ProgressionPredicate{
		world::PredicateMetric::win_with_color, 1, std::nullopt, rules::ManaColor::red, "Knight", "c1", "n1", "p1"
	};
	s8.active_bounties = { pb };

	const std::string json8 = game::serialize_campaign_save(s8);
	const world::CampaignSave rt8 = game::parse_campaign_save(json8, "v9_full.json");
	CHECK(rt8.schema_version == 9);
	CHECK(rt8.crafting_shards == 345);
	CHECK(rt8.shop_rotation_seed == 0xCAFEBABE12345678ULL);
	CHECK(rt8.duels_since_shop_refresh == 2);
	CHECK(rt8.completed_quest_ids == std::vector<std::string>{ "q_one" });
	CHECK(rt8.quest_progress.at("q_two") == 3);
	CHECK(rt8.unlocked_cosmetic_ids == std::vector<std::string>{ "mat_1" });
	CHECK(rt8.foil_card_ids == std::vector<std::string>{ "demo_ward_guard" });
	CHECK(rt8.equipped_playmat_id == "mat_1");
	CHECK(rt8.equipped_card_back_id == "back_1");
	CHECK(rt8.equipped_avatar_id == "av_1");
	REQUIRE(rt8.rival_stage_progress.count("rival_1") == 1);
	CHECK(rt8.rival_stage_progress.at("rival_1").current_stage == 1);
	CHECK(rt8.rival_stage_progress.at("rival_1").wins == 2);
	CHECK(rt8.rival_stage_progress.at("rival_1").losses == 1);
	CHECK(rt8.rival_stage_progress.at("rival_1").highest_stage_won == 0);
	CHECK(rt8.rival_stage_progress.at("rival_1").last_match_lost);
	CHECK(rt8.puzzle_best_actions.at("puz_1") == 4);
	CHECK(rt8.sfx_muted);
	CHECK_FALSE(rt8.music_muted);
	CHECK_FALSE(rt8.muted);
	CHECK(rt8.high_contrast);
	CHECK(rt8.large_text);
	CHECK(rt8.tap_only_mode);
	CHECK(rt8.left_handed_hud);
	CHECK(rt8.casual_assist);
	CHECK(rt8.auto_resume_on_launch);
	REQUIRE(rt8.custom_decks.size() == 1);
	REQUIRE(rt8.custom_decks[0].sideboard.size() == 1);
	CHECK(rt8.custom_decks[0].sideboard[0].card_id == "demo_ward_guard");
	CHECK(rt8.custom_decks[0].sideboard[0].count == 2);
	REQUIRE(rt8.active_bounties.size() == 1);
	CHECK(rt8.active_bounties[0].template_id == "tpl_custom");
	REQUIRE(rt8.active_bounties[0].predicate.has_value());
	CHECK(rt8.active_bounties[0].predicate->color == rules::ManaColor::red);
	CHECK(rt8.active_bounties[0].predicate->subtype == "Knight");
}

namespace
{
	struct MiniCodecDto
	{
		int schema_version = 2;
		std::string name;
		std::vector<int> tags;
	};

	struct MiniCodecSchema
	{
		static constexpr auto fields = std::make_tuple(
			game::codec::Field<MiniCodecDto, &MiniCodecDto::schema_version, 1>{ "schema_version" },
			game::codec::Field<MiniCodecDto, &MiniCodecDto::name, 1>{ "name" },
			game::codec::Field<MiniCodecDto, &MiniCodecDto::tags, 2>{ "tags", game::codec::FieldPresence::optional_omit_default });
	};
}

TEST_CASE("Wave 2B additive ResumeSnapshot v2 -> v3 migration, v3 combat/keeper/cube validation, and json_codec")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string c_plains = "demo_plains";
	const std::string c_guard = "demo_ward_guard";

	// Minimal v2 snapshot additively migrates to v3 with defaults.
	const std::string v2_json = R"({
  "schema_version": 2,
  "pack_id": "demo",
  "cup_modifier": "pauper"
})";
	const game::ResumeSnapshot migrated = game::parse_resume_snapshot(v2_json, "resume_v2.json");
	CHECK(migrated.schema_version == 4);
	CHECK(migrated.pack_id == "demo");
	CHECK(migrated.cup_modifier == rules::DuelModifier::pauper);
	CHECK(migrated.pending_attackers.empty());
	CHECK(migrated.pending_blocks.empty());
	CHECK_NOTHROW(game::validate_resume_snapshot(migrated, pack));

	// v2 JSON must reject v3-only keys.
	CHECK_THROWS_AS(
		game::parse_resume_snapshot(R"({"schema_version":2,"pack_id":"demo","pending_attackers":[]})", "v2_with_v3key.json"),
		std::runtime_error);

	// v3 round-trip and negative validation of pending_attackers, pending_blocks, and cube_id.
	game::ResumeSnapshot s3;
	s3.schema_version = game::current_resume_schema_version;
	s3.pack_id = pack.id;
	s3.pending_attackers = { 1 };
	CHECK_THROWS_AS(game::validate_resume_snapshot(s3, pack), std::runtime_error); // requires match_state

	rules::MatchState m;
	m.active_player = 0;
	m.players[0].library = { c_plains };
	m.players[1].library = { c_plains };
	rules::Permanent p1;
	p1.instance_id = 1;
	p1.card_id = c_guard;
	p1.controller = 0;
	rules::Permanent p2;
	p2.instance_id = 2;
	p2.card_id = c_guard;
	p2.controller = 1;
	m.battlefield = { p1, p2 };
	m.combat.attackers = { 1 };
	m.next_instance_id = 3;
	s3.match_state = m;
	s3.pending_attackers = { 1 };
	s3.pending_blocks = { { 2, 1 } };

	world::LimitedRunState krun;
	krun.format = world::LimitedFormat::sealed;
	krun.stage = world::LimitedStage::deck_building;
	krun.is_keeper = true;
	krun.pool_granted_to_collection = true;
	krun.player_pool = { c_guard };
	s3.limited_run = krun;

	const std::string j3 = game::serialize_resume_snapshot(s3);
	const game::ResumeSnapshot rt3 = game::parse_resume_snapshot(j3, "v3_full.json");
	CHECK_NOTHROW(game::validate_resume_snapshot(rt3, pack));
	CHECK(rt3.pending_attackers == std::vector<int>{ 1 });
	REQUIRE(rt3.pending_blocks.size() == 1);
	CHECK(rt3.pending_blocks[0].blocker_id == 2);
	CHECK(rt3.pending_blocks[0].attacker_id == 1);
	REQUIRE(rt3.limited_run.has_value());
	CHECK(rt3.limited_run->is_keeper);
	CHECK(rt3.limited_run->pool_granted_to_collection);

	// Negative checks on pending_attackers / pending_blocks / unknown cube_id.
	auto bad = rt3;
	bad.pending_attackers = { 2 }; // wrong controller
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.pending_attackers = { 1, 1 }; // duplicate
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.pending_attackers = { 999 }; // unknown permanent
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.pending_blocks = { { 1, 1 } }; // self / wrong controller
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.pending_blocks = { { 2, 2 } }; // non-attacker target
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.limited_run->cube_id = "unknown_cube";
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);

	// Direct json_codec.h Field<Struct, MemberPtr, MinVersion> round-trip & version gating.
	constexpr auto v1_keys = game::codec::allowed_keys_for_version<1>(MiniCodecSchema::fields);
	constexpr auto v2_keys = game::codec::allowed_keys_for_version<2>(MiniCodecSchema::fields);
	CHECK(v1_keys.size() == 2);
	CHECK(v2_keys.size() == 3);

	MiniCodecDto src{ 2, "alpha", { 7, 9 } };
	labrador::JsonWriter w(true);
	w.begin_object();
	game::codec::write_fields<MiniCodecSchema>(w, src, 2);
	w.end_object();
	const labrador::JsonDocument doc = labrador::parse_json(w.finish(), "mini.json");
	CHECK_NOTHROW((game::codec::reject_unknown_keys_for_version<1, 2, MiniCodecSchema>(doc.root(), 2)));
	CHECK_THROWS_AS((game::codec::reject_unknown_keys_for_version<1, 2, MiniCodecSchema>(doc.root(), 1)), std::runtime_error);
	MiniCodecDto dst;
	game::codec::read_fields<MiniCodecSchema>(doc.root(), dst, 2);
	CHECK(dst.name == "alpha");
	CHECK(dst.tags == std::vector<int>{ 7, 9 });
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
		CHECK(pack.limited_cubes[0].card_ids == std::vector<std::string>{ "unit_w", "copy_u" });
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
		CHECK(pack.clubs[0].npcs[0].dialogue_variants[0].trigger == world::DialogueTrigger::after_loss);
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
		CHECK(unit->static_rules[0].enters_tapped_scope == rules::PermanentScope::opponent_creatures);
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

	SUBCASE("negative load_pack_from_directory rejects bad files, multi-error aggregation, and bad Wave 2A keys")
	{
		TempPackDir missing("missing_dir");
		CHECK_THROWS_AS(game::load_pack_from_directory((missing.path() / "nope").string()), std::runtime_error);

		TempPackDir bad("bad_w2a");
		write_base_v1_pack(bad);
		bad.write_file("achievements.json", R"({"achievements":[{"id":"a1","name":"A","extra":1,"predicate":{"metric":"wins","min_value":1}}]})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad.path().string()), std::runtime_error);

		bad.write_file("achievements.json", R"({"achievements":[{"id":"a1","name":"A","predicate":{"metric":"wins","min_value":1}}]})");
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

	SUBCASE("multi-root discover_staged_packs source tags, canonical dedup, duplicate quarantine, and persisted active pack")
	{
		TempPackDir bundled("mr_bundled");
		TempPackDir extra("mr_extra");

		const auto write_manifest = [](const TempPackDir& root, std::string_view rel, std::string_view id)
		{
			root.write_file(rel, std::string("{\"schema_version\":1,\"id\":\"") + std::string(id) +
				"\",\"display_name\":\"" + std::string(id) +
				"\",\"currency_name\":\"C\",\"min_deck_size\":4,\"max_copies_per_card\":4,\"starter_decks\":[\"s\"]}");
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
		const auto merged = game::discover_staged_packs(
			bundled.path().string(), extra.path().string(), false);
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
				if (info.valid) ++shared_valid;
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
		CHECK(game::persisted_active_pack_path(dir_utf8).find("active_pack.json") != std::string::npos);
		CHECK_THROWS_AS(game::write_persisted_active_pack_id("../escape", dir_utf8), std::runtime_error);
		game::write_persisted_active_pack_id("test_pack_alpha", dir_utf8);
		CHECK(game::read_persisted_active_pack_id(dir_utf8) == "test_pack_alpha");
		game::write_persisted_active_pack_id("test_pack_beta", dir_utf8);
		CHECK(game::read_persisted_active_pack_id(dir_utf8) == "test_pack_beta");
	}
}

TEST_CASE("Wave 2B purchased_shop_deals persistence, foil_upgrade target_card_id loading, and non-ASCII pack quarantine")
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
		CHECK(rt.schema_version == 9);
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
		CHECK(loaded_legacy.schema_version == 9);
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
		const std::string v7_bad = R"({"schema_version":7,"pack_id":"synth_v2","selected_deck_id":"starter_v2","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":0,"limited_trophies":0,"best_limited_wins":0,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":0,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true,"bounty_streak":0,"pity_uncommon":0,"pity_rare":0,"purchased_shop_deals":[]})";
		CHECK_THROWS_AS(
			game::parse_campaign_save(v7_bad, "bad_v7_deals.json"),
			std::runtime_error);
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

	SUBCASE("discover_staged_packs quarantines non-ASCII pack directory names without aborting discovery")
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

TEST_CASE("Wave 2C save v8 -> v9 migration, v9 full round-trip, and strict versioned keys")
{
	const std::string v8_json = R"({
  "schema_version": 8,
  "pack_id": "synth_v1",
  "selected_deck_id": "starter_one",
  "currency": 310,
  "wins": 9,
  "losses": 2,
  "draws": 1,
  "defeated_npc_ids": ["npc_one"],
  "earned_badge_club_ids": ["hall_one"],
  "collection": { "unit_w": 2 },
  "custom_decks": [],
  "active_deck_slot": 0,
  "pending_bonus_boosters": [],
  "champion_defeated": true,
  "sfx_volume": 0.8,
  "music_volume": 0.6,
  "muted": false,
  "display_filter": "lcd",
  "reduce_motion": false,
  "tournaments_won": 1,
  "best_tournament_round": 4,
  "current_win_streak": 3,
  "best_win_streak": 5,
  "total_damage_dealt": 120,
  "total_spells_cast": 40,
  "total_creatures_summoned": 25,
  "rematch_defeated_npc_ids": [],
  "ai_speed": "fast",
  "solved_puzzle_ids": [],
  "limited_runs_completed": 1,
  "limited_trophies": 1,
  "best_limited_wins": 3,
  "unlocked_achievement_ids": [],
  "active_bounties": [],
  "bounty_rotation_seed": 42,
  "bounty_reroll_available": true,
  "bounties_completed": 2,
  "skirmishes_played": 3,
  "modifier_cups_won": 1,
  "colorblind_mode": false,
  "rumble_enabled": true,
  "bounty_streak": 2,
  "pity_uncommon": 1,
  "pity_rare": 2,
  "crafting_shards": 75,
  "shop_rotation_seed": 99,
  "duels_since_shop_refresh": 1,
  "purchased_shop_deals": [],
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
	world::CampaignSave v8 = game::parse_campaign_save(v8_json, "legacy_v8.json");
	CHECK(v8.schema_version == 8);
	CHECK(v8.currency == 310);
	CHECK(v8.crafting_shards == 75);

	TempPackDir dir("v8_to_v9");
	write_base_v1_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	world::sanitize_save(v8, pack);
	CHECK(v8.schema_version == 9);
	CHECK(v8.currency == 310);
	CHECK(v8.master_league_tier == 0);
	CHECK(v8.title_defenses == 0);
	CHECK(v8.ng_plus_badge_club_ids.empty());
	CHECK(v8.completed_lesson_ids.empty());
	CHECK(v8.completed_daily_seed == 0);
	CHECK(v8.completed_weekly_seed == 0);
	CHECK(v8.daily_cup_best_score == 0);
	CHECK(v8.swiss_leagues_won == 0);
	CHECK(v8.unlocked_secret_npc_ids.empty());
	CHECK(v8.trader_last_swap_seed == 0);

	// v8 must reject v9-only keys.
	std::string v8_bad = v8_json;
	const std::size_t pos = v8_bad.find("\"auto_resume_on_launch\": false");
	REQUIRE(pos != std::string::npos);
	v8_bad.replace(pos, 30, "\"auto_resume_on_launch\": false, \"master_league_tier\": 1");
	CHECK_THROWS_AS(game::parse_campaign_save(v8_bad, "bad_v8_v9key.json"), std::runtime_error);

	// Full v9 round-trip with > INT64_MAX uint64 seeds.
	world::CampaignSave s9;
	s9.schema_version = world::current_save_schema_version;
	s9.pack_id = "demo";
	s9.selected_deck_id = "ember_vanguard";
	s9.master_league_tier = 2;
	s9.title_defenses = 5;
	s9.ng_plus_badge_club_ids = { "founders_hall" };
	s9.completed_lesson_ids = { "lesson_basics_combat", "lesson_stack_instants" };
	s9.completed_daily_seed = 0xD000000000000001ULL;
	s9.completed_weekly_seed = 0xE000000000000002ULL;
	s9.daily_cup_best_score = 1650;
	s9.swiss_leagues_won = 3;
	s9.unlocked_secret_npc_ids = { "secret_1" };
	s9.trader_last_swap_seed = 0xF000000000000003ULL;

	const std::string j9 = game::serialize_campaign_save(s9);
	const world::CampaignSave rt9 = game::parse_campaign_save(j9, "v9_full.json");
	CHECK(rt9.schema_version == 9);
	CHECK(rt9.master_league_tier == 2);
	CHECK(rt9.title_defenses == 5);
	CHECK(rt9.ng_plus_badge_club_ids == s9.ng_plus_badge_club_ids);
	CHECK(rt9.completed_lesson_ids == s9.completed_lesson_ids);
	CHECK(rt9.completed_daily_seed == 0xD000000000000001ULL);
	CHECK(rt9.completed_weekly_seed == 0xE000000000000002ULL);
	CHECK(rt9.daily_cup_best_score == 1650);
	CHECK(rt9.swiss_leagues_won == 3);
	CHECK(rt9.unlocked_secret_npc_ids == s9.unlocked_secret_npc_ids);
	CHECK(rt9.trader_last_swap_seed == 0xF000000000000003ULL);

	// Unknown key in v9 rejected.
	std::string j9_bad = j9;
	const std::size_t end_pos = j9_bad.rfind('}');
	REQUIRE(end_pos != std::string::npos);
	j9_bad.insert(end_pos, ",\"extra_v9\": 1");
	CHECK_THROWS_AS(game::parse_campaign_save(j9_bad, "bad_v9_key.json"), std::runtime_error);
}

TEST_CASE("Wave 2C ResumeSnapshot v3 -> v4 additive migration, v4 full round-trip, and negative validation")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string c_plains = "demo_plains";
	const std::string c_guard = "demo_ward_guard";

	// Minimal v3 snapshot additively migrates to v4.
	const std::string v3_json = R"({
  "schema_version": 3,
  "pack_id": "demo",
  "cup_modifier": "singleton",
  "pending_attackers": []
})";
	const game::ResumeSnapshot mig = game::parse_resume_snapshot(v3_json, "resume_v3.json");
	CHECK(mig.schema_version == 4);
	CHECK(mig.cup_modifier == rules::DuelModifier::singleton);
	CHECK(mig.cup_modifiers.empty());
	CHECK_NOTHROW(game::validate_resume_snapshot(mig, pack));

	// v3 JSON must reject v4-only keys.
	CHECK_THROWS_AS(
		game::parse_resume_snapshot(R"({"schema_version":3,"pack_id":"demo","cup_modifiers":["peasant"]})", "v3_with_v4key.json"),
		std::runtime_error);

	// Full v4 round-trip covering counters, replacements, prevent_combat_damage, overrides, emblems, goldfish, tournament v4.
	game::ResumeSnapshot s4;
	s4.schema_version = game::current_resume_schema_version;
	s4.pack_id = pack.id;
	s4.cup_modifiers.add(rules::ModifierFlag::peasant);
	s4.cup_modifiers.add(rules::ModifierFlag::tribal);

	rules::MatchState m;
	m.active_player = 0;
	m.players[0].library = { c_plains };
	m.players[1].library = { c_plains };
	m.config.modifiers.add(rules::ModifierFlag::turbo_mana);
	m.config.goldfish_mode = true;
	m.config.overrides.sides[0].starting_life = 17;
	m.config.overrides.sides[0].starting_hand_size = 0;
	m.config.overrides.sides[1].starting_life = 25;
	m.config.overrides.sides[1].starting_hand_size = 5;
	rules::EmblemDef emb;
	emb.id = "test_emblem";
	emb.label = "Test Emblem";
	rules::StaticBuffDef sbuf;
	sbuf.scope = rules::StaticBuffScope::friendly_creatures;
	sbuf.protection_colors.add(rules::ManaColor::red);
	emb.static_buffs.push_back(sbuf);
	emb.triggers.push_back({
		rules::TriggerEvent::at_upkeep,
		{ { rules::EffectKind::gain_life, 1 } } });
	m.config.overrides.sides[0].emblems.push_back(emb);

	rules::Permanent p1;
	p1.instance_id = 1;
	p1.card_id = c_guard;
	p1.controller = 0;
	p1.shield_counters = 2;
	p1.minus_one_counters = 1;
	p1.keyword_counters.add(rules::Keyword::flying);
	p1.stun_counters = 1;
	p1.charge_counters = 3;
	p1.replacements.push_back({ rules::ReplacementKind::prevent_next_damage, 2, true, true });
	m.battlefield = { p1 };
	m.next_instance_id = 2;
	m.combat.prevent_combat_damage = true;
	s4.match_state = m;

	world::TournamentBracket tb = world::generate_daily_cup(pack, 123456789ULL);
	tb.locked_modifiers = {};
	tb.locked_modifiers.add(rules::ModifierFlag::fast_start);
	tb.locked_modifiers.add(rules::ModifierFlag::tribal);
	std::string alt_loaner_deck;
	for (const world::DeckDef& deck : pack.decks)
	{
		if (deck.id != tb.loaner_deck_id)
		{
			alt_loaner_deck = deck.id;
			break;
		}
	}
	REQUIRE_FALSE(alt_loaner_deck.empty());
	tb.loaner_deck_id = alt_loaner_deck;
	tb.challenge_score = 850;
	tb.entrants[0].match_wins = 1;
	tb.entrants[0].match_draws = 2;
	tb.entrants[0].match_losses = 3;
	tb.entrants[0].match_points = 5;
	tb.entrants[0].omw_pct = 0.5;
	tb.entrants[0].opponent_seats = { 1 };
	tb.entrants[1].opponent_seats = { 0 };
	tb.bracket_matches[0].winner_seat = tb.bracket_matches[0].seat_a;
	tb.bracket_matches[0].completed = true;
	tb.bracket_matches[0].reward_currency = 77;
	s4.tournament = tb;

	const std::string j4 = game::serialize_resume_snapshot(s4);
	const game::ResumeSnapshot rt4 = game::parse_resume_snapshot(j4, "resume_v4.json");
	CHECK_NOTHROW(game::validate_resume_snapshot(rt4, pack));
	CHECK(rt4.schema_version == 4);
	CHECK(rt4.cup_modifiers == s4.cup_modifiers);
	REQUIRE(rt4.match_state.has_value());
	CHECK(rt4.match_state->combat.prevent_combat_damage);
	CHECK(rt4.match_state->config.goldfish_mode);
	CHECK(rt4.match_state->config.modifiers.has(rules::ModifierFlag::turbo_mana));
	CHECK(rt4.match_state->config.overrides.sides[0].starting_life == 17);
	CHECK(rt4.match_state->config.overrides.sides[0].starting_hand_size == 0);
	CHECK(rt4.match_state->config.overrides.sides[1].starting_life == 25);
	CHECK(rt4.match_state->config.overrides.sides[1].starting_hand_size == 5);
	REQUIRE(rt4.match_state->config.overrides.sides[0].emblems.size() == 1);
	CHECK(rt4.match_state->config.overrides.sides[0].emblems[0].static_buffs[0].protection_colors.has(rules::ManaColor::red));
	REQUIRE(rt4.match_state->battlefield.size() == 1);
	const auto& rp = rt4.match_state->battlefield[0];
	CHECK(rp.shield_counters == 2);
	CHECK(rp.minus_one_counters == 1);
	CHECK(rp.keyword_counters.has(rules::Keyword::flying));
	CHECK(rp.stun_counters == 1);
	CHECK(rp.charge_counters == 3);
	REQUIRE(rp.replacements.size() == 1);
	CHECK(rp.replacements[0].kind == rules::ReplacementKind::prevent_next_damage);
	CHECK(rp.replacements[0].amount == 2);
	REQUIRE(rt4.tournament.has_value());
	CHECK(rt4.tournament->format == world::TournamentFormat::daily_cup);
	CHECK(rt4.tournament->total_rounds == 3);
	CHECK(rt4.tournament->challenge_seed == 123456789ULL);
	CHECK(rt4.tournament->challenge_score == 850);
	CHECK(rt4.tournament->locked_modifiers == tb.locked_modifiers);
	CHECK(rt4.tournament->loaner_deck_id == alt_loaner_deck);
	REQUIRE(rt4.tournament->entrants.size() == 8);
	CHECK(rt4.tournament->entrants[0].match_wins == 1);
	CHECK(rt4.tournament->entrants[0].match_draws == 2);
	CHECK(rt4.tournament->entrants[0].match_losses == 3);
	CHECK(rt4.tournament->entrants[0].match_points == 5);
	CHECK(rt4.tournament->entrants[0].omw_pct == doctest::Approx(0.5));
	CHECK(rt4.tournament->entrants[0].opponent_seats == std::vector<int>{ 1 });
	CHECK(rt4.tournament->entrants[1].opponent_seats == std::vector<int>{ 0 });
	REQUIRE(rt4.tournament->bracket_matches.size() == 7);
	CHECK(rt4.tournament->bracket_matches[0].match_index == tb.bracket_matches[0].match_index);
	CHECK(rt4.tournament->bracket_matches[0].round_index == tb.bracket_matches[0].round_index);
	CHECK(rt4.tournament->bracket_matches[0].slot_in_round == tb.bracket_matches[0].slot_in_round);
	CHECK(rt4.tournament->bracket_matches[0].seat_a == tb.bracket_matches[0].seat_a);
	CHECK(rt4.tournament->bracket_matches[0].seat_b == tb.bracket_matches[0].seat_b);
	CHECK(rt4.tournament->bracket_matches[0].winner_seat == tb.bracket_matches[0].seat_a);
	CHECK(rt4.tournament->bracket_matches[0].completed);
	CHECK(rt4.tournament->bracket_matches[0].is_player_match == tb.bracket_matches[0].is_player_match);
	CHECK(rt4.tournament->bracket_matches[0].reward_currency == 77);
	CHECK(rt4.tournament->bracket_matches[0].is_final == tb.bracket_matches[0].is_final);

	// Round-trip TournamentFormat::swiss_4 (4-round, 8-entrant Swiss league) with locked_modifiers and loaner_deck_id.
	{
		rules::ModifierFlags swiss_mods;
		swiss_mods.add(rules::ModifierFlag::fast_start);
		world::TournamentBracket tb_swiss = world::generate_swiss_league(pack, 98765ULL, swiss_mods);
		tb_swiss.loaner_deck_id = alt_loaner_deck;
		game::ResumeSnapshot swiss_snap;
		swiss_snap.schema_version = game::current_resume_schema_version;
		swiss_snap.pack_id = pack.id;
		swiss_snap.tournament = tb_swiss;
		const std::string j_swiss = game::serialize_resume_snapshot(swiss_snap);
		const game::ResumeSnapshot rt_swiss = game::parse_resume_snapshot(j_swiss, "resume_v4_swiss.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt_swiss, pack));
		REQUIRE(rt_swiss.tournament.has_value());
		CHECK(rt_swiss.tournament->format == world::TournamentFormat::swiss_4);
		CHECK(rt_swiss.tournament->total_rounds == world::swiss_round_count);
		CHECK(rt_swiss.tournament->locked_modifiers == swiss_mods);
		CHECK(rt_swiss.tournament->loaner_deck_id == alt_loaner_deck);
		CHECK(rt_swiss.tournament->entrants.size() == 8);
		CHECK(rt_swiss.tournament->bracket_matches.size() == tb_swiss.bracket_matches.size());
	}

	// Negative v4 validation checks.
	auto bad_v4 = [&](auto mutator)
	{
		game::ResumeSnapshot copy = rt4;
		mutator(copy);
		CHECK_THROWS_AS(game::validate_resume_snapshot(copy, pack), std::runtime_error);
	};
	bad_v4([](game::ResumeSnapshot& s) { s.cup_modifiers.add(rules::ModifierFlag::pauper); });
	bad_v4([](game::ResumeSnapshot& s) {
		s.match_state->config.modifiers.add(rules::ModifierFlag::pauper);
		s.match_state->config.modifiers.add(rules::ModifierFlag::peasant);
	});
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->battlefield[0].shield_counters = -1; });
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->battlefield[0].minus_one_counters = -1; });
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->battlefield[0].stun_counters = -1; });
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->battlefield[0].charge_counters = -1; });
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->battlefield[0].replacements[0].amount = -1; });
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->config.overrides.sides[0].starting_life = 0; });
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->config.overrides.sides[0].starting_hand_size = -1; });
	bad_v4([](game::ResumeSnapshot& s) {
		s.match_state->config.overrides.sides[0].emblems[0].triggers[0].effects[0].token_card_id = "ghost_tok";
	});
	bad_v4([](game::ResumeSnapshot& s) {
		s.tournament->locked_modifiers.add(rules::ModifierFlag::pauper);
		s.tournament->locked_modifiers.add(rules::ModifierFlag::peasant);
	});
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->loaner_deck_id = "ghost_deck"; });
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->challenge_score = -5; });
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->entrants[0].omw_pct = 1.5; });
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->entrants[0].opponent_seats = { 0 }; });
	bad_v4([](game::ResumeSnapshot& s) {
		s.tournament->bracket_matches[0].seat_a = 1;
		s.tournament->bracket_matches[0].seat_b = 1;
	});
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->bracket_matches[0].winner_seat = 99; });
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
		CHECK(unit->activated_abilities[0].effects[0].kind == rules::EffectKind::add_shield_counters);
		CHECK(unit->activated_abilities[0].effects[0].amount == 1);
		CHECK(unit->activated_abilities[0].effects[0].target == rules::EffectTarget::friendly_creature);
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
		CHECK(npc.rule_overrides.sides[0].emblems[0].static_buffs[0].scope == rules::StaticBuffScope::friendly_creatures);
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
		CHECK(pz.player.exile == std::vector<std::string>{ "kw_sp" });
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
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_prop.path().string()), std::runtime_error);

		TempPackDir bad_sides("v4_bad_sides");
		write_base_v1_pack(bad_sides);
		bad_sides.write_file("clubs.json", R"({
  "clubs": [
    { "id": "hall_one", "name": "H", "badge_name": "B",
      "npcs": [ { "id": "npc_one", "name": "R", "title": "H", "deck_id": "starter_one", "greeting": "Hi", "reward_currency": 10,
        "rule_overrides": { "sides": [ { "starting_life": 15 } ] } } ] }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_sides.path().string()), std::runtime_error);

		TempPackDir bad_unlock("v4_bad_unlock");
		write_base_v1_pack(bad_unlock);
		bad_unlock.write_file("clubs.json", R"({
  "clubs": [
    { "id": "hall_one", "name": "H", "badge_name": "B",
      "npcs": [ { "id": "npc_one", "name": "R", "title": "H", "deck_id": "starter_one", "greeting": "Hi", "reward_currency": 10,
        "unlock_condition": { "min_badges": 1, "extra": true } } ] }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_unlock.path().string()), std::runtime_error);

		TempPackDir bad_stack("v4_bad_stack");
		write_base_v1_pack(bad_stack);
		bad_stack.write_file("puzzles.json", R"({
  "puzzles": [
    { "id": "p1", "title": "P", "difficulty": "easy",
      "starting_stack": [ { "card_id": "unit_w", "bogus": 1 } ],
      "player": { "life": 10 }, "opponent": { "life": 10 } }
  ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_stack.path().string()), std::runtime_error);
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
		auto expect_error_contains = [](const TempPackDir& dir,
			std::string_view expected_file,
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
		CHECK_THROWS_AS(game::load_pack_from_directory(long_hint.path().string()), std::runtime_error);

		TempPackDir empty_hint("tut_empty_hint");
		write_base_v1_pack(empty_hint);
		empty_hint.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 },
  "hints": [ { "text": "" } ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(empty_hint.path().string()), std::runtime_error);

		TempPackDir bad_player_card("tut_bad_p_card");
		write_base_v1_pack(bad_player_card);
		bad_player_card.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20, "hand": ["nonexistent_card"] },
  "opponent": { "life": 10 }
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_player_card.path().string()), std::runtime_error);

		TempPackDir bad_opp_card("tut_bad_o_card");
		write_base_v1_pack(bad_opp_card);
		bad_opp_card.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10, "battlefield": [ { "card_id": "missing_opp" } ] }
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_opp_card.path().string()), std::runtime_error);

		TempPackDir bad_turn_range("tut_bad_turn_range");
		write_base_v1_pack(bad_turn_range);
		bad_turn_range.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 },
  "hints": [ { "min_turn": 3, "max_turn": 2, "text": "Bad range." } ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_turn_range.path().string()), std::runtime_error);

		TempPackDir bad_min_turn("tut_bad_min_turn");
		write_base_v1_pack(bad_min_turn);
		bad_min_turn.write_file("tutorial.json", R"({
  "tutor_npc": { "id": "coach_one", "name": "Coach" },
  "player": { "life": 20 },
  "opponent": { "life": 10 },
  "hints": [ { "min_turn": 0, "text": "Zero turn." } ]
})");
		CHECK_THROWS_AS(game::load_pack_from_directory(bad_min_turn.path().string()), std::runtime_error);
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
		const world::PackData warn_pack = game::load_pack_from_directory_unvalidated(warn_dir.path().string());
		const auto diags = world::lint_pack(warn_pack);
		bool saw_hints_warn = false;
		bool saw_empty_player_warn = false;
		for (const world::PackDiagnostic& d : diags)
		{
			if (d.file == "tutorial.json" && d.severity == world::PackDiagnosticSeverity::warning)
			{
				if (d.field == "hints") saw_hints_warn = true;
				if (d.field == "player") saw_empty_player_warn = true;
			}
		}
		CHECK(saw_hints_warn);
		CHECK(saw_empty_player_warn);
	}

	SUBCASE("declarative hint matching selects first matching rule and returns nullopt when unmatched")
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
		CHECK(world::match_tutorial_hint(
			pack.tutorial, rules::Phase::main_1, 1, true, false, false, true, true, true) == "Pick a target.");
		// Stack rule matches when targeting is false.
		CHECK(world::match_tutorial_hint(
			pack.tutorial, rules::Phase::main_1, 2, false, false, true, false, false, false) == "Tap RESOLVE now.");
		// Turn-bounded main_1 land rule matches turn 1 but not turn 2.
		CHECK(world::match_tutorial_hint(
			pack.tutorial, rules::Phase::main_1, 1, false, false, false, true, false, false) == "Play your first land.");
		CHECK_FALSE(world::match_tutorial_hint(
			pack.tutorial, rules::Phase::main_1, 2, false, false, false, true, false, false).has_value());
		// Combat attacker rule matches when has_attackers is true.
		CHECK(world::match_tutorial_hint(
			pack.tutorial, rules::Phase::combat_attackers, 2, false, false, false, false, false, true) == "Swing with attackers.");
		// Unmatched state returns nullopt so caller falls back to tutorial_hint_for_state().
		CHECK_FALSE(world::match_tutorial_hint(
			pack.tutorial, rules::Phase::end, 2, false, false, false, false, false, false).has_value());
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
		CHECK(game::codec::trim_trailing_separators("\\\\server\\share\\.") == "\\\\server\\share\\");
		CHECK(game::codec::trim_trailing_separators("\\\\server\\share\\dir\\.") == "\\\\server\\share\\dir");
		CHECK(game::codec::trim_trailing_separators("C:.") == "C:.");
#endif
	}

	SUBCASE("read_optional_json_file_bounded distinguishes missing from directory and rejects symlinks")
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

		CHECK_THROWS_AS(
			game::codec::read_json_file_bounded(
				labrador::path_to_utf8(dir.path()), 1024u, 8u, true),
			std::runtime_error);
		CHECK_THROWS_AS(
			game::codec::read_optional_json_file_bounded(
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
			MESSAGE("[SKIP-ENV] File symlink creation unavailable on this host: ", sym_ec.message());
		}
		else
		{
			CHECK(game::codec::is_symlink_entry(sym_json));
			const std::string sym_utf8 = labrador::path_to_utf8(sym_json);
			CHECK_THROWS_AS(
				game::codec::read_json_file_bounded(sym_utf8, 1024u, 8u, true),
				std::runtime_error);
			CHECK_THROWS_AS(
				game::codec::read_json_file_bounded(sym_utf8 + "/", 1024u, 8u, true),
				std::runtime_error);
			CHECK_THROWS_AS(
				game::codec::read_json_file_bounded(sym_utf8 + "/.", 1024u, 8u, true),
				std::runtime_error);
			CHECK_THROWS_AS(
				game::codec::read_optional_json_file_bounded(sym_utf8, 1024u, 8u, true),
				std::runtime_error);
		}

		const std::filesystem::path sym_dir = dir.path() / "link_dir";
		sym_ec.clear();
		std::filesystem::create_directory_symlink(dir.path(), sym_dir, sym_ec);
		if (sym_ec)
		{
			MESSAGE("[SKIP-ENV] Directory symlink creation unavailable on this host: ", sym_ec.message());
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

TEST_CASE("F022 resume_io v4 round-trips and validates source_card_id and is_spell on all 4 pending choices")
{
	TempPackDir dir("f022_pending_sources");
	write_base_v2_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());
	const std::string card_id = pack.cards.front().id;
	const std::string basic_land_id = [&]() -> std::string
	{
		for (const auto& c : pack.cards)
		{
			if (c.type == rules::CardType::land && !c.enters_tapped &&
				!rules::card_has_subtype(c, "Nonbasic") &&
				rules::card_mana_colors(c).size() == 1)
			{
				return c.id;
			}
		}
		return card_id;
	}();

	auto make_base_snap = [&]() -> game::ResumeSnapshot
	{
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = pack.id;
		game::DuelResumeContext ctx;
		ctx.kind = game::DuelResumeKind::campaign;
		ctx.club_id = pack.clubs.front().id;
		ctx.npc = pack.clubs.front().npcs.front();
		ctx.player_deck_cards = { basic_land_id };
		ctx.opp_deck_cards = { basic_land_id };
		snap.duel_context = ctx;

		rules::MatchState m;
		m.turn_number = 1;
		m.phase = rules::Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].library = { basic_land_id };
		m.players[1].library = { basic_land_id };
		m.players[0].hand = { basic_land_id };
		m.players[1].hand = { basic_land_id };
		rules::EmblemDef emb;
		emb.id = "emblem_test_source";
		emb.label = "Test Emblem";
		m.config.overrides.sides[0].emblems.push_back(emb);
		snap.match_state = m;
		return snap;
	};

	SUBCASE("PendingScry round-trips card source_card_id and is_spell")
	{
		game::ResumeSnapshot snap = make_base_snap();
		rules::PendingScry scry;
		scry.player = 0;
		scry.cards = { basic_land_id };
		scry.source_card_id = card_id;
		scry.is_spell = true;
		snap.match_state->set_pending_choice(std::move(scry));
		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "f022_scry.json");
		game::validate_resume_snapshot(rt, pack);
		REQUIRE(rt.match_state->pending_scry() != nullptr);
		CHECK(rt.match_state->pending_scry()->source_card_id == card_id);
		CHECK(rt.match_state->pending_scry()->is_spell);
	}

	SUBCASE("PendingDiscard round-trips card source_card_id and is_spell")
	{
		game::ResumeSnapshot snap = make_base_snap();
		rules::PendingDiscard disc;
		disc.player = 1;
		disc.remaining = 1;
		disc.source_card_id = card_id;
		disc.is_spell = true;
		snap.match_state->set_pending_choice(std::move(disc));
		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "f022_discard.json");
		game::validate_resume_snapshot(rt, pack);
		REQUIRE(rt.match_state->pending_discard() != nullptr);
		CHECK(rt.match_state->pending_discard()->source_card_id == card_id);
		CHECK(rt.match_state->pending_discard()->is_spell);
	}

	SUBCASE("PendingSacrifice round-trips emblem source_card_id with is_spell=false")
	{
		std::string creature_id;
		for (const auto& c : pack.cards)
		{
			if (c.type == rules::CardType::creature)
			{
				creature_id = c.id;
				break;
			}
		}
		REQUIRE_FALSE(creature_id.empty());

		game::ResumeSnapshot snap = make_base_snap();
		rules::Permanent opp_creature;
		opp_creature.instance_id = 1;
		opp_creature.card_id = creature_id;
		opp_creature.controller = 1;
		snap.match_state->battlefield.push_back(std::move(opp_creature));
		snap.match_state->next_instance_id = 2;

		rules::PendingSacrifice sac;
		sac.player = 1;
		sac.remaining = 1;
		sac.after_source_permanent_id = 0;
		sac.source_card_id = "emblem_test_source";
		sac.is_spell = false;
		snap.match_state->set_pending_choice(std::move(sac));
		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "f022_sac.json");
		game::validate_resume_snapshot(rt, pack);
		REQUIRE(rt.match_state->pending_sacrifice() != nullptr);
		CHECK(rt.match_state->pending_sacrifice()->source_card_id == "emblem_test_source");
		CHECK_FALSE(rt.match_state->pending_sacrifice()->is_spell);
	}

	SUBCASE("PendingLandFetch round-trips card source_card_id and rejects unknown card")
	{
		const auto colors = rules::card_mana_colors(*world::find_card(pack, basic_land_id));
		REQUIRE_FALSE(colors.empty());
		game::ResumeSnapshot snap = make_base_snap();
		rules::PendingLandFetch fetch;
		fetch.player = 0;
		fetch.available_colors = { colors.front() };
		fetch.source_card_id = card_id;
		fetch.is_spell = false;
		snap.match_state->set_pending_choice(fetch);
		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "f022_fetch.json");
		game::validate_resume_snapshot(rt, pack);
		REQUIRE(rt.match_state->pending_land_fetch() != nullptr);
		CHECK(rt.match_state->pending_land_fetch()->source_card_id == card_id);
		CHECK_FALSE(rt.match_state->pending_land_fetch()->is_spell);

		fetch.source_card_id = "nonexistent_card_xyz";
		snap.match_state->set_pending_choice(fetch);
		const std::string bad_json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot bad_rt = game::parse_resume_snapshot(bad_json, "f022_bad.json");
		CHECK_THROWS_AS(game::validate_resume_snapshot(bad_rt, pack), std::runtime_error);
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
		const std::string oversized_arr =
			make_zero_array_json(game::codec::k_max_array_items + 1u);
		const std::array<std::string_view, 7> card_sub_arrays = {
			"modal_options",
			"saga_chapters",
			"activated_abilities",
			"static_buffs",
			"cost_modifiers",
			"static_rules",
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
					std::string(field_name) + "\":" + oversized_arr + "}]}" );
			expect_limit_error(dir, field_name);
		}
	}

	SUBCASE("top-level and nested pack JSON arrays reject count above k_max_array_items")
	{
		const std::string oversized_arr =
			make_zero_array_json(game::codec::k_max_array_items + 1u);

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
			dir.write_file(
				"clubs.json",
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
			dir.write_file(
				"rivals.json",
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

	auto has_error_diag = [](const std::vector<world::PackDiagnostic>& diags,
		std::string_view file,
		std::string_view substr) -> bool
	{
		for (const world::PackDiagnostic& diag : diags)
		{
			if (diag.severity == world::PackDiagnosticSeverity::error &&
				diag.file == file &&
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
			if (i > 0) slots_json.push_back(',');
			slots_json += R"({"rarity":"common","count":1})";
		}
		slots_json.push_back(']');
		over_slots_arr.write_file(
			"boosters.json",
			R"({"boosters":[{"id":"b1","name":"B1","price":100,"slots":)" + slots_json + "}]}");
		expect_load_error_contains(over_slots_arr, "exceeds limit");

		// Verify world::lint_pack independently rejects oversized boosters constructed in memory.
		TempPackDir base_dir("f0924_b_lint");
		write_base_v1_pack(base_dir);
		const world::PackData base_pack = game::load_pack_from_directory(base_dir.path().string());

		world::PackData p_slot = base_pack;
		p_slot.boosters[0].slots = { world::BoosterSlot{ rules::CardRarity::common, 65, {}, false, false } };
		CHECK(has_error_diag(world::lint_pack(p_slot), "boosters.json", "exceeds max"));

		world::PackData p_total = base_pack;
		p_total.boosters[0].slots = {
			world::BoosterSlot{ rules::CardRarity::common, 33, {}, false, false },
			world::BoosterSlot{ rules::CardRarity::common, 33, {}, false, false },
		};
		CHECK(has_error_diag(world::lint_pack(p_total), "boosters.json", "exceeds max"));

		world::PackData p_slots = base_pack;
		p_slots.boosters[0].slots.assign(
			33u, world::BoosterSlot{ rules::CardRarity::common, 1, {}, false, false });
		CHECK(has_error_diag(world::lint_pack(p_slots), "boosters.json", "(max 32)"));
	}

	SUBCASE("limited_cubes pack_count, pack_size, total draft cards, and sealed_pool_size caps")
	{
		auto write_cube_pack = [](const TempPackDir& dir,
			int pack_count,
			int pack_size,
			int sealed_pool_size)
		{
			write_base_v1_pack(dir);
			dir.write_file(
				"pack.json",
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
      "pack_count": )" + std::to_string(pack_count) + R"(,
      "pack_size": )" + std::to_string(pack_size) + R"(,
      "sealed_pool_size": )" + std::to_string(sealed_pool_size) + R"(,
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

		auto make_cube = [](int pack_count, int pack_size, int sealed_pool_size) -> world::LimitedCubeDef
		{
			world::LimitedCubeDef cube;
			cube.id = "cube_one";
			cube.name = "Cube One";
			cube.pack_count = pack_count;
			cube.pack_size = pack_size;
			cube.sealed_pool_size = sealed_pool_size;
			cube.card_ids = { "land_w", "unit_w" };
			return cube;
		};

		world::PackData p_count = base_pack;
		p_count.limited_cubes = { make_cube(25, 4, 10) };
		CHECK(has_error_diag(world::lint_pack(p_count), "pack.json", "pack_count"));

		world::PackData p_size = base_pack;
		p_size.limited_cubes = { make_cube(3, 65, 10) };
		CHECK(has_error_diag(world::lint_pack(p_size), "pack.json", "pack_size"));

		world::PackData p_total = base_pack;
		p_total.limited_cubes = { make_cube(16, 33, 10) };
		CHECK(has_error_diag(world::lint_pack(p_total), "pack.json", "total draft cards"));

		world::PackData p_sealed = base_pack;
		p_sealed.limited_cubes = { make_cube(3, 4, 513) };
		CHECK(has_error_diag(world::lint_pack(p_sealed), "pack.json", "sealed_pool_size"));
	}

	SUBCASE("puzzle zone arrays reject more than 256 cards")
	{
		std::string cards_257 = "[";
		for (int i = 0; i < 257; ++i)
		{
			if (i > 0) cards_257.push_back(',');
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

TEST_CASE("F0929 resume_io v4 round-trips is_title_defense and validates campaign-only invariant")
{
	TempPackDir dir("f0929_title_defense");
	write_base_v2_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());

	auto make_td_snap = [&](std::string_view pack_id, bool title_defense, game::DuelResumeKind kind)
		-> game::ResumeSnapshot
	{
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = std::string(pack_id);
		game::DuelResumeContext ctx;
		ctx.kind = kind;
		ctx.club_id = pack.clubs[1].id;
		ctx.npc = pack.clubs[1].npcs[0];
		ctx.rematch_mode = true;
		ctx.is_title_defense = title_defense;
		ctx.player_deck_cards = { "land_w", "unit_common" };
		ctx.opp_deck_cards = { "land_w", "unit_common" };
		snap.duel_context = std::move(ctx);
		return snap;
	};

	SUBCASE("round-trips is_title_defense true and omits false by default")
	{
		const game::ResumeSnapshot td_snap =
			make_td_snap(pack.id, true, game::DuelResumeKind::campaign);
		const std::string td_json = game::serialize_resume_snapshot(td_snap);
		CHECK(td_json.find("\"is_title_defense\":true") != std::string::npos);

		const game::ResumeSnapshot td_rt = game::parse_resume_snapshot(td_json, "td_v4.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(td_rt, pack));
		REQUIRE(td_rt.duel_context.has_value());
		CHECK(td_rt.duel_context->is_title_defense);

		// False is omitted in v4 output and omitted input defaults to false.
		const game::ResumeSnapshot normal_snap =
			make_td_snap(pack.id, false, game::DuelResumeKind::campaign);
		const std::string normal_json = game::serialize_resume_snapshot(normal_snap);
		CHECK(normal_json.find("is_title_defense") == std::string::npos);
		const game::ResumeSnapshot normal_rt = game::parse_resume_snapshot(normal_json, "norm_v4.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(normal_rt, pack));
		REQUIRE(normal_rt.duel_context.has_value());
		CHECK_FALSE(normal_rt.duel_context->is_title_defense);

		// v3 rejects is_title_defense because it was added in schema_version 4.
		std::string v3_json = td_json;
		const std::size_t ver_pos = v3_json.find("\"schema_version\":4");
		REQUIRE(ver_pos != std::string::npos);
		v3_json.replace(ver_pos, std::string("\"schema_version\":4").size(), "\"schema_version\":3");
		try
		{
			(void)game::parse_resume_snapshot(v3_json, "td_v3.json");
			FAIL("Expected std::runtime_error for is_title_defense in schema_version 3");
		}
		catch (const std::runtime_error& err)
		{
			const std::string msg = err.what();
			CAPTURE(msg);
			CHECK(msg.find("is_title_defense") != std::string::npos);
		}
	}

	SUBCASE("rejects is_title_defense true for non-campaign resume kinds")
	{
		for (const game::DuelResumeKind bad_kind :
			{ game::DuelResumeKind::tournament, game::DuelResumeKind::limited })
		{
			CAPTURE(game::to_string(bad_kind));
			const game::ResumeSnapshot bad_snap = make_td_snap(pack.id, true, bad_kind);
			try
			{
				game::validate_resume_snapshot(bad_snap, pack);
				FAIL("Expected std::runtime_error for non-campaign is_title_defense");
			}
			catch (const std::runtime_error& err)
			{
				const std::string msg = err.what();
				CHECK(msg.find("is_title_defense") != std::string::npos);
			}
		}
	}

	SUBCASE("save_resume_snapshot and load_resume_snapshot preserve is_title_defense")
	{
		const std::string temp_id = make_unique_test_pack_id("f0929");
		ScopedResumeSnapshotCleanup res_cleanup(temp_id);
		world::PackData temp_pack = pack;
		temp_pack.id = temp_id;

		const game::ResumeSnapshot td_snap =
			make_td_snap(temp_id, true, game::DuelResumeKind::campaign);
		game::save_resume_snapshot(td_snap);

		std::string err;
		const std::optional<game::ResumeSnapshot> loaded =
			game::load_resume_snapshot(temp_pack, &err);
		CHECK(err.empty());
		REQUIRE(loaded.has_value());
		REQUIRE(loaded->duel_context.has_value());
		CHECK(loaded->duel_context->is_title_defense);
	}
}

TEST_CASE("F0261 resume_io caps command_log size and count and stays under max_resume_json_bytes")
{
	TempPackDir dir("f0261_cmd_log");
	write_base_v2_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());

	auto make_base_snap = [&](std::string_view pack_id) -> game::ResumeSnapshot
	{
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = std::string(pack_id);
		rules::MatchState m;
		m.turn_number = 1;
		m.phase = rules::Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].library = { "land_w" };
		m.players[1].library = { "land_w" };
		snap.match_state = std::move(m);
		return snap;
	};

	SUBCASE("compact output keeps trailing 512 command_log entries")
	{
		game::ResumeSnapshot snap = make_base_snap(pack.id);
		for (std::uint64_t seq = 1; seq <= 600u; ++seq)
		{
			rules::MatchCommand cmd;
			cmd.command_seq = seq;
			snap.match_state->command_log.push_back(std::move(cmd));
		}
		snap.match_state->next_command_seq = 601u;

		const std::string json = game::serialize_resume_snapshot(snap);
		CHECK(json.find('\n') == std::string::npos);
		CHECK(json.size() < game::max_resume_json_bytes);

		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "cmd_512.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
		REQUIRE(rt.match_state.has_value());
		REQUIRE(rt.match_state->command_log.size() == 512u);
		CHECK(rt.match_state->command_log.front().command_seq == 89u);
		CHECK(rt.match_state->command_log.back().command_seq == 600u);
	}

	SUBCASE("byte-budget cap trims verbose command_log below 256 KiB and 1 MiB")
	{
		game::ResumeSnapshot snap = make_base_snap(pack.id);
		for (std::uint64_t seq = 1; seq <= 150u; ++seq)
		{
			rules::MatchCommand cmd;
			cmd.command_seq = seq;
			cmd.attacker_ids.assign(64u, 1);
			cmd.ordered_blocker_ids.assign(32u, 2);
			snap.match_state->command_log.push_back(std::move(cmd));
		}
		snap.match_state->next_command_seq = 151u;

		const std::string json = game::serialize_resume_snapshot(snap);
		CHECK(json.size() < game::max_resume_json_bytes);

		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "cmd_budget.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
		REQUIRE(rt.match_state.has_value());
		CHECK_FALSE(rt.match_state->command_log.empty());
		CHECK(rt.match_state->command_log.size() < 150u);
		CHECK(rt.match_state->command_log.back().command_seq == 150u);
	}

	SUBCASE("parse_resume_snapshot rejects command_log above k_max_command_log_items")
	{
		game::ResumeSnapshot snap = make_base_snap(pack.id);
		rules::MatchCommand seed_cmd;
		seed_cmd.command_seq = 1u;
		snap.match_state->command_log.push_back(seed_cmd);
		std::string json = game::serialize_resume_snapshot(snap);

		const std::string needle = R"("command_log":[{"command_seq":1}])";
		const std::size_t pos = json.find(needle);
		REQUIRE(pos != std::string::npos);

		const std::size_t count = game::codec::k_max_command_log_items + 1u;
		std::string oversized_log = "\"command_log\":[";
		oversized_log.reserve(count * 3u + 16u);
		for (std::size_t i = 0; i < count; ++i)
		{
			if (i > 0) oversized_log.push_back(',');
			oversized_log += "{}";
		}
		oversized_log.push_back(']');
		json.replace(pos, needle.size(), oversized_log);
		REQUIRE(json.size() < game::max_resume_json_bytes);

		try
		{
			(void)game::parse_resume_snapshot(json, "cmd_over_4096.json");
			FAIL("Expected std::runtime_error for command_log > k_max_command_log_items");
		}
		catch (const std::runtime_error& err)
		{
			const std::string msg = err.what();
			CHECK(msg.find("command_log") != std::string::npos);
			CHECK(msg.find("exceeds limit") != std::string::npos);
		}
	}

	SUBCASE("save_resume_snapshot clears command_log above 4096 entries and reloads cleanly")
	{
		const std::string temp_id = make_unique_test_pack_id("f0261");
		ScopedResumeSnapshotCleanup res_cleanup(temp_id);
		world::PackData temp_pack = pack;
		temp_pack.id = temp_id;

		game::ResumeSnapshot snap = make_base_snap(temp_id);
		const std::size_t over_count = game::codec::k_max_command_log_items + 32u;
		snap.match_state->command_log.reserve(over_count);
		for (std::size_t i = 0; i < over_count; ++i)
		{
			rules::MatchCommand cmd;
			cmd.command_seq = static_cast<std::uint64_t>(i + 1u);
			snap.match_state->command_log.push_back(std::move(cmd));
		}
		snap.match_state->next_command_seq = static_cast<std::uint64_t>(over_count + 1u);

		CHECK_NOTHROW(game::save_resume_snapshot(snap));
		std::string err;
		const std::optional<game::ResumeSnapshot> loaded =
			game::load_resume_snapshot(temp_pack, &err);
		CHECK(err.empty());
		REQUIRE(loaded.has_value());
		REQUIRE(loaded->match_state.has_value());
		CHECK(loaded->match_state->command_log.empty());
	}
}

TEST_CASE("F0262 validate_match_state allows detached Equipment overflow above max_support_slots")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string c_plains = "demo_plains";
	const std::string c_support = "demo_radiant_anthem";
	const std::string c_equip = "demo_iron_blade";
	const std::string c_creature = "demo_ward_guard";
	const rules::CardDef* support_def = world::find_card(pack, c_support);
	const rules::CardDef* equip_def = world::find_card(pack, c_equip);
	REQUIRE(support_def != nullptr);
	REQUIRE(equip_def != nullptr);
	REQUIRE(support_def->type == rules::CardType::enchantment);
	REQUIRE_FALSE(support_def->is_aura);
	REQUIRE(equip_def->type == rules::CardType::artifact);
	REQUIRE(equip_def->is_equipment);
	REQUIRE(world::find_card(pack, c_plains) != nullptr);
	REQUIRE(world::find_card(pack, c_creature) != nullptr);

	auto make_snap = [&]() -> game::ResumeSnapshot
	{
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = pack.id;
		rules::MatchState m;
		m.turn_number = 3;
		m.phase = rules::Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.config.max_creature_slots = 4;
		m.config.max_support_slots = 4;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].library = { c_plains };
		m.players[1].library = { c_plains };
		snap.match_state = std::move(m);
		return snap;
	};

	auto add_perm = [](rules::MatchState& m,
		int id,
		const std::string& card_id,
		int controller,
		bool is_token = false,
		int attached_to = 0)
	{
		rules::Permanent p;
		p.instance_id = id;
		p.card_id = card_id;
		p.controller = controller;
		p.is_token = is_token;
		p.attached_to = attached_to;
		m.battlefield.push_back(std::move(p));
		if (m.next_instance_id <= id)
		{
			m.next_instance_id = id + 1;
		}
	};

	SUBCASE("four non-equipment supports plus detached Equipment round-trips cleanly")
	{
		game::ResumeSnapshot snap = make_snap();
		for (int id = 1; id <= 4; ++id)
		{
			add_perm(*snap.match_state, id, c_support, 0);
		}
		add_perm(*snap.match_state, 5, c_equip, 0, false, 0);

		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "f0262_detached.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
	}

	SUBCASE("duplicate unattached support tokens deduplicate to one slot alongside detached Equipment")
	{
		game::ResumeSnapshot snap = make_snap();
		for (int id = 1; id <= 3; ++id)
		{
			add_perm(*snap.match_state, id, c_support, 0);
		}
		add_perm(*snap.match_state, 4, c_support, 0, true);
		add_perm(*snap.match_state, 5, c_support, 0, true);
		add_perm(*snap.match_state, 6, c_equip, 0, false, 0);

		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "f0262_tokens.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
	}

	SUBCASE("five non-equipment unattached supports are still rejected")
	{
		game::ResumeSnapshot snap = make_snap();
		for (int id = 1; id <= 5; ++id)
		{
			add_perm(*snap.match_state, id, c_support, 0);
		}
		try
		{
			game::validate_resume_snapshot(snap, pack);
			FAIL("Expected std::runtime_error for non-equipment support overflow");
		}
		catch (const std::runtime_error& err)
		{
			const std::string msg = err.what();
			CHECK(msg.find("support slots") != std::string::npos);
		}

		// Attaching an Equipment does not excuse exceeding max_support_slots with non-equipment supports.
		add_perm(*snap.match_state, 6, c_creature, 0);
		add_perm(*snap.match_state, 7, c_equip, 0, false, 6);
		CHECK_THROWS_AS(game::validate_resume_snapshot(snap, pack), std::runtime_error);
	}
}

TEST_CASE("F0253 save_resume_snapshot enforces size limit and protects .bak on failure, corrupt primary, and pack_id mismatch")
{
	TempPackDir dir("f0253_resume_bak");
	write_base_v2_pack(dir);
	const world::PackData base_pack = game::load_pack_from_directory(dir.path().string());

	const std::string temp_id = make_unique_test_pack_id("f0253");
	ScopedResumeSnapshotCleanup res_cleanup(temp_id);
	world::PackData temp_pack = base_pack;
	temp_pack.id = temp_id;

	const std::filesystem::path primary_path = labrador::path_from_utf8(res_cleanup.primary_path());
	const std::filesystem::path bak_path = labrador::path_from_utf8(res_cleanup.primary_path() + ".bak");
	const std::filesystem::path corrupt_path = labrador::path_from_utf8(res_cleanup.primary_path() + ".corrupt");

	auto read_file_bytes = [](const std::filesystem::path& path) -> std::string
	{
		std::ifstream in(path, std::ios::binary);
		REQUIRE(in.is_open());
		return std::string(
			std::istreambuf_iterator<char>(in),
			std::istreambuf_iterator<char>());
	};

	auto write_file_bytes = [](const std::filesystem::path& path, std::string_view content)
	{
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		REQUIRE(out.is_open());
		out << content;
		REQUIRE(out.good());
	};

	auto make_snap = [&](std::string_view pack_id, int turn) -> game::ResumeSnapshot
	{
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = std::string(pack_id);
		game::DuelResumeContext ctx;
		ctx.kind = game::DuelResumeKind::campaign;
		ctx.club_id = base_pack.clubs[0].id;
		ctx.npc = base_pack.clubs[0].npcs[0];
		ctx.player_deck_cards = { "land_w", "unit_common" };
		ctx.opp_deck_cards = { "land_w", "unit_common" };
		snap.duel_context = std::move(ctx);
		rules::MatchState m;
		m.turn_number = turn;
		m.phase = rules::Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].library = { "land_w" };
		m.players[1].library = { "land_w" };
		snap.match_state = std::move(m);
		return snap;
	};

	game::save_resume_snapshot(make_snap(temp_id, 1));
	game::save_resume_snapshot(make_snap(temp_id, 2));
	const std::string primary_v2_bytes = read_file_bytes(primary_path);
	const std::string bak_v1_bytes = read_file_bytes(bak_path);
	REQUIRE(game::parse_resume_snapshot(primary_v2_bytes).match_state->turn_number == 2);
	REQUIRE(game::parse_resume_snapshot(bak_v1_bytes).match_state->turn_number == 1);

	SUBCASE("oversized snapshot throws before rotating backup or overwriting primary")
	{
		game::ResumeSnapshot oversized = make_snap(temp_id, 99);
		oversized.duel_context->player_deck_name.assign(game::max_resume_json_bytes + 64u, 'x');
		try
		{
			game::save_resume_snapshot(oversized);
			FAIL("Expected std::runtime_error for oversized resume snapshot");
		}
		catch (const std::runtime_error& err)
		{
			const std::string msg = err.what();
			CHECK(msg.find("exceeds limit") != std::string::npos);
		}
		CHECK(read_file_bytes(primary_path) == primary_v2_bytes);
		CHECK(read_file_bytes(bak_path) == bak_v1_bytes);
		CHECK_FALSE(std::filesystem::exists(corrupt_path));
	}

	SUBCASE("command_log is trimmed when combined serialized snapshot exceeds max_resume_json_bytes")
	{
		game::ResumeSnapshot near_limit = make_snap(temp_id, 5);
		near_limit.duel_context->player_deck_name.assign(game::max_resume_json_bytes - 8000u, 'p');
		REQUIRE(game::serialize_resume_snapshot(near_limit).size() < game::max_resume_json_bytes);

		for (std::uint64_t seq = 1; seq <= 120u; ++seq)
		{
			rules::MatchCommand cmd;
			cmd.command_seq = seq;
			cmd.attacker_ids.assign(64u, 100000);
			near_limit.match_state->command_log.push_back(std::move(cmd));
		}
		near_limit.match_state->next_command_seq = 121u;
		REQUIRE(game::serialize_resume_snapshot(near_limit).size() > game::max_resume_json_bytes);

		CHECK_NOTHROW(game::save_resume_snapshot(near_limit));
		std::string err;
		const std::optional<game::ResumeSnapshot> loaded =
			game::load_resume_snapshot(temp_pack, &err);
		CHECK(err.empty());
		REQUIRE(loaded.has_value());
		REQUIRE(loaded->match_state.has_value());
		CHECK(loaded->match_state->turn_number == 5);
		CHECK(loaded->match_state->command_log.empty());
	}

	SUBCASE("corrupt primary and pack_id-mismatched primary are quarantined without clobbering .bak")
	{
		const std::string corrupt_bytes = "{ broken resume json";
		write_file_bytes(primary_path, corrupt_bytes);
		game::save_resume_snapshot(make_snap(temp_id, 3));

		CHECK(std::filesystem::exists(corrupt_path));
		CHECK(read_file_bytes(corrupt_path) == corrupt_bytes);
		CHECK(read_file_bytes(bak_path) == bak_v1_bytes);
		CHECK(game::parse_resume_snapshot(read_file_bytes(primary_path)).match_state->turn_number == 3);

		std::error_code ec;
		std::filesystem::remove(corrupt_path, ec);

		const std::string wrong_pack_bytes =
			game::serialize_resume_snapshot(make_snap("other_pack_id", 7));
		write_file_bytes(primary_path, wrong_pack_bytes);
		game::save_resume_snapshot(make_snap(temp_id, 4));

		CHECK(std::filesystem::exists(corrupt_path));
		CHECK(read_file_bytes(corrupt_path) == wrong_pack_bytes);
		CHECK(read_file_bytes(bak_path) == bak_v1_bytes);
		CHECK(game::parse_resume_snapshot(read_file_bytes(primary_path)).match_state->turn_number == 4);
	}

	SUBCASE("parse_resume_snapshot rejects nesting depth above max_resume_json_nesting_depth")
	{
		const std::size_t depth = game::max_resume_json_nesting_depth + 1u;
		const std::string deep_json = std::string(depth, '[') + std::string(depth, ']');
		try
		{
			(void)game::parse_resume_snapshot(deep_json, "deep.json");
			FAIL("Expected std::runtime_error for excessive JSON nesting depth");
		}
		catch (const std::runtime_error& err)
		{
			const std::string msg = err.what();
			CHECK(msg.find("nesting depth") != std::string::npos);
		}
	}
}

TEST_CASE("F0235 save_io v9 optional daily_paid and weekly_paid round-trip and backward compatibility")
{
	TempPackDir dir("f0235_paid_rounds");
	write_base_v1_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());

	SUBCASE("older v9 omitting optional paid fields defaults to zero and serializer omits defaults")
	{
		world::CampaignSave base;
		base.schema_version = world::current_save_schema_version;
		base.pack_id = pack.id;
		base.selected_deck_id = "starter_one";

		const std::string json = game::serialize_campaign_save(base);
		CHECK(json.find("\"daily_paid_seed\"") == std::string::npos);
		CHECK(json.find("\"daily_paid_rounds_mask\"") == std::string::npos);
		CHECK(json.find("\"weekly_paid_seed\"") == std::string::npos);
		CHECK(json.find("\"weekly_paid_rounds_mask\"") == std::string::npos);

		world::CampaignSave rt = game::parse_campaign_save(json, "f0235_v9_omitted.json");
		CHECK(rt.schema_version == world::current_save_schema_version);
		CHECK(rt.daily_paid_seed == 0);
		CHECK(rt.daily_paid_rounds_mask == 0);
		CHECK(rt.weekly_paid_seed == 0);
		CHECK(rt.weekly_paid_rounds_mask == 0);
		world::sanitize_save(rt, pack);
		CHECK(rt.daily_paid_seed == 0);
		CHECK(rt.daily_paid_rounds_mask == 0);
		CHECK(rt.weekly_paid_seed == 0);
		CHECK(rt.weekly_paid_rounds_mask == 0);
	}

	SUBCASE("v8 migrates to v9 with zeroed paid fields and rejects v9 paid keys")
	{
		const std::string v8_json = R"({
  "schema_version": 8,
  "pack_id": "synth_v1",
  "selected_deck_id": "starter_one",
  "currency": 100,
  "wins": 1,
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
  "display_filter": "lcd",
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
  "bounty_rotation_seed": 0,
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
  "purchased_shop_deals": [],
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
		world::CampaignSave v8 = game::parse_campaign_save(v8_json, "f0235_v8.json");
		world::sanitize_save(v8, pack);
		CHECK(v8.schema_version == world::current_save_schema_version);
		CHECK(v8.daily_paid_seed == 0);
		CHECK(v8.daily_paid_rounds_mask == 0);
		CHECK(v8.weekly_paid_seed == 0);
		CHECK(v8.weekly_paid_rounds_mask == 0);

		const std::array<const char*, 4> v9_paid_keys = {
			"\"daily_paid_seed\": 1",
			"\"daily_paid_rounds_mask\": 1",
			"\"weekly_paid_seed\": 1",
			"\"weekly_paid_rounds_mask\": 1"
		};
		for (const char* injected_kv : v9_paid_keys)
		{
			std::string bad_v8 = v8_json;
			const std::size_t end_pos = bad_v8.rfind('}');
			REQUIRE(end_pos != std::string::npos);
			bad_v8.insert(end_pos, std::string(", ") + injected_kv);
			CHECK_THROWS_AS(game::parse_campaign_save(bad_v8, "f0235_bad_v8.json"), std::runtime_error);
		}
	}

	SUBCASE("full round-trip with uint64 seeds above INT64_MAX and sanitize_save mask clamping")
	{
		world::CampaignSave save;
		save.schema_version = world::current_save_schema_version;
		save.pack_id = pack.id;
		save.selected_deck_id = "starter_one";
		save.daily_paid_seed = 0xD100000000000001ULL;
		save.daily_paid_rounds_mask = 0x5u;
		save.weekly_paid_seed = 0xE200000000000002ULL;
		save.weekly_paid_rounds_mask = 0x7u;

		const std::string json = game::serialize_campaign_save(save);
		CHECK(json.find("\"daily_paid_seed\"") != std::string::npos);
		CHECK(json.find("\"daily_paid_rounds_mask\"") != std::string::npos);
		CHECK(json.find("\"weekly_paid_seed\"") != std::string::npos);
		CHECK(json.find("\"weekly_paid_rounds_mask\"") != std::string::npos);

		world::CampaignSave rt = game::parse_campaign_save(json, "f0235_v9_full.json");
		CHECK(rt.daily_paid_seed == 0xD100000000000001ULL);
		CHECK(rt.daily_paid_rounds_mask == 0x5u);
		CHECK(rt.weekly_paid_seed == 0xE200000000000002ULL);
		CHECK(rt.weekly_paid_rounds_mask == 0x7u);
		world::sanitize_save(rt, pack);
		CHECK(rt.daily_paid_seed == 0xD100000000000001ULL);
		CHECK(rt.daily_paid_rounds_mask == 0x5u);
		CHECK(rt.weekly_paid_seed == 0xE200000000000002ULL);
		CHECK(rt.weekly_paid_rounds_mask == 0x7u);

		// sanitize_save masks bits above 0x7 and clears orphan masks when seed is 0.
		world::CampaignSave clamped = rt;
		clamped.daily_paid_rounds_mask = 0xFFu;
		clamped.weekly_paid_seed = 0;
		clamped.weekly_paid_rounds_mask = 0x5u;
		world::sanitize_save(clamped, pack);
		CHECK(clamped.daily_paid_rounds_mask == 0x7u);
		CHECK(clamped.weekly_paid_seed == 0);
		CHECK(clamped.weekly_paid_rounds_mask == 0);
	}
}

TEST_CASE("F0044 F0046 F0125 F0126 resume_io v4 optional deferred spell, source_keywords, and emblem metadata")
{
	TempPackDir dir("f0044_f0046_f0125_f0126_resume");
	write_base_v2_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());

	auto make_base_snap = [&]() -> game::ResumeSnapshot
	{
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = pack.id;
		game::DuelResumeContext ctx;
		ctx.kind = game::DuelResumeKind::campaign;
		ctx.club_id = pack.clubs.front().id;
		ctx.npc = pack.clubs.front().npcs.front();
		ctx.player_deck_cards = { "land_w", "unit_common" };
		ctx.opp_deck_cards = { "land_w", "unit_uncommon" };
		snap.duel_context = std::move(ctx);

		rules::MatchState m;
		m.turn_number = 2;
		m.phase = rules::Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].library = { "land_w" };
		m.players[1].library = { "land_w" };
		m.players[0].hand = { "land_w", "spell_rare" };
		m.players[1].hand = { "land_w" };
		rules::EmblemDef emb;
		emb.id = "emblem_test_source";
		emb.label = "Test Emblem";
		m.config.overrides.sides[0].emblems.push_back(emb);

		rules::Permanent opp_creature;
		opp_creature.instance_id = 1;
		opp_creature.card_id = "unit_uncommon";
		opp_creature.controller = 1;
		m.battlefield.push_back(std::move(opp_creature));
		m.next_instance_id = 2;
		m.next_stack_id = 1;
		snap.match_state = std::move(m);
		return snap;
	};

	auto replace_first = [](std::string& text, std::string_view from, std::string_view to)
	{
		const std::size_t pos = text.find(from);
		REQUIRE(pos != std::string::npos);
		text.replace(pos, from.size(), to);
	};

	SUBCASE("older v4 and v3 omit optional fields, default cleanly, and v3 rejects v4-only keys")
	{
		game::ResumeSnapshot snap = make_base_snap();

		rules::StackItem item;
		item.stack_id = 1;
		item.card_id = "unit_uncommon";
		item.controller = 1;
		item.kind = rules::StackItemKind::triggered_ability;
		item.source_permanent_id = 1;
		snap.match_state->stack.push_back(item);
		snap.match_state->next_stack_id = 2;

		rules::PendingTrigger trig;
		trig.controller = 1;
		trig.source_card_id = "unit_uncommon";
		trig.source_permanent_id = 1;
		trig.event = rules::TriggerEvent::when_dies;
		trig.effect.kind = rules::EffectKind::deal_damage;
		trig.effect.amount = 1;
		snap.match_state->pending_triggers.push_back(trig);

		rules::PendingScry scry;
		scry.player = 0;
		scry.cards = { "land_w" };
		scry.source_card_id = "spell_rare";
		scry.is_spell = true;
		snap.match_state->set_pending_choice(scry);

		const std::string json_v4 = game::serialize_resume_snapshot(snap);
		CHECK(json_v4.find("\"source_keywords\"") == std::string::npos);
		CHECK(json_v4.find("\"is_emblem_source\"") == std::string::npos);
		CHECK(json_v4.find("\"source_label\"") == std::string::npos);
		CHECK(json_v4.find("\"defer_spell_move\"") == std::string::npos);
		CHECK(json_v4.find("\"deferred_spell_card_id\"") == std::string::npos);
		CHECK(json_v4.find("\"deferred_spell_controller\"") == std::string::npos);
		CHECK(json_v4.find("\"deferred_spell_from_flashback\"") == std::string::npos);

		const game::ResumeSnapshot rt_v4 = game::parse_resume_snapshot(json_v4, "v4_defaults.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt_v4, pack));
		REQUIRE(rt_v4.match_state.has_value());
		REQUIRE(rt_v4.match_state->stack.size() == 1);
		CHECK(rt_v4.match_state->stack[0].source_keywords.bits == 0);
		CHECK_FALSE(rt_v4.match_state->stack[0].is_emblem_source);
		CHECK(rt_v4.match_state->stack[0].source_label.empty());
		REQUIRE(rt_v4.match_state->pending_triggers.size() == 1);
		CHECK(rt_v4.match_state->pending_triggers[0].source_keywords.bits == 0);
		CHECK_FALSE(rt_v4.match_state->pending_triggers[0].is_emblem_source);
		CHECK(rt_v4.match_state->pending_triggers[0].source_label.empty());
		REQUIRE(rt_v4.match_state->pending_scry() != nullptr);
		CHECK(rt_v4.match_state->pending_scry()->source_keywords.bits == 0);
		CHECK_FALSE(rt_v4.match_state->pending_scry()->defer_spell_move);
		CHECK(rt_v4.match_state->pending_scry()->deferred_spell_card_id.empty());
		CHECK(rt_v4.match_state->pending_scry()->deferred_spell_controller == 0);
		CHECK_FALSE(rt_v4.match_state->pending_scry()->deferred_spell_from_flashback);

		game::ResumeSnapshot v3_snap = snap;
		v3_snap.match_state->config.overrides = {};
		std::string json_v3 = game::serialize_resume_snapshot(v3_snap);
		replace_first(json_v3, "\"schema_version\":4", "\"schema_version\":3");
		replace_first(json_v3, ",\"record_log\":true", "");
		const game::ResumeSnapshot rt_v3 = game::parse_resume_snapshot(json_v3, "v3_defaults.json");
		CHECK(rt_v3.schema_version == game::current_resume_schema_version);
		CHECK_NOTHROW(game::validate_resume_snapshot(rt_v3, pack));
		REQUIRE(rt_v3.match_state->stack.size() == 1);
		CHECK(rt_v3.match_state->stack[0].source_keywords.bits == 0);
		CHECK_FALSE(rt_v3.match_state->stack[0].is_emblem_source);
		CHECK(rt_v3.match_state->stack[0].source_label.empty());
		REQUIRE(rt_v3.match_state->pending_scry() != nullptr);
		CHECK_FALSE(rt_v3.match_state->pending_scry()->defer_spell_move);

		// v3 rejects v4-only keys on StackItem, PendingTrigger, and PendingScry.
		std::string bad_stack = json_v3;
		replace_first(bad_stack, "\"stack_id\":1", "\"stack_id\":1,\"is_emblem_source\":false");
		CHECK_THROWS_AS(game::parse_resume_snapshot(bad_stack, "v3_stack_emblem.json"), std::runtime_error);

		std::string bad_trig = json_v3;
		replace_first(bad_trig, "\"source_card_id\":\"unit_uncommon\"", "\"source_card_id\":\"unit_uncommon\",\"source_label\":\"X\"");
		CHECK_THROWS_AS(game::parse_resume_snapshot(bad_trig, "v3_trig_label.json"), std::runtime_error);

		std::string bad_scry_kw = json_v3;
		replace_first(bad_scry_kw, "\"player\":0,\"cards\"", "\"player\":0,\"source_keywords\":[\"lifelink\"],\"cards\"");
		CHECK_THROWS_AS(game::parse_resume_snapshot(bad_scry_kw, "v3_scry_kw.json"), std::runtime_error);

		std::string bad_scry_defer = json_v3;
		replace_first(bad_scry_defer, "\"player\":0,\"cards\"", "\"player\":0,\"defer_spell_move\":true,\"cards\"");
		CHECK_THROWS_AS(game::parse_resume_snapshot(bad_scry_defer, "v3_scry_defer.json"), std::runtime_error);
	}

	SUBCASE("StackItem and PendingTrigger round-trip source_keywords, is_emblem_source, source_label, and validate emblem invariants")
	{
		rules::KeywordFlags kw_both;
		kw_both.add(rules::Keyword::lifelink);
		kw_both.add(rules::Keyword::deathtouch);

		rules::KeywordFlags kw_life;
		kw_life.add(rules::Keyword::lifelink);

		rules::KeywordFlags kw_death;
		kw_death.add(rules::Keyword::deathtouch);

		game::ResumeSnapshot snap = make_base_snap();

		rules::StackItem perm_item;
		perm_item.stack_id = 1;
		perm_item.card_id = "unit_uncommon";
		perm_item.controller = 1;
		perm_item.kind = rules::StackItemKind::triggered_ability;
		perm_item.source_permanent_id = 1;
		perm_item.source_keywords = kw_both;
		perm_item.source_label = "Scout Echo";
		snap.match_state->stack.push_back(perm_item);

		rules::StackItem emb_item;
		emb_item.stack_id = 2;
		emb_item.card_id = "emblem_test_source";
		emb_item.controller = 0;
		emb_item.kind = rules::StackItemKind::triggered_ability;
		emb_item.source_permanent_id = 0;
		emb_item.is_emblem_source = true;
		emb_item.source_label = "Test Emblem";
		emb_item.source_keywords = kw_life;
		snap.match_state->stack.push_back(emb_item);
		snap.match_state->next_stack_id = 3;

		rules::PendingTrigger perm_trig;
		perm_trig.controller = 1;
		perm_trig.source_card_id = "unit_uncommon";
		perm_trig.source_permanent_id = 1;
		perm_trig.event = rules::TriggerEvent::when_dies;
		perm_trig.effect.kind = rules::EffectKind::deal_damage;
		perm_trig.effect.amount = 1;
		perm_trig.source_keywords = kw_death;
		perm_trig.source_label = "Scout LKI";
		snap.match_state->pending_triggers.push_back(perm_trig);

		rules::PendingTrigger emb_trig;
		emb_trig.controller = 0;
		emb_trig.source_card_id = "emblem_test_source";
		emb_trig.source_permanent_id = 0;
		emb_trig.event = rules::TriggerEvent::at_upkeep;
		emb_trig.effect.kind = rules::EffectKind::gain_life;
		emb_trig.effect.amount = 1;
		emb_trig.is_emblem_source = true;
		emb_trig.source_label = "Test Emblem";
		emb_trig.source_keywords = kw_both;
		snap.match_state->pending_triggers.push_back(emb_trig);

		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "v4_stack_trigger_meta.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
		REQUIRE(rt.match_state.has_value());
		REQUIRE(rt.match_state->stack.size() == 2);
		CHECK(rt.match_state->stack[0].source_keywords.bits == kw_both.bits);
		CHECK_FALSE(rt.match_state->stack[0].is_emblem_source);
		CHECK(rt.match_state->stack[0].source_label == "Scout Echo");
		CHECK(rt.match_state->stack[1].source_keywords.bits == kw_life.bits);
		CHECK(rt.match_state->stack[1].is_emblem_source);
		CHECK(rt.match_state->stack[1].source_label == "Test Emblem");

		REQUIRE(rt.match_state->pending_triggers.size() == 2);
		CHECK(rt.match_state->pending_triggers[0].source_keywords.bits == kw_death.bits);
		CHECK_FALSE(rt.match_state->pending_triggers[0].is_emblem_source);
		CHECK(rt.match_state->pending_triggers[0].source_label == "Scout LKI");
		CHECK(rt.match_state->pending_triggers[1].source_keywords.bits == kw_both.bits);
		CHECK(rt.match_state->pending_triggers[1].is_emblem_source);
		CHECK(rt.match_state->pending_triggers[1].source_label == "Test Emblem");

		auto expect_invalid = [&](auto mutator)
		{
			game::ResumeSnapshot copy = rt;
			mutator(copy);
			CHECK_THROWS_AS(game::validate_resume_snapshot(copy, pack), std::runtime_error);
		};
		expect_invalid([](game::ResumeSnapshot& s) {
			s.match_state->stack[1].kind = rules::StackItemKind::spell;
		});
		expect_invalid([](game::ResumeSnapshot& s) {
			s.match_state->stack[1].source_permanent_id = 1;
		});
		expect_invalid([](game::ResumeSnapshot& s) {
			s.match_state->stack[1].card_id = "missing_emblem";
		});
		expect_invalid([](game::ResumeSnapshot& s) {
			s.match_state->pending_triggers[1].source_permanent_id = 1;
		});
		expect_invalid([](game::ResumeSnapshot& s) {
			s.match_state->pending_triggers[1].source_card_id = "missing_emblem";
		});
	}

	SUBCASE("all 4 pending choices round-trip source_keywords and deferred spell move and validate invariants")
	{
		rules::KeywordFlags kw_both;
		kw_both.add(rules::Keyword::lifelink);
		kw_both.add(rules::Keyword::deathtouch);

		auto check_deferred_round_trip = [&](auto make_choice, auto get_choice)
		{
			game::ResumeSnapshot snap = make_base_snap();
			auto choice = make_choice();
			choice.source_keywords = kw_both;
			choice.defer_spell_move = true;
			choice.deferred_spell_card_id = "spell_rare";
			choice.deferred_spell_controller = 1;
			choice.deferred_spell_from_flashback = true;
			snap.match_state->set_pending_choice(choice);

			const std::string json = game::serialize_resume_snapshot(snap);
			const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "v4_deferred.json");
			CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
			const auto* loaded = get_choice(*rt.match_state);
			REQUIRE(loaded != nullptr);
			CHECK(loaded->source_keywords.bits == kw_both.bits);
			CHECK(loaded->defer_spell_move);
			CHECK(loaded->deferred_spell_card_id == "spell_rare");
			CHECK(loaded->deferred_spell_controller == 1);
			CHECK(loaded->deferred_spell_from_flashback);

			// defer_spell_move=true requires a valid card ID.
			auto bad_empty = choice;
			bad_empty.deferred_spell_card_id.clear();
			snap.match_state->set_pending_choice(bad_empty);
			CHECK_THROWS_AS(game::validate_resume_snapshot(snap, pack), std::runtime_error);

			auto bad_unknown = choice;
			bad_unknown.deferred_spell_card_id = "ghost_spell";
			snap.match_state->set_pending_choice(bad_unknown);
			CHECK_THROWS_AS(game::validate_resume_snapshot(snap, pack), std::runtime_error);

			// defer_spell_move=false still rejects an unknown card ID.
			auto bad_inactive_unknown = choice;
			bad_inactive_unknown.defer_spell_move = false;
			bad_inactive_unknown.deferred_spell_card_id = "ghost_spell";
			snap.match_state->set_pending_choice(bad_inactive_unknown);
			CHECK_THROWS_AS(game::validate_resume_snapshot(snap, pack), std::runtime_error);

			// deferred_spell_controller must be 0 or 1.
			auto bad_controller = choice;
			bad_controller.deferred_spell_controller = 2;
			snap.match_state->set_pending_choice(bad_controller);
			CHECK_THROWS_AS(game::validate_resume_snapshot(snap, pack), std::runtime_error);
		};

		check_deferred_round_trip(
			[]()
			{
				rules::PendingScry scry;
				scry.player = 0;
				scry.cards = { "land_w" };
				scry.source_card_id = "spell_rare";
				scry.is_spell = true;
				return scry;
			},
			[](const rules::MatchState& m) { return m.pending_scry(); });

		check_deferred_round_trip(
			[]()
			{
				rules::PendingDiscard disc;
				disc.player = 1;
				disc.remaining = 1;
				disc.source_card_id = "spell_rare";
				disc.is_spell = true;
				return disc;
			},
			[](const rules::MatchState& m) { return m.pending_discard(); });

		check_deferred_round_trip(
			[]()
			{
				rules::PendingSacrifice sac;
				sac.player = 1;
				sac.remaining = 1;
				sac.source_card_id = "spell_rare";
				sac.is_spell = true;
				return sac;
			},
			[](const rules::MatchState& m) { return m.pending_sacrifice(); });

		check_deferred_round_trip(
			[]()
			{
				rules::PendingLandFetch fetch;
				fetch.player = 0;
				fetch.available_colors = { rules::ManaColor::white };
				fetch.source_card_id = "spell_rare";
				fetch.is_spell = true;
				return fetch;
			},
			[](const rules::MatchState& m) { return m.pending_land_fetch(); });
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
