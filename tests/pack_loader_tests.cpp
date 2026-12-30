#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "game/pack_loader.h"
#include "game/save_io.h"
#include "rules/ai.h"
#include "rules/catalog.h"
#include "rules/match.h"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

using namespace manaclub;

namespace
{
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
		rules::MatchState match = rules::create_match_with_mulligan(expanded_0, expanded_1, 42, 0);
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

TEST_CASE("built-in demo pack covers all v1 keywords and effects and finishes AI duel")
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
	for (const rules::CardDef& card : pack.cards)
	{
		seen_keywords.bits |= card.keywords.bits;
		switch (card.effect.kind)
		{
		case rules::EffectKind::deal_damage: has_damage = true; break;
		case rules::EffectKind::destroy_creature: has_destroy = true; break;
		case rules::EffectKind::tap_creature: has_tap = true; break;
		case rules::EffectKind::buff_until_eot: has_buff = true; break;
		case rules::EffectKind::draw_cards: has_draw = true; break;
		case rules::EffectKind::gain_life: has_gain_life = true; break;
		case rules::EffectKind::none: break;
		}
	}
	CHECK(seen_keywords.has(rules::Keyword::flying));
	CHECK(seen_keywords.has(rules::Keyword::haste));
	CHECK(seen_keywords.has(rules::Keyword::first_strike));
	CHECK(seen_keywords.has(rules::Keyword::vigilance));
	CHECK(seen_keywords.has(rules::Keyword::deathtouch));
	CHECK(has_damage);
	CHECK(has_destroy);
	CHECK(has_tap);
	CHECK(has_buff);
	CHECK(has_draw);
	CHECK(has_gain_life);
}

TEST_CASE("campaign save JSON round-trips and rejects unknown keys")
{
	world::CampaignSave save;
	save.schema_version = 1;
	save.pack_id = "demo";
	save.selected_deck_id = "ember_vanguard";
	save.currency = 110;
	save.wins = 3;
	save.losses = 1;
	save.draws = 0;
	save.defeated_npc_ids = { "club_host_rowan", "club_scout_bren" };
	save.earned_badge_club_ids = { "founders_hall" };

	const std::string json = game::serialize_campaign_save(save);
	const world::CampaignSave loaded = game::parse_campaign_save(json, "test_save.json");
	CHECK(loaded.pack_id == "demo");
	CHECK(loaded.selected_deck_id == "ember_vanguard");
	CHECK(loaded.currency == 110);
	CHECK(loaded.wins == 3);
	CHECK(loaded.losses == 1);
	CHECK(loaded.draws == 0);
	CHECK(loaded.defeated_npc_ids == save.defeated_npc_ids);
	CHECK(loaded.earned_badge_club_ids == save.earned_badge_club_ids);

	CHECK_THROWS_AS(
		game::parse_campaign_save(R"({"schema_version":1,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"extra":true})", "bad.json"),
		std::runtime_error);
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
