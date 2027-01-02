#include "tests/game_test_helpers.h"

using namespace manaclub;
using namespace manaclub::game_test;

TEST_CASE("save_io migrates v1/v2 to v3, round-trips v3 fields, and rejects unknown keys")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);

	// v1 -> v3 migration
	const std::string v1_json = R"({
  "schema_version": 1,
  "pack_id": "demo",
  "selected_deck_id": ")" + pack.starter_deck_ids.front() +
								R"(",
  "currency": 75,
  "wins": 2,
  "losses": 1,
  "draws": 0,
  "defeated_npc_ids": [],
  "earned_badge_club_ids": []
})";
	world::CampaignSave s1 = game::parse_campaign_save(v1_json, "save_v1.json");
	CHECK(s1.schema_version == 1);
	world::sanitize_save(s1, pack);
	CHECK(s1.schema_version == world::current_save_schema_version);
	CHECK(s1.currency == 75);
	CHECK(s1.display_filter == world::DisplayFilter::off);
	CHECK(!s1.reduce_motion);

	// round-trip
	s1.display_filter = world::DisplayFilter::lcd;
	s1.reduce_motion = true;
	s1.tournaments_won = 2;
	s1.best_tournament_round = 4;
	s1.current_win_streak = 3;
	s1.best_win_streak = 5;
	s1.total_damage_dealt = 123;
	s1.total_spells_cast = 45;
	s1.total_creatures_summoned = 67;
	s1.rematch_defeated_npc_ids = {pack.clubs.front().npcs.back().id};

	const std::string serialized = game::serialize_campaign_save(s1);
	world::CampaignSave rt = game::parse_campaign_save(serialized, "roundtrip_v4.json");
	CHECK(rt.schema_version == world::current_save_schema_version);
	CHECK(rt.display_filter == world::DisplayFilter::lcd);
	CHECK(rt.reduce_motion);
	CHECK(rt.tournaments_won == 2);
	CHECK(rt.best_tournament_round == 4);
	CHECK(rt.current_win_streak == 3);
	CHECK(rt.best_win_streak == 5);
	CHECK(rt.total_damage_dealt == 123);
	CHECK(rt.total_spells_cast == 45);
	CHECK(rt.total_creatures_summoned == 67);
	CHECK(rt.rematch_defeated_npc_ids == s1.rematch_defeated_npc_ids);

	// Unknown key rejected loudly
	const std::string bad_json = R"({
  "schema_version": 3,
  "pack_id": "demo",
  "bogus_field": 42
})";
	CHECK_THROWS_AS(game::parse_campaign_save(bad_json, "bad_save.json"), std::runtime_error);
}

TEST_CASE("deck code import clamps non-basics to owned copies while keeping unlimited basic lands")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
	save.collection.clear();

	std::string owned_nonbasic;
	std::string missing_nonbasic;
	std::string basic_land;
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.is_token)
		{
			continue;
		}
		if (world::is_unlimited_land(card) && basic_land.empty())
		{
			basic_land = card.id;
		}
		else if (!world::is_unlimited_land(card) && card.type != rules::CardType::land)
		{
			if (owned_nonbasic.empty())
			{
				owned_nonbasic = card.id;
			}
			else if (missing_nonbasic.empty())
			{
				missing_nonbasic = card.id;
			}
		}
	}
	REQUIRE(!owned_nonbasic.empty());
	REQUIRE(!missing_nonbasic.empty());
	REQUIRE(!basic_land.empty());

	// Own exactly 1 copy of owned_nonbasic, 0 copies of missing_nonbasic.
	save.collection[owned_nonbasic] = 1;

	const std::vector<world::DeckEntry> wanted = {
		{owned_nonbasic, 3},
		{missing_nonbasic, 2},
		{basic_land, 8},
	};
	const std::string code = world::encode_deck_code(pack, wanted);
	const world::DeckCodeImportSummary summary = world::import_deck_code_clamped(code, save, pack);
	REQUIRE(summary.ok);
	CHECK(summary.total_imported == 9); // 1 owned non-basic + 8 basics
	CHECK(summary.clamped_copies == 4); // 2 excess owned + 2 missing
	CHECK(summary.missing_cards == 1);	// missing_nonbasic

	std::map<std::string, int> got;
	for (const world::DeckEntry& entry : summary.entries)
	{
		got[entry.card_id] = entry.count;
	}
	CHECK(got[owned_nonbasic] == 1);
	CHECK(got.count(missing_nonbasic) == 0);
	CHECK(got[basic_land] == 8);
}

TEST_CASE("discover_staged_packs finds demo pack sorted deterministically")
{
	const std::filesystem::path content_root =
		std::filesystem::path(MANACLUB_DEMO_PACK_DIR).parent_path().parent_path();
	const auto packs = game::discover_staged_packs(content_root.string());
	REQUIRE(!packs.empty());

	bool found_demo = false;
	for (std::size_t i = 0; i < packs.size(); ++i)
	{
		CHECK(!packs[i].id.empty());
		CHECK(!packs[i].display_name.empty());
		CHECK(!packs[i].dir.empty());
		if (i > 0)
		{
			CHECK(packs[i - 1].id < packs[i].id);
		}
		if (packs[i].id == "demo")
		{
			found_demo = true;
		}
	}
	CHECK(found_demo);
}

TEST_CASE("save_io enum errors name literal snake_case field keys")
{
	const std::string bad_filter = R"({
  "schema_version": 4,
  "pack_id": "demo",
  "selected_deck_id": "starter_a",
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
  "sfx_volume": 0.5,
  "music_volume": 0.5,
  "muted": false,
  "display_filter": "bogus_filter",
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
  "best_limited_wins": 0
})";
	bool filter_named = false;
	try
	{
		(void)game::parse_campaign_save(bad_filter, "bad_filter.json");
	}
	catch (const std::runtime_error& err)
	{
		filter_named = std::string(err.what()).find("display_filter") != std::string::npos;
	}
	CHECK(filter_named);

	const std::string bad_ai_speed = R"({
  "schema_version": 4,
  "pack_id": "demo",
  "selected_deck_id": "starter_a",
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
  "sfx_volume": 0.5,
  "music_volume": 0.5,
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
  "ai_speed": "turbo",
  "solved_puzzle_ids": [],
  "limited_runs_completed": 0,
  "limited_trophies": 0,
  "best_limited_wins": 0
})";
	bool ai_named = false;
	try
	{
		(void)game::parse_campaign_save(bad_ai_speed, "bad_ai.json");
	}
	catch (const std::runtime_error& err)
	{
		ai_named = std::string(err.what()).find("ai_speed") != std::string::npos;
	}
	CHECK(ai_named);
}

TEST_CASE("resume_io rejects invalid pending_sacrifice and pending_land_fetch payloads")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);

	game::ResumeSnapshot sac_snap;
	sac_snap.schema_version = game::current_resume_schema_version;
	sac_snap.pack_id = pack.id;
	sac_snap.match_state.emplace();
	sac_snap.match_state->set_pending_choice(rules::PendingSacrifice{0, 0});
	CHECK_THROWS_AS(game::validate_resume_snapshot(sac_snap, pack), std::runtime_error);

	game::ResumeSnapshot empty_fetch;
	empty_fetch.schema_version = game::current_resume_schema_version;
	empty_fetch.pack_id = pack.id;
	empty_fetch.match_state.emplace();
	empty_fetch.match_state->set_pending_choice(rules::PendingLandFetch{0, {}});
	CHECK_THROWS_AS(game::validate_resume_snapshot(empty_fetch, pack), std::runtime_error);

	game::ResumeSnapshot unmatched_fetch;
	unmatched_fetch.schema_version = game::current_resume_schema_version;
	unmatched_fetch.pack_id = pack.id;
	unmatched_fetch.match_state.emplace();
	unmatched_fetch.match_state->set_pending_choice(
		rules::PendingLandFetch{0, {rules::ManaColor::white}});
	CHECK_THROWS_AS(game::validate_resume_snapshot(unmatched_fetch, pack), std::runtime_error);
}

TEST_CASE("MC1 deck codes round-trip v3.0 cards cleanly")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());

	std::string modal_id;
	std::string cycling_id;
	std::string flashback_id;
	std::string saga_id;
	std::string x_cost_id;
	std::string add_cost_id;
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.is_token || card.type == rules::CardType::land)
		{
			continue;
		}
		if (modal_id.empty() && !card.modal_options.empty())
			modal_id = card.id;
		if (cycling_id.empty() && card.cycling_cost.has_value())
			cycling_id = card.id;
		if (flashback_id.empty() && card.flashback_cost.has_value())
			flashback_id = card.id;
		if (saga_id.empty() && !card.saga_chapters.empty())
			saga_id = card.id;
		if (x_cost_id.empty() && card.has_x_cost)
			x_cost_id = card.id;
		if (add_cost_id.empty() && card.additional_cost.kind != rules::AdditionalCostKind::none)
		{
			add_cost_id = card.id;
		}
	}

	REQUIRE_FALSE(modal_id.empty());
	REQUIRE_FALSE(cycling_id.empty());
	REQUIRE_FALSE(flashback_id.empty());
	REQUIRE_FALSE(saga_id.empty());
	REQUIRE_FALSE(x_cost_id.empty());
	REQUIRE_FALSE(add_cost_id.empty());

	std::vector<world::DeckEntry> entries;
	for (const std::string& id :
		 {modal_id, cycling_id, flashback_id, saga_id, x_cost_id, add_cost_id})
	{
		save.collection[id] = 2;
		bool seen = false;
		for (const world::DeckEntry& existing : entries)
		{
			if (existing.card_id == id)
			{
				seen = true;
				break;
			}
		}
		if (!seen)
		{
			entries.push_back(world::DeckEntry{id, 1});
		}
	}

	const std::string code = world::encode_deck_code(pack, entries);
	CHECK(code.rfind("MC1:" + pack.id + ":", 0) == 0);

	const world::DeckCodeDecodeResult decoded = world::decode_deck_code(code, pack);
	REQUIRE(decoded.ok);
	CHECK(decoded.entries.size() == entries.size());

	const world::DeckCodeImportSummary imported = world::import_deck_code_clamped(code, save, pack);
	REQUIRE(imported.ok);
	CHECK(imported.clamped_copies == 0);
	CHECK(imported.missing_cards == 0);
	CHECK(imported.total_imported == static_cast<int>(entries.size()));
	CHECK(world::validate_deck_for_modifier(imported.entries, pack, rules::DuelModifier::singleton)
			  .legal);
}

TEST_CASE("save_io exports v9 and migrates v1 through v8 backup JSONs cleanly")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::CampaignSave base = world::make_new_game_save(pack, pack.starter_deck_ids.front());
	base.currency = 321;
	base.skirmishes_played = 4;
	base.modifier_cups_won = 2;
	base.colorblind_mode = true;
	base.rumble_enabled = false;
	base.bounty_streak = 3;
	base.pity_uncommon = 2;
	base.pity_rare = 4;
	base.master_league_tier = 3;
	base.title_defenses = 5;
	base.ng_plus_badge_club_ids = {pack.clubs.front().id};
	base.completed_lesson_ids = {"lesson_basics_combat"};
	base.completed_daily_seed = 0x123456789ABCDEF0ULL;
	base.completed_weekly_seed = 0x0FEDCBA987654321ULL;
	base.daily_cup_best_score = 4;
	base.swiss_leagues_won = 2;
	base.unlocked_secret_npc_ids = {"secret_rival_1"};
	base.trader_last_swap_seed = 0xCAFEBABE11223344ULL;
	const std::string exported_v9 = game::serialize_campaign_save(base);
	CHECK(exported_v9.find("\"schema_version\": 10") != std::string::npos);

	const world::CampaignSave roundtrip = game::parse_campaign_save(exported_v9, "export_v9.json");
	CHECK(roundtrip.schema_version == world::current_save_schema_version);
	CHECK(roundtrip.currency == 321);
	CHECK(roundtrip.skirmishes_played == 4);
	CHECK(roundtrip.modifier_cups_won == 2);
	CHECK(roundtrip.colorblind_mode);
	CHECK_FALSE(roundtrip.rumble_enabled);
	CHECK(roundtrip.bounty_streak == 3);
	CHECK(roundtrip.pity_uncommon == 2);
	CHECK(roundtrip.pity_rare == 4);
	CHECK(roundtrip.master_league_tier == 3);
	CHECK(roundtrip.title_defenses == 5);
	CHECK(roundtrip.ng_plus_badge_club_ids == base.ng_plus_badge_club_ids);
	CHECK(roundtrip.completed_lesson_ids == base.completed_lesson_ids);
	CHECK(roundtrip.completed_daily_seed == 0x123456789ABCDEF0ULL);
	CHECK(roundtrip.completed_weekly_seed == 0x0FEDCBA987654321ULL);
	CHECK(roundtrip.daily_cup_best_score == 4);
	CHECK(roundtrip.swiss_leagues_won == 2);
	CHECK(roundtrip.unlocked_secret_npc_ids == base.unlocked_secret_npc_ids);
	CHECK(roundtrip.trader_last_swap_seed == 0xCAFEBABE11223344ULL);

	const std::array<std::string, 8> legacy_backups =
		{
			{R"({"schema_version":1,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":11,"wins":1,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[]})", R"({"schema_version":2,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":22,"wins":2,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false})", R"({"schema_version":3,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":33,"wins":3,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"lcd","reduce_motion":true,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[]})", R"({"schema_version":4,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":44,"wins":4,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"crt","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"fast","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2})", R"({"schema_version":5,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":55,"wins":5,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0})", R"({"schema_version":6,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":66,"wins":6,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true})", R"({"schema_version":7,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":77,"wins":7,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true,"bounty_streak":0,"pity_uncommon":0,"pity_rare":0})", R"({"schema_version":8,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":88,"wins":8,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true,"bounty_streak":0,"pity_uncommon":0,"pity_rare":0,"crafting_shards":0,"shop_rotation_seed":0,"duels_since_shop_refresh":0,"completed_quest_ids":[],"quest_progress":{},"unlocked_cosmetic_ids":[],"foil_card_ids":[],"equipped_playmat_id":"","equipped_card_back_id":"","equipped_avatar_id":"","rival_stage_progress":{},"puzzle_best_actions":{},"sfx_muted":false,"music_muted":false,"high_contrast":false,"large_text":false,"tap_only_mode":false,"left_handed_hud":false,"casual_assist":false,"auto_resume_on_launch":false})"}};

	for (std::size_t i = 0; i < legacy_backups.size(); ++i)
	{
		world::CampaignSave migrated =
			game::parse_campaign_save(legacy_backups[i], "legacy_backup.json");
		CHECK(migrated.schema_version == static_cast<int>(i + 1));
		world::sanitize_save(migrated, pack);
		CHECK(migrated.schema_version == world::current_save_schema_version);
		CHECK(migrated.currency == static_cast<int>((i + 1) * 11));
		CHECK(migrated.wins == static_cast<int>(i + 1));
		CHECK_FALSE(migrated.colorblind_mode);
		CHECK(migrated.rumble_enabled);
		CHECK(migrated.bounty_streak == 0);
		CHECK(migrated.pity_uncommon == 0);
		CHECK(migrated.pity_rare == 0);
		CHECK(migrated.master_league_tier == 0);
		CHECK(migrated.title_defenses == 0);
		CHECK(migrated.ng_plus_badge_club_ids.empty());
		CHECK(migrated.completed_lesson_ids.empty());
		CHECK(migrated.completed_daily_seed == 0u);
		CHECK(migrated.completed_weekly_seed == 0u);
		CHECK(migrated.daily_cup_best_score == 0);
		CHECK(migrated.swiss_leagues_won == 0);
		CHECK(migrated.unlocked_secret_npc_ids.empty());
		CHECK(migrated.trader_last_swap_seed == 0u);
		CHECK(migrated.active_bounties.size() == world::active_bounty_count);
		CHECK(migrated.custom_decks.size() == world::max_custom_deck_slots);
	}

	// File-level legacy v8 .bak recovery and rotate_verified_save_backup refusal guards.
	world::PackData bak_pack = pack;
	bak_pack.id = "tst_v9_bak_rot";
	const std::string bak_save_path = game::campaign_save_path(bak_pack.id);
	struct V9SaveCleanup
	{
		std::string primary;
		static void erase_all(const std::string& p) noexcept
		{
			std::error_code ec;
			std::filesystem::remove(labrador::path_from_utf8(p), ec);
			std::filesystem::remove(labrador::path_from_utf8(p + ".bak"), ec);
			std::filesystem::remove(labrador::path_from_utf8(p + ".corrupt"), ec);
		}
		explicit V9SaveCleanup(std::string p) : primary(std::move(p))
		{
			erase_all(this->primary);
		}
		~V9SaveCleanup()
		{
			erase_all(this->primary);
		}
	} v9_cleanup(bak_save_path);

	auto write_raw_save = [](const std::string& path, const std::string& text)
	{
		const std::filesystem::path native = labrador::path_from_utf8(path);
		std::filesystem::create_directories(native.parent_path());
		std::ofstream out(native, std::ios::binary | std::ios::trunc);
		REQUIRE(out.good());
		out.write(text.data(), static_cast<std::streamsize>(text.size()));
		out.close();
		REQUIRE(out.good());
	};
	auto read_raw_save = [](const std::string& path) -> std::string
	{
		std::ifstream in(labrador::path_from_utf8(path), std::ios::binary);
		std::ostringstream ss;
		ss << in.rdbuf();
		return ss.str();
	};

	std::string v8_for_bak = legacy_backups[7];
	const std::size_t demo_pos = v8_for_bak.find("\"pack_id\":\"demo\"");
	REQUIRE(demo_pos != std::string::npos);
	v8_for_bak.replace(demo_pos, std::string("\"pack_id\":\"demo\"").size(),
					   "\"pack_id\":\"tst_v9_bak_rot\"");
	write_raw_save(bak_save_path, "{corrupt primary");
	write_raw_save(bak_save_path + ".bak", v8_for_bak);

	std::string load_warn;
	const world::CampaignSave recovered_v8 = game::load_campaign_save(bak_pack, &load_warn);
	CHECK(load_warn.find("restored backup") != std::string::npos);
	CHECK(recovered_v8.schema_version == world::current_save_schema_version);
	CHECK(recovered_v8.currency == 88);
	CHECK(recovered_v8.wins == 8);
	CHECK(recovered_v8.master_league_tier == 0);

	// Establish valid v9 primary (222) -> rotate to .bak on saving (333).
	V9SaveCleanup::erase_all(bak_save_path);
	world::CampaignSave v9_a =
		world::make_new_game_save(bak_pack, bak_pack.starter_deck_ids.front());
	v9_a.currency = 222;
	game::save_campaign_save(v9_a);
	world::CampaignSave v9_b = v9_a;
	v9_b.currency = 333;
	game::save_campaign_save(v9_b);

	// Corrupt primary must be quarantined and must NOT overwrite valid .bak (222).
	write_raw_save(bak_save_path, "{not valid json");
	world::CampaignSave v9_c = v9_a;
	v9_c.currency = 444;
	game::save_campaign_save(v9_c);
	CHECK(std::filesystem::exists(labrador::path_from_utf8(bak_save_path + ".corrupt")));
	const world::CampaignSave bak_after_corrupt =
		game::parse_campaign_save(read_raw_save(bak_save_path + ".bak"), "bak_after_corrupt.json");
	CHECK(bak_after_corrupt.currency == 222);

	// Mismatched pack_id primary must NOT overwrite valid .bak (222).
	world::CampaignSave wrong_pack = v9_a;
	wrong_pack.pack_id = "other_pack";
	wrong_pack.currency = 999;
	write_raw_save(bak_save_path, game::serialize_campaign_save(wrong_pack));
	world::CampaignSave v9_d = v9_a;
	v9_d.currency = 555;
	game::save_campaign_save(v9_d);
	const world::CampaignSave bak_after_mismatch =
		game::parse_campaign_save(read_raw_save(bak_save_path + ".bak"), "bak_after_mismatch.json");
	CHECK(bak_after_mismatch.pack_id == bak_pack.id);
	CHECK(bak_after_mismatch.currency == 222);
}

TEST_CASE("SessionModel handles pack discovery fallback, quarantine rejection, and .bak "
		  "save/resume warnings")
{
	ScopedTempDir temp("session_model");
	ScopedSaveCleanup cleanup;
	const std::string pack_a = "tst_sm_a";
	const std::string pack_b = "tst_sm_b";
	const std::string pack_q = "tst_sm_q";
	const std::string pack_bad = "tst_sm_bad";
	cleanup.track(pack_a);
	cleanup.track(pack_b);
	cleanup.track(pack_q);
	cleanup.track(pack_bad);

	const std::filesystem::path root = temp.path;
	copy_demo_pack_with_id(root / "packs" / pack_a, pack_a);
	copy_demo_pack_with_id(root / "packs" / pack_b, pack_b);

	// Quarantined pack manifest (unknown key).
	write_text_file(
		root / "packs" / pack_q / "pack.json",
		R"({"schema_version":1,"id":"tst_sm_q","display_name":"Bad Q","bogus_key":true})");

	// Valid manifest that fails load_pack_from_directory() (missing
	// cards.json/clubs.json/decks.json).
	write_text_file(root / "packs" / pack_bad / "pack.json",
					R"({"schema_version":1,"id":"tst_sm_bad","display_name":"Broken Load"})");

	SUBCASE("healthy init, deterministic RNG seeds, and load_direct")
	{
		write_text_file(root / "active_pack.json", R"({"active_pack":"tst_sm_a"})");
		game::SessionModel s1;
		s1.include_default_pack_roots = false;
		s1.init(root.string(), true);
		CHECK(s1.active_pack_id == pack_a);
		CHECK_FALSE(s1.has_warning());
		CHECK_FALSE(s1.has_existing_save);
		CHECK_FALSE(s1.has_resume_snapshot);

		game::SessionModel s2;
		s2.include_default_pack_roots = false;
		s2.init(root.string(), true);
		const std::uint64_t r1a = s1.next_rng_seed();
		const std::uint64_t r1b = s1.next_rng_seed();
		CHECK(r1a != r1b);
		CHECK(r1a == s2.next_rng_seed());
		CHECK(r1b == s2.next_rng_seed());

		game::SessionModel direct;
		direct.include_default_pack_roots = false;
		direct.load_direct((root / "packs" / pack_b).string(), true);
		CHECK(direct.active_pack_id == pack_b);
		CHECK(direct.content_root.empty());
		CHECK(direct.available_packs.size() == 1);
		CHECK_FALSE(direct.has_warning());
	}

	SUBCASE("init falls back to demo or first valid pack with warnings on corrupt "
			"active_pack.json, quarantine, and load failure")
	{
		// Corrupt active_pack.json falls back to first valid pack (demo absent here -> tst_sm_a).
		write_text_file(root / "active_pack.json", "{not valid json");
		game::SessionModel s_corrupt;
		s_corrupt.include_default_pack_roots = false;
		s_corrupt.init(root.string(), false);
		CHECK(s_corrupt.active_pack_id == pack_a);
		REQUIRE(s_corrupt.has_warning());
		const std::string w_corrupt = s_corrupt.take_warning();
		CHECK(w_corrupt.find("active_pack.json") != std::string::npos);
		CHECK_FALSE(s_corrupt.has_warning());

		// Active pack pointing to quarantined pack skips it and warns.
		write_text_file(root / "active_pack.json", R"({"active_pack":"tst_sm_q"})");
		game::SessionModel s_q;
		s_q.include_default_pack_roots = false;
		s_q.init(root.string(), false);
		CHECK(s_q.active_pack_id == pack_a);
		const std::string w_q = s_q.take_warning();
		CHECK(w_q.find("quarantined") != std::string::npos);
		CHECK(w_q.find(pack_q) != std::string::npos);

		// Active pack pointing to manifest-valid pack with missing data files falls back and warns.
		write_text_file(root / "active_pack.json", R"({"active_pack":"tst_sm_bad"})");
		game::SessionModel s_bad;
		s_bad.include_default_pack_roots = false;
		s_bad.init(root.string(), false);
		CHECK(s_bad.active_pack_id == pack_a);
		const std::string w_bad = s_bad.take_warning();
		CHECK(w_bad.find(pack_bad) != std::string::npos);
		CHECK(w_bad.find("fell back") != std::string::npos);

		// When a demo pack exists and active_pack.json is missing, falls back specifically to demo.
		copy_demo_pack_with_id(root / "packs" / "demo", "demo");
		std::error_code rm_ec;
		std::filesystem::remove(root / "active_pack.json", rm_ec);
		game::SessionModel s_demo;
		s_demo.include_default_pack_roots = false;
		s_demo.init(root.string(), false);
		CHECK(s_demo.active_pack_id == "demo");
		CHECK(s_demo.has_warning());
	}

	SUBCASE("switch_pack is transactional and rejects unknown, quarantined, and broken packs")
	{
		write_text_file(root / "active_pack.json", R"({"active_pack":"tst_sm_a"})");
		game::SessionModel s;
		s.include_default_pack_roots = false;
		s.init(root.string(), true);
		s.save.currency = 777;
		s.persist_save();
		REQUIRE(s.has_existing_save);

		CHECK_THROWS_AS(s.switch_pack("does_not_exist"), std::runtime_error);
		CHECK(s.active_pack_id == pack_a);
		CHECK(s.save.currency == 777);
		CHECK(s.has_warning());

		CHECK_THROWS_AS(s.switch_pack(pack_q), std::runtime_error);
		CHECK(s.active_pack_id == pack_a);
		CHECK(s.save.currency == 777);
		CHECK(s.take_warning().find("quarantined") != std::string::npos);

		CHECK_THROWS_AS(s.switch_pack(pack_bad), std::runtime_error);
		CHECK(s.active_pack_id == pack_a);
		CHECK(s.save.currency == 777);
		CHECK(s.take_warning().find(pack_bad) != std::string::npos);

		s.switch_pack(pack_b);
		CHECK(s.active_pack_id == pack_b);
		CHECK_FALSE(s.has_warning());
	}

	SUBCASE("save .bak recovery, unrecoverable save reset, resume .bak/v1 warnings, and reset_save "
			"cleanup")
	{
		write_text_file(root / "active_pack.json", R"({"active_pack":"tst_sm_a"})");
		game::SessionModel s;
		s.include_default_pack_roots = false;
		s.init(root.string(), true);

		// Persist twice so primary=333 and .bak=222.
		s.save.currency = 222;
		s.save.reduce_motion = true;
		s.persist_save();
		s.save.currency = 333;
		s.persist_save();

		// Save two valid resume snapshots so primary=singleton and .bak=pauper.
		game::ResumeSnapshot snap1;
		snap1.schema_version = game::current_resume_schema_version;
		snap1.pack_id = pack_a;
		snap1.cup_modifier = rules::DuelModifier::pauper;
		s.save_resume(snap1);

		game::ResumeSnapshot snap2 = snap1;
		snap2.cup_modifier = rules::DuelModifier::singleton;
		s.save_resume(snap2);

		const std::string save_path = game::campaign_save_path(pack_a);
		const std::string resume_path = game::resume_snapshot_path(pack_a);

		// Corrupt both primary save and primary resume -> both recover from .bak and join warnings
		// with " | ".
		write_text_file(save_path, "{corrupt save");
		write_text_file(resume_path, "{corrupt resume");

		game::SessionModel recovered;
		recovered.include_default_pack_roots = false;
		recovered.init(root.string(), true, false);
		CHECK(recovered.has_existing_save);
		CHECK(recovered.save.currency == 222);
		CHECK(recovered.has_resume_snapshot);
		const std::string combined_warn = recovered.take_warning();
		CHECK(combined_warn.find("restored backup") != std::string::npos);
		CHECK(combined_warn.find(" | ") != std::string::npos);

		// Corrupt both save and save.bak -> resets fresh with default_reduce_motion = true.
		write_text_file(save_path + ".bak", "{corrupt bak");
		std::error_code ec;
		std::filesystem::remove(resume_path + ".bak", ec);
		write_text_file(resume_path, R"({"schema_version":1,"pack_id":"tst_sm_a"})");

		game::SessionModel reset_loaded;
		reset_loaded.include_default_pack_roots = false;
		reset_loaded.init(root.string(), true, true);
		CHECK_FALSE(reset_loaded.has_existing_save);
		CHECK(reset_loaded.save.reduce_motion);
		CHECK_FALSE(reset_loaded.has_resume_snapshot);
		CHECK_FALSE(std::filesystem::exists(resume_path, ec));
		const std::string reset_warn = reset_loaded.take_warning();
		CHECK(reset_warn.find("starting fresh") != std::string::npos);
		CHECK(reset_warn.find("v1") != std::string::npos);

		// reset_save deletes primary and .bak for both save and resume while preserving user prefs.
		reset_loaded.save.sfx_volume = 0.25f;
		reset_loaded.save.music_volume = 0.45f;
		reset_loaded.save.muted = true;
		reset_loaded.save.display_filter = world::DisplayFilter::crt;
		reset_loaded.save.reduce_motion = true;
		reset_loaded.save.colorblind_mode = true;
		reset_loaded.save.rumble_enabled = false;
		reset_loaded.persist_save();
		reset_loaded.persist_save();
		reset_loaded.save_resume(snap1);
		reset_loaded.save_resume(snap2);
		REQUIRE(std::filesystem::exists(save_path, ec));
		REQUIRE(std::filesystem::exists(save_path + ".bak", ec));
		REQUIRE(std::filesystem::exists(resume_path, ec));
		REQUIRE(std::filesystem::exists(resume_path + ".bak", ec));

		reset_loaded.reset_save();
		CHECK_FALSE(reset_loaded.has_existing_save);
		CHECK_FALSE(reset_loaded.has_resume_snapshot);
		CHECK_FALSE(std::filesystem::exists(save_path, ec));
		CHECK_FALSE(std::filesystem::exists(save_path + ".bak", ec));
		CHECK_FALSE(std::filesystem::exists(resume_path, ec));
		CHECK_FALSE(std::filesystem::exists(resume_path + ".bak", ec));
		CHECK(reset_loaded.save.sfx_volume == doctest::Approx(0.25f));
		CHECK(reset_loaded.save.music_volume == doctest::Approx(0.45f));
		CHECK(reset_loaded.save.muted);
		CHECK(reset_loaded.save.display_filter == world::DisplayFilter::crt);
		CHECK(reset_loaded.save.reduce_motion);
		CHECK(reset_loaded.save.colorblind_mode);
		CHECK_FALSE(reset_loaded.save.rumble_enabled);
	}
}

TEST_CASE("DesktopPrefs JSON round-trip, validation/clamping, parse_startup_args, and "
		  "ScalingMode::aspect_fit view math")
{
	SUBCASE("ScalingMode enum conversion, presets, and sanitization")
	{
		CHECK(game::to_string(game::ScalingMode::integer_pixel) == "integer_pixel");
		CHECK(game::to_string(game::ScalingMode::aspect_fit) == "aspect_fit");
		CHECK(game::parse_scaling_mode("integer_pixel") == game::ScalingMode::integer_pixel);
		CHECK(game::parse_scaling_mode("aspect_fit") == game::ScalingMode::aspect_fit);
		CHECK_THROWS_AS(game::parse_scaling_mode("stretch"), std::invalid_argument);

		CHECK(game::desktop_window_preset_size(0) == labrador::Vector2I(288, 512));
		CHECK(game::desktop_window_preset_size(1) == labrador::Vector2I(288, 512));
		CHECK(game::desktop_window_preset_size(2) == labrador::Vector2I(576, 1024));
		CHECK(game::desktop_window_preset_size(3) == labrador::Vector2I(864, 1536));
		CHECK(game::desktop_window_preset_size(9) == labrador::Vector2I(864, 1536));

		game::DesktopPrefs clamped;
		clamped.client_width = 100;
		clamped.client_height = 99999;
		game::sanitize_desktop_prefs(clamped);
		CHECK(clamped.client_width == game::min_desktop_client_width);
		CHECK(clamped.client_height == game::max_desktop_client_height);
	}

	SUBCASE("DesktopPrefs JSON round-trip, defaults, clamping, unknown key rejection, and size cap")
	{
		game::DesktopPrefs prefs;
		prefs.client_width = 864;
		prefs.client_height = 1536;
		prefs.fullscreen = true;
		prefs.vsync = false;
		prefs.scaling_mode = game::ScalingMode::aspect_fit;

		const std::string json = game::serialize_desktop_prefs(prefs);
		const game::DesktopPrefs roundtrip = game::parse_desktop_prefs(json, "rt_prefs.json");
		CHECK(roundtrip.client_width == 864);
		CHECK(roundtrip.client_height == 1536);
		CHECK(roundtrip.fullscreen);
		CHECK_FALSE(roundtrip.vsync);
		CHECK(roundtrip.scaling_mode == game::ScalingMode::aspect_fit);

		// Omitted keys default cleanly; out-of-range dimensions clamp.
		const game::DesktopPrefs defaults = game::parse_desktop_prefs("{}", "empty_prefs.json");
		CHECK(defaults.client_width == game::default_desktop_client_width);
		CHECK(defaults.client_height == game::default_desktop_client_height);
		CHECK_FALSE(defaults.fullscreen);
		CHECK(defaults.vsync);
		CHECK(defaults.scaling_mode == game::ScalingMode::integer_pixel);

		const game::DesktopPrefs clamped_json = game::parse_desktop_prefs(
			R"({"client_width":64,"client_height":50000})", "clamped.json");
		CHECK(clamped_json.client_width == game::min_desktop_client_width);
		CHECK(clamped_json.client_height == game::max_desktop_client_height);

		// Unknown key rejected.
		CHECK_THROWS_AS(game::parse_desktop_prefs(R"({"unknown_pref":true})", "bad_key.json"),
						std::runtime_error);

		// Invalid scaling_mode names literal field key.
		bool named_field = false;
		try
		{
			(void)game::parse_desktop_prefs(R"({"scaling_mode":"bogus"})", "bad_mode.json");
		}
		catch (const std::exception& err)
		{
			named_field = std::string(err.what()).find("scaling_mode") != std::string::npos;
		}
		CHECK(named_field);

		// Oversized JSON rejected.
		std::string oversized(game::max_desktop_prefs_json_bytes + 16u, ' ');
		oversized[0] = '{';
		oversized.back() = '}';
		CHECK_THROWS_AS(game::parse_desktop_prefs(oversized, "huge.json"), std::runtime_error);
	}

	SUBCASE("parse_startup_args handles argv and Windows CRT-style quoted/UTF-8 command lines")
	{
		const char* argv[] = {"ManaClub", "--smoke-test", "--packs-dir", "C:/packs/custom"};
		const game::StartupArgs a1 = game::parse_startup_args(4, argv);
		CHECK(a1.smoke_test);
		CHECK(a1.packs_dir == "C:/packs/custom");

		const char* argv_eq[] = {"ManaClub", "--packs-dir=/opt/my_packs"};
		const game::StartupArgs a2 = game::parse_startup_args(2, argv_eq);
		CHECK_FALSE(a2.smoke_test);
		CHECK(a2.packs_dir == "/opt/my_packs");

		const char* argv_missing[] = {"ManaClub", "--packs-dir"};
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_missing), std::invalid_argument);
		const char* argv_empty[] = {"ManaClub", "--packs-dir="};
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_empty), std::invalid_argument);

		// Quoted path with spaces, trailing backslash before quote, and non-ASCII BMP characters.
		const game::StartupArgs w1 = game::parse_startup_args(
			L"\"ManaClub.exe\" --smoke-test --packs-dir \"C:\\my packs\\caf\u00E9 \u2605\\\\\"");
		CHECK(w1.smoke_test);
		CHECK(w1.packs_dir == "C:\\my packs\\caf\xC3\xA9 \xE2\x98\x85\\");

		const game::StartupArgs w2 =
			game::parse_startup_args(L"ManaClub.exe --packs-dir=\"D:\\extra packs\"");
		CHECK_FALSE(w2.smoke_test);
		CHECK(w2.packs_dir == "D:\\extra packs");

		const char* argv_gc[] = {"ManaClub",	 "--golden-check",	"--golden-dir",
								 "tests/golden", "--golden-report", "out/report.json"};
		const game::StartupArgs agc = game::parse_startup_args(6, argv_gc);
		CHECK(agc.golden_check);
		CHECK_FALSE(agc.golden_update);
		CHECK(agc.golden_dir == "tests/golden");
		CHECK(agc.golden_report == "out/report.json");

		const char* argv_gu_eq[] = {"ManaClub", "--golden-update", "--golden-dir=/tmp/gold",
									"--golden-report=/tmp/rep.json"};
		const game::StartupArgs agu = game::parse_startup_args(4, argv_gu_eq);
		CHECK_FALSE(agu.golden_check);
		CHECK(agu.golden_update);
		CHECK(agu.golden_dir == "/tmp/gold");
		CHECK(agu.golden_report == "/tmp/rep.json");

		const char* argv_gd_missing[] = {"ManaClub", "--golden-dir"};
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_gd_missing), std::invalid_argument);
		const char* argv_gd_empty[] = {"ManaClub", "--golden-dir="};
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_gd_empty), std::invalid_argument);
		const char* argv_gd_empty_val[] = {"ManaClub", "--golden-dir", ""};
		CHECK_THROWS_AS(game::parse_startup_args(3, argv_gd_empty_val), std::invalid_argument);

		const char* argv_gr_missing[] = {"ManaClub", "--golden-report"};
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_gr_missing), std::invalid_argument);
		const char* argv_gr_empty[] = {"ManaClub", "--golden-report="};
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_gr_empty), std::invalid_argument);
		const char* argv_gr_empty_val[] = {"ManaClub", "--golden-report", ""};
		CHECK_THROWS_AS(game::parse_startup_args(3, argv_gr_empty_val), std::invalid_argument);

		const char* argv_conflict[] = {"ManaClub", "--golden-check", "--golden-update"};
		CHECK_THROWS_AS(game::parse_startup_args(3, argv_conflict), std::invalid_argument);

		const game::StartupArgs w_gold =
			game::parse_startup_args(L"ManaClub.exe --golden-check --golden-dir \"C:\\my goldens\" "
									 L"--golden-report=\"C:\\rep\\g.json\"");
		CHECK(w_gold.golden_check);
		CHECK_FALSE(w_gold.golden_update);
		CHECK(w_gold.golden_dir == "C:\\my goldens");
		CHECK(w_gold.golden_report == "C:\\rep\\g.json");
	}

	SUBCASE("compute_portrait_view ScalingMode::aspect_fit fills proportionally and adapts height "
			"up to 640")
	{
		// Exact 1x baseline.
		const auto v1 = game::compute_portrait_view(labrador::Vector2F(288.0f, 512.0f),
													game::ScalingMode::aspect_fit);
		CHECK(v1.scaling_mode == game::ScalingMode::aspect_fit);
		CHECK(v1.effective_scale == doctest::Approx(1.0f));
		CHECK(v1.integer_scale == 1);
		CHECK(v1.logical_h == doctest::Approx(512.0f));
		CHECK(v1.viewport.pixel_rect() == labrador::RectangleI(0, 0, 288, 512));
		CHECK(v1.camera.scale == doctest::Approx(1.0f));

		// Fractional 1.5x fills 432x768 without integer pillarboxing.
		const auto v_frac = game::compute_portrait_view(labrador::Vector2F(432.0f, 768.0f),
														game::ScalingMode::aspect_fit);
		CHECK(v_frac.effective_scale == doctest::Approx(1.5f));
		CHECK(v_frac.integer_scale == 1);
		CHECK(v_frac.logical_h == doctest::Approx(512.0f));
		CHECK(v_frac.viewport.pixel_rect() == labrador::RectangleI(0, 0, 432, 768));

		const auto v_int = game::compute_portrait_view(labrador::Vector2F(432.0f, 768.0f),
													   game::ScalingMode::integer_pixel);
		CHECK(v_int.effective_scale == doctest::Approx(1.0f));
		CHECK(v_int.viewport.pixel_rect().width == 288);

		// Tall mobile screen expands adaptive height to 640.
		const auto v_tall = game::compute_portrait_view(labrador::Vector2F(360.0f, 800.0f),
														game::ScalingMode::aspect_fit);
		CHECK(v_tall.effective_scale == doctest::Approx(1.25f));
		CHECK(v_tall.logical_h == doctest::Approx(640.0f));
		CHECK(v_tall.viewport.pixel_rect() == labrador::RectangleI(0, 0, 360, 800));

		// Extra-tall screen (< 9:20) caps logical height at 640 and letterboxes at scale_w (1.25x).
		const auto v_ultra_tall = game::compute_portrait_view(labrador::Vector2F(360.0f, 900.0f),
															  game::ScalingMode::aspect_fit);
		CHECK(v_ultra_tall.logical_h == doctest::Approx(640.0f));
		CHECK(v_ultra_tall.effective_scale == doctest::Approx(1.25f));
		CHECK(v_ultra_tall.camera.scale == doctest::Approx(1.25f));
		CHECK(v_ultra_tall.viewport.pixel_rect() == labrador::RectangleI(0, 50, 360, 800));

		// Wide desktop screen scales to height and pillarboxes symmetrically.
		const auto v_wide = game::compute_portrait_view(labrador::Vector2F(1920.0f, 1080.0f),
														game::ScalingMode::aspect_fit);
		const float expected_scale = 1080.0f / 512.0f;
		const int expected_w = static_cast<int>(std::floor(288.0f * expected_scale));
		const int expected_x =
			static_cast<int>(std::floor((1920.0f - static_cast<float>(expected_w)) * 0.5f));
		CHECK(v_wide.effective_scale == doctest::Approx(expected_scale));
		CHECK(v_wide.logical_h == doctest::Approx(512.0f));
		CHECK(v_wide.viewport.pixel_rect() ==
			  labrador::RectangleI(expected_x, 0, expected_w, 1080));
	}
}

TEST_CASE("DesktopPrefs json_codec round-trip, depth guard, backup rotation, and .bak corruption "
		  "recovery")
{
	SUBCASE("deeply nested JSON exceeding max_desktop_prefs_json_depth is rejected")
	{
		std::string nested;
		for (std::size_t i = 0; i <= game::max_desktop_prefs_json_depth + 2u; ++i)
		{
			nested.push_back('[');
		}
		for (std::size_t i = 0; i <= game::max_desktop_prefs_json_depth + 2u; ++i)
		{
			nested.push_back(']');
		}
		CHECK_THROWS_AS(game::parse_desktop_prefs(nested, "deep.json"), std::runtime_error);
	}

	ScopedTempDesktopPrefsDir temp_prefs;
	std::string warning;

	// Missing primary and backup yield defaults with no warning.
	CHECK_FALSE(game::desktop_prefs_exists(temp_prefs.dir_utf8));
	const game::DesktopPrefs initial = game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.empty());
	CHECK(initial.client_width == game::default_desktop_client_width);
	CHECK(initial.client_height == game::default_desktop_client_height);
	CHECK_FALSE(initial.fullscreen);
	CHECK(initial.vsync);
	CHECK(initial.scaling_mode == game::ScalingMode::integer_pixel);

	// Persist first prefs, then second prefs so first rotates into prefs.json.bak.
	game::DesktopPrefs first;
	first.client_width = 864;
	first.client_height = 1536;
	first.fullscreen = true;
	first.vsync = false;
	first.scaling_mode = game::ScalingMode::aspect_fit;
	game::save_desktop_prefs(first, temp_prefs.dir_utf8);
	CHECK(game::desktop_prefs_exists(temp_prefs.dir_utf8));

	const game::DesktopPrefs loaded_first = game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.empty());
	CHECK(loaded_first.client_width == 864);
	CHECK(loaded_first.client_height == 1536);
	CHECK(loaded_first.fullscreen);
	CHECK_FALSE(loaded_first.vsync);
	CHECK(loaded_first.scaling_mode == game::ScalingMode::aspect_fit);

	game::DesktopPrefs second;
	second.client_width = 576;
	second.client_height = 1024;
	second.fullscreen = false;
	second.vsync = true;
	second.scaling_mode = game::ScalingMode::integer_pixel;
	game::save_desktop_prefs(second, temp_prefs.dir_utf8);
	CHECK(std::filesystem::exists(temp_prefs.backup));

	const game::DesktopPrefs loaded_second =
		game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.empty());
	CHECK(loaded_second.client_width == 576);
	CHECK(loaded_second.scaling_mode == game::ScalingMode::integer_pixel);

	// Corrupt primary -> recovers first from .bak with warning.
	write_text_file(temp_prefs.primary, "{not valid json");
	const game::DesktopPrefs recovered_corrupt =
		game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.find("restored backup") != std::string::npos);
	CHECK(recovered_corrupt.client_width == 864);
	CHECK(recovered_corrupt.client_height == 1536);
	CHECK(recovered_corrupt.fullscreen);
	CHECK_FALSE(recovered_corrupt.vsync);
	CHECK(recovered_corrupt.scaling_mode == game::ScalingMode::aspect_fit);

	// Saving while primary is corrupt must preserve the verified .bak (must not overwrite it).
	game::DesktopPrefs third;
	third.client_width = 288;
	third.client_height = 512;
	third.scaling_mode = game::ScalingMode::aspect_fit;
	game::save_desktop_prefs(third, temp_prefs.dir_utf8);
	write_text_file(temp_prefs.primary, R"({"scaling_mode":"aspect_fit","bogus_key":1})");
	const game::DesktopPrefs recovered_unknown_key =
		game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.find("restored backup") != std::string::npos);
	CHECK(recovered_unknown_key.client_width == 864);
	CHECK(recovered_unknown_key.fullscreen);

	// Missing primary with valid .bak restores backup with missing-file warning.
	std::error_code rm_ec;
	std::filesystem::remove(temp_prefs.primary, rm_ec);
	CHECK(game::desktop_prefs_exists(temp_prefs.dir_utf8));
	const game::DesktopPrefs recovered_missing =
		game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.find("missing") != std::string::npos);
	CHECK(warning.find("restored backup") != std::string::npos);
	CHECK(recovered_missing.client_width == 864);
	CHECK(recovered_missing.scaling_mode == game::ScalingMode::aspect_fit);

	// Both primary and .bak unreadable -> returns defaults with warning.
	write_text_file(temp_prefs.primary, "{bad primary");
	write_text_file(temp_prefs.backup, "{bad backup");
	const game::DesktopPrefs fallback_defaults =
		game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.find("defaults") != std::string::npos);
	CHECK(fallback_defaults.client_width == game::default_desktop_client_width);
	CHECK(fallback_defaults.client_height == game::default_desktop_client_height);
	CHECK_FALSE(fallback_defaults.fullscreen);
	CHECK(fallback_defaults.vsync);
	CHECK(fallback_defaults.scaling_mode == game::ScalingMode::integer_pixel);
}

TEST_CASE("diagnostics_log ring buffer, rotation, fatal capture, and report formatting")
{
	static std::uint64_t diag_dir_seq = 0u;
	++diag_dir_seq;
	const std::filesystem::path temp_dir =
		std::filesystem::temp_directory_path() /
		("manaclub_diag_log_test_" + std::to_string(diag_dir_seq));
	std::error_code ec;
	std::filesystem::remove_all(temp_dir, ec);

	struct CleanupGuard
	{
		std::filesystem::path dir;
		~CleanupGuard()
		{
			game::set_diagnostics_active_pack("");
			game::shutdown_diagnostics_log();
#if !defined(__EMSCRIPTEN__)
			std::error_code rm_ec;
			std::filesystem::remove_all(this->dir, rm_ec);
#endif
		}
	} guard{temp_dir};

	auto read_file = [](const std::filesystem::path& path) -> std::string
	{
		std::ifstream in(path, std::ios::binary);
		std::ostringstream ss;
		ss << in.rdbuf();
		return ss.str();
	};

	const std::string temp_dir_utf8 = labrador::path_to_utf8(temp_dir);
	const std::filesystem::path log_path = temp_dir / "manaclub.log";
	const std::filesystem::path rotated_path = temp_dir / "manaclub.log.1";

	SUBCASE("ring buffer caps at capacity and retains newest lines")
	{
		game::init_diagnostics_log(temp_dir_utf8);
		constexpr std::size_t total_lines = game::diagnostics_ring_capacity + 17u;
		for (std::size_t i = 0u; i < total_lines; ++i)
		{
			game::record_diagnostics_line("entry_" + std::to_string(i));
		}
		const std::vector<std::string> lines = game::recent_diagnostics_lines();
		REQUIRE(lines.size() == game::diagnostics_ring_capacity);
		CHECK(lines.front().find("entry_17") != std::string::npos);
		CHECK(lines.back().find("entry_" + std::to_string(total_lines - 1u)) != std::string::npos);
		CHECK(lines.front().find("entry_0") == std::string::npos);
	}

	SUBCASE("labrador::report_diagnostic writes to ring buffer and log file")
	{
		game::init_diagnostics_log(temp_dir_utf8);
		CHECK(game::diagnostics_log_path() == labrador::path_to_utf8(log_path));
		labrador::report_diagnostic("engine_warning_alpha\n");

		const std::vector<std::string> lines = game::recent_diagnostics_lines();
		REQUIRE(lines.size() == 1u);
		CHECK(lines.front().find("engine_warning_alpha") != std::string::npos);

		const std::string contents = read_file(log_path);
		CHECK(contents.find("engine_warning_alpha") != std::string::npos);
	}

	SUBCASE("init rotates across 3 sessions and preserves .1 when current log is 0 bytes")
	{
		game::init_diagnostics_log(temp_dir_utf8);
		labrador::report_diagnostic("first_session_marker");

		game::init_diagnostics_log(temp_dir_utf8);
		REQUIRE(std::filesystem::exists(rotated_path));
		REQUIRE(std::filesystem::exists(log_path));
		CHECK(read_file(rotated_path).find("first_session_marker") != std::string::npos);
		CHECK(read_file(log_path).find("first_session_marker") == std::string::npos);
		labrador::report_diagnostic("second_session_marker");

		// 3rd session rotates session 2 over session 1 backup.
		game::init_diagnostics_log(temp_dir_utf8);
		CHECK(read_file(rotated_path).find("second_session_marker") != std::string::npos);
		CHECK(read_file(rotated_path).find("first_session_marker") == std::string::npos);
		CHECK(read_file(log_path).find("second_session_marker") == std::string::npos);

		// 0-byte current log must NOT rotate over existing non-empty manaclub.log.1.
		game::shutdown_diagnostics_log();
		const std::filesystem::path empty_dir = temp_dir / "zero_byte_case";
		std::filesystem::create_directories(empty_dir);
		write_text_file(empty_dir / "manaclub.log", "");
		write_text_file(empty_dir / "manaclub.log.1", "keep_existing_backup");
		game::init_diagnostics_log(labrador::path_to_utf8(empty_dir));
		CHECK(read_file(empty_dir / "manaclub.log.1").find("keep_existing_backup") !=
			  std::string::npos);
	}

	SUBCASE(
		"record_fatal_error honors explicit pack_id, active-pack fallback, and <unknown> fallback")
	{
		game::init_diagnostics_log(temp_dir_utf8);
		game::set_diagnostics_active_pack("demo");
		CHECK(game::diagnostics_active_pack() == "demo");
		game::record_fatal_error("boom_explicit", "override_pack");
		game::record_fatal_error("boom_active_fallback");
		game::set_diagnostics_active_pack("");
		game::record_fatal_error("boom_unknown_fallback");

		const std::vector<std::string> lines = game::recent_diagnostics_lines();
		REQUIRE(lines.size() == 3u);
		CHECK(lines[0].find("FATAL") != std::string::npos);
		CHECK(lines[0].find("pack=override_pack") != std::string::npos);
		CHECK(lines[0].find("boom_explicit") != std::string::npos);
		CHECK(lines[1].find("pack=demo") != std::string::npos);
		CHECK(lines[1].find("boom_active_fallback") != std::string::npos);
		CHECK(lines[2].find("pack=<unknown>") != std::string::npos);
		CHECK(lines[2].find("boom_unknown_fallback") != std::string::npos);

		const std::string contents = read_file(log_path);
		CHECK(contents.find("pack=demo") != std::string::npos);
		CHECK(contents.find("pack=<unknown>") != std::string::npos);
	}

	SUBCASE(
		"line sanitization truncates >4096 bytes and scrubs NUL, CRLF, controls, and home paths")
	{
		game::init_diagnostics_log(temp_dir_utf8);
		std::string dirty("prefix");
		dirty.push_back('\0');
		dirty.append("mid\r\nline\t\x01 C:\\Users\\alice\\secret ");
		dirty.append(4200u, 'Z');
		game::record_diagnostics_line(dirty);

		const std::vector<std::string> lines = game::recent_diagnostics_lines();
		REQUIRE(lines.size() == 1u);
		const std::string& got = lines.front();
		CHECK(got.find('\0') == std::string::npos);
		CHECK(got.find('\r') == std::string::npos);
		CHECK(got.find('\n') == std::string::npos);
		CHECK(got.find("\\t") != std::string::npos);
		CHECK(got.find("\\x01") != std::string::npos);
		CHECK(got.find("alice") == std::string::npos);
		CHECK(got.find("<HOME>") != std::string::npos);
		CHECK(got.size() <= 4200u);
		CHECK(got.ends_with("..."));
	}

	SUBCASE("init refuses symlinked manaclub.log and symlinked log_dir with trailing separators")
	{
		const std::filesystem::path sym_dir = temp_dir / "sym_case";
		const std::filesystem::path sym_target = temp_dir / "outside_target.txt";
		std::filesystem::create_directories(sym_dir);
		write_text_file(sym_target, "untouched");
		std::error_code sym_ec;
		std::filesystem::create_symlink(sym_target, sym_dir / "manaclub.log", sym_ec);
		if (sym_ec)
		{
			MESSAGE("[SKIP-ENV] Symlink creation unavailable on this host: ", sym_ec.message());
		}
		else
		{
			game::init_diagnostics_log(labrador::path_to_utf8(sym_dir));
			game::record_diagnostics_line("should_not_touch_target");
			CHECK(read_file(sym_target) == "untouched");
			CHECK(game::diagnostics_log_path().empty());
		}

		const std::filesystem::path real_log_dir = temp_dir / "real_log_dir";
		const std::filesystem::path sym_log_dir = temp_dir / "sym_log_dir";
		std::filesystem::create_directories(real_log_dir);
		sym_ec.clear();
		std::filesystem::create_directory_symlink(real_log_dir, sym_log_dir, sym_ec);
		if (sym_ec)
		{
			MESSAGE("[SKIP-ENV] Directory symlink creation unavailable on this host: ",
					sym_ec.message());
		}
		else
		{
			const std::string sym_log_utf8 = labrador::path_to_utf8(sym_log_dir);
			game::init_diagnostics_log(sym_log_utf8 + "/");
			CHECK(game::diagnostics_log_path().empty());
			CHECK_FALSE(std::filesystem::exists(real_log_dir / "manaclub.log"));

			game::init_diagnostics_log(sym_log_utf8 + "/.");
			CHECK(game::diagnostics_log_path().empty());
			CHECK_FALSE(std::filesystem::exists(real_log_dir / "manaclub.log"));

			game::init_diagnostics_log(sym_log_utf8 + "/./");
			CHECK(game::diagnostics_log_path().empty());
			CHECK_FALSE(std::filesystem::exists(real_log_dir / "manaclub.log"));
		}
	}

	SUBCASE("format_diagnostics_report includes metadata, timings, log lines, and empty fallbacks")
	{
		game::DiagnosticsSnapshot snap;
		snap.active_pack_id = "demo";
		snap.save_schema_version = world::current_save_schema_version;
		snap.resume_schema_version = game::current_resume_schema_version;
		snap.platform_label = "Windows";
		snap.display_width = 576;
		snap.display_height = 1024;
		snap.content_scale = 1.5f;
		snap.refresh_hz = 120;
		snap.frame_time_ms = 16.67;
		snap.update_time_ms = 1.25;
		snap.draw_time_ms = 2.50;
		snap.lines = {"[DIAG] sample_one", "[FATAL] sample_two"};

		const std::string report = game::format_diagnostics_report(snap);
		CHECK(report.find("demo") != std::string::npos);
		CHECK(report.find("Windows") != std::string::npos);
		CHECK(report.find("v10") != std::string::npos);
		CHECK(report.find("v5") != std::string::npos);
		CHECK(report.find("576x1024") != std::string::npos);
		CHECK(report.find("1.50") != std::string::npos);
		CHECK(report.find("120 Hz") != std::string::npos);
		CHECK(report.find("16.67") != std::string::npos);
		CHECK(report.find("1.25") != std::string::npos);
		CHECK(report.find("2.50") != std::string::npos);
		CHECK(report.find("[DIAG] sample_one") != std::string::npos);
		CHECK(report.find("[FATAL] sample_two") != std::string::npos);

		const game::DiagnosticsSnapshot empty_snap;
		const std::string empty_report = game::format_diagnostics_report(empty_snap);
		CHECK(empty_report.find("Platform: unknown") != std::string::npos);
		CHECK(empty_report.find("Active Pack: <none>") != std::string::npos);
		CHECK(empty_report.find("Display: unknown") != std::string::npos);
		CHECK(empty_report.find("scale=unknown") != std::string::npos);
		CHECK(empty_report.find("refresh=unknown") != std::string::npos);
		CHECK(empty_report.find("(none)") != std::string::npos);
	}

#if !defined(__EMSCRIPTEN__)
	SUBCASE("shutdown_diagnostics_log clears path, active pack, and ring buffer on native builds")
	{
		game::init_diagnostics_log(temp_dir_utf8);
		game::set_diagnostics_active_pack("demo");
		game::record_diagnostics_line("before_shutdown");
		CHECK_FALSE(game::diagnostics_log_path().empty());
		CHECK_FALSE(game::diagnostics_active_pack().empty());
		CHECK_FALSE(game::recent_diagnostics_lines().empty());

		game::shutdown_diagnostics_log();
		CHECK(game::diagnostics_log_path().empty());
		CHECK(game::diagnostics_active_pack().empty());
		CHECK(game::recent_diagnostics_lines().empty());
	}
#endif
}

namespace
{
std::uint32_t test_crc32(const std::vector<std::uint8_t>& data)
{
	std::uint32_t crc = 0xFFFFFFFFu;
	for (const std::uint8_t byte : data)
	{
		crc ^= byte;
		for (int bit = 0; bit < 8; ++bit)
		{
			crc = (crc & 1u) != 0u ? ((crc >> 1u) ^ 0xEDB88320u) : (crc >> 1u);
		}
	}
	return crc ^ 0xFFFFFFFFu;
}

std::uint32_t test_adler32(const std::vector<std::uint8_t>& data)
{
	std::uint32_t s1 = 1u;
	std::uint32_t s2 = 0u;
	for (const std::uint8_t byte : data)
	{
		s1 = (s1 + byte) % 65521u;
		s2 = (s2 + s1) % 65521u;
	}
	return (s2 << 16u) | s1;
}

void append_u16_le(std::vector<std::uint8_t>& out, std::uint16_t v)
{
	out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
	out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
}

void append_u32_le(std::vector<std::uint8_t>& out, std::uint32_t v)
{
	out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
	out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
	out.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
	out.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
}

void append_u32_be(std::vector<std::uint8_t>& out, std::uint32_t v)
{
	out.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
	out.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
	out.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
	out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

// Emits a valid RFC 1951 raw DEFLATE stream using uncompressed stored blocks (BTYPE=00).
std::vector<std::uint8_t> deflate_store_raw(const std::vector<std::uint8_t>& data)
{
	std::vector<std::uint8_t> out;
	std::size_t offset = 0u;
	do
	{
		const std::size_t chunk = std::min<std::size_t>(65535u, data.size() - offset);
		const bool is_final = (offset + chunk) >= data.size();
		out.push_back(is_final ? 0x01u : 0x00u);
		const auto len = static_cast<std::uint16_t>(chunk);
		const auto nlen = static_cast<std::uint16_t>(~len);
		append_u16_le(out, len);
		append_u16_le(out, nlen);
		out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(offset),
				   data.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
		offset += chunk;
	} while (offset < data.size());
	return out;
}

// Emits a valid RFC 1951 fixed-Huffman DEFLATE stream (BTYPE=01) encoding literal bytes.
std::vector<std::uint8_t> deflate_fixed_huffman(const std::vector<std::uint8_t>& data)
{
	std::vector<std::uint8_t> out;
	std::uint32_t bit_buf = 0u;
	int bit_count = 0;

	const auto write_bits_lsb = [&](std::uint32_t value, int count)
	{
		bit_buf |= (value << static_cast<unsigned>(bit_count));
		bit_count += count;
		while (bit_count >= 8)
		{
			out.push_back(static_cast<std::uint8_t>(bit_buf & 0xFFu));
			bit_buf >>= 8u;
			bit_count -= 8;
		}
	};

	const auto write_huff_msb = [&](std::uint32_t code, int length)
	{
		for (int i = length - 1; i >= 0; --i)
		{
			write_bits_lsb((code >> static_cast<unsigned>(i)) & 1u, 1);
		}
	};

	// BFINAL=1 (1 bit), BTYPE=01 fixed Huffman (2 bits, LSB-first).
	write_bits_lsb(1u, 1);
	write_bits_lsb(1u, 2);

	for (const std::uint8_t byte : data)
	{
		if (byte <= 143u)
		{
			write_huff_msb(0x30u + byte, 8);
		}
		else
		{
			write_huff_msb(0x190u + (byte - 144u), 9);
		}
	}
	// End-of-block symbol 256 -> 7 zero bits.
	write_huff_msb(0u, 7);

	if (bit_count > 0)
	{
		out.push_back(static_cast<std::uint8_t>(bit_buf & 0xFFu));
	}
	return out;
}

void append_png_chunk(std::vector<std::uint8_t>& out, const char type[4],
					  const std::vector<std::uint8_t>& payload)
{
	append_u32_be(out, static_cast<std::uint32_t>(payload.size()));
	std::vector<std::uint8_t> crc_input;
	crc_input.reserve(4u + payload.size());
	crc_input.insert(crc_input.end(), type, type + 4);
	crc_input.insert(crc_input.end(), payload.begin(), payload.end());
	out.insert(out.end(), crc_input.begin(), crc_input.end());
	append_u32_be(out, test_crc32(crc_input));
}

std::vector<std::uint8_t> make_rgba_png(std::uint32_t width, std::uint32_t height,
										const std::vector<std::uint8_t>& rgba_pixels)
{
	std::vector<std::uint8_t> png = {137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u};

	std::vector<std::uint8_t> ihdr;
	append_u32_be(ihdr, width);
	append_u32_be(ihdr, height);
	ihdr.push_back(8u); // bit depth
	ihdr.push_back(6u); // RGBA
	ihdr.push_back(0u); // compression
	ihdr.push_back(0u); // filter
	ihdr.push_back(0u); // interlace
	append_png_chunk(png, "IHDR", ihdr);

	const std::size_t row_bytes = static_cast<std::size_t>(width) * 4u;
	std::vector<std::uint8_t> scanlines;
	scanlines.reserve((row_bytes + 1u) * static_cast<std::size_t>(height));
	for (std::uint32_t y = 0u; y < height; ++y)
	{
		scanlines.push_back(0u); // filter type: None
		const std::size_t row_off = static_cast<std::size_t>(y) * row_bytes;
		scanlines.insert(scanlines.end(),
						 rgba_pixels.begin() + static_cast<std::ptrdiff_t>(row_off),
						 rgba_pixels.begin() + static_cast<std::ptrdiff_t>(row_off + row_bytes));
	}

	std::vector<std::uint8_t> zlib_data;
	zlib_data.push_back(0x78u);
	zlib_data.push_back(0x01u);
	const std::vector<std::uint8_t> deflated = deflate_store_raw(scanlines);
	zlib_data.insert(zlib_data.end(), deflated.begin(), deflated.end());
	append_u32_be(zlib_data, test_adler32(scanlines));
	append_png_chunk(png, "IDAT", zlib_data);

	append_png_chunk(png, "IEND", {});
	return png;
}

std::vector<std::uint8_t> to_bytes(const std::string& text)
{
	return std::vector<std::uint8_t>(text.begin(), text.end());
}

struct ZipTestEntry
{
	std::string name;
	std::vector<std::uint8_t> data;
	std::uint16_t method = 0u; // 0 = STORE, 8 = DEFLATE
	std::uint16_t flags = 0u;
	std::uint16_t version_made_by = 0x0314u;
	std::uint32_t external_attr = (0x8000u << 16u);
	std::optional<std::uint32_t> crc_override{};
	std::vector<std::uint8_t> cd_extra{};
	std::optional<std::uint32_t> comp_size_override{};
	std::optional<std::uint32_t> uncomp_size_override{};
	std::optional<std::uint16_t> lh_flags_override{};
	std::optional<std::uint16_t> lh_method_override{};
	std::optional<std::uint32_t> local_offset_override{};
	std::optional<std::uint16_t> disk_start_override{};
	std::optional<std::vector<std::uint8_t>> raw_payload_override{};
};

struct ZipArchiveOptions
{
	std::uint16_t disk_num = 0u;
	std::uint16_t cd_disk = 0u;
	std::optional<std::uint16_t> total_entries_override{};
	std::optional<std::uint32_t> cd_size_override{};
	std::optional<std::uint32_t> cd_offset_override{};
	bool prepend_zip64_locator = false;
};

std::vector<std::uint8_t> build_zip_archive(const std::vector<ZipTestEntry>& entries,
											const ZipArchiveOptions& opts = {})
{
	struct WrittenMeta
	{
		std::uint32_t local_offset = 0u;
		std::uint32_t crc = 0u;
		std::uint32_t comp_size = 0u;
		std::uint32_t uncomp_size = 0u;
	};

	std::vector<std::uint8_t> zip;
	std::vector<WrittenMeta> metas;
	metas.reserve(entries.size());

	for (const ZipTestEntry& e : entries)
	{
		const std::vector<std::uint8_t> payload =
			e.raw_payload_override.has_value()
				? *e.raw_payload_override
				: ((e.method == 8u) ? deflate_fixed_huffman(e.data) : e.data);
		const std::uint32_t crc = e.crc_override.has_value()
									  ? *e.crc_override
									  : (e.data.empty() ? 0u : test_crc32(e.data));

		WrittenMeta meta;
		meta.local_offset =
			e.local_offset_override.value_or(static_cast<std::uint32_t>(zip.size()));
		meta.crc = crc;
		meta.comp_size = e.comp_size_override.value_or(static_cast<std::uint32_t>(payload.size()));
		meta.uncomp_size =
			e.uncomp_size_override.value_or(static_cast<std::uint32_t>(e.data.size()));
		metas.push_back(meta);

		// Local file header (30 bytes + filename).
		append_u32_le(zip, 0x04034b50u);
		append_u16_le(zip, 20u);
		append_u16_le(zip, e.lh_flags_override.value_or(e.flags));
		append_u16_le(zip, e.lh_method_override.value_or(e.method));
		append_u16_le(zip, 0u); // mod time
		append_u16_le(zip, 0u); // mod date
		append_u32_le(zip, meta.crc);
		append_u32_le(zip, meta.comp_size);
		append_u32_le(zip, meta.uncomp_size);
		append_u16_le(zip, static_cast<std::uint16_t>(e.name.size()));
		append_u16_le(zip, 0u); // extra len
		zip.insert(zip.end(), e.name.begin(), e.name.end());
		zip.insert(zip.end(), payload.begin(), payload.end());
	}

	const std::uint32_t cd_offset = static_cast<std::uint32_t>(zip.size());
	for (std::size_t i = 0u; i < entries.size(); ++i)
	{
		const ZipTestEntry& e = entries[i];
		const WrittenMeta& meta = metas[i];
		append_u32_le(zip, 0x02014b50u);
		append_u16_le(zip, e.version_made_by);
		append_u16_le(zip, 20u); // version needed
		append_u16_le(zip, e.flags);
		append_u16_le(zip, e.method);
		append_u16_le(zip, 0u); // mod time
		append_u16_le(zip, 0u); // mod date
		append_u32_le(zip, meta.crc);
		append_u32_le(zip, meta.comp_size);
		append_u32_le(zip, meta.uncomp_size);
		append_u16_le(zip, static_cast<std::uint16_t>(e.name.size()));
		append_u16_le(zip, static_cast<std::uint16_t>(e.cd_extra.size()));
		append_u16_le(zip, 0u);									// comment len
		append_u16_le(zip, e.disk_start_override.value_or(0u)); // disk start
		append_u16_le(zip, 0u);									// internal attr
		append_u32_le(zip, e.external_attr);
		append_u32_le(zip, meta.local_offset);
		zip.insert(zip.end(), e.name.begin(), e.name.end());
		zip.insert(zip.end(), e.cd_extra.begin(), e.cd_extra.end());
	}

	const std::uint32_t cd_size = static_cast<std::uint32_t>(zip.size()) - cd_offset;
	if (opts.prepend_zip64_locator)
	{
		// 20-byte ZIP64 End of Central Directory Locator signature header.
		append_u32_le(zip, 0x07064b50u);
		append_u32_le(zip, 0u);
		append_u32_le(zip, 0u);
		append_u32_le(zip, 0u);
		append_u32_le(zip, 1u);
	}
	const std::uint16_t entry_count =
		opts.total_entries_override.value_or(static_cast<std::uint16_t>(entries.size()));
	append_u32_le(zip, 0x06054b50u);
	append_u16_le(zip, opts.disk_num);
	append_u16_le(zip, opts.cd_disk);
	append_u16_le(zip, entry_count);
	append_u16_le(zip, entry_count);
	append_u32_le(zip, opts.cd_size_override.value_or(cd_size));
	append_u32_le(zip, opts.cd_offset_override.value_or(cd_offset));
	append_u16_le(zip, 0u); // comment len
	return zip;
}

std::vector<std::uint8_t> make_ihdr_only_png(std::uint32_t width, std::uint32_t height)
{
	std::vector<std::uint8_t> png = {137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u};
	std::vector<std::uint8_t> ihdr;
	append_u32_be(ihdr, width);
	append_u32_be(ihdr, height);
	ihdr.push_back(8u); // bit depth
	ihdr.push_back(6u); // RGBA
	ihdr.push_back(0u);
	ihdr.push_back(0u);
	ihdr.push_back(0u);
	append_png_chunk(png, "IHDR", ihdr);
	append_png_chunk(png, "IEND", {});
	return png;
}

std::vector<ZipTestEntry> make_minimal_pack_entries(const std::string& pack_id,
													const std::string& display_name,
													const std::string& prefix = "",
													bool deflate_some = false)
{
	const std::string pack_json =
		R"({
  "schema_version": 1,
  "id": ")" +
		pack_id + R"(",
  "display_name": ")" +
		display_name + R"(",
  "currency_name": "Coins",
  "min_deck_size": 12,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_ember"]
})";
	const std::string palette_json = R"({
  "name": "Ember Slate 256",
  "max_colors": 256,
  "bg_hex": "141824",
  "panel_hex": "22293b",
  "border_hex": "687a9c",
  "accent_hex": "f2c14e",
  "text_hex": "f4f1ea"
})";
	const std::string cards_json = R"({
  "cards": [
    {
      "id": "mp_mountain",
      "name": "Ash Ridge",
      "cost": "",
      "type": "land",
      "rarity": "common",
      "subtypes": ["Basic", "Mountain"],
      "produces": "R",
      "rules_text": "Tap: Add R."
    },
    {
      "id": "mp_scout",
      "name": "Cinder Runner",
      "cost": "1R",
      "type": "creature",
      "rarity": "common",
      "subtypes": ["Scout"],
      "power": 2,
      "toughness": 1,
      "keywords": ["haste"],
      "rules_text": "Haste."
    },
    {
      "id": "mp_spark",
      "name": "Ember Bolt",
      "cost": "R",
      "type": "instant",
      "rarity": "uncommon",
      "effect": { "kind": "deal_damage", "amount": 2, "target": "any" },
      "rules_text": "Deal 2 damage to any target."
    },
    {
      "id": "mp_drake",
      "name": "Ridgewing Drake",
      "cost": "3R",
      "type": "creature",
      "rarity": "rare",
      "subtypes": ["Drake"],
      "power": 4,
      "toughness": 3,
      "keywords": ["flying"],
      "rules_text": "Flying."
    }
  ]
})";
	const std::string decks_json = R"({
  "decks": [
    {
      "id": "starter_ember",
      "name": "Ember Starter",
      "archetype_tag": "Aggro",
      "difficulty_tag": "Easy",
      "summary": "Fast hasty attackers backed by direct burn.",
      "cards": [
        { "card_id": "mp_mountain", "count": 5 },
        { "card_id": "mp_scout", "count": 4 },
        { "card_id": "mp_spark", "count": 2 },
        { "card_id": "mp_drake", "count": 1 }
      ]
    }
  ]
})";
	const std::string clubs_json = R"({
  "clubs": [
    {
      "id": "ember_club",
      "name": "Ember Hall",
      "badge_name": "Ember Badge",
      "required_badges": 0,
      "is_champion": true,
      "npcs": [
        {
          "id": "ember_lead",
          "name": "Kira",
          "title": "Club Captain",
          "role": "champion",
          "deck_id": "starter_ember",
          "greeting": "Ready for a quick match?",
          "victory_line": "Sharp play!",
          "defeat_line": "Rematch anytime.",
          "reward_currency": 50
        }
      ]
    }
  ]
})";

	const std::uint16_t alt_method = deflate_some ? 8u : 0u;
	return {
		ZipTestEntry{prefix + "pack.json", to_bytes(pack_json), alt_method},
		ZipTestEntry{prefix + "palette.json", to_bytes(palette_json), 0u},
		ZipTestEntry{prefix + "cards.json", to_bytes(cards_json), alt_method},
		ZipTestEntry{prefix + "decks.json", to_bytes(decks_json), 0u},
		ZipTestEntry{prefix + "clubs.json", to_bytes(clubs_json), alt_method},
	};
}

bool has_dot_temp_dirs(const std::filesystem::path& packs_root)
{
	std::error_code ec;
	if (!std::filesystem::exists(packs_root, ec) || ec)
	{
		return false;
	}
	for (const auto& entry : std::filesystem::directory_iterator(packs_root, ec))
	{
		const std::string name = labrador::path_to_utf8(entry.path().filename());
		if (name.rfind(".staging_", 0u) == 0u || name.rfind(".old_", 0u) == 0u ||
			name.rfind(".incoming_", 0u) == 0u)
		{
			return true;
		}
	}
	return false;
}

} // namespace

TEST_CASE("zip_import path safety and extension allowlist helpers")
{
	std::string norm;
	CHECK(game::is_safe_pack_relative_path("pack.json", &norm));
	CHECK(norm == "pack.json");
	CHECK(game::is_safe_pack_relative_path("art\\cards\\hero.png", &norm));
	CHECK(norm == "art/cards/hero.png");

	CHECK_FALSE(game::is_safe_pack_relative_path(""));
	CHECK_FALSE(game::is_safe_pack_relative_path("../evil.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("a/../../b.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("a\\..\\b.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("/abs.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("\\abs.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("C:evil.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("pack.json:ads"));
	CHECK_FALSE(game::is_safe_pack_relative_path("CON"));
	CHECK_FALSE(game::is_safe_pack_relative_path("sub/lpt1.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("dir/"));
	CHECK_FALSE(game::is_safe_pack_relative_path("a//b.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("a/./b.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("bad.json."));
	CHECK_FALSE(game::is_safe_pack_relative_path("bad.json "));
	CHECK_FALSE(game::is_safe_pack_relative_path("dir /pack.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path(std::string("bad\x01.json", 9)));
	CHECK_FALSE(game::is_safe_pack_relative_path(std::string("bad\x7F.json", 9)));
	CHECK_FALSE(game::is_safe_pack_relative_path("a<b.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("a>b.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("a\"b.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("a|b.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("a?b.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("a*b.json"));
	// Invalid UTF-8 sequences (overlong, invalid lead byte, UTF-16 surrogate).
	CHECK_FALSE(game::is_safe_pack_relative_path("\xC0\xAF.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("\xFF.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path("\xED\xA0\x80.json"));
	// Length boundary: 240 bytes allowed, 241 bytes rejected.
	CHECK(game::is_safe_pack_relative_path(std::string(235u, 'a') + ".json"));
	CHECK_FALSE(game::is_safe_pack_relative_path(std::string(236u, 'a') + ".json"));
	// Segment boundary: 16 segments allowed, 17 segments rejected.
	std::string seg16;
	for (int s = 0; s < 15; ++s)
	{
		seg16 += "d/";
	}
	CHECK(game::is_safe_pack_relative_path(seg16 + "a.json"));
	CHECK_FALSE(game::is_safe_pack_relative_path(seg16 + "x/a.json"));

	CHECK(game::is_allowed_pack_extension("pack.json"));
	CHECK(game::is_allowed_pack_extension("art/icon.png"));
	CHECK(game::is_allowed_pack_extension("audio/theme.ogg"));
	CHECK_FALSE(game::is_allowed_pack_extension("art/ICON.PNG"));
	CHECK_FALSE(game::is_allowed_pack_extension("audio/Theme.Ogg"));
	CHECK_FALSE(game::is_allowed_pack_extension("tool.exe"));
	CHECK_FALSE(game::is_allowed_pack_extension("script.js"));
	CHECK_FALSE(game::is_allowed_pack_extension("page.html"));
	CHECK_FALSE(game::is_allowed_pack_extension("notes.txt"));
	CHECK_FALSE(game::is_allowed_pack_extension("README"));
	CHECK_FALSE(game::is_allowed_pack_extension(".json"));
}

TEST_CASE("zip_import extracts valid root and wrapped packs with STORE, DEFLATE, and 256-color PNG")
{
	TempDirGuard tmp("manaclub_zip_valid_test");
	const std::filesystem::path packs_root = tmp.dir / "packs";
	const std::string packs_root_utf8 = labrador::path_to_utf8(packs_root);

	SUBCASE("root pack.json with mixed STORE/DEFLATE and <=256-color PNG commits cleanly")
	{
		std::vector<ZipTestEntry> entries =
			make_minimal_pack_entries("zip_root_pack", "Zip Root Pack", "", true);
		const std::vector<std::uint8_t> two_color_rgba = {
			20u, 24u, 36u, 255u, 242u, 193u, 78u, 255u, 242u, 193u, 78u, 255u, 20u, 24u, 36u, 255u,
		};
		entries.push_back(ZipTestEntry{"art/tiny.png", make_rgba_png(2u, 2u, two_color_rgba), 8u});

		const std::vector<std::uint8_t> archive = build_zip_archive(entries);
		const game::ZipImportResult res = game::import_pack_zip_bytes(archive, packs_root_utf8);
		INFO(res.error);
		REQUIRE(res.ok);
		CHECK(res.pack_id == "zip_root_pack");
		CHECK(res.file_count == 6u);
		CHECK(std::filesystem::exists(packs_root / "zip_root_pack" / "pack.json"));
		CHECK(std::filesystem::exists(packs_root / "zip_root_pack" / "art" / "tiny.png"));
		CHECK_FALSE(has_dot_temp_dirs(packs_root));
	}

	SUBCASE("single top-level wrapper folder is stripped cleanly and import_pack_zip_file succeeds")
	{
		std::vector<ZipTestEntry> entries;
		entries.push_back(ZipTestEntry{"my_wrapper/", {}, 0u, 0u, 0x0314u, (0x4000u << 16u)});
		const std::vector<ZipTestEntry> pack_entries =
			make_minimal_pack_entries("zip_wrap_pack", "Zip Wrap Pack", "my_wrapper/", true);
		entries.insert(entries.end(), pack_entries.begin(), pack_entries.end());

		const std::filesystem::path zip_path = tmp.dir / "wrapped.zip";
		{
			const std::vector<std::uint8_t> archive = build_zip_archive(entries);
			std::ofstream out(zip_path, std::ios::binary | std::ios::trunc);
			out.write(reinterpret_cast<const char*>(archive.data()),
					  static_cast<std::streamsize>(archive.size()));
		}

		const game::ZipImportResult res =
			game::import_pack_zip_file(labrador::path_to_utf8(zip_path), packs_root_utf8);
		INFO(res.error);
		REQUIRE(res.ok);
		CHECK(res.pack_id == "zip_wrap_pack");
		CHECK(res.file_count == 5u);
		CHECK(std::filesystem::exists(packs_root / "zip_wrap_pack" / "pack.json"));
		CHECK_FALSE(std::filesystem::exists(packs_root / "zip_wrap_pack" / "my_wrapper"));
		CHECK_FALSE(has_dot_temp_dirs(packs_root));
	}
}

TEST_CASE("zip_import rejects path traversal, disallowed extensions, >256-color PNGs, bad "
		  "manifests, and demo collisions")
{
	TempDirGuard tmp("manaclub_zip_reject_test");
	const std::filesystem::path packs_root = tmp.dir / "packs";
	std::error_code ec;
	std::filesystem::create_directories(packs_root, ec);
	const std::string packs_root_utf8 = labrador::path_to_utf8(packs_root);

	SUBCASE("path traversal entries rejected with zero files written")
	{
		for (const std::string bad_path : {"../evil.json", "/abs.json", "a\\..\\b.json"})
		{
			std::vector<ZipTestEntry> entries = make_minimal_pack_entries("trav_pack", "Trav Pack");
			entries.push_back(ZipTestEntry{bad_path, to_bytes("{}"), 0u});
			const game::ZipImportResult res =
				game::import_pack_zip_bytes(build_zip_archive(entries), packs_root_utf8);
			CHECK_FALSE(res.ok);
			CHECK_FALSE(res.error.empty());
			CHECK(std::filesystem::is_empty(packs_root));
			CHECK_FALSE(std::filesystem::exists(tmp.dir / "evil.json"));
		}
	}

	SUBCASE("disallowed extensions rejected with zero files written")
	{
		for (const std::string bad_name : {"payload.exe", "script.js", "page.html", "readme.txt"})
		{
			std::vector<ZipTestEntry> entries = make_minimal_pack_entries("ext_pack", "Ext Pack");
			entries.push_back(ZipTestEntry{bad_name, to_bytes("data"), 0u});
			const game::ZipImportResult res =
				game::import_pack_zip_bytes(build_zip_archive(entries), packs_root_utf8);
			CHECK_FALSE(res.ok);
			CHECK(res.error.find("extension") != std::string::npos);
			CHECK(std::filesystem::is_empty(packs_root));
		}
	}

	SUBCASE(">256-color RGBA PNG rejected with rollback and zero leftover staging dirs")
	{
		constexpr std::uint32_t dim = 17u; // 289 unique colors > 256
		std::vector<std::uint8_t> rgba;
		rgba.reserve(dim * dim * 4u);
		for (std::uint32_t i = 0u; i < dim * dim; ++i)
		{
			rgba.push_back(static_cast<std::uint8_t>(i & 0xFFu));
			rgba.push_back(static_cast<std::uint8_t>((i >> 8u) & 0xFFu));
			rgba.push_back(static_cast<std::uint8_t>((i * 37u) & 0xFFu));
			rgba.push_back(255u);
		}
		std::vector<ZipTestEntry> entries =
			make_minimal_pack_entries("png_overflow", "PNG Overflow");
		entries.push_back(
			ZipTestEntry{"art/too_many_colors.png", make_rgba_png(dim, dim, rgba), 0u});

		const game::ZipImportResult res =
			game::import_pack_zip_bytes(build_zip_archive(entries), packs_root_utf8);
		CHECK_FALSE(res.ok);
		CHECK(res.error.find("256-color") != std::string::npos);
		CHECK_FALSE(std::filesystem::exists(packs_root / "png_overflow"));
		CHECK_FALSE(has_dot_temp_dirs(packs_root));
	}

	SUBCASE("invalid pack.json (unknown key or missing required field) fails with diagnostic error")
	{
		std::vector<ZipTestEntry> unknown_entries =
			make_minimal_pack_entries("bad_manifest_a", "Bad A");
		unknown_entries[0].data = to_bytes(R"({
  "schema_version": 1,
  "id": "bad_manifest_a",
  "display_name": "Bad A",
  "currency_name": "Coins",
  "min_deck_size": 12,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_ember"],
  "unexpected_key": true
})");
		const game::ZipImportResult res_unknown =
			game::import_pack_zip_bytes(build_zip_archive(unknown_entries), packs_root_utf8);
		CHECK_FALSE(res_unknown.ok);
		CHECK(res_unknown.error.find("unexpected_key") != std::string::npos);
		CHECK_FALSE(has_dot_temp_dirs(packs_root));

		std::vector<ZipTestEntry> missing_entries =
			make_minimal_pack_entries("bad_manifest_b", "Bad B");
		missing_entries[0].data = to_bytes(R"({
  "schema_version": 1,
  "id": "bad_manifest_b",
  "currency_name": "Coins",
  "min_deck_size": 12,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_ember"]
})");
		const game::ZipImportResult res_missing =
			game::import_pack_zip_bytes(build_zip_archive(missing_entries), packs_root_utf8);
		CHECK_FALSE(res_missing.ok);
		CHECK(res_missing.error.find("display_name") != std::string::npos);
		CHECK_FALSE(has_dot_temp_dirs(packs_root));
	}

	SUBCASE("demo and builtin pack ID collisions rejected cleanly")
	{
		const auto demo_entries = make_minimal_pack_entries("demo", "Fake Demo");
		const game::ZipImportResult res_demo =
			game::import_pack_zip_bytes(build_zip_archive(demo_entries), packs_root_utf8);
		CHECK_FALSE(res_demo.ok);
		CHECK(res_demo.error.find("demo") != std::string::npos);
		CHECK_FALSE(std::filesystem::exists(packs_root / "demo"));
		CHECK_FALSE(has_dot_temp_dirs(packs_root));

		const auto builtin_entries = make_minimal_pack_entries("custom_builtin", "Fake Builtin");
		const game::ZipImportResult res_builtin = game::import_pack_zip_bytes(
			build_zip_archive(builtin_entries), packs_root_utf8, {"custom_builtin"});
		CHECK_FALSE(res_builtin.ok);
		CHECK(res_builtin.error.find("custom_builtin") != std::string::npos);
		CHECK_FALSE(has_dot_temp_dirs(packs_root));
	}

	SUBCASE("archive security guards reject bad CRC, symlinks, encryption, unsupported method, and "
			"manifest count")
	{
		// CRC-32 mismatch
		auto bad_crc = make_minimal_pack_entries("crc_pack", "CRC Pack");
		bad_crc[0].crc_override = 0xDEADBEEFu;
		const auto res_crc =
			game::import_pack_zip_bytes(build_zip_archive(bad_crc), packs_root_utf8);
		CHECK_FALSE(res_crc.ok);
		CHECK(res_crc.error.find("CRC-32") != std::string::npos);

		// Symlink entry (Unix S_IFLNK)
		auto sym_entries = make_minimal_pack_entries("sym_pack", "Sym Pack");
		sym_entries[0].external_attr = (0xA000u << 16u);
		const auto res_sym =
			game::import_pack_zip_bytes(build_zip_archive(sym_entries), packs_root_utf8);
		CHECK_FALSE(res_sym.ok);
		CHECK(res_sym.error.find("Symlink") != std::string::npos);

		// Encrypted flag
		auto enc_entries = make_minimal_pack_entries("enc_pack", "Enc Pack");
		enc_entries[0].flags = 0x0001u;
		const auto res_enc =
			game::import_pack_zip_bytes(build_zip_archive(enc_entries), packs_root_utf8);
		CHECK_FALSE(res_enc.ok);
		CHECK(res_enc.error.find("Encrypted") != std::string::npos);

		// Unsupported compression method
		auto method_entries = make_minimal_pack_entries("meth_pack", "Meth Pack");
		method_entries[0].method = 99u;
		const auto res_method =
			game::import_pack_zip_bytes(build_zip_archive(method_entries), packs_root_utf8);
		CHECK_FALSE(res_method.ok);
		CHECK(res_method.error.find("Unsupported compression") != std::string::npos);

		// Missing pack.json
		const std::vector<ZipTestEntry> missing_manifest = {
			ZipTestEntry{"palette.json", to_bytes("{}"), 0u},
		};
		const auto res_no_manifest =
			game::import_pack_zip_bytes(build_zip_archive(missing_manifest), packs_root_utf8);
		CHECK_FALSE(res_no_manifest.ok);
		CHECK(res_no_manifest.error.find("missing pack.json") != std::string::npos);

		// Duplicate pack.json
		auto dup_manifest = make_minimal_pack_entries("dup_pack", "Dup Pack");
		dup_manifest.push_back(ZipTestEntry{"sub/pack.json", dup_manifest[0].data, 0u});
		const auto res_dup =
			game::import_pack_zip_bytes(build_zip_archive(dup_manifest), packs_root_utf8);
		CHECK_FALSE(res_dup.ok);
		CHECK(res_dup.error.find("multiple pack.json") != std::string::npos);

		CHECK_FALSE(has_dot_temp_dirs(packs_root));
	}

	SUBCASE(
		"archive-bomb, ZIP64, multi-disk, cap, header-mismatch, wrapper, duplicate, and PNG guards")
	{
		// Deflated uncomp_size mismatch (both larger and smaller than inflated output).
		auto deflate_mismatch = make_minimal_pack_entries("def_mm", "Deflate MM", "", true);
		deflate_mismatch[0].uncomp_size_override =
			static_cast<std::uint32_t>(deflate_mismatch[0].data.size() + 1u);
		const auto res_def_mm =
			game::import_pack_zip_bytes(build_zip_archive(deflate_mismatch), packs_root_utf8);
		CHECK_FALSE(res_def_mm.ok);
		CHECK(res_def_mm.error.find("does not match") != std::string::npos);

		// STORE comp_size != uncomp_size mismatch.
		auto store_mismatch = make_minimal_pack_entries("sto_mm", "Store MM");
		store_mismatch[1].uncomp_size_override =
			static_cast<std::uint32_t>(store_mismatch[1].data.size() + 2u);
		const auto res_sto_mm =
			game::import_pack_zip_bytes(build_zip_archive(store_mismatch), packs_root_utf8);
		CHECK_FALSE(res_sto_mm.ok);
		CHECK(res_sto_mm.error.find("mismatched") != std::string::npos);

		// Overlapping local-header/payload intervals.
		auto overlap_entries = make_minimal_pack_entries("ovlp_pack", "Overlap");
		overlap_entries[1].local_offset_override = 0u;
		const auto res_ovlp =
			game::import_pack_zip_bytes(build_zip_archive(overlap_entries), packs_root_utf8);
		CHECK_FALSE(res_ovlp.ok);
		CHECK(res_ovlp.error.find("overlapping") != std::string::npos);

		// ZIP64 locator immediately preceding EOCD.
		const auto z64_loc = make_minimal_pack_entries("z64_loc", "Z64 Loc");
		ZipArchiveOptions z64_loc_opts;
		z64_loc_opts.prepend_zip64_locator = true;
		const auto res_z64_loc =
			game::import_pack_zip_bytes(build_zip_archive(z64_loc, z64_loc_opts), packs_root_utf8);
		CHECK_FALSE(res_z64_loc.ok);
		CHECK(res_z64_loc.error.find("ZIP64") != std::string::npos);

		// ZIP64 EOCD sentinel (total_entries == 0xFFFF).
		ZipArchiveOptions z64_sent_opts;
		z64_sent_opts.total_entries_override = 0xFFFFu;
		const auto res_z64_sent =
			game::import_pack_zip_bytes(build_zip_archive(z64_loc, z64_sent_opts), packs_root_utf8);
		CHECK_FALSE(res_z64_sent.ok);
		CHECK(res_z64_sent.error.find("ZIP64") != std::string::npos);

		// ZIP64 central-directory extra field (header ID 0x0001).
		auto z64_extra = make_minimal_pack_entries("z64_ex", "Z64 Extra");
		z64_extra[0].cd_extra = {0x01u, 0x00u, 0x00u, 0x00u};
		const auto res_z64_ex =
			game::import_pack_zip_bytes(build_zip_archive(z64_extra), packs_root_utf8);
		CHECK_FALSE(res_z64_ex.ok);
		CHECK(res_z64_ex.error.find("ZIP64") != std::string::npos);

		// Multi-disk EOCD and entry rejection.
		ZipArchiveOptions md_opts;
		md_opts.disk_num = 1u;
		const auto res_md_eocd =
			game::import_pack_zip_bytes(build_zip_archive(z64_loc, md_opts), packs_root_utf8);
		CHECK_FALSE(res_md_eocd.ok);
		CHECK(res_md_eocd.error.find("Multi-disk") != std::string::npos);
		auto md_entry = make_minimal_pack_entries("md_ent", "MD Entry");
		md_entry[0].disk_start_override = 1u;
		const auto res_md_ent =
			game::import_pack_zip_bytes(build_zip_archive(md_entry), packs_root_utf8);
		CHECK_FALSE(res_md_ent.ok);
		CHECK(res_md_ent.error.find("Multi-disk") != std::string::npos);

		// Archive size cap (>24 MiB).
		const std::vector<std::uint8_t> huge_archive(game::max_zip_archive_bytes + 1u, 0u);
		const auto res_huge = game::import_pack_zip_bytes(huge_archive, packs_root_utf8);
		CHECK_FALSE(res_huge.ok);
		CHECK(res_huge.error.find("24 MiB") != std::string::npos);

		// Entry count cap (>1024 entries).
		std::vector<ZipTestEntry> many_entries;
		many_entries.reserve(game::max_zip_entries + 1u);
		for (std::size_t idx = 0u; idx < game::max_zip_entries + 1u; ++idx)
		{
			many_entries.push_back(ZipTestEntry{"f" + std::to_string(idx) + ".json", {}, 0u});
		}
		const auto res_many =
			game::import_pack_zip_bytes(build_zip_archive(many_entries), packs_root_utf8);
		CHECK_FALSE(res_many.ok);
		CHECK(res_many.error.find("1024") != std::string::npos);

		// Per-entry uncompressed cap (>8 MiB header claim).
		auto big_entry = make_minimal_pack_entries("big_ent", "Big Ent");
		big_entry[0].uncomp_size_override =
			static_cast<std::uint32_t>(game::max_zip_entry_uncompressed_bytes + 1u);
		const auto res_big_ent =
			game::import_pack_zip_bytes(build_zip_archive(big_entry), packs_root_utf8);
		CHECK_FALSE(res_big_ent.ok);
		CHECK(res_big_ent.error.find("8 MiB") != std::string::npos);

		// Total uncompressed cap (>32 MiB cumulative header claim: 5 * 7 MiB = 35 MiB).
		auto big_total = make_minimal_pack_entries("big_tot", "Big Tot");
		for (ZipTestEntry& e : big_total)
		{
			e.uncomp_size_override = 7u * 1024u * 1024u;
		}
		const auto res_big_tot =
			game::import_pack_zip_bytes(build_zip_archive(big_total), packs_root_utf8);
		CHECK_FALSE(res_big_tot.ok);
		CHECK(res_big_tot.error.find("32 MiB") != std::string::npos);

		// Compression ratio bomb guard (>200:1 on >64 KiB declared uncompressed).
		auto ratio_bomb = make_minimal_pack_entries("bomb_pack", "Bomb", "", true);
		ratio_bomb[0].uncomp_size_override = 100u * 1024u;
		ratio_bomb[0].comp_size_override = 10u;
		ratio_bomb[0].raw_payload_override = std::vector<std::uint8_t>(10u, 0u);
		const auto res_ratio =
			game::import_pack_zip_bytes(build_zip_archive(ratio_bomb), packs_root_utf8);
		CHECK_FALSE(res_ratio.ok);
		CHECK(res_ratio.error.find("compression ratio") != std::string::npos);

		// Local-header encrypted flag & method mismatch.
		auto lh_enc = make_minimal_pack_entries("lh_enc", "LH Enc");
		lh_enc[0].lh_flags_override = 0x0001u;
		const auto res_lh_enc =
			game::import_pack_zip_bytes(build_zip_archive(lh_enc), packs_root_utf8);
		CHECK_FALSE(res_lh_enc.ok);
		CHECK(res_lh_enc.error.find("Encrypted") != std::string::npos);

		auto lh_meth = make_minimal_pack_entries("lh_meth", "LH Meth");
		lh_meth[0].lh_method_override = 8u;
		const auto res_lh_meth =
			game::import_pack_zip_bytes(build_zip_archive(lh_meth), packs_root_utf8);
		CHECK_FALSE(res_lh_meth.ok);
		CHECK(res_lh_meth.error.find("method mismatch") != std::string::npos);

		// Case-insensitive duplicate path.
		auto ci_dup = make_minimal_pack_entries("ci_dup", "CI Dup");
		ci_dup.push_back(ZipTestEntry{"Palette.json", ci_dup[1].data, 0u});
		const auto res_ci_dup =
			game::import_pack_zip_bytes(build_zip_archive(ci_dup), packs_root_utf8);
		CHECK_FALSE(res_ci_dup.ok);
		CHECK(res_ci_dup.error.find("duplicate") != std::string::npos);

		// Files outside single top-level wrapper directory.
		auto outside_wrap = make_minimal_pack_entries("wrap_mix", "Wrap Mix", "wrap/");
		outside_wrap.push_back(ZipTestEntry{"stray.json", to_bytes("{}"), 0u});
		const auto res_outside =
			game::import_pack_zip_bytes(build_zip_archive(outside_wrap), packs_root_utf8);
		CHECK_FALSE(res_outside.ok);
		CHECK(res_outside.error.find("outside wrapper") != std::string::npos);

		// Deeply nested pack.json (>1 directory level).
		auto deep_manifest = make_minimal_pack_entries("deep_pack", "Deep Pack", "a/b/");
		const auto res_deep =
			game::import_pack_zip_bytes(build_zip_archive(deep_manifest), packs_root_utf8);
		CHECK_FALSE(res_deep.ok);
		CHECK(res_deep.error.find("single top-level") != std::string::npos);

		// PNG rejections: empty, corrupt bytes, 0-dimension, >4096 dim, >4 MP, corrupt IDAT.
		auto add_png_and_import =
			[&](const std::string& pid, const std::vector<std::uint8_t>& png_bytes)
		{
			auto pe = make_minimal_pack_entries(pid, pid);
			pe.push_back(ZipTestEntry{"art/bad.png", png_bytes, 0u});
			return game::import_pack_zip_bytes(build_zip_archive(pe), packs_root_utf8);
		};
		const auto res_png_empty = add_png_and_import("png_empty", {});
		CHECK_FALSE(res_png_empty.ok);
		CHECK(res_png_empty.error.find("empty") != std::string::npos);

		const auto res_png_garbage = add_png_and_import("png_garbage", to_bytes("not a png file"));
		CHECK_FALSE(res_png_garbage.ok);
		CHECK(res_png_garbage.error.find("invalid") != std::string::npos);

		// lodepng_inspect rejects zero-width PNG IHDR per spec before the dimension range check.
		const auto res_png_zero = add_png_and_import("png_zero", make_ihdr_only_png(0u, 1u));
		CHECK_FALSE(res_png_zero.ok);
		CHECK(res_png_zero.error.find("PNG 'art/bad.png' is invalid:") != std::string::npos);

		const auto res_png_dim = add_png_and_import("png_dim", make_ihdr_only_png(4097u, 1u));
		CHECK_FALSE(res_png_dim.ok);
		CHECK(res_png_dim.error.find("out of range") != std::string::npos);

		const auto res_png_4mp = add_png_and_import("png_4mp", make_ihdr_only_png(2049u, 2049u));
		CHECK_FALSE(res_png_4mp.ok);
		CHECK(res_png_4mp.error.find("4 MP") != std::string::npos);

		std::vector<std::uint8_t> corrupt_idat = make_ihdr_only_png(2u, 2u);
		const auto res_png_idat = add_png_and_import("png_idat", corrupt_idat);
		CHECK_FALSE(res_png_idat.ok);
		CHECK((res_png_idat.error.find("failed to decode") != std::string::npos ||
			   res_png_idat.error.find("invalid") != std::string::npos));

		// Filesystem symlink guards on packs_root, staging_dir, and target_dir.
		const std::filesystem::path real_target = tmp.dir / "real_target";
		std::filesystem::create_directories(real_target);
		const std::filesystem::path sym_root = tmp.dir / "sym_packs_root";
		std::error_code sym_ec;
		std::filesystem::create_directory_symlink(real_target, sym_root, sym_ec);
		if (sym_ec)
		{
			MESSAGE("[SKIP-ENV] Directory symlink creation unavailable on this host: ",
					sym_ec.message());
		}
		else
		{
			const std::string sym_root_utf8 = labrador::path_to_utf8(sym_root);
			const auto res_sym_root = game::import_pack_zip_bytes(
				build_zip_archive(make_minimal_pack_entries("sym_root_ok", "Sym Root")),
				sym_root_utf8);
			CHECK_FALSE(res_sym_root.ok);
			CHECK((res_sym_root.error.find("symlink") != std::string::npos ||
				   res_sym_root.error.find("Symlink") != std::string::npos));

			const auto res_sym_root_slash = game::import_pack_zip_bytes(
				build_zip_archive(make_minimal_pack_entries("sym_root_ok", "Sym Root")),
				sym_root_utf8 + "/");
			CHECK_FALSE(res_sym_root_slash.ok);
			CHECK((res_sym_root_slash.error.find("symlink") != std::string::npos ||
				   res_sym_root_slash.error.find("Symlink") != std::string::npos));

			const auto res_sym_root_dot = game::import_pack_zip_bytes(
				build_zip_archive(make_minimal_pack_entries("sym_root_ok", "Sym Root")),
				sym_root_utf8 + "/.");
			CHECK_FALSE(res_sym_root_dot.ok);
			CHECK((res_sym_root_dot.error.find("symlink") != std::string::npos ||
				   res_sym_root_dot.error.find("Symlink") != std::string::npos));

			const std::filesystem::path sym_stage = packs_root / ".sym_stage";
			sym_ec.clear();
			std::filesystem::create_directory_symlink(real_target, sym_stage, sym_ec);
			if (!sym_ec)
			{
				const std::string sym_stage_utf8 = labrador::path_to_utf8(sym_stage);
				const auto res_sym_stage =
					game::validate_and_commit_staged_pack(sym_stage_utf8, packs_root_utf8);
				CHECK_FALSE(res_sym_stage.ok);
				CHECK(res_sym_stage.error.find("symlink") != std::string::npos);

				const auto res_sym_stage_dot = game::validate_and_commit_staged_pack(
					sym_stage_utf8 + "/.", packs_root_utf8 + "/.");
				CHECK_FALSE(res_sym_stage_dot.ok);
				CHECK(res_sym_stage_dot.error.find("symlink") != std::string::npos);
				std::filesystem::remove(sym_stage, sym_ec);
			}

			const std::filesystem::path sym_pack_target = packs_root / "sym_tgt_pack";
			sym_ec.clear();
			std::filesystem::create_directory_symlink(real_target, sym_pack_target, sym_ec);
			if (!sym_ec)
			{
				const auto res_sym_tgt = game::import_pack_zip_bytes(
					build_zip_archive(make_minimal_pack_entries("sym_tgt_pack", "Sym Target")),
					packs_root_utf8);
				CHECK_FALSE(res_sym_tgt.ok);
				CHECK(res_sym_tgt.error.find("symlink") != std::string::npos);
				std::filesystem::remove(sym_pack_target, sym_ec);
			}
		}

		// Negative tests for import_pack_zip_file().
		CHECK_FALSE(game::import_pack_zip_file("", packs_root_utf8).ok);
		CHECK_FALSE(game::import_pack_zip_file(
						labrador::path_to_utf8(tmp.dir / "does_not_exist.zip"), packs_root_utf8)
						.ok);
		CHECK_FALSE(
			game::import_pack_zip_file(labrador::path_to_utf8(tmp.dir), packs_root_utf8).ok);
		const std::filesystem::path big_zip = tmp.dir / "oversized.zip";
		{
			std::ofstream out(big_zip, std::ios::binary | std::ios::trunc);
			const std::vector<char> zeros(64u * 1024u, '\0');
			std::size_t remaining = game::max_zip_archive_bytes + 1u;
			while (remaining > 0u)
			{
				const std::size_t chunk = std::min(remaining, zeros.size());
				out.write(zeros.data(), static_cast<std::streamsize>(chunk));
				remaining -= chunk;
			}
		}
		const auto res_big_file =
			game::import_pack_zip_file(labrador::path_to_utf8(big_zip), packs_root_utf8);
		CHECK_FALSE(res_big_file.ok);
		CHECK(res_big_file.error.find("exceeds maximum size") != std::string::npos);

		// Negative tests for validate_and_commit_staged_pack().
		CHECK_FALSE(game::validate_and_commit_staged_pack("", packs_root_utf8).ok);
		CHECK_FALSE(game::validate_and_commit_staged_pack(
						labrador::path_to_utf8(packs_root / ".missing_stage"), packs_root_utf8)
						.ok);

		const std::filesystem::path non_dot_stage = packs_root / "plain_stage";
		std::filesystem::create_directories(non_dot_stage);
		const auto res_non_dot = game::validate_and_commit_staged_pack(
			labrador::path_to_utf8(non_dot_stage), packs_root_utf8);
		CHECK_FALSE(res_non_dot.ok);
		CHECK(res_non_dot.error.find("dot-prefixed") != std::string::npos);

		const std::filesystem::path outside_stage = tmp.dir / ".outside_stage";
		std::filesystem::create_directories(outside_stage);
		const auto res_outside_stage = game::validate_and_commit_staged_pack(
			labrador::path_to_utf8(outside_stage), packs_root_utf8);
		CHECK_FALSE(res_outside_stage.ok);
		CHECK(res_outside_stage.error.find("direct child") != std::string::npos);

		const std::filesystem::path bad_slug_stage = packs_root / ".bad_slug";
		std::filesystem::create_directories(bad_slug_stage);
		for (const ZipTestEntry& e : make_minimal_pack_entries("Bad_ID!", "Bad Slug"))
		{
			write_text_file(bad_slug_stage / e.name, std::string(e.data.begin(), e.data.end()));
		}
		const auto res_bad_slug = game::validate_and_commit_staged_pack(
			labrador::path_to_utf8(bad_slug_stage), packs_root_utf8);
		CHECK_FALSE(res_bad_slug.ok);
		CHECK((res_bad_slug.error.find("Invalid pack ID") != std::string::npos ||
			   res_bad_slug.error.find("slug") != std::string::npos ||
			   res_bad_slug.error.find("Bad_ID!") != std::string::npos));

		const std::filesystem::path lint_stage = packs_root / ".lint_err";
		std::filesystem::create_directories(lint_stage);
		auto lint_entries = make_minimal_pack_entries("lint_err_pack", "Lint Err");
		std::string bad_decks(lint_entries[3].data.begin(), lint_entries[3].data.end());
		const std::size_t cid_pos = bad_decks.find("mp_drake");
		REQUIRE(cid_pos != std::string::npos);
		bad_decks.replace(cid_pos, 8u, "nonexistent_card");
		lint_entries[3].data = to_bytes(bad_decks);
		for (const ZipTestEntry& e : lint_entries)
		{
			write_text_file(lint_stage / e.name, std::string(e.data.begin(), e.data.end()));
		}
		const auto res_lint = game::validate_and_commit_staged_pack(
			labrador::path_to_utf8(lint_stage), packs_root_utf8);
		CHECK_FALSE(res_lint.ok);
		CHECK_FALSE(res_lint.error.empty());

		std::filesystem::remove_all(non_dot_stage, ec);
		std::filesystem::remove_all(outside_stage, ec);
		CHECK_FALSE(has_dot_temp_dirs(packs_root));
	}
}

TEST_CASE("zip_import replaces existing user pack atomically and preserves it on failure")
{
	TempDirGuard tmp("manaclub_zip_replace_test");
	const std::filesystem::path packs_root = tmp.dir / "packs";
	const std::string packs_root_utf8 = labrador::path_to_utf8(packs_root);

	// Install v1 with an extra valid JSON marker file.
	auto v1 = make_minimal_pack_entries("reimport_pack", "Version One");
	v1.push_back(ZipTestEntry{"old_marker.json", to_bytes("{}"), 0u});
	const game::ZipImportResult res_v1 =
		game::import_pack_zip_bytes(build_zip_archive(v1), packs_root_utf8);
	INFO(res_v1.error);
	REQUIRE(res_v1.ok);
	CHECK(std::filesystem::exists(packs_root / "reimport_pack" / "old_marker.json"));
	CHECK(read_text_file(packs_root / "reimport_pack" / "pack.json").find("Version One") !=
		  std::string::npos);

	// Failing re-import must keep v1 intact with zero leftover temp dirs.
	auto bad_v2 = make_minimal_pack_entries("reimport_pack", "Broken Two");
	bad_v2[0].data = to_bytes(R"({"schema_version":1,"id":"reimport_pack","bogus_field":1})");
	const game::ZipImportResult res_bad =
		game::import_pack_zip_bytes(build_zip_archive(bad_v2), packs_root_utf8);
	CHECK_FALSE(res_bad.ok);
	CHECK(std::filesystem::exists(packs_root / "reimport_pack" / "old_marker.json"));
	CHECK(read_text_file(packs_root / "reimport_pack" / "pack.json").find("Version One") !=
		  std::string::npos);
	CHECK_FALSE(has_dot_temp_dirs(packs_root));

	// Valid re-import replaces cleanly and leaves zero .staging_* or .old_* dirs.
	const auto v2 = make_minimal_pack_entries("reimport_pack", "Version Two", "", true);
	const game::ZipImportResult res_v2 =
		game::import_pack_zip_bytes(build_zip_archive(v2), packs_root_utf8);
	INFO(res_v2.error);
	REQUIRE(res_v2.ok);
	CHECK(res_v2.pack_id == "reimport_pack");
	CHECK_FALSE(std::filesystem::exists(packs_root / "reimport_pack" / "old_marker.json"));
	CHECK(read_text_file(packs_root / "reimport_pack" / "pack.json").find("Version Two") !=
		  std::string::npos);
	CHECK_FALSE(has_dot_temp_dirs(packs_root));

	// Direct validate_and_commit_staged_pack accepts trailing separators.
	const std::filesystem::path staged = packs_root / ".incoming_trailing";
	std::error_code ec;
	std::filesystem::create_directories(staged, ec);
	for (const ZipTestEntry& entry : make_minimal_pack_entries("trailing_pack", "Trailing Pack"))
	{
		std::ofstream out(staged / entry.name, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char*>(entry.data.data()),
				  static_cast<std::streamsize>(entry.data.size()));
	}
	const game::ZipImportResult res_trailing = game::validate_and_commit_staged_pack(
		labrador::path_to_utf8(staged) + "/.", packs_root_utf8 + "/./");
	INFO(res_trailing.error);
	REQUIRE(res_trailing.ok);
	CHECK(res_trailing.pack_id == "trailing_pack");
	CHECK_FALSE(std::filesystem::exists(staged));
	CHECK(std::filesystem::exists(packs_root / "trailing_pack" / "pack.json"));
	CHECK_FALSE(has_dot_temp_dirs(packs_root));
}

TEST_CASE("zip_import deterministic adversarial fuzz corpus never throws, leaks temp dirs, or "
		  "corrupts packs")
{
	TempDirGuard fuzz_tmp("manaclub_zip_fuzz_test");
	const std::filesystem::path fuzz_root = fuzz_tmp.dir / "packs";
	const std::string fuzz_root_utf8 = labrador::path_to_utf8(fuzz_root);

	const auto sentinel_entries = make_minimal_pack_entries("sentinel_pack", "Sentinel One");
	const game::ZipImportResult sentinel_res =
		game::import_pack_zip_bytes(build_zip_archive(sentinel_entries), fuzz_root_utf8);
	INFO(sentinel_res.error);
	REQUIRE(sentinel_res.ok);

	const std::vector<std::uint8_t> valid_store =
		build_zip_archive(make_minimal_pack_entries("fuzz_pack", "Fuzz Store"));
	const std::vector<std::uint8_t> valid_deflate =
		build_zip_archive(make_minimal_pack_entries("fuzz_pack", "Fuzz Deflate", "wrap/", true));

	// Sampled prefix truncations of both STORE and DEFLATE archives.
	for (const std::vector<std::uint8_t>* base_zip : {&valid_store, &valid_deflate})
	{
		for (std::size_t len = 0u; len < base_zip->size(); len += 17u)
		{
			const std::vector<std::uint8_t> truncated(
				base_zip->begin(), base_zip->begin() + static_cast<std::ptrdiff_t>(len));
			game::ZipImportResult res;
			REQUIRE_NOTHROW(res = game::import_pack_zip_bytes(truncated, fuzz_root_utf8));
			CHECK_FALSE(res.ok);
		}
	}

	// Deterministic xorshift64 mutated ZIP corpus (mirrors libFuzzer selector-5 coverage).
	std::uint64_t rng_state = 0x5A17C0DE20270102ULL;
	auto next_u64 = [&rng_state]() noexcept -> std::uint64_t
	{
		std::uint64_t x = rng_state;
		x ^= x << 13u;
		x ^= x >> 7u;
		x ^= x << 17u;
		rng_state = x;
		return x;
	};

	for (std::size_t iter = 0u; iter < 128u; ++iter)
	{
		std::vector<std::uint8_t> mutated = ((iter & 1u) == 0u) ? valid_store : valid_deflate;
		const std::uint64_t mode = next_u64() % 5u;
		if (mode == 0u)
		{
			const std::size_t raw_len = static_cast<std::size_t>(next_u64() % 256u);
			mutated.resize(raw_len);
			for (std::size_t byte_idx = 0u; byte_idx < raw_len; ++byte_idx)
			{
				mutated[byte_idx] = static_cast<std::uint8_t>(next_u64() & 0xFFu);
			}
		}
		else if (!mutated.empty())
		{
			if (mode == 1u)
			{
				const std::size_t pos = static_cast<std::size_t>(next_u64() % mutated.size());
				mutated[pos] ^= static_cast<std::uint8_t>((next_u64() % 255u) + 1u);
			}
			else if (mode == 2u)
			{
				const std::size_t pos = static_cast<std::size_t>(next_u64() % mutated.size());
				mutated.erase(mutated.begin() + static_cast<std::ptrdiff_t>(pos));
			}
			else if (mode == 3u)
			{
				const std::size_t pos = static_cast<std::size_t>(next_u64() % mutated.size());
				mutated.insert(mutated.begin() + static_cast<std::ptrdiff_t>(pos),
							   static_cast<std::uint8_t>(next_u64() & 0xFFu));
			}
			else
			{
				const std::size_t flips = 1u + static_cast<std::size_t>(next_u64() % 8u);
				for (std::size_t flip = 0u; flip < flips; ++flip)
				{
					const std::size_t pos = static_cast<std::size_t>(next_u64() % mutated.size());
					mutated[pos] = static_cast<std::uint8_t>(next_u64() & 0xFFu);
				}
			}
		}

		game::ZipImportResult res;
		REQUIRE_NOTHROW(res = game::import_pack_zip_bytes(mutated, fuzz_root_utf8));
		if (res.ok)
		{
			CHECK(res.pack_id != "demo");
			CHECK(res.pack_id != "sentinel_pack");
		}
	}

	// Adversarial relative path / extension fuzzing.
	const std::array<std::string_view, 12> bad_paths = {{
		"",
		"/",
		"../pack.json",
		"art/../../secret.png",
		"C:/pack.json",
		"CON.json",
		"pack.JSON",
		"art/img.bmp",
		"audio/clip.wav",
		"pack.json ",
		".hidden",
		"dir\\..\\pack.json",
	}};
	for (const std::string_view bad_rel : bad_paths)
	{
		std::string normalized;
		const bool safe = game::is_safe_pack_relative_path(bad_rel, &normalized);
		if (safe)
		{
			CHECK_FALSE(game::is_allowed_pack_extension(normalized));
		}
	}
	CHECK_FALSE(game::is_safe_pack_relative_path(std::string("pack\0.json", 10u)));

	// Sentinel pack must stay intact, demo must never exist, and zero temp dirs remain.
	CHECK_FALSE(has_dot_temp_dirs(fuzz_root));
	CHECK_FALSE(std::filesystem::exists(fuzz_root / "demo"));
	CHECK(read_text_file(fuzz_root / "sentinel_pack" / "pack.json").find("Sentinel One") !=
		  std::string::npos);
	const world::PackData reloaded =
		game::load_pack_from_directory(labrador::path_to_utf8(fuzz_root / "sentinel_pack"));
	CHECK(reloaded.id == "sentinel_pack");
}

TEST_CASE("desktop_prefs handles uncreatable directory paths safely and rejects invalid dir args")
{
	TempDirGuard tmp("manaclub_prefs_uncreatable_test");
	const std::filesystem::path blocker = tmp.dir / "not_a_dir";
	write_text_file(blocker, "regular file");
	const std::string blocker_utf8 = labrador::path_to_utf8(blocker);

	// On POSIX lstat() returns ENOTDIR (warning set); on Windows GetFileAttributesW()
	// reports ERROR_PATH_NOT_FOUND (treated as absent). Either way loading must not
	// throw and must return valid defaults; saving must throw without touching blocker.
	std::string warning;
	game::DesktopPrefs loaded;
	REQUIRE_NOTHROW(loaded = game::load_desktop_prefs(blocker_utf8, &warning));
	CHECK(loaded.client_width == game::default_desktop_client_width);
	CHECK(loaded.client_height == game::default_desktop_client_height);
	CHECK(loaded.scaling_mode == game::ScalingMode::integer_pixel);

	game::DesktopPrefs to_save;
	to_save.client_width = 864;
	CHECK_THROWS_AS(game::save_desktop_prefs(to_save, blocker_utf8), std::runtime_error);
	CHECK(read_text_file(blocker) == "regular file");

	// Non-regular prefs.json path (directory) fails loudly on save and warns on load
	// across both Windows and POSIX.
	const std::filesystem::path dir_as_file_root = tmp.dir / "dir_as_file";
	std::error_code ec;
	std::filesystem::create_directories(dir_as_file_root / "prefs.json", ec);
	const std::string dir_as_file_utf8 = labrador::path_to_utf8(dir_as_file_root);
	std::string dir_warning;
	game::DesktopPrefs dir_loaded;
	REQUIRE_NOTHROW(dir_loaded = game::load_desktop_prefs(dir_as_file_utf8, &dir_warning));
	CHECK_FALSE(dir_warning.empty());
	CHECK(dir_loaded.client_width == game::default_desktop_client_width);
	CHECK_THROWS_AS(game::save_desktop_prefs(to_save, dir_as_file_utf8), std::runtime_error);

	CHECK_THROWS_AS((void)game::desktop_prefs_path(""), std::invalid_argument);
	CHECK_THROWS_AS((void)game::desktop_prefs_path(std::string("bad\0dir", 7u)),
					std::invalid_argument);

	std::string default_warn;
	CHECK_NOTHROW((void)game::load_desktop_prefs(&default_warn));
}

TEST_CASE("post_duel_routing formats cosmetic refund toast and tracks legacy_4 modifier cups")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::CampaignSave save = world::make_default_save(pack);

	world::PostDuelProgressionResult prog;
	prog.quests.newly_completed_ids.push_back("q_verdant_bloom");
	prog.quests.refunded_cosmetic_currency = 100;
	prog.quests.refunded_cosmetic_shards = 25;
	const game::PostDuelToast toast = game::format_post_duel_progression_toast(pack, prog);
	CHECK(toast.text.find("+100c/+25s") != std::string::npos);

	world::TournamentBracket legacy = world::generate_tournament_bracket(pack, 999ULL);
	REQUIRE(legacy.format == world::TournamentFormat::legacy_4);
	rules::ModifierFlags cup_mods;
	cup_mods.add(rules::ModifierFlag::fast_start);
	legacy.current_round = static_cast<int>(legacy.rounds.size()) - 1;
	const world::DuelTelemetry tel;
	const auto out = game::apply_tournament_post_duel(save, pack, legacy, cup_mods,
													  rules::DuelModifier::none, 1, tel);
	CHECK(out.round_summary.tournament_won_now);
	CHECK(save.modifier_cups_won == 1);
	CHECK(out.primary_toast.text.find("MOD CUP CHAMP!") != std::string::npos);
}

TEST_CASE("DesktopPrefs schema_version defaults legacy files, serializes v1, and rejects "
		  "unsupported versions")
{
	SUBCASE("legacy file without schema_version loads as v1")
	{
		const game::DesktopPrefs legacy = game::parse_desktop_prefs(
			R"({"client_width":576,"client_height":1024,"fullscreen":false,"vsync":true,"scaling_mode":"integer_pixel"})",
			"legacy_prefs.json");
		CHECK(legacy.schema_version == 1);
		CHECK(legacy.client_width == 576);
		CHECK(legacy.client_height == 1024);
	}

	SUBCASE("serialized prefs contain schema_version 1")
	{
		game::DesktopPrefs prefs;
		const std::string json = game::serialize_desktop_prefs(prefs);
		CHECK(json.find("\"schema_version\": 1") != std::string::npos);
		const game::DesktopPrefs roundtrip = game::parse_desktop_prefs(json, "rt_schema.json");
		CHECK(roundtrip.schema_version == game::current_desktop_prefs_schema_version);
	}

	SUBCASE("unsupported schema_version values 0 and 99 are rejected loudly")
	{
		bool rejected_zero = false;
		try
		{
			(void)game::parse_desktop_prefs(R"({"schema_version":0})", "zero_prefs.json");
		}
		catch (const std::runtime_error& err)
		{
			rejected_zero = std::string(err.what()).find("schema_version") != std::string::npos;
		}
		CHECK(rejected_zero);

		bool rejected_99 = false;
		try
		{
			(void)game::parse_desktop_prefs(R"({"schema_version":99})", "future_prefs.json");
		}
		catch (const std::runtime_error& err)
		{
			rejected_99 = std::string(err.what()).find("schema_version") != std::string::npos;
		}
		CHECK(rejected_99);
	}
}

TEST_CASE("Unified save migration upgrades v7 muted flag to split sfx_muted and music_muted")
{
	SUBCASE("world::migrate_save_fields splits pre-v8 muted flag and leaves v8+ intact")
	{
		world::CampaignSave v7;
		v7.schema_version = 7;
		v7.muted = true;
		v7.sfx_muted = false;
		v7.music_muted = false;
		world::migrate_save_fields(v7, 7);
		CHECK(v7.sfx_muted);
		CHECK(v7.music_muted);

		world::CampaignSave v8;
		v8.schema_version = 8;
		v8.muted = true;
		v8.sfx_muted = false;
		v8.music_muted = false;
		world::migrate_save_fields(v8, 8);
		CHECK_FALSE(v8.sfx_muted);
		CHECK_FALSE(v8.music_muted);
	}

	SUBCASE("parse_campaign_save applies migration for v7 JSON immediately")
	{
		const std::string v7_muted_json = R"({
  "schema_version": 7,
  "pack_id": "demo",
  "selected_deck_id": "ember_vanguard",
  "currency": 50,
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
  "bounty_streak": 0,
  "pity_uncommon": 0,
  "pity_rare": 0
})";
		const world::CampaignSave parsed =
			game::parse_campaign_save(v7_muted_json, "v7_muted.json");
		CHECK(parsed.schema_version == 7);
		CHECK(parsed.sfx_muted);
		CHECK(parsed.music_muted);
	}
}

TEST_CASE("PackAssets exposes spire_bgm and adaptive_layers accessors and clears on release_all")
{
	game::PackAssets assets;
	CHECK_FALSE(assets.spire_bgm().valid());
	CHECK(assets.spire_bgm_stem().empty());
	const game::AdaptiveStemPair missing = assets.adaptive_stems("duel_bgm");
	CHECK_FALSE(missing.tension.valid());
	CHECK_FALSE(missing.low_life.valid());
	game::AudioManager audio;
	assets.bind_adaptive_stems(audio);
	assets.release_all();
	CHECK_FALSE(assets.spire_bgm().valid());
	CHECK(assets.spire_bgm_stem().empty());
}

TEST_CASE("SessionModel UserPrefs preserves M13 locale, mood, and adaptive BGM across reset")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	game::SessionModel model;
	model.enable_saves = false;
	model.pack = pack;
	model.active_pack_id = pack.id;
	model.save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
	model.save.active_locale = "es";
	model.save.active_mood_id = "pocket_green";
	model.save.adaptive_bgm_enabled = false;

	model.start_new_game_with_starter(pack.starter_deck_ids.front());
	CHECK(model.save.active_locale == "es");
	CHECK(model.save.active_mood_id == "pocket_green");
	CHECK_FALSE(model.save.adaptive_bgm_enabled);

	model.reset_save();
	CHECK(model.save.active_locale == "es");
	CHECK(model.save.active_mood_id == "pocket_green");
	CHECK_FALSE(model.save.adaptive_bgm_enabled);
}
