#pragma once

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
#include <random>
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

namespace manaclub::pack_loader_test
{
class TempPackDir
{
public:
	TempPackDir(std::string_view label)
	{
		static std::atomic<int> counter{0};
		const int id = counter.fetch_add(1);
#if defined(_WIN32)
		const long process_id = static_cast<long>(_getpid());
#else
		const long process_id = static_cast<long>(::getpid());
#endif
		// Process id + per-process salt keep concurrent test processes (sharded CTest, parallel
		// agents) from sharing or deleting each other's directories.
		static const std::string salt = []()
		{
			std::random_device device;
			return std::to_string(device());
		}();
		path_ = std::filesystem::temp_directory_path() /
				("manaclub_pack_loader_test_" + std::string(label) + "_" +
				 std::to_string(process_id) + "_" + salt + "_" + std::to_string(id));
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

inline void write_base_v1_pack(const TempPackDir& dir)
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

inline void write_base_v2_pack(const TempPackDir& dir)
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

inline std::string make_unique_test_pack_id(std::string_view label)
{
	static std::atomic<int> counter{0};
	const int seq = counter.fetch_add(1);
#if defined(_WIN32)
	const long pid = static_cast<long>(_getpid());
#else
	const long pid = static_cast<long>(getpid());
#endif
	return "t_" + std::string(label) + "_" + std::to_string(pid) + "_" + std::to_string(seq);
}

inline void remove_file_and_sidecars(const std::string& primary_utf8)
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
		: pack_id_(std::move(pack_id)), primary_path_(game::campaign_save_path(pack_id_))
	{
		remove_file_and_sidecars(primary_path_);
	}

	~ScopedCampaignSaveCleanup()
	{
		remove_file_and_sidecars(primary_path_);
	}

	ScopedCampaignSaveCleanup(const ScopedCampaignSaveCleanup&) = delete;
	ScopedCampaignSaveCleanup& operator=(const ScopedCampaignSaveCleanup&) = delete;

	const std::string& primary_path() const noexcept
	{
		return primary_path_;
	}

private:
	std::string pack_id_;
	std::string primary_path_;
};

class ScopedResumeSnapshotCleanup
{
public:
	explicit ScopedResumeSnapshotCleanup(std::string pack_id)
		: pack_id_(std::move(pack_id)), primary_path_(game::resume_snapshot_path(pack_id_))
	{
		remove_file_and_sidecars(primary_path_);
	}

	~ScopedResumeSnapshotCleanup()
	{
		remove_file_and_sidecars(primary_path_);
	}

	ScopedResumeSnapshotCleanup(const ScopedResumeSnapshotCleanup&) = delete;
	ScopedResumeSnapshotCleanup& operator=(const ScopedResumeSnapshotCleanup&) = delete;

	const std::string& primary_path() const noexcept
	{
		return primary_path_;
	}

private:
	std::string pack_id_;
	std::string primary_path_;
};

inline int pending_actor(const rules::MatchState& match) noexcept
{
	if (match.phase == rules::Phase::mulligan)
	{
		return (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0
																							 : 1;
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

inline void check_pack_and_starters(const std::filesystem::path& pack_dir)
{
	const world::PackData pack = game::load_pack_from_directory(pack_dir.string());
	CHECK_FALSE(pack.cards.empty());
	CHECK_FALSE(pack.starter_deck_ids.empty());
	CHECK_FALSE(pack.clubs.empty());

	const world::DeckDef* deck_0 = world::find_deck(pack, pack.starter_deck_ids[0]);
	const world::DeckDef* deck_1 =
		world::find_deck(pack, pack.starter_deck_ids.size() > 1 ? pack.starter_deck_ids[1]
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
} // namespace manaclub::pack_loader_test
