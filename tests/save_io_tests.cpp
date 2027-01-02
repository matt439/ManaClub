#include "tests/pack_loader_test_helpers.h"

using namespace manaclub;
using namespace manaclub::pack_loader_test;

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
	save.defeated_npc_ids = {"club_host_rowan", "club_scout_bren"};
	save.earned_badge_club_ids = {"founders_hall"};
	save.collection = {{"demo_ward_guard", 3}, {"demo_spark_runner", 4}};
	save.custom_decks = {
		{"Alpha", {{"demo_plains", 20}, {"demo_ward_guard", 3}}},
		{"Deck 2", {}},
		{"Deck 3", {}},
		{"Deck 4", {}},
	};
	save.active_deck_slot = 0;
	save.pending_bonus_boosters = {"ember_pack"};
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
		game::parse_campaign_save(
			R"({"schema_version":1,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"extra":true})",
			"bad_v1.json"),
		std::runtime_error);

	// Unknown key in v2 save rejected.
	CHECK_THROWS_AS(
		game::parse_campaign_save(
			R"({"schema_version":2,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"extra":1})",
			"bad_v2.json"),
		std::runtime_error);

	// Unsupported schema version rejected.
	CHECK_THROWS_AS(
		game::parse_campaign_save(R"({"schema_version":11,"pack_id":"demo"})", "bad_v11.json"),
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
	CHECK(save.defeated_npc_ids == std::vector<std::string>{"npc_one"});
	CHECK(save.earned_badge_club_ids == std::vector<std::string>{"hall_one"});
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

TEST_CASE("save v4 round-trips, v3 migrates to v4, and unknown keys rejected")
{
	world::CampaignSave save;
	save.schema_version = world::current_save_schema_version;
	save.pack_id = "demo";
	save.selected_deck_id = "ember_vanguard";
	save.ai_speed = world::AiSpeed::fast;
	save.solved_puzzle_ids = {"p1", "p2"};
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
		game::parse_campaign_save(
			R"({"schema_version":3,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"fast"})",
			"bad_v3.json"),
		std::runtime_error);

	// Unknown key in v4 rejected.
	CHECK_THROWS_AS(
		game::parse_campaign_save(
			R"({"schema_version":4,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":0,"limited_trophies":0,"best_limited_wins":0,"extra":1})",
			"bad_v4.json"),
		std::runtime_error);
}

TEST_CASE("save v5 round-trips uint64 seed and bounties, migrates v4 -> v5, rejects unknown keys")
{
	world::CampaignSave save;
	save.schema_version = world::current_save_schema_version;
	save.pack_id = "demo";
	save.selected_deck_id = "ember_vanguard";
	save.unlocked_achievement_ids = {"first_win", "v3_tactician"};
	save.active_bounties = {
		{"b_1", world::BountyKind::win_duels, "Win 2 duels", 2, 1, 60, false},
		{"b_2", world::BountyKind::cast_spells, "Cast 5 spells", 5, 3, 35, false},
		{"b_3", world::BountyKind::play_skirmish, "Play 1 skirmish", 1, 1, 35, true},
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
		game::parse_campaign_save(
			R"({"schema_version":5,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":0,"limited_trophies":0,"best_limited_wins":0,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":1,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":0,"modifier_cups_won":0,"unknown_v5":1})",
			"bad_v5_key.json"),
		std::runtime_error);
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
	CHECK(json.find("\"schema_version\": 10") != std::string::npos);
	CHECK(json.find("\"colorblind_mode\": true") != std::string::npos);
	CHECK(json.find("\"rumble_enabled\": false") != std::string::npos);

	const world::CampaignSave rt = game::parse_campaign_save(json, "save_v9_rt.json");
	CHECK(rt.schema_version == world::current_save_schema_version);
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
	CHECK(v5.schema_version == world::current_save_schema_version);
	CHECK(v5.currency == 88);
	CHECK(v5.reduce_motion);
	CHECK_FALSE(v5.colorblind_mode);
	CHECK(v5.rumble_enabled);

	CHECK_THROWS_AS(
		game::parse_campaign_save(
			R"({"schema_version":6,"pack_id":"demo","selected_deck_id":"a","currency":0,"wins":0,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.8,"music_volume":0.6,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":0,"best_tournament_round":0,"current_win_streak":0,"best_win_streak":0,"total_damage_dealt":0,"total_spells_cast":0,"total_creatures_summoned":0,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":0,"limited_trophies":0,"best_limited_wins":0,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":1,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":0,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true,"unknown_v6":1})",
			"bad_v6_key.json"),
		std::runtime_error);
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
		R"({"schema_version":11,"pack_id":"demo"})",
		R"({"schema_version":"7","pack_id":"demo"})",
		std::string(game::max_save_json_nesting_depth + 2, '{') +
			std::string(game::max_save_json_nesting_depth + 2, '}'),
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
	CHECK(v7_rt.schema_version == world::current_save_schema_version);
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
		game::parse_campaign_save(
			replace_once(v7_json, "\"currency\": 0", "\"currency\": \"lots\""), "bad_curr.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"muted\": false", "\"muted\": 1"),
								  "bad_muted.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(replace_once(v7_json, "\"collection\": {}", "\"collection\": []"),
								  "bad_coll_type.json"),
		std::runtime_error);
	CHECK_THROWS_AS(game::parse_campaign_save(
						replace_once(v7_json, "\"custom_decks\": []", "\"custom_decks\": {}"),
						"bad_decks_type.json"),
					std::runtime_error);
	CHECK_THROWS_AS(game::parse_campaign_save(replace_once(v7_json, "\"display_filter\": \"off\"",
														   "\"display_filter\": \"vhs\""),
											  "bad_filter.json"),
					std::runtime_error);
	CHECK_THROWS_AS(game::parse_campaign_save(replace_once(v7_json, "\"ai_speed\": \"normal\"",
														   "\"ai_speed\": \"turbo\""),
											  "bad_ai.json"),
					std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_campaign_save(
			replace_once(
				v7_json, "\"active_bounties\": []",
				R"("active_bounties": [{"id":"b","kind":"destroy_moon","label":"","target_value":1,"progress":0,"reward_currency":1,"completed":false}])"),
			"bad_bounty.json"),
		std::runtime_error);
	CHECK_THROWS_AS(game::parse_campaign_save(
						replace_once(v7_json, "\"collection\": {}", R"("collection": {"": 1})"),
						"empty_key.json"),
					std::runtime_error);
	CHECK_THROWS_AS(game::parse_campaign_save(replace_once(v7_json, "\"collection\": {}",
														   R"("collection": {"a\u0000b": 1})"),
											  "nul_key.json"),
					std::runtime_error);
	CHECK_THROWS_AS(game::parse_campaign_save(replace_once(v7_json, "\"pity_rare\": 4",
														   "\"pity_rare\": 4, \"extra_v7\": true"),
											  "extra_v7.json"),
					std::runtime_error);

	// Size cap check.
	CHECK_THROWS_AS(game::parse_campaign_save(std::string(game::max_save_json_bytes + 1, ' '),
											  "oversize_save.json"),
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
	CHECK(v6.schema_version == world::current_save_schema_version);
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
	const std::filesystem::path primary_path =
		labrador::path_from_utf8(save_cleanup.primary_path());
	const std::filesystem::path bak_path =
		labrador::path_from_utf8(save_cleanup.primary_path() + ".bak");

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

TEST_CASE(
	"Wave 2B save v7 -> v8 legacy mute migration, v8 full round-trip, and strict versioned keys")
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
	CHECK_THROWS_AS(game::parse_campaign_save(v7_with_v8_key, "bad_v7_v8key.json"),
					std::runtime_error);

	// Full v9 round-trip of all Wave 2A/v8 fields, sideboard, predicate bounty, and RivalProgress.
	world::CampaignSave s8;
	s8.schema_version = world::current_save_schema_version;
	s8.pack_id = "demo";
	s8.selected_deck_id = "ember_vanguard";
	s8.crafting_shards = 345;
	s8.shop_rotation_seed = 0xCAFEBABE12345678ULL;
	s8.duels_since_shop_refresh = 2;
	s8.completed_quest_ids = {"q_one"};
	s8.quest_progress = {{"q_two", 3}};
	s8.unlocked_cosmetic_ids = {"mat_1"};
	s8.foil_card_ids = {"demo_ward_guard"};
	s8.equipped_playmat_id = "mat_1";
	s8.equipped_card_back_id = "back_1";
	s8.equipped_avatar_id = "av_1";
	s8.rival_stage_progress["rival_1"] = {1, 2, 1, 0, true};
	s8.puzzle_best_actions = {{"puz_1", 4}};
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
	cd.entries = {{"demo_plains", 4}};
	cd.sideboard = {{"demo_ward_guard", 2}};
	s8.custom_decks = {cd};

	world::ActiveBounty pb;
	pb.id = "pb_1";
	pb.kind = world::BountyKind::win_duels;
	pb.label = "Custom";
	pb.target_value = 2;
	pb.progress = 1;
	pb.reward_currency = 80;
	pb.completed = false;
	pb.template_id = "tpl_custom";
	pb.predicate = world::ProgressionPredicate{world::PredicateMetric::win_with_color,
											   1,
											   std::nullopt,
											   rules::ManaColor::red,
											   "Knight",
											   "c1",
											   "n1",
											   "p1"};
	s8.active_bounties = {pb};

	const std::string json8 = game::serialize_campaign_save(s8);
	const world::CampaignSave rt8 = game::parse_campaign_save(json8, "v9_full.json");
	CHECK(rt8.schema_version == world::current_save_schema_version);
	CHECK(rt8.crafting_shards == 345);
	CHECK(rt8.shop_rotation_seed == 0xCAFEBABE12345678ULL);
	CHECK(rt8.duels_since_shop_refresh == 2);
	CHECK(rt8.completed_quest_ids == std::vector<std::string>{"q_one"});
	CHECK(rt8.quest_progress.at("q_two") == 3);
	CHECK(rt8.unlocked_cosmetic_ids == std::vector<std::string>{"mat_1"});
	CHECK(rt8.foil_card_ids == std::vector<std::string>{"demo_ward_guard"});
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
	CHECK(v8.schema_version == world::current_save_schema_version);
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
	s9.ng_plus_badge_club_ids = {"founders_hall"};
	s9.completed_lesson_ids = {"lesson_basics_combat", "lesson_stack_instants"};
	s9.completed_daily_seed = 0xD000000000000001ULL;
	s9.completed_weekly_seed = 0xE000000000000002ULL;
	s9.daily_cup_best_score = 1650;
	s9.swiss_leagues_won = 3;
	s9.unlocked_secret_npc_ids = {"secret_1"};
	s9.trader_last_swap_seed = 0xF000000000000003ULL;

	const std::string j9 = game::serialize_campaign_save(s9);
	const world::CampaignSave rt9 = game::parse_campaign_save(j9, "v9_full.json");
	CHECK(rt9.schema_version == world::current_save_schema_version);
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

TEST_CASE(
	"F0235 save_io v9 optional daily_paid and weekly_paid round-trip and backward compatibility")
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
			"\"daily_paid_seed\": 1", "\"daily_paid_rounds_mask\": 1", "\"weekly_paid_seed\": 1",
			"\"weekly_paid_rounds_mask\": 1"};
		for (const char* injected_kv : v9_paid_keys)
		{
			std::string bad_v8 = v8_json;
			const std::size_t end_pos = bad_v8.rfind('}');
			REQUIRE(end_pos != std::string::npos);
			bad_v8.insert(end_pos, std::string(", ") + injected_kv);
			CHECK_THROWS_AS(game::parse_campaign_save(bad_v8, "f0235_bad_v8.json"),
							std::runtime_error);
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

TEST_CASE("save v10 round-trips narrative, spire, locale, mood, and adaptive BGM fields")
{
	TempPackDir dir("v10_roundtrip");
	write_base_v1_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());

	world::CampaignSave save;
	save.schema_version = world::current_save_schema_version;
	save.pack_id = pack.id;
	save.selected_deck_id = "starter_one";
	save.story_flags = {"joined_vanguard", "met_archivist"};
	save.seen_beat_ids = {"intro_beat", "hall_one_beat"};
	save.quest_branch_choices = {{"quest_fork", "help_scholars"}, {"quest_relic", "keep"}};
	save.spire_runs_completed = 4;
	save.spire_highest_floor = 9;
	save.spire_clears = 2;
	save.active_locale = "en";
	save.active_mood_id = "ember_dusk";
	save.adaptive_bgm_enabled = false;

	const std::string json = game::serialize_campaign_save(save);
	CHECK(json.find("\"schema_version\": 10") != std::string::npos);
	CHECK(json.find("\"adaptive_bgm_enabled\": false") != std::string::npos);

	const world::CampaignSave rt = game::parse_campaign_save(json, "v10_rt.json");
	CHECK(rt.schema_version == 10);
	CHECK(rt.story_flags == save.story_flags);
	CHECK(rt.seen_beat_ids == save.seen_beat_ids);
	CHECK(rt.quest_branch_choices == save.quest_branch_choices);
	CHECK(rt.spire_runs_completed == 4);
	CHECK(rt.spire_highest_floor == 9);
	CHECK(rt.spire_clears == 2);
	CHECK(rt.active_locale == "en");
	CHECK(rt.active_mood_id == "ember_dusk");
	CHECK_FALSE(rt.adaptive_bgm_enabled);

	// Unknown key in v10 rejected.
	std::string bad_v10 = json;
	const std::size_t end_pos = bad_v10.rfind('}');
	REQUIRE(end_pos != std::string::npos);
	bad_v10.insert(end_pos, ",\"extra_v10\": 1");
	CHECK_THROWS_AS(game::parse_campaign_save(bad_v10, "bad_v10_key.json"), std::runtime_error);

	// Minimal v10 save omitting optional v10 fields defaults safely (adaptive_bgm_enabled = true).
	const std::string v9_json = R"({
  "schema_version": 9,
  "pack_id": "synth_v1",
  "selected_deck_id": "starter_one",
  "currency": 120,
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
  "shop_rotation_seed": 1,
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
  "auto_resume_on_launch": false,
  "master_league_tier": 0,
  "title_defenses": 0,
  "ng_plus_badge_club_ids": [],
  "completed_lesson_ids": [],
  "completed_daily_seed": 0,
  "completed_weekly_seed": 0,
  "daily_cup_best_score": 0,
  "swiss_leagues_won": 0,
  "unlocked_secret_npc_ids": [],
  "trader_last_swap_seed": 0
})";
	world::CampaignSave v9 = game::parse_campaign_save(v9_json, "legacy_v9.json");
	CHECK(v9.schema_version == 9);
	CHECK(v9.adaptive_bgm_enabled);
	world::sanitize_save(v9, pack);
	CHECK(v9.schema_version == world::current_save_schema_version);
	CHECK(v9.story_flags.empty());
	CHECK(v9.seen_beat_ids.empty());
	CHECK(v9.quest_branch_choices.empty());
	CHECK(v9.spire_runs_completed == 0);
	CHECK(v9.spire_highest_floor == 0);
	CHECK(v9.spire_clears == 0);
	CHECK(v9.active_locale.empty());
	CHECK(v9.active_mood_id.empty());
	CHECK(v9.adaptive_bgm_enabled);

	// v9 must reject v10-only keys.
	std::string v9_bad = v9_json;
	const std::size_t v9_end = v9_bad.rfind('}');
	REQUIRE(v9_end != std::string::npos);
	v9_bad.insert(v9_end, ",\"story_flags\": [\"x\"]");
	CHECK_THROWS_AS(game::parse_campaign_save(v9_bad, "bad_v9_v10key.json"), std::runtime_error);

	// Partial v10 omitting all 9 v10 fields defaults safely.
	std::string v10_minimal = v9_json;
	const std::size_t ver_pos = v10_minimal.find("\"schema_version\": 9");
	REQUIRE(ver_pos != std::string::npos);
	v10_minimal.replace(ver_pos, 19, "\"schema_version\": 10");
	const world::CampaignSave v10_min = game::parse_campaign_save(v10_minimal, "v10_min.json");
	CHECK(v10_min.schema_version == 10);
	CHECK(v10_min.adaptive_bgm_enabled);
	CHECK(v10_min.story_flags.empty());
	CHECK(v10_min.quest_branch_choices.empty());
	CHECK(v10_min.spire_runs_completed == 0);

	// File persistence + .bak recovery preserves v10 fields.
	const std::string temp_id = make_unique_test_pack_id("save_v10_bak");
	ScopedCampaignSaveCleanup cleanup(temp_id);
	world::PackData temp_pack = pack;
	temp_pack.id = temp_id;
	world::QuestDef q_fork;
	q_fork.id = "quest_fork";
	world::QuestDef q_relic;
	q_relic.id = "quest_relic";
	temp_pack.quests.push_back(std::move(q_fork));
	temp_pack.quests.push_back(std::move(q_relic));
	save.pack_id = temp_id;
	game::save_campaign_save(save);
	// Second save rotates first save into .bak.
	world::CampaignSave updated = save;
	updated.spire_clears = 3;
	game::save_campaign_save(updated);
	// Corrupt primary and verify .bak recovery retains v10 fields.
	{
		std::ofstream out(labrador::path_from_utf8(cleanup.primary_path()),
						  std::ios::binary | std::ios::trunc);
		out << "{corrupt";
	}
	std::string warning;
	const world::CampaignSave recovered = game::load_campaign_save(temp_pack, &warning);
	CHECK_FALSE(warning.empty());
	CHECK(recovered.story_flags == save.story_flags);
	CHECK(recovered.quest_branch_choices == save.quest_branch_choices);
	CHECK(recovered.spire_clears == 2);
	CHECK(recovered.active_mood_id == "ember_dusk");
	CHECK_FALSE(recovered.adaptive_bgm_enabled);
}

TEST_CASE("save_campaign_save refuses to write through a symlinked .bak and stays atomic")
{
	const std::string temp_id = make_unique_test_pack_id("sbaklink");
	ScopedCampaignSaveCleanup save_cleanup(temp_id);
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::PackData temp_pack = pack;
	temp_pack.id = temp_id;

	const std::filesystem::path primary_path =
		labrador::path_from_utf8(save_cleanup.primary_path());
	const std::filesystem::path bak_path =
		labrador::path_from_utf8(save_cleanup.primary_path() + ".bak");
	const std::filesystem::path victim_path =
		labrador::path_from_utf8(save_cleanup.primary_path() + ".victim");
	struct VictimCleanup
	{
		std::filesystem::path p;
		~VictimCleanup()
		{
			std::error_code ec;
			std::filesystem::remove(p, ec);
		}
	} victim_cleanup{victim_path};

	world::CampaignSave s1 = world::make_default_save(temp_pack);
	s1.currency = 10;
	game::save_campaign_save(s1);
	world::CampaignSave s2 = s1;
	s2.currency = 20;
	game::save_campaign_save(s2); // primary is valid, .bak holds s1.

	// Normal saves leave no temp files behind and remain loadable.
	std::string warning;
	CHECK(game::load_campaign_save(temp_pack, &warning).currency == 20);
	CHECK(warning.empty());

	const std::string sentinel = "do-not-touch";
	{
		std::ofstream out(victim_path, std::ios::binary | std::ios::trunc);
		REQUIRE(out.is_open());
		out << sentinel;
	}
	std::error_code ec;
	std::filesystem::remove(bak_path, ec);
	std::filesystem::create_symlink(victim_path, bak_path, ec);
	if (ec)
	{
		MESSAGE("[SKIP-ENV] File symlink creation unavailable on this host: " << ec.message());
		return;
	}

	world::CampaignSave s3 = s1;
	s3.currency = 30;
	CHECK_THROWS_AS(game::save_campaign_save(s3), std::runtime_error);

	std::ifstream in(victim_path, std::ios::binary);
	const std::string victim_after((std::istreambuf_iterator<char>(in)),
								   std::istreambuf_iterator<char>());
	CHECK(victim_after == sentinel);
}