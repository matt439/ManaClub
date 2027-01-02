#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "engine/input/gamepad_reader.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/input/mouse.h"
#include "engine/input/scripted_gamepad_source.h"
#include "engine/input/touch.h"
#include "engine/audio/audio_device.h"
#include "engine/audio/audio_resources.h"
#include "engine/audio/music_stream.h"
#include "engine/core/diagnostic.h"
#include "engine/core/file_path.h"
#include "engine/core/utf8.h"
#include "engine/render/font.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "engine/render/resource_factory.h"
#include "game/audio_manager.h"
#include "game/card_renderer.h"
#include "game/desktop_prefs.h"
#include "game/diagnostics_log.h"
#include "game/duel_hud.h"
#include "game/duel_layout.h"
#include "game/duel_modals.h"
#include "game/duel_target_flow.h"
#include "game/duel_vfx.h"
#include "game/overworld_map.h"
#include "game/pack_assets.h"
#include "game/pack_loader.h"
#include "game/post_duel_routing.h"
#include "game/resume_io.h"
#include "game/save_io.h"
#include "game/screen_transition.h"
#include "game/session_model.h"
#include "game/tutorial_script.h"
#include "game/ui_input.h"
#include "game/ui_theme.h"
#include "game/zip_import.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/match.h"
#include "world/bounties.h"
#include "world/campaign.h"
#include "world/club.h"
#include "world/deck_code.h"
#include "world/modifiers.h"
#include "world/puzzle.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace manaclub;

TEST_CASE("Hub room contains all 9 interactive stations orthogonally adjacent and reachable via BFS")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
	const game::ClubRoom hub = game::build_hub_room(pack, save);

	CHECK(hub.is_hub);
	CHECK(hub.spawn == game::GridPos{ 4, 6 });
	CHECK(game::is_walkable(hub, hub.spawn));
	CHECK(hub.stations.size() == 9);

	std::set<game::RoomStationKind> kinds;
	std::map<game::RoomStationKind, game::GridPos> positions;
	for (const game::RoomStation& st : hub.stations)
	{
		kinds.insert(st.kind);
		positions.insert_or_assign(st.kind, st.pos);

		// Confirm at least one orthogonal neighbor is walkable.
		constexpr std::array<game::GridPos, 4> ortho = {{
			{ 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 }
		}};
		bool has_walkable_neighbor = false;
		for (const game::GridPos d : ortho)
		{
			if (game::is_walkable(hub, game::GridPos{ st.pos.x + d.x, st.pos.y + d.y }))
			{
				has_walkable_neighbor = true;
				break;
			}
		}
		CHECK(has_walkable_neighbor);

		const auto adj = game::find_adjacent_walkable(hub, st.pos, hub.spawn);
		REQUIRE(adj.has_value());
		if (*adj != hub.spawn)
		{
			const auto path = game::find_path(hub, hub.spawn, *adj);
			CHECK(!path.empty());
			CHECK(path.back() == *adj);
		}
	}
	CHECK(kinds.count(game::RoomStationKind::trophy_plinth) == 1);
	CHECK(kinds.count(game::RoomStationKind::shop) == 1);
	CHECK(kinds.count(game::RoomStationKind::deck_pc) == 1);
	CHECK(kinds.count(game::RoomStationKind::limited) == 1);
	CHECK(kinds.count(game::RoomStationKind::puzzles) == 1);
	CHECK(kinds.count(game::RoomStationKind::tournament) == 1);
	CHECK(kinds.count(game::RoomStationKind::club_directory) == 1);
	CHECK(kinds.count(game::RoomStationKind::bounties) == 1);
	CHECK(kinds.count(game::RoomStationKind::skirmish) == 1);

	CHECK(positions[game::RoomStationKind::trophy_plinth] == game::GridPos{ 4, 1 });
	CHECK(positions[game::RoomStationKind::shop] == game::GridPos{ 2, 1 });
	CHECK(positions[game::RoomStationKind::deck_pc] == game::GridPos{ 6, 1 });
	CHECK(positions[game::RoomStationKind::limited] == game::GridPos{ 1, 3 });
	CHECK(positions[game::RoomStationKind::puzzles] == game::GridPos{ 7, 3 });
	CHECK(positions[game::RoomStationKind::tournament] == game::GridPos{ 2, 5 });
	CHECK(positions[game::RoomStationKind::club_directory] == game::GridPos{ 6, 5 });
	CHECK(positions[game::RoomStationKind::bounties] == game::GridPos{ 1, 6 });
	CHECK(positions[game::RoomStationKind::skirmish] == game::GridPos{ 7, 6 });
}

TEST_CASE("Every demo club room has reachable NPC placements")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
	REQUIRE(pack.clubs.size() >= 6);

	for (std::size_t i = 0; i < pack.clubs.size(); ++i)
	{
		const game::ClubRoom room = game::build_club_room(pack, save, i);
		const auto active_rivals = world::active_rival_stages_in_club(save, pack, pack.clubs[i].id);
		std::size_t visible_npc_count = 0;
		for (const world::NpcDef& npc : pack.clubs[i].npcs)
		{
			if (world::is_npc_visible(save, pack, pack.clubs[i].id, npc.id))
			{
				++visible_npc_count;
			}
		}
		CHECK(!room.is_hub);
		CHECK(game::is_walkable(room, room.spawn));
		CHECK(room.npcs.size() == visible_npc_count + active_rivals.size());
		std::size_t club_npc_count = 0;
		std::size_t rival_npc_count = 0;
		for (const game::RoomNpcPlacement& npc : room.npcs)
		{
			if (npc.is_rival)
			{
				++rival_npc_count;
			}
			else
			{
				++club_npc_count;
			}
			const auto adj = game::find_adjacent_walkable(room, npc.pos, room.spawn);
			REQUIRE(adj.has_value());
			if (*adj != room.spawn)
			{
				const auto path = game::find_path(room, room.spawn, *adj);
				CHECK(!path.empty());
			}
		}
		CHECK(club_npc_count == visible_npc_count);
		CHECK(rival_npc_count == active_rivals.size());
	}
}

TEST_CASE("DuelVfxState updates timers and suppresses shake with reduce_motion")
{
	game::DuelVfxState vfx;
	const labrador::Colour white = labrador::Colour::white;

	vfx.trigger_shake(6.0f, 0.2f, true);
	CHECK(vfx.shake_offset(false).x == doctest::Approx(0.0f));
	CHECK(vfx.shake_timer() == doctest::Approx(0.0f));

	vfx.trigger_shake(5.0f, 0.25f, false);
	CHECK(vfx.shake_timer() > 0.0f);
	const auto reduced = vfx.shake_offset(true);
	CHECK(reduced.x == doctest::Approx(0.0f));
	CHECK(reduced.y == doctest::Approx(0.0f));

	vfx.trigger_lunge(7, labrador::Vector2F(0.0f, -10.0f), 0.2f);
	CHECK(vfx.lunge_offset(7, true).y == doctest::Approx(0.0f));
	CHECK(vfx.lunge_offset(7, false).y == doctest::Approx(0.0f));

	vfx.spawn_projectile(labrador::Vector2F(10.0f, 10.0f), labrador::Vector2F(100.0f, 100.0f), white, 0.2f);
	vfx.spawn_floating_text(labrador::Vector2F(50.0f, 50.0f), "-3", white, 0.5f);
	vfx.spawn_burst(labrador::Vector2F(50.0f, 50.0f), white, 6, 40.0f);
	vfx.show_phase_banner("COMBAT", white, 0.5f);

	CHECK(vfx.active_projectile_count() == 1);
	CHECK(vfx.active_text_count() == 1);
	CHECK(vfx.active_particle_count() == 6);
	CHECK(vfx.has_phase_banner());

	vfx.update(0.1f, false);
	CHECK(vfx.lunge_offset(7, true).y == doctest::Approx(0.0f));
	CHECK(vfx.lunge_offset(7, false).y < -5.0f);
	CHECK(vfx.lunge_offset(7, false).y == doctest::Approx(-10.0f));
	CHECK(vfx.has_phase_banner());

	vfx.update(1.0f, false);
	CHECK(vfx.lunge_offset(7, false).y == doctest::Approx(0.0f));
	CHECK(vfx.active_projectile_count() == 0);
	CHECK(vfx.active_text_count() == 0);
	CHECK(vfx.active_particle_count() == 0);
	CHECK(!vfx.has_phase_banner());
	CHECK(vfx.shake_timer() == doctest::Approx(0.0f));
}

TEST_CASE("duel_layout keeps all rects strictly in bounds across adaptive heights")
{
	constexpr std::array<float, 3> heights = {{ 512.0f, 560.0f, 640.0f }};
	for (const float vh : heights)
	{
		const game::DuelLayoutRects r = game::compute_duel_layout_rects(vh);
		auto check_bounds = [vh](const labrador::RectangleF& rect)
		{
			CHECK(rect.x >= 0.0f);
			CHECK(rect.y >= 0.0f);
			CHECK(rect.x + rect.width <= game::logical_width + 0.01f);
			CHECK(rect.y + rect.height <= vh + 0.01f);
		};
		check_bounds(r.opp_bar);
		check_bounds(r.center_bar);
		check_bounds(r.player_bar);
		check_bounds(r.hand_area);
		check_bounds(r.pass_btn);
		check_bounds(r.ctrl_btn);

		for (int slots = 1; slots <= 4; ++slots)
		{
			const auto frames = game::compute_duel_slot_frames(r.player_creature_y, slots);
			CHECK(static_cast<int>(frames.size()) == slots);
			for (const auto& f : frames)
			{
				check_bounds(f);
			}
		}

		for (std::size_t hand = 0; hand <= 10; ++hand)
		{
			const std::optional<std::size_t> sel = hand > 0 ? std::optional<std::size_t>(hand / 2) : std::nullopt;
			const auto cards = game::compute_duel_hand_rects(hand, vh, sel);
			CHECK(cards.size() == hand);
			for (const auto& c : cards)
			{
				check_bounds(c);
			}
		}
	}
}

TEST_CASE("save_io migrates v1/v2 to v3, round-trips v3 fields, and rejects unknown keys")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);

	// v1 -> v3 migration
	const std::string v1_json = R"({
  "schema_version": 1,
  "pack_id": "demo",
  "selected_deck_id": ")" + pack.starter_deck_ids.front() + R"(",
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
	s1.rematch_defeated_npc_ids = { pack.clubs.front().npcs.back().id };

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

TEST_CASE("card_renderer pure formatting helpers handle MTG v2.5 keywords, ward, triggers, and combat badges")
{
	CHECK(game::format_ward_label(0).empty());
	CHECK(game::format_ward_label(2) == "WARD 2");

	rules::CardDef ds;
	ds.type = rules::CardType::creature;
	ds.keywords.add(rules::Keyword::double_strike);
	CHECK(game::format_card_effect_hint(ds) == "2ST");

	rules::CardDef prw;
	prw.type = rules::CardType::creature;
	prw.keywords.add(rules::Keyword::prowess);
	CHECK(game::format_card_effect_hint(prw) == "PRW");

	rules::CardDef ca;
	ca.type = rules::CardType::creature;
	ca.keywords.add(rules::Keyword::cant_attack);
	CHECK(game::format_card_effect_hint(ca) == "!ATK");

	rules::CardDef cb;
	cb.type = rules::CardType::creature;
	cb.keywords.add(rules::Keyword::cant_block);
	CHECK(game::format_card_effect_hint(cb) == "!BLK");

	rules::CardDef warded;
	warded.type = rules::CardType::creature;
	warded.ward_cost = 3;
	CHECK(game::format_card_effect_hint(warded) == "WARD 3");

	rules::CardDef fight_spell;
	fight_spell.type = rules::CardType::sorcery;
	fight_spell.effects.push_back({ rules::EffectKind::fight });
	CHECK(game::format_card_effect_hint(fight_spell) == "FGHT");

	rules::CardDef sac_spell;
	sac_spell.type = rules::CardType::sorcery;
	sac_spell.effects.push_back({ rules::EffectKind::opponent_sacrifices, 1 });
	CHECK(game::format_card_effect_hint(sac_spell) == "SAC 1");

	rules::CardDef drain_spell;
	drain_spell.type = rules::CardType::sorcery;
	drain_spell.effects.push_back({ rules::EffectKind::drain_life, 3 });
	CHECK(game::format_card_effect_hint(drain_spell) == "DRN 3");

	rules::CardDef fetch_spell;
	fetch_spell.type = rules::CardType::sorcery;
	fetch_spell.effects.push_back({ rules::EffectKind::fetch_basic_land });
	CHECK(game::format_card_effect_hint(fetch_spell) == "LAND");

	rules::CardDef trg;
	trg.triggers.push_back({ rules::TriggerEvent::when_deals_combat_damage, {} });
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "HIT");
	trg.triggers[0].event = rules::TriggerEvent::at_upkeep;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "UPK");
	trg.triggers[0].event = rules::TriggerEvent::at_end_step;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "END");
	trg.triggers[0].event = rules::TriggerEvent::when_cast_noncreature;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "CST");
	trg.triggers[0].event = rules::TriggerEvent::when_gains_life;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "LFE");
	trg.triggers[0].event = rules::TriggerEvent::when_any_creature_dies;
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "MORT");
	trg.triggers.push_back({ rules::TriggerEvent::when_enters, {} });
	CHECK(std::string(game::format_card_trigger_badge(trg)) == "TRG");

	CHECK(game::format_combat_trade_badge(false, false, 0).empty());
	CHECK(game::format_combat_trade_badge(false, true, 0) == "KILL");
	CHECK(game::format_combat_trade_badge(true, true, 0) == "TRADE");
	CHECK(game::format_combat_trade_badge(true, false, 0) == "DIES");
	CHECK(game::format_combat_trade_badge(false, true, 4) == "TRMP 4");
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
		{ owned_nonbasic, 3 },
		{ missing_nonbasic, 2 },
		{ basic_land, 8 },
	};
	const std::string code = world::encode_deck_code(pack, wanted);
	const world::DeckCodeImportSummary summary =
		world::import_deck_code_clamped(code, save, pack);
	REQUIRE(summary.ok);
	CHECK(summary.total_imported == 9);   // 1 owned non-basic + 8 basics
	CHECK(summary.clamped_copies == 4);   // 2 excess owned + 2 missing
	CHECK(summary.missing_cards == 1);    // missing_nonbasic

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
	sac_snap.match_state->set_pending_choice(rules::PendingSacrifice{ 0, 0 });
	CHECK_THROWS_AS(game::validate_resume_snapshot(sac_snap, pack), std::runtime_error);

	game::ResumeSnapshot empty_fetch;
	empty_fetch.schema_version = game::current_resume_schema_version;
	empty_fetch.pack_id = pack.id;
	empty_fetch.match_state.emplace();
	empty_fetch.match_state->set_pending_choice(rules::PendingLandFetch{ 0, {} });
	CHECK_THROWS_AS(game::validate_resume_snapshot(empty_fetch, pack), std::runtime_error);

	game::ResumeSnapshot unmatched_fetch;
	unmatched_fetch.schema_version = game::current_resume_schema_version;
	unmatched_fetch.pack_id = pack.id;
	unmatched_fetch.match_state.emplace();
	unmatched_fetch.match_state->set_pending_choice(
		rules::PendingLandFetch{ 0, { rules::ManaColor::white } });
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
		if (modal_id.empty() && !card.modal_options.empty()) modal_id = card.id;
		if (cycling_id.empty() && card.cycling_cost.has_value()) cycling_id = card.id;
		if (flashback_id.empty() && card.flashback_cost.has_value()) flashback_id = card.id;
		if (saga_id.empty() && !card.saga_chapters.empty()) saga_id = card.id;
		if (x_cost_id.empty() && card.has_x_cost) x_cost_id = card.id;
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
	for (const std::string& id : { modal_id, cycling_id, flashback_id, saga_id, x_cost_id, add_cost_id })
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
			entries.push_back(world::DeckEntry{ id, 1 });
		}
	}

	const std::string code = world::encode_deck_code(pack, entries);
	CHECK(code.rfind("MC1:" + pack.id + ":", 0) == 0);

	const world::DeckCodeDecodeResult decoded = world::decode_deck_code(code, pack);
	REQUIRE(decoded.ok);
	CHECK(decoded.entries.size() == entries.size());

	const world::DeckCodeImportSummary imported =
		world::import_deck_code_clamped(code, save, pack);
	REQUIRE(imported.ok);
	CHECK(imported.clamped_copies == 0);
	CHECK(imported.missing_cards == 0);
	CHECK(imported.total_imported == static_cast<int>(entries.size()));
	CHECK(world::validate_deck_for_modifier(imported.entries, pack, rules::DuelModifier::singleton).legal);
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
	base.ng_plus_badge_club_ids = { pack.clubs.front().id };
	base.completed_lesson_ids = { "lesson_basics_combat" };
	base.completed_daily_seed = 0x123456789ABCDEF0ULL;
	base.completed_weekly_seed = 0x0FEDCBA987654321ULL;
	base.daily_cup_best_score = 4;
	base.swiss_leagues_won = 2;
	base.unlocked_secret_npc_ids = { "secret_rival_1" };
	base.trader_last_swap_seed = 0xCAFEBABE11223344ULL;
	const std::string exported_v9 = game::serialize_campaign_save(base);
	CHECK(exported_v9.find("\"schema_version\": 9") != std::string::npos);

	const world::CampaignSave roundtrip = game::parse_campaign_save(exported_v9, "export_v9.json");
	CHECK(roundtrip.schema_version == 9);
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

	const std::array<std::string, 8> legacy_backups = {{
		R"({"schema_version":1,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":11,"wins":1,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[]})",
		R"({"schema_version":2,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":22,"wins":2,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false})",
		R"({"schema_version":3,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":33,"wins":3,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"lcd","reduce_motion":true,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[]})",
		R"({"schema_version":4,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":44,"wins":4,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"crt","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"fast","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2})",
		R"({"schema_version":5,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":55,"wins":5,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0})",
		R"({"schema_version":6,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":66,"wins":6,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true})",
		R"({"schema_version":7,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":77,"wins":7,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true,"bounty_streak":0,"pity_uncommon":0,"pity_rare":0})",
		R"({"schema_version":8,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":88,"wins":8,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true,"bounty_streak":0,"pity_uncommon":0,"pity_rare":0,"crafting_shards":0,"shop_rotation_seed":0,"duels_since_shop_refresh":0,"completed_quest_ids":[],"quest_progress":{},"unlocked_cosmetic_ids":[],"foil_card_ids":[],"equipped_playmat_id":"","equipped_card_back_id":"","equipped_avatar_id":"","rival_stage_progress":{},"puzzle_best_actions":{},"sfx_muted":false,"music_muted":false,"high_contrast":false,"large_text":false,"tap_only_mode":false,"left_handed_hud":false,"casual_assist":false,"auto_resume_on_launch":false})"
	}};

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
		explicit V9SaveCleanup(std::string p) : primary(std::move(p)) { erase_all(this->primary); }
		~V9SaveCleanup() { erase_all(this->primary); }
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
	v8_for_bak.replace(demo_pos, std::string("\"pack_id\":\"demo\"").size(), "\"pack_id\":\"tst_v9_bak_rot\"");
	write_raw_save(bak_save_path, "{corrupt primary");
	write_raw_save(bak_save_path + ".bak", v8_for_bak);

	std::string load_warn;
	const world::CampaignSave recovered_v8 = game::load_campaign_save(bak_pack, &load_warn);
	CHECK(load_warn.find("restored backup") != std::string::npos);
	CHECK(recovered_v8.schema_version == 9);
	CHECK(recovered_v8.currency == 88);
	CHECK(recovered_v8.wins == 8);
	CHECK(recovered_v8.master_league_tier == 0);

	// Establish valid v9 primary (222) -> rotate to .bak on saving (333).
	V9SaveCleanup::erase_all(bak_save_path);
	world::CampaignSave v9_a = world::make_new_game_save(bak_pack, bak_pack.starter_deck_ids.front());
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

TEST_CASE("PointerTracker arbitrates drag (>= 12 px), stationary tap, and stationary long-press")
{
	const labrador::Viewport viewport(0.0f, 0.0f, 288.0f, 512.0f);
	const labrador::Camera camera(0.0f, 0.0f, 1.0f);
	game::set_pointer_unwarp(nullptr, nullptr);

	SUBCASE("stationary short tap fires tap_released without drag or long-press")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(40, 40));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(down.pressed);
		CHECK(down.held);
		CHECK_FALSE(down.dragging);

		mouse.on_move(labrador::Vector2I(43, 44));
		mouse.poll();
		const auto hold = tracker.update(0.10f, mouse, touch, camera, viewport);
		CHECK(hold.held);
		CHECK_FALSE(hold.drag_started);
		CHECK_FALSE(hold.dragging);
		CHECK_FALSE(hold.long_pressed);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto up = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(up.released);
		CHECK(up.tap_released);
		CHECK_FALSE(up.drag_released);
		CHECK_FALSE(up.long_pressed);
	}

	SUBCASE("stationary hold >= 0.35s fires long_pressed without drag or tap")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(50, 80));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.poll();
		const auto lp = tracker.update(0.36f, mouse, touch, camera, viewport);
		CHECK(lp.held);
		CHECK(lp.long_pressed);
		CHECK_FALSE(lp.drag_started);
		CHECK_FALSE(lp.dragging);

		// Moving >= 12 px after long_press_fired_ must not retroactively enter drag.
		mouse.on_move(labrador::Vector2I(80, 80));
		mouse.poll();
		const auto after = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(after.drag_started);
		CHECK_FALSE(after.dragging);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto up = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(up.released);
		CHECK_FALSE(up.tap_released);
		CHECK_FALSE(up.drag_released);
	}

	SUBCASE("mouse drag >= 12 px suppresses tap and long-press")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(100, 200));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_move(labrador::Vector2I(112, 200));
		mouse.poll();
		const auto d0 = tracker.update(0.05f, mouse, touch, camera, viewport);
		CHECK(d0.drag_started);
		CHECK(d0.dragging);
		CHECK(d0.drag_delta.x == doctest::Approx(12.0f));
		CHECK(d0.drag_delta.y == doctest::Approx(0.0f));
		CHECK_FALSE(d0.long_pressed);

		mouse.on_move(labrador::Vector2I(112, 160));
		mouse.poll();
		const auto d1 = tracker.update(0.50f, mouse, touch, camera, viewport);
		CHECK_FALSE(d1.drag_started);
		CHECK(d1.dragging);
		CHECK(d1.drag_delta.x == doctest::Approx(12.0f));
		CHECK(d1.drag_delta.y == doctest::Approx(-40.0f));
		CHECK_FALSE(d1.long_pressed);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto up = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(up.released);
		CHECK(up.drag_released);
		CHECK_FALSE(up.tap_released);
		CHECK_FALSE(up.long_pressed);
		CHECK(up.drag_delta.x == doctest::Approx(12.0f));
		CHECK(up.drag_delta.y == doctest::Approx(-40.0f));
	}

	SUBCASE("touch drag >= 12 px suppresses tap and long-press")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		touch.set_focused(true);
		touch.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		touch.on_down(99u, labrador::Vector2I(60, 400));
		touch.poll();
		const auto down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(down.pressed);

		touch.on_move(99u, labrador::Vector2I(60, 388));
		touch.poll();
		const auto d0 = tracker.update(0.05f, mouse, touch, camera, viewport);
		CHECK(d0.drag_started);
		CHECK(d0.dragging);
		CHECK(d0.drag_delta.y == doctest::Approx(-12.0f));

		touch.poll();
		const auto d1 = tracker.update(0.45f, mouse, touch, camera, viewport);
		CHECK_FALSE(d1.long_pressed);
		CHECK(d1.dragging);

		touch.on_move(99u, labrador::Vector2I(60, 370));
		touch.poll();
		const auto d2 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(d2.dragging);
		CHECK(d2.drag_delta.y == doctest::Approx(-30.0f));

		touch.on_up(99u, labrador::Vector2I(60, 370));
		touch.poll();
		const auto up = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(up.released);
		CHECK(up.drag_released);
		CHECK_FALSE(up.tap_released);
		CHECK_FALSE(up.long_pressed);
		CHECK(up.drag_delta.y == doctest::Approx(-30.0f));
	}
}

TEST_CASE("UiInput combines held-level edges, filters stick deadzone, flips InputVisualMode, and gates rumble")
{
	labrador::ScriptedGamepadSource source;
	labrador::GamepadReader reader(source);
	labrador::Gamepads gamepads(&reader);
	labrador::Keyboard keyboard;
	game::UiInput ui_input;

	keyboard.set_focused(true);
	keyboard.poll();

	labrador::GamepadState pad0;
	pad0.connected = true;
	source.set_state(0, pad0);
	gamepads.poll();

	// Initial idle frame stays in pointer mode.
	auto s0 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s0.visual_mode == game::InputVisualMode::pointer);
	CHECK_FALSE(s0.show_focus_ring());

	// Press A on gamepad -> confirm edge fires, mode flips to nav.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::a);
	source.set_state(0, pad0);
	gamepads.poll();
	keyboard.poll();
	auto s1 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s1.is_pressed(game::UiNavAction::confirm));
	CHECK(s1.is_held(game::UiNavAction::confirm));
	CHECK(s1.visual_mode == game::InputVisualMode::nav);
	CHECK(s1.show_focus_ring());
	CHECK(ui_input.last_active_gamepad_slot() == 0);

	// Press Enter on keyboard WHILE A is still held -> combined held level must NOT fire a second edge.
	keyboard.on_key_down(labrador::Key::enter);
	keyboard.poll();
	gamepads.poll();
	auto s2 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s2.is_pressed(game::UiNavAction::confirm));
	CHECK(s2.is_held(game::UiNavAction::confirm));

	// Release A while Enter stays held -> still held, no new edge.
	pad0.buttons = 0;
	source.set_state(0, pad0);
	gamepads.poll();
	keyboard.poll();
	auto s3 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s3.is_pressed(game::UiNavAction::confirm));
	CHECK(s3.is_held(game::UiNavAction::confirm));

	// Release Enter -> returns to not held.
	keyboard.on_key_up(labrador::Key::enter);
	keyboard.poll();
	gamepads.poll();
	auto s4 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s4.is_held(game::UiNavAction::confirm));

	// Pointer activity flips visual mode back to pointer.
	auto s5 = ui_input.update(0.016f, &keyboard, &gamepads, true);
	CHECK(s5.visual_mode == game::InputVisualMode::pointer);
	CHECK_FALSE(s5.show_focus_ring());

	// Stick deflection inside deadzone (0.35f) emits no nav input.
	pad0.left_stick = labrador::Vector2F(0.25f, 0.15f);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s6 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s6.is_held(game::UiNavAction::right));
	CHECK_FALSE(s6.is_pressed(game::UiNavAction::right));
	CHECK(s6.visual_mode == game::InputVisualMode::pointer);

	// Stick deflection beyond deadzone fires right edge, then auto-repeats after initial delay.
	pad0.left_stick = labrador::Vector2F(0.90f, 0.0f);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s7 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s7.is_pressed(game::UiNavAction::right));
	CHECK(s7.visual_mode == game::InputVisualMode::nav);

	gamepads.poll();
	auto s8 = ui_input.update(0.20f, &keyboard, &gamepads, false);
	CHECK_FALSE(s8.is_pressed(game::UiNavAction::right));
	auto s9 = ui_input.update(0.20f, &keyboard, &gamepads, false);
	CHECK(s9.is_pressed(game::UiNavAction::right));

	// Rumble gating: disabled or reduce_motion suppresses vibration; enabled submits & stop emits stop.
	source.clear_records();
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, false, false, 0.5f, 0.3f, 0.12f, 0));
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, true, true, 0.5f, 0.3f, 0.12f, 0));
	CHECK(source.records().empty());

	CHECK(game::trigger_gamepad_rumble(&gamepads, true, false, 0.5f, 0.3f, 0.12f, 0));
	game::stop_all_gamepad_rumble(&gamepads);
	bool saw_vibrate = false;
	bool saw_stop = false;
	for (const labrador::ScriptedGamepadRecord& rec : source.records())
	{
		if (rec.event == labrador::ScriptedGamepadEvent::vibrate && rec.slot == 0 && rec.accepted)
		{
			saw_vibrate = true;
		}
		if (rec.event == labrador::ScriptedGamepadEvent::stop && rec.slot == 0)
		{
			saw_stop = true;
		}
	}
	CHECK(saw_vibrate);
	CHECK(saw_stop);
}

TEST_CASE("AudioManager handles null init safely and resolves BGM fallbacks cleanly")
{
	// Null init safety: all calls must be safe no-ops.
	{
		game::AudioManager null_audio;
		null_audio.init(nullptr, nullptr);
		null_audio.apply_settings(0.5f, 0.7f, false);
		null_audio.apply_settings(1.5f, -0.5f, true);
		CHECK_FALSE(null_audio.unlocked());
		null_audio.request_bgm(game::BgmTrack::cup);
		null_audio.request_bgm(game::BgmTrack::puzzle);
		null_audio.request_bgm(game::BgmTrack::victory);
		null_audio.notify_user_gesture();
		CHECK(null_audio.unlocked());
		null_audio.play_sfx(game::SfxId::saga_chime);
		null_audio.play_sfx(game::SfxId::cycling_swoosh);
		null_audio.play_sfx(game::SfxId::flashback_echo);
		null_audio.play_sfx(game::SfxId::modal_select);
		null_audio.play_sfx(game::SfxId::bounty_complete);
		null_audio.play_sfx(game::SfxId::achievement_fanfare);
		null_audio.update(0.1f);
		CHECK_FALSE(null_audio.resolve_music_handle(game::BgmTrack::none).valid());
		CHECK_FALSE(null_audio.resolve_music_handle(game::BgmTrack::club).valid());
		CHECK_FALSE(null_audio.resolve_music_handle(game::BgmTrack::duel).valid());
		CHECK_FALSE(null_audio.resolve_music_handle(game::BgmTrack::cup).valid());
		CHECK_FALSE(null_audio.resolve_music_handle(game::BgmTrack::puzzle).valid());
		CHECK_FALSE(null_audio.resolve_music_handle(game::BgmTrack::victory).valid());
	}

	// BGM fallback chains with valid MusicHandles from AudioResources.
	labrador::AudioResources resources;
	resources.add_music("club", labrador::MusicStream::silent());
	resources.add_music("duel", labrador::MusicStream::silent());
	resources.add_music("boss", labrador::MusicStream::silent());
	resources.add_music("cup", labrador::MusicStream::silent());
	resources.add_music("puzzle", labrador::MusicStream::silent());
	resources.add_music("victory", labrador::MusicStream::silent());

	const auto club = resources.resolve_music("club");
	const auto duel = resources.resolve_music("duel");
	const auto boss = resources.resolve_music("boss");
	const auto cup = resources.resolve_music("cup");
	const auto puzzle = resources.resolve_music("puzzle");
	const auto victory = resources.resolve_music("victory");

	game::AudioManager audio;
	audio.init(nullptr, nullptr);

	// Only club bound: cup, puzzle, boss, and victory all fall back to club.
	audio.bind_music(club, {});
	CHECK(audio.resolve_music_handle(game::BgmTrack::club) == club);
	CHECK_FALSE(audio.resolve_music_handle(game::BgmTrack::duel).valid());
	CHECK(audio.resolve_music_handle(game::BgmTrack::boss) == club);
	CHECK(audio.resolve_music_handle(game::BgmTrack::cup) == club);
	CHECK(audio.resolve_music_handle(game::BgmTrack::puzzle) == club);
	CHECK(audio.resolve_music_handle(game::BgmTrack::victory) == club);

	// Club + duel bound: cup/puzzle/boss fall back to duel; victory falls back to club.
	audio.bind_music(club, duel);
	CHECK(audio.resolve_music_handle(game::BgmTrack::boss) == duel);
	CHECK(audio.resolve_music_handle(game::BgmTrack::cup) == duel);
	CHECK(audio.resolve_music_handle(game::BgmTrack::puzzle) == duel);
	CHECK(audio.resolve_music_handle(game::BgmTrack::victory) == club);

	// All 6 bound: every track resolves to its own handle.
	audio.bind_music(club, duel, boss, cup, puzzle, victory);
	CHECK(audio.resolve_music_handle(game::BgmTrack::club) == club);
	CHECK(audio.resolve_music_handle(game::BgmTrack::duel) == duel);
	CHECK(audio.resolve_music_handle(game::BgmTrack::boss) == boss);
	CHECK(audio.resolve_music_handle(game::BgmTrack::cup) == cup);
	CHECK(audio.resolve_music_handle(game::BgmTrack::puzzle) == puzzle);
	CHECK(audio.resolve_music_handle(game::BgmTrack::victory) == victory);
	CHECK_FALSE(audio.resolve_music_handle(game::BgmTrack::none).valid());
}

TEST_CASE("AudioManager split mutes, focus mute, ducking, and lazy rebind crossfade")
{
	// Declare AudioDevice before AudioResources so streams/banks are destroyed before device.
	const std::filesystem::path audio_dir =
		std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	labrador::AudioDevice device;
	labrador::AudioResources resources;
	const auto club_stream_h = device.open_music_stream(
		labrador::path_to_utf8(audio_dir / "club_bgm.ogg"));
	const auto duel_stream_h = device.open_music_stream(
		labrador::path_to_utf8(audio_dir / "duel_bgm.ogg"));
	resources.add_music("club", std::make_unique<labrador::MusicStream>(&device, club_stream_h));
	resources.add_music("duel", std::make_unique<labrador::MusicStream>(&device, duel_stream_h));
	const auto club = resources.resolve_music("club");
	const auto duel = resources.resolve_music("duel");
	labrador::MusicStream* club_ptr = resources.music(club);
	labrador::MusicStream* duel_ptr = resources.music(duel);
	REQUIRE(club_ptr != nullptr);
	REQUIRE(duel_ptr != nullptr);
	REQUIRE(club_ptr->audible());
	REQUIRE(duel_ptr->audible());

	game::AudioManager audio;
	audio.init(&device, &resources);
	const auto sfx_grp = resources.resolve_sound_group("sfx");
	const auto music_grp = resources.resolve_sound_group("music");

	audio.apply_settings(0.8f, 0.6f, true, false);
	CHECK(audio.sfx_muted());
	CHECK_FALSE(audio.music_muted());
	CHECK_FALSE(audio.focus_muted());
	CHECK(audio.duck_gain() == doctest::Approx(1.0f));
	CHECK(resources.group_volume(sfx_grp) == doctest::Approx(0.0f));
	CHECK(resources.group_volume(music_grp) == doctest::Approx(0.6f));

	audio.apply_settings(0.8f, 0.6f, false, true);
	CHECK_FALSE(audio.sfx_muted());
	CHECK(audio.music_muted());
	CHECK(resources.group_volume(sfx_grp) == doctest::Approx(0.8f));
	CHECK(resources.group_volume(music_grp) == doctest::Approx(0.0f));

	audio.set_focus_muted(true);
	CHECK(audio.focus_muted());
	CHECK(resources.group_volume(sfx_grp) == doctest::Approx(0.0f));
	CHECK(resources.group_volume(music_grp) == doctest::Approx(0.0f));
	audio.set_focus_muted(false);
	CHECK_FALSE(audio.focus_muted());
	CHECK(resources.group_volume(sfx_grp) == doctest::Approx(0.8f));
	CHECK(resources.group_volume(music_grp) == doctest::Approx(0.0f));

	// Muted SFX must not trigger music ducking.
	audio.apply_settings(0.8f, 0.6f, true, false);
	audio.notify_user_gesture();
	audio.play_sfx(game::SfxId::victory_fanfare);
	CHECK(audio.duck_gain() == doctest::Approx(1.0f));
	CHECK(resources.group_volume(music_grp) == doctest::Approx(0.6f));

	// Active crossfade transitions both streams cleanly across 0.35s duration.
	audio.apply_settings(0.8f, 0.6f, false, false);
	audio.bind_music(club, duel);
	audio.request_bgm(game::BgmTrack::club);
	CHECK(club_ptr->state() == labrador::SoundState::playing);
	CHECK(duel_ptr->state() == labrador::SoundState::stopped);
	audio.update(0.40f);
	audio.request_bgm(game::BgmTrack::duel);
	CHECK(club_ptr->state() == labrador::SoundState::playing);
	CHECK(duel_ptr->state() == labrador::SoundState::playing);
	audio.update(0.18f);
	CHECK(club_ptr->state() == labrador::SoundState::playing);
	CHECK(duel_ptr->state() == labrador::SoundState::playing);
	audio.update(0.25f);
	CHECK(club_ptr->state() == labrador::SoundState::stopped);
	CHECK(duel_ptr->state() == labrador::SoundState::playing);

	// Late-arriving duel BGM rebind keeps desired_track() intact and starts streaming.
	audio.reset_bgm_state();
	CHECK(duel_ptr->state() == labrador::SoundState::stopped);
	audio.bind_music(club, {});
	audio.request_bgm(game::BgmTrack::duel);
	CHECK(audio.desired_track() == game::BgmTrack::duel);
	CHECK(duel_ptr->state() == labrador::SoundState::stopped);
	audio.bind_music(club, duel);
	CHECK(audio.resolve_music_handle(game::BgmTrack::duel) == duel);
	CHECK(duel_ptr->state() == labrador::SoundState::playing);
	audio.update(0.40f);

	// victory_fanfare ducks music to 0.18 (hold 1.10s, release 0.45s) and recovers smoothly.
	audio.play_sfx(game::SfxId::victory_fanfare);
	CHECK(audio.duck_gain() == doctest::Approx(0.18f));
	CHECK(resources.group_volume(music_grp) == doctest::Approx(0.6f * 0.18f));
	audio.update(1.00f);
	CHECK(audio.duck_gain() == doctest::Approx(0.18f));
	audio.update(0.32f);
	CHECK(audio.duck_gain() > 0.18f);
	CHECK(audio.duck_gain() < 1.0f);
	CHECK(resources.group_volume(music_grp) == doctest::Approx(0.6f * audio.duck_gain()));
	audio.update(0.30f);
	CHECK(audio.duck_gain() == doctest::Approx(1.0f));
	CHECK(resources.group_volume(music_grp) == doctest::Approx(0.6f));

	audio.reset_bgm_state();
	CHECK(audio.desired_track() == game::BgmTrack::none);
	CHECK(duel_ptr->state() == labrador::SoundState::stopped);
}

TEST_CASE("DuelVfxState CardFlight and ClashRing lifecycle and reduce_motion suppression")
{
	game::DuelVfxState vfx;
	CHECK(vfx.active_flight_count() == 0);
	CHECK(vfx.active_clash_count() == 0);

	// Invalid durations / radii / NaN are safely ignored.
	vfx.spawn_card_flight(
		labrador::Vector2F(0.0f, 0.0f), labrador::Vector2F(10.0f, 10.0f),
		labrador::Colour::white, "BAD", 0.0f, 12.0f);
	vfx.spawn_card_flight(
		labrador::Vector2F(0.0f, 0.0f), labrador::Vector2F(10.0f, 10.0f),
		labrador::Colour::white, "NAN", std::numeric_limits<float>::quiet_NaN(), 12.0f);
	vfx.spawn_clash_ring(labrador::Vector2F(50.0f, 50.0f), labrador::Colour::white, -0.1f, 20.0f);
	vfx.spawn_clash_ring(labrador::Vector2F(50.0f, 50.0f), labrador::Colour::white, 0.24f, 0.0f);
	CHECK(vfx.active_flight_count() == 0);
	CHECK(vfx.active_clash_count() == 0);

	// Valid flights and clash rings decay cleanly over time.
	vfx.spawn_card_flight(
		labrador::Vector2F(20.0f, 300.0f), labrador::Vector2F(140.0f, 200.0f),
		labrador::Colour(242, 193, 78), "BOLT", 0.22f, 18.0f);
	vfx.spawn_clash_ring(
		labrador::Vector2F(144.0f, 120.0f), labrador::Colour(220, 82, 82), 0.24f, 26.0f);
	CHECK(vfx.active_flight_count() == 1);
	CHECK(vfx.active_clash_count() == 1);

	vfx.update(0.10f, false);
	CHECK(vfx.active_flight_count() == 1);
	CHECK(vfx.active_clash_count() == 1);

	vfx.update(0.13f, false);
	CHECK(vfx.active_flight_count() == 0);
	CHECK(vfx.active_clash_count() == 1);

	vfx.update(0.05f, false);
	CHECK(vfx.active_clash_count() == 0);

	// reduce_motion clears active flights, clash rings, and shake immediately.
	vfx.spawn_card_flight(
		labrador::Vector2F(10.0f, 10.0f), labrador::Vector2F(100.0f, 100.0f),
		labrador::Colour::white, "DRW", 0.22f, 14.0f);
	vfx.spawn_clash_ring(
		labrador::Vector2F(80.0f, 80.0f), labrador::Colour::white, 0.24f, 24.0f);
	vfx.trigger_shake(3.0f, 0.20f, false);
	CHECK(vfx.active_flight_count() == 1);
	CHECK(vfx.active_clash_count() == 1);
	CHECK(vfx.shake_timer() > 0.0f);

	vfx.update(0.016f, true);
	CHECK(vfx.active_flight_count() == 0);
	CHECK(vfx.active_clash_count() == 0);
	CHECK(vfx.shake_timer() == doctest::Approx(0.0f));
}

TEST_CASE("ScreenTransition quantizes 4-step retro fade-in/fade-out and skips instantly on reduce_motion")
{
	game::ScreenTransition tr;
	CHECK_FALSE(tr.active());
	CHECK_FALSE(tr.is_fading_out());
	CHECK_FALSE(tr.finished_fade_out());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	// Quantized 4-step fade-in (1.0 -> 0.75 -> 0.5 -> 0.25 -> 0.0).
	tr.start_fade_in(labrador::Colour::black, 0.20f, false);
	CHECK(tr.active());
	CHECK_FALSE(tr.is_fading_out());
	CHECK(tr.alpha() == doctest::Approx(1.0f));

	tr.update(0.05f, false); // progress 0.25 -> raw 0.75
	CHECK(tr.alpha() == doctest::Approx(0.75f));

	tr.update(0.05f, false); // progress 0.50 -> raw 0.50
	CHECK(tr.alpha() == doctest::Approx(0.50f));

	tr.update(0.05f, false); // progress 0.75 -> raw 0.25
	CHECK(tr.alpha() == doctest::Approx(0.25f));

	tr.update(0.05f, false); // done
	CHECK_FALSE(tr.active());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	// Quantized 4-step fade-out holding at 1.0 until consumed.
	tr.start_fade_out(labrador::Colour::black, 0.20f, false);
	CHECK(tr.active());
	CHECK(tr.is_fading_out());
	CHECK_FALSE(tr.finished_fade_out());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	tr.update(0.05f, false);
	CHECK(tr.alpha() == doctest::Approx(0.25f));
	tr.update(0.05f, false);
	CHECK(tr.alpha() == doctest::Approx(0.50f));
	tr.update(0.05f, false);
	CHECK(tr.alpha() == doctest::Approx(0.75f));
	tr.update(0.06f, false);
	CHECK_FALSE(tr.active());
	CHECK(tr.finished_fade_out());
	CHECK(tr.alpha() == doctest::Approx(1.0f));
	CHECK(tr.consume_finished_fade_out());
	CHECK_FALSE(tr.finished_fade_out());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	// reduce_motion skips fade-in and fade-out instantaneously.
	tr.start_fade_in(labrador::Colour::black, 0.15f, true);
	CHECK_FALSE(tr.active());
	CHECK(tr.alpha() == doctest::Approx(0.0f));

	tr.start_fade_out(labrador::Colour::black, 0.15f, true);
	CHECK_FALSE(tr.active());
	CHECK(tr.finished_fade_out());
	CHECK(tr.consume_finished_fade_out());

	// Enabling reduce_motion mid fade-out completes immediately.
	tr.start_fade_out(labrador::Colour::black, 0.15f, false);
	CHECK(tr.active());
	tr.update(0.016f, true);
	CHECK_FALSE(tr.active());
	CHECK(tr.finished_fade_out());
	tr.clear();
	CHECK_FALSE(tr.finished_fade_out());
}

TEST_CASE("colorblind_mode toggles cleanly and resets back to default")
{
	const bool original = game::colorblind_mode();
	game::set_colorblind_mode(false);
	CHECK_FALSE(game::colorblind_mode());

	game::set_colorblind_mode(true);
	CHECK(game::colorblind_mode());

	game::set_colorblind_mode(true);
	CHECK(game::colorblind_mode());

	game::set_colorblind_mode(false);
	CHECK_FALSE(game::colorblind_mode());

	game::set_colorblind_mode(original);
}

TEST_CASE("trigger_gamepad_rumble suppresses when disabled or reduce_motion and stops all slots")
{
	labrador::ScriptedGamepadSource source;
	labrador::GamepadReader reader(source);
	labrador::Gamepads gamepads(&reader);

	labrador::GamepadState pad0;
	pad0.connected = true;
	labrador::GamepadState pad1;
	pad1.connected = true;
	source.set_state(0, pad0);
	source.set_state(1, pad1);
	gamepads.poll();

	// Suppressed when rumble disabled.
	source.clear_records();
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, false, false, 0.6f, 0.4f, 0.15f));
	CHECK(source.records().empty());

	// Suppressed when reduce_motion is enabled.
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, true, true, 0.6f, 0.4f, 0.15f));
	CHECK(source.records().empty());

	// Suppressed when both disabled and reduce_motion are true.
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, false, true, 0.6f, 0.4f, 0.15f));
	CHECK(source.records().empty());

	// Suppressed on zero duration or zero strength.
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, true, false, 0.6f, 0.4f, 0.0f));
	CHECK_FALSE(game::trigger_gamepad_rumble(&gamepads, true, false, 0.0f, 0.0f, 0.15f));
	CHECK(source.records().empty());

	// Enabled + no reduce_motion broadcasts to connected slots, then stop_all stops all slots.
	CHECK(game::trigger_gamepad_rumble(&gamepads, true, false, 0.5f, 0.25f, 0.12f));
	game::stop_all_gamepad_rumble(&gamepads);

	int vibrate_count = 0;
	bool saw_stop_0 = false;
	bool saw_stop_1 = false;
	for (const labrador::ScriptedGamepadRecord& rec : source.records())
	{
		if (rec.event == labrador::ScriptedGamepadEvent::vibrate && rec.accepted)
		{
			++vibrate_count;
		}
		else if (rec.event == labrador::ScriptedGamepadEvent::stop)
		{
			if (rec.slot == 0) saw_stop_0 = true;
			if (rec.slot == 1) saw_stop_1 = true;
		}
	}
	CHECK(vibrate_count == 2);
	CHECK(saw_stop_0);
	CHECK(saw_stop_1);

	// Null Gamepads pointer is a safe no-op.
	CHECK_FALSE(game::trigger_gamepad_rumble(nullptr, true, false, 0.5f, 0.5f, 0.1f));
	game::stop_all_gamepad_rumble(nullptr);
}

TEST_CASE("UiInput multi-frame gamepad navigation sequence and auto-hiding focus ring")
{
	labrador::ScriptedGamepadSource source;
	labrador::GamepadReader reader(source);
	labrador::Gamepads gamepads(&reader);
	labrador::Keyboard keyboard;
	keyboard.set_focused(true);

	game::UiInput ui_input;
	ui_input.reset();

	// Starts in pointer mode (focus ring hidden).
	auto s0 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s0.visual_mode == game::InputVisualMode::pointer);
	CHECK_FALSE(s0.show_focus_ring());

	// Frame 1: Connect gamepad (idle) -> still pointer mode.
	labrador::GamepadState pad0;
	pad0.connected = true;
	source.set_state(0, pad0);
	gamepads.poll();
	auto s1 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s1.show_focus_ring());

	// Frame 2: D-pad down moves -> shows focus ring.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::dpad_down);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s2 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s2.is_pressed(game::UiNavAction::down));
	CHECK(s2.show_focus_ring());

	// Frame 3: Release D-pad, press A -> confirms, focus ring remains visible.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::a);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s3 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s3.is_pressed(game::UiNavAction::down));
	CHECK(s3.is_pressed(game::UiNavAction::confirm));
	CHECK(s3.show_focus_ring());

	// Frame 4: Release A, press B -> cancels, focus ring remains visible.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::b);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s4 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s4.is_pressed(game::UiNavAction::cancel));
	CHECK(s4.show_focus_ring());

	// Frame 5: Release B, simulate mouse/touch input -> hides focus ring.
	pad0.buttons = 0;
	source.set_state(0, pad0);
	gamepads.poll();
	auto s5 = ui_input.update(0.016f, &keyboard, &gamepads, true);
	CHECK(s5.visual_mode == game::InputVisualMode::pointer);
	CHECK_FALSE(s5.show_focus_ring());

	// Frame 6: Idle frame stays in pointer mode.
	auto s6 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK_FALSE(s6.show_focus_ring());

	// Frame 7: D-pad right -> shows focus ring again.
	pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::dpad_right);
	source.set_state(0, pad0);
	gamepads.poll();
	auto s7 = ui_input.update(0.016f, &keyboard, &gamepads, false);
	CHECK(s7.is_pressed(game::UiNavAction::right));
	CHECK(s7.visual_mode == game::InputVisualMode::nav);
	CHECK(s7.show_focus_ring());
}

namespace
{
	bool rects_overlap(
		const labrador::RectangleF& a,
		const labrador::RectangleF& b,
		float eps = 0.001f) noexcept
	{
		return a.x < (b.x + b.width - eps) &&
			b.x < (a.x + a.width - eps) &&
			a.y < (b.y + b.height - eps) &&
			b.y < (a.y + a.height - eps);
	}

	void check_rect_in_bounds(const labrador::RectangleF& rect, float view_height)
	{
		CHECK(rect.width > 0.0f);
		CHECK(rect.height > 0.0f);
		CHECK(rect.x >= -0.001f);
		CHECK(rect.y >= -0.001f);
		CHECK(rect.x + rect.width <= game::logical_width + 0.01f);
		CHECK(rect.y + rect.height <= view_height + 0.01f);
	}

	void check_pairwise_disjoint(const std::vector<labrador::RectangleF>& rects)
	{
		for (std::size_t i = 0; i < rects.size(); ++i)
		{
			for (std::size_t j = i + 1; j < rects.size(); ++j)
			{
				CHECK_FALSE(rects_overlap(rects[i], rects[j]));
			}
		}
	}

	void check_mirrored_x(
		const labrador::RectangleF& normal,
		const labrador::RectangleF& left_handed)
	{
		CHECK(left_handed.x == doctest::Approx(game::logical_width - normal.x - normal.width));
		CHECK(left_handed.y == doctest::Approx(normal.y));
		CHECK(left_handed.width == doctest::Approx(normal.width));
		CHECK(left_handed.height == doctest::Approx(normal.height));
	}

	rules::CardDef make_tf_land(const char* id, const char* name, rules::ManaColor color)
	{
		rules::CardDef card;
		card.id = id;
		card.name = name;
		card.type = rules::CardType::land;
		card.produces_colors = { color };
		return card;
	}

	rules::CardDef make_tf_creature(
		const char* id,
		const char* name,
		const char* cost,
		int power,
		int toughness,
		int ward_cost = 0,
		bool is_token = false)
	{
		rules::CardDef card;
		card.id = id;
		card.name = name;
		card.cost = rules::parse_mana_cost(cost);
		card.type = rules::CardType::creature;
		card.power = power;
		card.toughness = toughness;
		card.ward_cost = ward_cost;
		card.is_token = is_token;
		return card;
	}

	int add_tf_perm(
		rules::MatchState& match,
		int controller,
		const char* card_id,
		bool tapped = false,
		bool sick = false,
		bool is_token = false)
	{
		rules::Permanent perm;
		perm.instance_id = match.next_instance_id++;
		perm.card_id = card_id;
		perm.controller = controller;
		perm.tapped = tapped;
		perm.summoning_sick = sick;
		perm.is_token = is_token;
		match.battlefield.push_back(perm);
		return perm.instance_id;
	}

	rules::MatchState make_tf_match()
	{
		rules::MatchState match;
		match.active_player = 0;
		match.priority_player = 0;
		match.phase = rules::Phase::main_1;
		match.turn_number = 3;
		match.players[0].life = 20;
		match.players[1].life = 20;
		match.players[0].library = { "t_mountain", "t_mountain", "t_mountain" };
		match.players[1].library = { "t_mountain", "t_mountain", "t_mountain" };
		return match;
	}

	std::string read_text_file(const std::filesystem::path& path)
	{
		std::ifstream in(path, std::ios::binary);
		if (!in)
		{
			throw std::runtime_error("Failed to open test input file: " + path.string());
		}
		std::ostringstream ss;
		ss << in.rdbuf();
		return ss.str();
	}

	void write_text_file(const std::filesystem::path& path, std::string_view content)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		if (!out)
		{
			throw std::runtime_error("Failed to write test output file: " + path.string());
		}
		out.write(content.data(), static_cast<std::streamsize>(content.size()));
	}

	struct ScopedTempDir
	{
		std::filesystem::path path;

		explicit ScopedTempDir(const std::string& tag)
		{
			static int counter = 0;
			++counter;
			path = std::filesystem::temp_directory_path() /
				("manaclub_w5c_" + tag + "_" + std::to_string(counter));
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
			std::filesystem::create_directories(path);
		}

		~ScopedTempDir()
		{
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
		}

		ScopedTempDir(const ScopedTempDir&) = delete;
		ScopedTempDir& operator=(const ScopedTempDir&) = delete;
	};

	struct ScopedSaveCleanup
	{
		std::vector<std::string> pack_ids;

		void track(const std::string& pack_id)
		{
			pack_ids.push_back(pack_id);
			remove_files_for(pack_id);
		}

		~ScopedSaveCleanup()
		{
			for (const std::string& id : pack_ids)
			{
				remove_files_for(id);
			}
		}

		static void remove_files_for(const std::string& pack_id) noexcept
		{
			try
			{
				const std::string save_path = game::campaign_save_path(pack_id);
				const std::string resume_path = game::resume_snapshot_path(pack_id);
				std::error_code ec;
				std::filesystem::remove(save_path, ec);
				std::filesystem::remove(save_path + ".bak", ec);
				std::filesystem::remove(resume_path, ec);
				std::filesystem::remove(resume_path + ".bak", ec);
			}
			catch (...)
			{
			}
		}
	};

	void copy_demo_pack_with_id(
		const std::filesystem::path& dest_dir,
		const std::string& pack_id)
	{
		const std::filesystem::path src_dir(MANACLUB_DEMO_PACK_DIR);
		std::filesystem::create_directories(dest_dir);

		std::string pack_json = read_text_file(src_dir / "pack.json");
		const std::string needle = "\"id\": \"demo\"";
		const std::size_t pos = pack_json.find(needle);
		REQUIRE(pos != std::string::npos);
		pack_json.replace(pos, needle.size(), "\"id\": \"" + pack_id + "\"");
		write_text_file(dest_dir / "pack.json", pack_json);

		constexpr std::array<const char*, 6> copy_files = {{
			"palette.json",
			"cards.json",
			"decks.json",
			"clubs.json",
			"boosters.json",
			"puzzles.json",
		}};
		for (const char* name : copy_files)
		{
			const std::filesystem::path src_file = src_dir / name;
			std::error_code ec;
			if (std::filesystem::exists(src_file, ec) && !ec)
			{
				write_text_file(dest_dir / name, read_text_file(src_file));
			}
		}
	}

	std::unique_ptr<labrador::Font> make_fixed_width_test_font(int advance_w, int line_h)
	{
		std::vector<labrador::Glyph> glyphs;
		glyphs.reserve(100);
		auto push_glyph = [&](char32_t cp)
		{
			labrador::Glyph g;
			g.character = cp;
			g.subrect = labrador::RectangleI(0, 0, advance_w, line_h);
			g.x_offset = 0.0f;
			g.y_offset = 0.0f;
			g.x_advance = 0.0f;
			glyphs.push_back(g);
		};
		for (char32_t cp = 32; cp <= 126; ++cp)
		{
			push_glyph(cp);
		}
		push_glyph(U'\u00E9'); // 2-byte UTF-8: é
		push_glyph(U'\u03A9'); // 2-byte UTF-8: Ω
		push_glyph(U'\u2605'); // 3-byte UTF-8: ★
		push_glyph(U'\U0001F600'); // 4-byte UTF-8: 😀

		auto font = std::make_unique<labrador::Font>(
			labrador::TextureHandle{},
			std::move(glyphs),
			static_cast<float>(line_h));
		font->set_stand_in('?');
		return font;
	}

	struct ScopedFontScaleMap
	{
		explicit ScopedFontScaleMap(const game::UiFontScaleMap& map)
		{
			game::set_ui_font_scale_map(map);
		}

		~ScopedFontScaleMap()
		{
			game::set_ui_font_scale_map(game::UiFontScaleMap{});
		}

		ScopedFontScaleMap(const ScopedFontScaleMap&) = delete;
		ScopedFontScaleMap& operator=(const ScopedFontScaleMap&) = delete;
	};

	bool is_valid_utf8_prefix_of_codepoints(std::string_view value)
	{
		std::size_t idx = 0;
		while (idx < value.size())
		{
			const std::size_t before = idx;
			const char32_t cp = labrador::next_utf8_code_point(value, idx);
			if (idx <= before || cp == U'\uFFFD')
			{
				return false;
			}
		}
		return true;
	}
}

TEST_CASE("DuelLayoutRects enforces bounds, non-overlap, >=24px targets, and left-handed mirror at 288x512 and 288x640")
{
	struct LayoutCase
	{
		float view_height;
		float safe_top;
		float safe_bottom;
	};
	constexpr std::array<LayoutCase, 4> cases = {{
		{ 512.0f, 0.0f, 0.0f },
		{ 640.0f, 0.0f, 0.0f },
		{ 512.0f, 18.0f, 16.0f },
		{ 640.0f, 18.0f, 16.0f },
	}};

	for (const LayoutCase& tc : cases)
	{
		for (const bool left_handed : { false, true })
		{
			const game::DuelLayoutRects r =
				game::compute_duel_layout_rects(tc.view_height, tc.safe_top, tc.safe_bottom, left_handed);

			CHECK(r.left_handed == left_handed);
			CHECK(r.opp_bar.y >= tc.safe_top - 0.01f);
			CHECK(r.bottom_bar.y + r.bottom_bar.height <= tc.view_height - tc.safe_bottom + 0.01f);

			const std::vector<labrador::RectangleF> all_rects = {
				r.opp_bar, r.center_bar, r.player_land_bar, r.player_bar,
				r.banner_strip, r.hand_area, r.bottom_bar,
				r.opp_life_rect, r.opp_gy_btn_rect, r.opp_exile_rect,
				r.opp_portrait_rect, r.opp_name_rect, r.opp_counts_rect,
				r.modifier_badge_rect, r.help_btn_rect, r.log_btn_rect, r.menu_btn_rect,
				r.center_text_rect, r.stack_badge_rect,
				r.floating_mana_area, r.undo_tap_rect,
				r.player_life_rect, r.player_counts_rect, r.player_sup_btn_rect,
				r.player_exile_rect, r.player_gy_btn_rect, r.player_fb_pill_rect,
				r.tutorial_banner_rect, r.puzzle_turns_rect, r.puzzle_hint_btn,
				r.puzzle_reset_btn, r.puzzle_diff_rect, r.puzzle_hint_overlay,
				r.left_action_btn, r.mid_action_btn, r.cycle_left_btn,
				r.cycle_mid_btn, r.ctrl_btn, r.pass_btn,
			};
			for (const labrador::RectangleF& rect : all_rects)
			{
				check_rect_in_bounds(rect, tc.view_height);
			}

			// Vertical bands do not overlap each other or creature slot rows.
			const std::vector<labrador::RectangleF> vertical_bands = {
				r.opp_bar,
				labrador::RectangleF(0.0f, r.opp_creature_y, game::logical_width, r.slot_height),
				r.center_bar,
				labrador::RectangleF(0.0f, r.player_creature_y, game::logical_width, r.slot_height),
				r.player_land_bar,
				r.player_bar,
				r.banner_strip,
				r.hand_area,
				r.bottom_bar,
			};
			check_pairwise_disjoint(vertical_bands);

			// Simultaneous intra-bar regions are pairwise disjoint.
			check_pairwise_disjoint({
				r.opp_life_rect, r.opp_gy_btn_rect, r.opp_exile_rect,
				r.opp_portrait_rect, r.opp_name_rect, r.modifier_badge_rect,
				r.opp_counts_rect, r.help_btn_rect, r.log_btn_rect, r.menu_btn_rect,
			});
			check_pairwise_disjoint({ r.center_text_rect, r.stack_badge_rect });
			check_pairwise_disjoint({ r.floating_mana_area, r.undo_tap_rect });
			check_pairwise_disjoint({
				r.player_life_rect, r.player_counts_rect, r.player_sup_btn_rect,
				r.player_exile_rect, r.player_gy_btn_rect, r.player_fb_pill_rect,
			});
			check_pairwise_disjoint({
				r.puzzle_turns_rect, r.puzzle_hint_btn, r.puzzle_reset_btn, r.puzzle_diff_rect,
			});
			check_pairwise_disjoint({
				r.left_action_btn, r.mid_action_btn, r.ctrl_btn, r.pass_btn,
			});
			check_pairwise_disjoint({
				r.cycle_left_btn, r.cycle_mid_btn, r.ctrl_btn, r.pass_btn,
			});

			// Interactive touch targets satisfy the >= 24px minimum height contract.
			const std::vector<labrador::RectangleF> touch_targets = {
				r.opp_life_rect, r.opp_gy_btn_rect, r.opp_exile_rect,
				r.help_btn_rect, r.log_btn_rect, r.menu_btn_rect,
				r.stack_badge_rect, r.undo_tap_rect,
				r.player_life_rect, r.player_sup_btn_rect,
				r.player_exile_rect, r.player_gy_btn_rect, r.player_fb_pill_rect,
				r.puzzle_hint_btn, r.puzzle_reset_btn,
				r.left_action_btn, r.mid_action_btn,
				r.cycle_left_btn, r.cycle_mid_btn,
				r.ctrl_btn, r.pass_btn,
			};
			for (const labrador::RectangleF& target : touch_targets)
			{
				CHECK(target.height >= game::min_touch_target_height);
			}

			// Minimum 4px gaps between adjacent buttons on shared rows (both handedness modes).
			CHECK((r.opp_gy_btn_rect.y - (r.opp_life_rect.y + r.opp_life_rect.height)) >=
				game::min_touch_target_gap - 0.01f);
			if (!left_handed)
			{
				CHECK((r.opp_exile_rect.x - (r.opp_gy_btn_rect.x + r.opp_gy_btn_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.log_btn_rect.x - (r.help_btn_rect.x + r.help_btn_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.menu_btn_rect.x - (r.log_btn_rect.x + r.log_btn_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.player_exile_rect.x - (r.player_sup_btn_rect.x + r.player_sup_btn_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.player_gy_btn_rect.x - (r.player_exile_rect.x + r.player_exile_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.player_fb_pill_rect.x - (r.player_gy_btn_rect.x + r.player_gy_btn_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_hint_btn.x - (r.puzzle_turns_rect.x + r.puzzle_turns_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_reset_btn.x - (r.puzzle_hint_btn.x + r.puzzle_hint_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_diff_rect.x - (r.puzzle_reset_btn.x + r.puzzle_reset_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.mid_action_btn.x - (r.left_action_btn.x + r.left_action_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.ctrl_btn.x - (r.mid_action_btn.x + r.mid_action_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.pass_btn.x - (r.ctrl_btn.x + r.ctrl_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.cycle_mid_btn.x - (r.cycle_left_btn.x + r.cycle_left_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
			}
			else
			{
				CHECK((r.opp_gy_btn_rect.x - (r.opp_exile_rect.x + r.opp_exile_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.help_btn_rect.x - (r.log_btn_rect.x + r.log_btn_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.log_btn_rect.x - (r.menu_btn_rect.x + r.menu_btn_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.player_sup_btn_rect.x - (r.player_exile_rect.x + r.player_exile_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.player_exile_rect.x - (r.player_gy_btn_rect.x + r.player_gy_btn_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.player_gy_btn_rect.x - (r.player_fb_pill_rect.x + r.player_fb_pill_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_turns_rect.x - (r.puzzle_hint_btn.x + r.puzzle_hint_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_hint_btn.x - (r.puzzle_reset_btn.x + r.puzzle_reset_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.puzzle_reset_btn.x - (r.puzzle_diff_rect.x + r.puzzle_diff_rect.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.left_action_btn.x - (r.mid_action_btn.x + r.mid_action_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.mid_action_btn.x - (r.ctrl_btn.x + r.ctrl_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.ctrl_btn.x - (r.pass_btn.x + r.pass_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
				CHECK((r.cycle_left_btn.x - (r.cycle_mid_btn.x + r.cycle_mid_btn.width)) >=
					game::min_touch_target_gap - 0.01f);
			}

			// Hand band membership boundary checks.
			CHECK_FALSE(game::in_duel_hand_band(r, r.hand_area.y - 0.1f));
			CHECK(game::in_duel_hand_band(r, r.hand_area.y));
			CHECK(game::in_duel_hand_band(r, r.hand_area.y + r.hand_area.height - 0.1f));
			CHECK_FALSE(game::in_duel_hand_band(r, r.hand_area.y + r.hand_area.height));
		}

		// Left-handed mirror helper identity/involution and layout symmetry.
		const labrador::RectangleF sample(12.0f, 34.0f, 56.0f, 24.0f);
		const labrador::RectangleF unmirrored = game::mirror_rect_x(sample, false);
		CHECK(unmirrored.x == doctest::Approx(sample.x));
		CHECK(unmirrored.y == doctest::Approx(sample.y));
		const labrador::RectangleF remirrored =
			game::mirror_rect_x(game::mirror_rect_x(sample, true), true);
		CHECK(remirrored.x == doctest::Approx(sample.x));
		CHECK(remirrored.y == doctest::Approx(sample.y));
		CHECK(remirrored.width == doctest::Approx(sample.width));
		CHECK(remirrored.height == doctest::Approx(sample.height));

		const game::DuelLayoutRects rh =
			game::compute_duel_layout_rects(tc.view_height, tc.safe_top, tc.safe_bottom, false);
		const game::DuelLayoutRects lh =
			game::compute_duel_layout_rects(tc.view_height, tc.safe_top, tc.safe_bottom, true);
		check_mirrored_x(rh.opp_life_rect, lh.opp_life_rect);
		check_mirrored_x(rh.opp_gy_btn_rect, lh.opp_gy_btn_rect);
		check_mirrored_x(rh.opp_exile_rect, lh.opp_exile_rect);
		check_mirrored_x(rh.opp_portrait_rect, lh.opp_portrait_rect);
		check_mirrored_x(rh.opp_name_rect, lh.opp_name_rect);
		check_mirrored_x(rh.modifier_badge_rect, lh.modifier_badge_rect);
		check_mirrored_x(rh.opp_counts_rect, lh.opp_counts_rect);
		check_mirrored_x(rh.help_btn_rect, lh.help_btn_rect);
		check_mirrored_x(rh.log_btn_rect, lh.log_btn_rect);
		check_mirrored_x(rh.menu_btn_rect, lh.menu_btn_rect);
		check_mirrored_x(rh.center_text_rect, lh.center_text_rect);
		check_mirrored_x(rh.stack_badge_rect, lh.stack_badge_rect);
		check_mirrored_x(rh.floating_mana_area, lh.floating_mana_area);
		check_mirrored_x(rh.undo_tap_rect, lh.undo_tap_rect);
		check_mirrored_x(rh.player_life_rect, lh.player_life_rect);
		check_mirrored_x(rh.player_counts_rect, lh.player_counts_rect);
		check_mirrored_x(rh.player_sup_btn_rect, lh.player_sup_btn_rect);
		check_mirrored_x(rh.player_exile_rect, lh.player_exile_rect);
		check_mirrored_x(rh.player_gy_btn_rect, lh.player_gy_btn_rect);
		check_mirrored_x(rh.player_fb_pill_rect, lh.player_fb_pill_rect);
		check_mirrored_x(rh.puzzle_turns_rect, lh.puzzle_turns_rect);
		check_mirrored_x(rh.puzzle_hint_btn, lh.puzzle_hint_btn);
		check_mirrored_x(rh.puzzle_reset_btn, lh.puzzle_reset_btn);
		check_mirrored_x(rh.puzzle_diff_rect, lh.puzzle_diff_rect);
		check_mirrored_x(rh.left_action_btn, lh.left_action_btn);
		check_mirrored_x(rh.mid_action_btn, lh.mid_action_btn);
		check_mirrored_x(rh.cycle_left_btn, lh.cycle_left_btn);
		check_mirrored_x(rh.cycle_mid_btn, lh.cycle_mid_btn);
		check_mirrored_x(rh.ctrl_btn, lh.ctrl_btn);
		check_mirrored_x(rh.pass_btn, lh.pass_btn);
		CHECK(lh.tutorial_banner_rect.x == doctest::Approx(rh.tutorial_banner_rect.x));
	}
}

TEST_CASE("DuelTargetFlow drives hand cast, Flashback, modal, X-stepper, additional-cost cancel, mixed token stack picker, and Ward shortfall")
{
	rules::CardCatalog catalog;
	catalog.add(make_tf_land("t_mountain", "Test Mountain", rules::ManaColor::red));
	catalog.add(make_tf_land("t_swamp", "Test Swamp", rules::ManaColor::black));
	catalog.add(make_tf_creature("t_goblin", "Test Goblin", "R", 1, 1));
	catalog.add(make_tf_creature("t_token", "Test Token", "0", 1, 1, 0, true));
	catalog.add(make_tf_creature("t_warded", "Test Warded", "1R", 2, 2, 2));

	{
		rules::CardDef bolt;
		bolt.id = "t_bolt";
		bolt.name = "Test Bolt";
		bolt.cost = rules::parse_mana_cost("1R");
		bolt.type = rules::CardType::instant;
		bolt.effects = { rules::SpellEffect{ rules::EffectKind::deal_damage, 3, 0, 0, rules::EffectTarget::any } };
		catalog.add(bolt);
	}
	{
		rules::CardDef fb_bolt;
		fb_bolt.id = "t_fb_bolt";
		fb_bolt.name = "Test Flash Bolt";
		fb_bolt.cost = rules::parse_mana_cost("R");
		fb_bolt.flashback_cost = rules::parse_mana_cost("2R");
		fb_bolt.type = rules::CardType::sorcery;
		fb_bolt.effects = { rules::SpellEffect{ rules::EffectKind::deal_damage, 2, 0, 0, rules::EffectTarget::any } };
		catalog.add(fb_bolt);
	}
	{
		rules::CardDef charm;
		charm.id = "t_charm";
		charm.name = "Test Charm";
		charm.cost = rules::parse_mana_cost("1R");
		charm.type = rules::CardType::instant;
		rules::ModalOption opt0;
		opt0.label = "Ping creature";
		opt0.effects = { rules::SpellEffect{ rules::EffectKind::deal_damage, 2, 0, 0, rules::EffectTarget::creature } };
		rules::ModalOption opt1;
		opt1.label = "Draw one";
		opt1.effects = { rules::SpellEffect{ rules::EffectKind::draw_cards, 1 } };
		charm.modal_options = { opt0, opt1 };
		catalog.add(charm);
	}
	{
		rules::CardDef flare;
		flare.id = "t_flare_x";
		flare.name = "Test Flare X";
		flare.cost = rules::parse_mana_cost("R");
		flare.has_x_cost = true;
		flare.type = rules::CardType::sorcery;
		rules::SpellEffect eff;
		eff.kind = rules::EffectKind::deal_damage;
		eff.amount = 0;
		eff.target = rules::EffectTarget::any;
		eff.use_x = true;
		flare.effects = { eff };
		catalog.add(flare);
	}
	{
		rules::CardDef sac_draw;
		sac_draw.id = "t_sac_draw";
		sac_draw.name = "Test Sac Draw";
		sac_draw.cost = rules::parse_mana_cost("1B");
		sac_draw.type = rules::CardType::sorcery;
		sac_draw.additional_cost = rules::AdditionalCostDef{ rules::AdditionalCostKind::sacrifice_creature, 1 };
		sac_draw.effects = { rules::SpellEffect{ rules::EffectKind::draw_cards, 2 } };
		catalog.add(sac_draw);
	}
	{
		rules::CardDef disc_draw;
		disc_draw.id = "t_disc_draw";
		disc_draw.name = "Test Discard Draw";
		disc_draw.cost = rules::parse_mana_cost("1R");
		disc_draw.type = rules::CardType::sorcery;
		disc_draw.additional_cost = rules::AdditionalCostDef{ rules::AdditionalCostKind::discard_card, 1 };
		disc_draw.effects = { rules::SpellEffect{ rules::EffectKind::draw_cards, 2 } };
		catalog.add(disc_draw);
	}

	const game::DuelLayoutRects layout = game::compute_duel_layout_rects(512.0f);

	SUBCASE("hand cast targets opponent via tap and commits spell")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		match.players[0].hand = { "t_bolt" };

		game::DuelTargetFlow flow;
		const auto began = flow.begin_cast_from_hand(match, catalog, 0, 0);
		CHECK(began.status == game::TargetFlowStatus::advanced);
		CHECK(flow.active_mode(match, 0) == game::TargetingMode::spell_from_hand);
		CHECK(flow.awaiting_target());
		CHECK(flow.is_targeting(match, 0));

		const labrador::Vector2F opp_life_center(
			layout.opp_life_rect.x + layout.opp_life_rect.width * 0.5f,
			layout.opp_life_rect.y + layout.opp_life_rect.height * 0.5f);
		const auto committed =
			flow.resolve_target_tap(match, catalog, 0, opp_life_center, layout, {}, {});
		CHECK(committed.status == game::TargetFlowStatus::committed_spell);
		CHECK(committed.checkpoint_needed);
		CHECK(committed.clear_hand_selection);
		CHECK_FALSE(flow.state().active);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().card_id == "t_bolt");
		CHECK(match.stack.front().target == (rules::Target{ rules::TargetKind::player, 1 }));
		CHECK_FALSE(match.stack.front().from_flashback);
	}

	SUBCASE("Flashback cast from graveyard commits flashback and fails when mana is short")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		match.players[0].graveyard = { "t_fb_bolt" };

		game::DuelTargetFlow flow;
		const auto fail_res = flow.begin_flashback_from_graveyard(match, catalog, 0, 0);
		CHECK(fail_res.status == game::TargetFlowStatus::failed);
		CHECK_FALSE(flow.state().active);

		add_tf_perm(match, 0, "t_mountain");
		const auto began = flow.begin_flashback_from_graveyard(match, catalog, 0, 0);
		CHECK(began.status == game::TargetFlowStatus::advanced);
		CHECK(began.close_graveyard_modal);
		CHECK(began.clear_hand_selection);
		CHECK(flow.state().from_graveyard);
		CHECK(flow.active_mode(match, 0) == game::TargetingMode::flashback_from_graveyard);
		CHECK(flow.awaiting_target());

		const auto committed = flow.resolve_target_choice(
			match, catalog, 0, rules::Target{ rules::TargetKind::player, 1 });
		CHECK(committed.status == game::TargetFlowStatus::committed_flashback);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().from_flashback);
		CHECK(match.stack.front().card_id == "t_fb_bolt");
	}

	SUBCASE("modal choice rejects empty target mode and advances chosen mode")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		match.players[0].hand = { "t_charm" };

		game::DuelTargetFlow flow;
		const auto began = flow.begin_cast_from_hand(match, catalog, 0, 0);
		CHECK(began.status == game::TargetFlowStatus::advanced);
		CHECK(flow.awaiting_mode());
		CHECK(flow.awaits_modal_overlay());

		// Mode 0 needs a creature target, none exist on board.
		const auto rejected = flow.select_modal_mode(match, catalog, 0, 0);
		CHECK(rejected.status == game::TargetFlowStatus::invalid_target);
		CHECK(flow.awaiting_mode());

		// Mode 1 draws a card with no target and commits immediately.
		const auto draw_commit = flow.select_modal_mode(match, catalog, 0, 1);
		CHECK(draw_commit.status == game::TargetFlowStatus::committed_spell);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().chosen_mode == 1);

		// With an enemy creature present, mode 0 transitions to targeting and commits.
		rules::MatchState match2 = make_tf_match();
		add_tf_perm(match2, 0, "t_mountain");
		add_tf_perm(match2, 0, "t_mountain");
		const int enemy_id = add_tf_perm(match2, 1, "t_goblin");
		match2.players[0].hand = { "t_charm" };

		game::DuelTargetFlow flow2;
		REQUIRE(flow2.begin_cast_from_hand(match2, catalog, 0, 0).status == game::TargetFlowStatus::advanced);
		const auto picked = flow2.select_modal_mode(match2, catalog, 0, 0);
		CHECK(picked.status == game::TargetFlowStatus::advanced);
		CHECK_FALSE(flow2.awaiting_mode());
		CHECK(flow2.awaiting_target());

		const auto dmg_commit = flow2.resolve_target_choice(
			match2, catalog, 0, rules::Target{ rules::TargetKind::permanent, enemy_id });
		CHECK(dmg_commit.status == game::TargetFlowStatus::committed_spell);
		REQUIRE(match2.stack.size() == 1);
		CHECK(match2.stack.front().chosen_mode == 0);
		CHECK(match2.stack.front().target == (rules::Target{ rules::TargetKind::permanent, enemy_id }));
	}

	SUBCASE("X-stepper clamps to [0, max_x], supports set_x_to_max, and commits chosen_x")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		match.players[0].hand = { "t_flare_x" };

		game::DuelTargetFlow flow;
		const auto began = flow.begin_cast_from_hand(match, catalog, 0, 0);
		CHECK(began.status == game::TargetFlowStatus::advanced);
		// Targeting now runs before X-stepper so Ward taxes are priced into max_x.
		CHECK(flow.awaiting_target());
		CHECK_FALSE(flow.awaiting_x());

		const auto targeted = flow.resolve_target_choice(
			match, catalog, 0, rules::Target{ rules::TargetKind::player, 1 });
		CHECK(targeted.status == game::TargetFlowStatus::advanced);
		CHECK_FALSE(flow.awaiting_target());
		CHECK(flow.awaiting_x());
		CHECK(flow.awaits_modal_overlay());
		CHECK(flow.state().max_x == 3);
		CHECK(flow.state().chosen_x == 0);

		flow.adjust_x(-2);
		CHECK(flow.state().chosen_x == 0);
		flow.adjust_x(2);
		CHECK(flow.state().chosen_x == 2);
		flow.adjust_x(10);
		CHECK(flow.state().chosen_x == 3);
		flow.adjust_x(-1);
		CHECK(flow.state().chosen_x == 2);
		flow.set_x_to_max();
		CHECK(flow.state().chosen_x == 3);
		CHECK(flow.auto_tap_preview(match, catalog, 0, 0).size() == 4);

		const auto committed = flow.confirm_x(match, catalog, 0);
		CHECK(committed.status == game::TargetFlowStatus::committed_spell);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().chosen_x == 3);
		CHECK(match.stack.front().target == (rules::Target{ rules::TargetKind::player, 1 }));
	}

	SUBCASE("additional-cost sacrifice and discard cancel cleanly without spending mana or cards")
	{
		// Sacrifice additional cost
		rules::MatchState sac_match = make_tf_match();
		const int s1 = add_tf_perm(sac_match, 0, "t_swamp");
		const int s2 = add_tf_perm(sac_match, 0, "t_swamp");
		const int ally_id = add_tf_perm(sac_match, 0, "t_goblin");
		const int enemy_id = add_tf_perm(sac_match, 1, "t_goblin");
		sac_match.players[0].hand = { "t_sac_draw" };

		game::DuelTargetFlow sac_flow;
		REQUIRE(sac_flow.begin_cast_from_hand(sac_match, catalog, 0, 0).status == game::TargetFlowStatus::advanced);
		CHECK(sac_flow.awaiting_sac_perm());
		CHECK(sac_flow.select_additional_cost_sac(sac_match, catalog, 0, enemy_id).status ==
			game::TargetFlowStatus::invalid_target);

		const auto sac_cancel = sac_flow.cancel("Refunded");
		CHECK(sac_cancel.status == game::TargetFlowStatus::cancelled);
		CHECK_FALSE(sac_flow.state().active);
		CHECK_FALSE(rules::find_permanent(sac_match, s1)->tapped);
		CHECK_FALSE(rules::find_permanent(sac_match, s2)->tapped);
		CHECK(rules::find_permanent(sac_match, ally_id) != nullptr);
		CHECK(sac_match.players[0].hand.size() == 1);
		CHECK(sac_match.stack.empty());

		// Committing sacrifice succeeds and spends both creature and mana.
		REQUIRE(sac_flow.begin_cast_from_hand(sac_match, catalog, 0, 0).status == game::TargetFlowStatus::advanced);
		const auto sac_commit = sac_flow.select_additional_cost_sac(sac_match, catalog, 0, ally_id);
		CHECK(sac_commit.status == game::TargetFlowStatus::committed_spell);
		CHECK(rules::find_permanent(sac_match, ally_id) == nullptr);
		CHECK(rules::find_permanent(sac_match, s1)->tapped);
		CHECK(rules::find_permanent(sac_match, s2)->tapped);
		REQUIRE(sac_match.stack.size() == 1);

		// Discard additional cost
		rules::MatchState disc_match = make_tf_match();
		const int m1 = add_tf_perm(disc_match, 0, "t_mountain");
		const int m2 = add_tf_perm(disc_match, 0, "t_mountain");
		disc_match.players[0].hand = { "t_disc_draw", "t_goblin" };

		game::DuelTargetFlow disc_flow;
		REQUIRE(disc_flow.begin_cast_from_hand(disc_match, catalog, 0, 0).status == game::TargetFlowStatus::advanced);
		CHECK(disc_flow.awaiting_discard_hand());
		CHECK(disc_flow.select_additional_cost_discard(disc_match, catalog, 0, 0).status ==
			game::TargetFlowStatus::invalid_target);

		const auto disc_cancel = disc_flow.cancel();
		CHECK(disc_cancel.status == game::TargetFlowStatus::cancelled);
		CHECK_FALSE(rules::find_permanent(disc_match, m1)->tapped);
		CHECK_FALSE(rules::find_permanent(disc_match, m2)->tapped);
		CHECK(disc_match.players[0].hand.size() == 2);
		CHECK(disc_match.stack.empty());

		REQUIRE(disc_flow.begin_cast_from_hand(disc_match, catalog, 0, 0).status == game::TargetFlowStatus::advanced);
		const auto disc_commit = disc_flow.select_additional_cost_discard(disc_match, catalog, 0, 1);
		CHECK(disc_commit.status == game::TargetFlowStatus::committed_spell);
		CHECK(disc_match.players[0].hand.empty());
		REQUIRE(disc_match.stack.size() == 1);
	}

	SUBCASE("mixed token-stack tap triggers needs_stack_picker while uniform stack auto-picks")
	{
		rules::MatchState match = make_tf_match();
		add_tf_perm(match, 0, "t_mountain");
		add_tf_perm(match, 0, "t_mountain");
		const int tok1 = add_tf_perm(match, 1, "t_token", false, false, true);
		const int tok2 = add_tf_perm(match, 1, "t_token", false, false, true);
		match.players[0].hand = { "t_bolt" };

		const labrador::RectangleF slot_rect(20.0f, layout.opp_creature_y, 62.0f, layout.slot_height);
		const labrador::Vector2F slot_center(slot_rect.x + 20.0f, slot_rect.y + 20.0f);
		const std::vector<game::BoardSlotHit> opp_slots = {
			game::BoardSlotHit{ true, "t_token", { tok1, tok2 }, slot_rect },
		};

		// Uniform state: auto-picks without opening picker.
		CHECK_FALSE(game::DuelTargetFlow::tokens_have_mixed_state(match, { tok1, tok2 }));

		// Mixed via pending block assignment: triggers picker.
		const std::vector<rules::BlockAssignment> pending_blocks = {
			rules::BlockAssignment{ tok2, 999 },
		};
		CHECK(game::DuelTargetFlow::tokens_have_mixed_state(match, { tok1, tok2 }, pending_blocks));

		// Mixed via tapped bit: resolve_target_tap returns needs_stack_picker without casting.
		rules::find_permanent(match, tok2)->tapped = true;
		CHECK(game::DuelTargetFlow::tokens_have_mixed_state(match, { tok1, tok2 }));

		game::DuelTargetFlow flow;
		REQUIRE(flow.begin_cast_from_hand(match, catalog, 0, 0).status == game::TargetFlowStatus::advanced);
		const auto pick = flow.resolve_target_tap(match, catalog, 0, slot_center, layout, opp_slots, {});
		CHECK(pick.status == game::TargetFlowStatus::needs_stack_picker);
		CHECK(pick.stack_picker_mode == game::StackPickerMode::spell_target);
		CHECK(pick.stack_picker_card_id == "t_token");
		CHECK(pick.stack_picker_ids == std::vector<int>{ tok1, tok2 });
		CHECK(match.stack.empty());

		// Uniform again: auto-picks first legal token and commits spell.
		rules::find_permanent(match, tok2)->tapped = false;
		const auto auto_pick = flow.resolve_target_tap(match, catalog, 0, slot_center, layout, opp_slots, {});
		CHECK(auto_pick.status == game::TargetFlowStatus::committed_spell);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().target == (rules::Target{ rules::TargetKind::permanent, tok1 }));
	}

	SUBCASE("Ward mana-shortfall reports tax and preserves state until payable")
	{
		rules::MatchState match = make_tf_match();
		const int m1 = add_tf_perm(match, 0, "t_mountain");
		const int m2 = add_tf_perm(match, 0, "t_mountain");
		const int warded_id = add_tf_perm(match, 1, "t_warded");
		match.players[0].hand = { "t_bolt" };

		game::DuelTargetFlow flow;
		REQUIRE(flow.begin_cast_from_hand(match, catalog, 0, 0).status == game::TargetFlowStatus::advanced);
		const rules::Target warded_target{ rules::TargetKind::permanent, warded_id };
		CHECK(flow.ward_cost_for_target(match, catalog, 0, warded_target) == 2);

		const auto short_res = flow.resolve_target_choice(match, catalog, 0, warded_target);
		CHECK(short_res.status == game::TargetFlowStatus::ward_mana_shortfall);
		CHECK(short_res.ward_tax == 2);
		CHECK(short_res.toast.find("+2") != std::string::npos);
		CHECK_FALSE(rules::find_permanent(match, m1)->tapped);
		CHECK_FALSE(rules::find_permanent(match, m2)->tapped);
		CHECK(match.players[0].hand.size() == 1);
		CHECK(match.stack.empty());

		// Adding 2 more mountains covers 1R + Ward 2 = 3R.
		const int m3 = add_tf_perm(match, 0, "t_mountain");
		const int m4 = add_tf_perm(match, 0, "t_mountain");
		const auto paid_res = flow.resolve_target_choice(match, catalog, 0, warded_target);
		CHECK(paid_res.status == game::TargetFlowStatus::committed_spell);
		CHECK(rules::find_permanent(match, m1)->tapped);
		CHECK(rules::find_permanent(match, m2)->tapped);
		CHECK(rules::find_permanent(match, m3)->tapped);
		CHECK(rules::find_permanent(match, m4)->tapped);
		REQUIRE(match.stack.size() == 1);
		CHECK(match.stack.front().target == warded_target);
	}
}

TEST_CASE("SessionModel handles pack discovery fallback, quarantine rejection, and .bak save/resume warnings")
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

	// Valid manifest that fails load_pack_from_directory() (missing cards.json/clubs.json/decks.json).
	write_text_file(
		root / "packs" / pack_bad / "pack.json",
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

	SUBCASE("init falls back to demo or first valid pack with warnings on corrupt active_pack.json, quarantine, and load failure")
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

	SUBCASE("save .bak recovery, unrecoverable save reset, resume .bak/v1 warnings, and reset_save cleanup")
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

		// Corrupt both primary save and primary resume -> both recover from .bak and join warnings with " | ".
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

TEST_CASE("UiInput uncollides Enter/Tab, filters diagonal stick with hysteresis, honors D-pad precedence, and checks trigger threshold")
{
	labrador::ScriptedGamepadSource source;
	labrador::GamepadReader reader(source);
	labrador::Gamepads gamepads(&reader);
	labrador::Keyboard keyboard;
	keyboard.set_focused(true);

	labrador::GamepadState pad0;
	pad0.connected = true;
	source.set_state(0, pad0);
	gamepads.poll();

	game::UiInput ui_input;

	SUBCASE("plain Enter emits confirm only; Ctrl+Enter emits start and latches until Enter release")
	{
		keyboard.on_key_down(labrador::Key::enter);
		keyboard.poll();
		auto s1 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(s1.is_pressed(game::UiNavAction::confirm));
		CHECK_FALSE(s1.is_pressed(game::UiNavAction::start));
		CHECK_FALSE(s1.is_held(game::UiNavAction::start));

		keyboard.on_key_up(labrador::Key::enter);
		keyboard.poll();
		(void)ui_input.update(0.016f, &keyboard, &gamepads, false);

		// Ctrl down + Enter down -> start only.
		keyboard.on_key_down(labrador::Key::control);
		keyboard.on_key_down(labrador::Key::enter);
		keyboard.poll();
		auto s2 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(s2.is_pressed(game::UiNavAction::start));
		CHECK_FALSE(s2.is_pressed(game::UiNavAction::confirm));
		CHECK_FALSE(s2.is_held(game::UiNavAction::confirm));

		// Releasing Ctrl BEFORE Enter must NOT emit confirm.
		keyboard.on_key_up(labrador::Key::control);
		keyboard.poll();
		auto s3 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(s3.is_held(game::UiNavAction::start));
		CHECK_FALSE(s3.is_pressed(game::UiNavAction::confirm));
		CHECK_FALSE(s3.is_held(game::UiNavAction::confirm));

		// After releasing Enter, plain Enter emits confirm normally again.
		keyboard.on_key_up(labrador::Key::enter);
		keyboard.poll();
		(void)ui_input.update(0.016f, &keyboard, &gamepads, false);
		keyboard.on_key_down(labrador::Key::enter);
		keyboard.poll();
		auto s4 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(s4.is_pressed(game::UiNavAction::confirm));
		CHECK_FALSE(s4.is_pressed(game::UiNavAction::start));
	}

	SUBCASE("Tab emits back exclusively; Q/E/[/]/PageUp/PageDown emit tab_prev/tab_next; P emits start")
	{
		keyboard.on_key_down(labrador::Key::tab);
		keyboard.poll();
		auto tab_only = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(tab_only.is_pressed(game::UiNavAction::back));
		CHECK_FALSE(tab_only.is_pressed(game::UiNavAction::tab_prev));
		CHECK_FALSE(tab_only.is_pressed(game::UiNavAction::tab_next));

		keyboard.on_key_up(labrador::Key::tab);
		keyboard.poll();
		(void)ui_input.update(0.016f, &keyboard, &gamepads, false);

		// Shift+Tab no longer triggers tab_prev.
		keyboard.on_key_down(labrador::Key::shift);
		keyboard.on_key_down(labrador::Key::tab);
		keyboard.poll();
		auto shift_tab = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(shift_tab.is_pressed(game::UiNavAction::back));
		CHECK_FALSE(shift_tab.is_pressed(game::UiNavAction::tab_prev));
		CHECK_FALSE(shift_tab.is_pressed(game::UiNavAction::tab_next));
		keyboard.on_key_up(labrador::Key::tab);
		keyboard.on_key_up(labrador::Key::shift);
		keyboard.poll();
		(void)ui_input.update(0.016f, &keyboard, &gamepads, false);

		for (const labrador::Key key : { labrador::Key::q, labrador::Key::page_up, labrador::Key::left_bracket })
		{
			keyboard.on_key_down(key);
			keyboard.poll();
			auto s = ui_input.update(0.016f, &keyboard, &gamepads, false);
			CHECK(s.is_pressed(game::UiNavAction::tab_prev));
			CHECK_FALSE(s.is_pressed(game::UiNavAction::tab_next));
			CHECK_FALSE(s.is_pressed(game::UiNavAction::back));
			keyboard.on_key_up(key);
			keyboard.poll();
			(void)ui_input.update(0.016f, &keyboard, &gamepads, false);
		}

		for (const labrador::Key key : { labrador::Key::e, labrador::Key::page_down, labrador::Key::right_bracket })
		{
			keyboard.on_key_down(key);
			keyboard.poll();
			auto s = ui_input.update(0.016f, &keyboard, &gamepads, false);
			CHECK(s.is_pressed(game::UiNavAction::tab_next));
			CHECK_FALSE(s.is_pressed(game::UiNavAction::tab_prev));
			CHECK_FALSE(s.is_pressed(game::UiNavAction::back));
			keyboard.on_key_up(key);
			keyboard.poll();
			(void)ui_input.update(0.016f, &keyboard, &gamepads, false);
		}

		keyboard.on_key_down(labrador::Key::p);
		keyboard.poll();
		auto p_s = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(p_s.is_pressed(game::UiNavAction::start));
		CHECK_FALSE(p_s.is_pressed(game::UiNavAction::confirm));
	}

	SUBCASE("dominant-axis analog stick filtering prevents diagonal double-fire and applies hysteresis")
	{
		// Tie resolves horizontal.
		pad0.left_stick = labrador::Vector2F(0.75f, 0.75f);
		source.set_state(0, pad0);
		gamepads.poll();
		auto tie = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(tie.is_pressed(game::UiNavAction::right));
		CHECK(tie.is_held(game::UiNavAction::right));
		CHECK_FALSE(tie.is_held(game::UiNavAction::down));
		CHECK_FALSE(tie.is_pressed(game::UiNavAction::down));

		// Slight vertical lead stays latched on horizontal because delta < hysteresis (0.12).
		pad0.left_stick = labrador::Vector2F(0.68f, 0.74f);
		source.set_state(0, pad0);
		gamepads.poll();
		auto hyst = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(hyst.is_held(game::UiNavAction::right));
		CHECK_FALSE(hyst.is_held(game::UiNavAction::down));

		// Strong vertical dominance overcomes hysteresis and switches cleanly to down.
		pad0.left_stick = labrador::Vector2F(0.30f, 0.95f);
		source.set_state(0, pad0);
		gamepads.poll();
		auto switched = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(switched.is_held(game::UiNavAction::down));
		CHECK(switched.is_pressed(game::UiNavAction::down));
		CHECK_FALSE(switched.is_held(game::UiNavAction::right));

		// Non-finite stick values emit nothing and clear axis state.
		pad0.left_stick = labrador::Vector2F(
			std::numeric_limits<float>::quiet_NaN(),
			std::numeric_limits<float>::infinity());
		source.set_state(0, pad0);
		gamepads.poll();
		auto nan_s = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(nan_s.is_held(game::UiNavAction::left));
		CHECK_FALSE(nan_s.is_held(game::UiNavAction::right));
		CHECK_FALSE(nan_s.is_held(game::UiNavAction::up));
		CHECK_FALSE(nan_s.is_held(game::UiNavAction::down));
	}

	SUBCASE("D-pad takes precedence over left stick")
	{
		pad0.left_stick = labrador::Vector2F(0.95f, 0.0f);
		pad0.buttons = labrador::gamepad_button_bit(labrador::GamepadButton::dpad_up);
		source.set_state(0, pad0);
		gamepads.poll();
		auto s1 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(s1.is_pressed(game::UiNavAction::up));
		CHECK(s1.is_held(game::UiNavAction::up));
		CHECK_FALSE(s1.is_held(game::UiNavAction::right));

		pad0.buttons = 0;
		source.set_state(0, pad0);
		gamepads.poll();
		auto s2 = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(s2.is_held(game::UiNavAction::up));
		CHECK(s2.is_pressed(game::UiNavAction::right));
		CHECK(s2.is_held(game::UiNavAction::right));
	}

	SUBCASE("trigger tab_prev/tab_next enforces inclusive 0.5f threshold and ignores NaN")
	{
		pad0.left_trigger = 0.49f;
		pad0.right_trigger = 0.49f;
		source.set_state(0, pad0);
		gamepads.poll();
		auto below = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(below.is_held(game::UiNavAction::tab_prev));
		CHECK_FALSE(below.is_held(game::UiNavAction::tab_next));

		pad0.left_trigger = 0.50f;
		pad0.right_trigger = 0.50f;
		source.set_state(0, pad0);
		gamepads.poll();
		auto at_thresh = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK(at_thresh.is_pressed(game::UiNavAction::tab_prev));
		CHECK(at_thresh.is_held(game::UiNavAction::tab_prev));
		CHECK(at_thresh.is_pressed(game::UiNavAction::tab_next));
		CHECK(at_thresh.is_held(game::UiNavAction::tab_next));

		pad0.left_trigger = std::numeric_limits<float>::quiet_NaN();
		pad0.right_trigger = 0.0f;
		source.set_state(0, pad0);
		gamepads.poll();
		auto nan_t = ui_input.update(0.016f, &keyboard, &gamepads, false);
		CHECK_FALSE(nan_t.is_held(game::UiNavAction::tab_prev));
		CHECK_FALSE(nan_t.is_held(game::UiNavAction::tab_next));
	}
}

TEST_CASE("ui_theme truncate_text respects UTF-8 codepoint boundaries and measure_ui_text uses scale-aware font tiers")
{
	labrador::RenderResources resources;
	// Distinct advance/tier ratios (6.0, 5.5, 5.667, 5.75) prove tier selection.
	resources.add_font("f1", make_fixed_width_test_font(6, 8));
	resources.add_font("f2", make_fixed_width_test_font(11, 16));
	resources.add_font("f3", make_fixed_width_test_font(17, 24));
	resources.add_font("f4", make_fixed_width_test_font(23, 32));

	game::UiFontScaleMap map;
	map.small_fonts = {{
		resources.resolve_sprite_font("f1"),
		resources.resolve_sprite_font("f2"),
		resources.resolve_sprite_font("f3"),
		resources.resolve_sprite_font("f4"),
	}};
	ScopedFontScaleMap scoped_map(map);
	const labrador::FontHandle base = map.small_fonts[0];

	// Fractional scales > 1.0 ceil-select up to tier 4; exact > 4 picks largest divisor <= 4.
	CHECK(game::select_scaled_font(base, 1.0f).font == map.small_fonts[0]);
	CHECK(game::select_scaled_font(base, 1.5f).font == map.small_fonts[1]);
	CHECK(game::select_scaled_font(base, 1.5f).draw_scale == doctest::Approx(0.5f));
	CHECK(game::select_scaled_font(base, 2.25f).font == map.small_fonts[2]);
	CHECK(game::select_scaled_font(base, 2.25f).draw_scale == doctest::Approx(1.0f / 3.0f));
	CHECK(game::select_scaled_font(base, 3.1f).font == map.small_fonts[3]);
	CHECK(game::select_scaled_font(base, 5.25f).font == map.small_fonts[3]);
	CHECK(game::select_scaled_font(base, 6.0f).font == map.small_fonts[2]);
	CHECK(game::select_scaled_font(base, 8.0f).font == map.small_fonts[3]);
	CHECK(game::select_scaled_font(base, 0.75f).font == map.small_fonts[0]);
	CHECK(game::select_scaled_font(base, std::numeric_limits<float>::quiet_NaN()).font == map.small_fonts[0]);

	// measure_ui_text returns unscaled logical width using the selected tier.
	CHECK(game::measure_ui_text(resources, base, "ABCD", 1.0f).x == doctest::Approx(24.0f));
	CHECK(game::measure_ui_text(resources, base, "ABCD", 1.5f).x == doctest::Approx(22.0f));
	CHECK(game::measure_ui_text(resources, base, "ABCD", 2.25f).x == doctest::Approx(68.0f / 3.0f));
	CHECK(game::measure_ui_text(resources, base, "ABCD", 3.5f).x == doctest::Approx(23.0f));

	// Scale-aware truncation: "ABCD" fits in 22.5px at scale 1.5f (22px) but truncates at 1.0f (24px).
	CHECK(game::truncate_text(resources, base, "ABCD", 22.5f, 1.5f) == "ABCD");
	CHECK(game::truncate_text(resources, base, "ABCD", 22.5f, 1.0f) == "A..");

	// Empty / non-positive width edge cases.
	CHECK(game::truncate_text(resources, base, "", 20.0f, 1.0f).empty());
	CHECK(game::truncate_text(resources, base, "ABC", 0.0f, 1.0f).empty());
	CHECK(game::truncate_text(resources, base, "ABC", -5.0f, 1.0f).empty());

	// Mixed 1-, 2-, 3-, and 4-byte UTF-8 string (4 code points, 10 bytes, width 24.0f at 1x).
	const std::string utf8_mixed = "A\xC3\xA9\xE2\x98\x85\xF0\x9F\x98\x80";
	CHECK(game::measure_ui_text(resources, base, utf8_mixed, 1.0f).x == doctest::Approx(24.0f));
	CHECK(game::truncate_text(resources, base, utf8_mixed, 24.0f, 1.0f) == utf8_mixed);
	CHECK(game::truncate_text(resources, base, utf8_mixed, 23.0f, 1.0f) == "A..");
	CHECK(game::truncate_text(resources, base, utf8_mixed, 12.0f, 1.0f) == "A.");

	const std::array<std::string, 3> samples = {{
		"Caf\xC3\xA9\xC3\xA9",
		"A\xE2\x98\x85\xE2\x98\x85\xE2\x98\x85",
		"X\xF0\x9F\x98\x80\xF0\x9F\x98\x80Y",
	}};
	for (const std::string& sample : samples)
	{
		for (const float scale : { 1.0f, 1.5f, 2.25f })
		{
			for (float w = 0.0f; w <= 40.0f; w += 1.0f)
			{
				const std::string out = game::truncate_text(resources, base, sample, w, scale);
				CHECK(is_valid_utf8_prefix_of_codepoints(out));
				CHECK(game::measure_ui_text(resources, base, out, scale).x <= w + 0.001f);
			}
		}
	}
}

TEST_CASE("wave8 audit regressions: DuelHud, safe-area layout, TargetFlow Ward-before-X, Resume v2 invariants, transfer reserved names")
{
	auto rects_overlap = [](const labrador::RectangleF& a, const labrador::RectangleF& b) noexcept
	{
		return a.x < b.x + b.width && b.x < a.x + a.width &&
			a.y < b.y + b.height && b.y < a.y + a.height;
	};

	SUBCASE("512px nonzero safe area keeps hand above bottom_bar, player_bar non-overlapping, left_handed mirrored")
	{
		const game::DuelLayoutRects safe = game::compute_duel_layout_rects(512.0f, 24.0f, 24.0f, false);
		CHECK(safe.hand_area.y + safe.hand_area.height <= safe.bottom_bar.y + 0.01f);
		CHECK_FALSE(rects_overlap(safe.player_gy_btn_rect, safe.player_fb_pill_rect));
		CHECK(safe.player_fb_pill_rect.x - (safe.player_gy_btn_rect.x + safe.player_gy_btn_rect.width) >= 3.9f);
		CHECK_FALSE(rects_overlap(safe.player_sup_btn_rect, safe.player_exile_rect));
		CHECK_FALSE(rects_overlap(safe.player_exile_rect, safe.player_gy_btn_rect));

		const game::DuelLayoutRects lh = game::compute_duel_layout_rects(512.0f, 0.0f, 0.0f, true);
		const game::DuelLayoutRects rh = game::compute_duel_layout_rects(512.0f, 0.0f, 0.0f, false);
		CHECK(lh.player_life_rect.x == doctest::Approx(game::logical_width - rh.player_life_rect.x - rh.player_life_rect.width));
		CHECK(lh.opp_life_rect.x == doctest::Approx(game::logical_width - rh.opp_life_rect.x - rh.opp_life_rect.width));
	}

	auto make_perm = [](int id, const std::string& cid, int ctrl, bool sick = false)
	{
		rules::Permanent p;
		p.instance_id = id;
		p.card_id = cid;
		p.controller = ctrl;
		p.summoning_sick = sick;
		return p;
	};

	SUBCASE("DuelHud compute_duel_land_badges keeps >=4px gap between human land badges")
	{
		rules::CardCatalog catalog;
		rules::CardDef plains;
		plains.id = "plains"; plains.name = "Plains"; plains.type = rules::CardType::land;
		plains.produces_colors = { rules::ManaColor::white };
		catalog.add(plains);
		rules::CardDef island = plains;
		island.id = "island"; island.name = "Island";
		island.produces_colors = { rules::ManaColor::blue };
		catalog.add(island);
		rules::CardDef swamp = plains;
		swamp.id = "swamp"; swamp.name = "Swamp";
		swamp.produces_colors = { rules::ManaColor::black };
		catalog.add(swamp);

		rules::MatchState match;
		match.battlefield.push_back(make_perm(1, "plains", 0));
		match.battlefield.push_back(make_perm(2, "island", 0));
		match.battlefield.push_back(make_perm(3, "swamp", 0));

		const game::DuelLayoutRects layout = game::compute_duel_layout_rects(512.0f);
		const auto badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		REQUIRE(badges.size() == 3u);
		for (std::size_t i = 1; i < badges.size(); ++i)
		{
			const float gap = badges[i].rect.x - (badges[i - 1].rect.x + badges[i - 1].rect.width);
			CHECK(gap >= game::min_touch_target_gap - 0.01f);
		}
	}

	SUBCASE("DuelTargetFlow picks Ward target before finalizing X and handles drag hit-test/cancel")
	{
		rules::CardCatalog catalog;
		rules::CardDef mountain;
		mountain.id = "mountain"; mountain.name = "Mountain"; mountain.type = rules::CardType::land;
		mountain.produces_colors = { rules::ManaColor::red };
		catalog.add(mountain);

		rules::CardDef ward_bear;
		ward_bear.id = "ward_bear"; ward_bear.name = "Ward Bear"; ward_bear.type = rules::CardType::creature;
		ward_bear.power = 2; ward_bear.toughness = 2; ward_bear.ward_cost = 2;
		catalog.add(ward_bear);

		rules::CardDef x_burn;
		x_burn.id = "x_burn"; x_burn.name = "X Burn"; x_burn.type = rules::CardType::instant;
		x_burn.cost = rules::parse_mana_cost("R");
		x_burn.has_x_cost = true;
		x_burn.effects = { rules::SpellEffect{ rules::EffectKind::deal_damage, 0, 0, 0, rules::EffectTarget::creature, {} } };
		catalog.add(x_burn);

		rules::CardDef bolt;
		bolt.id = "bolt"; bolt.name = "Bolt"; bolt.type = rules::CardType::instant;
		bolt.cost = rules::parse_mana_cost("R");
		bolt.effects = { rules::SpellEffect{ rules::EffectKind::deal_damage, 3, 0, 0, rules::EffectTarget::any, {} } };
		catalog.add(bolt);

		rules::MatchState match;
		match.phase = rules::Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		for (int i = 0; i < 4; ++i)
		{
			match.battlefield.push_back(make_perm(i + 1, "mountain", 0));
		}
		match.battlefield.push_back(make_perm(10, "ward_bear", 1));
		match.next_instance_id = 11;
		match.players[0].hand = { "x_burn", "bolt" };

		game::DuelTargetFlow flow;
		// Ward-before-X: cast X burn first awaits target, then after choosing ward_bear, max_x = 4 - 1(R) - 2(ward) = 1.
		const game::TargetFlowResult start = flow.begin_cast_from_hand(match, catalog, 0, 0);
		CHECK(start.status == game::TargetFlowStatus::advanced);
		CHECK(flow.awaiting_target());
		CHECK_FALSE(flow.awaiting_x());

		const game::TargetFlowResult picked = flow.resolve_target_choice(
			match, catalog, 0, rules::Target{ rules::TargetKind::permanent, 10 });
		CHECK(picked.status == game::TargetFlowStatus::advanced);
		CHECK(flow.awaiting_x());
		CHECK(flow.state().max_x == 1);

		const game::TargetFlowResult cancelled = flow.cancel("Cancelled drag");
		CHECK(cancelled.status == game::TargetFlowStatus::cancelled);
		CHECK_FALSE(flow.state().active);

		// Confirming X == 1 against the Ward 2 target must commit cleanly without double-taxation.
		rules::MatchState confirm_match = match;
		game::DuelTargetFlow confirm_flow;
		CHECK(confirm_flow.begin_cast_from_hand(confirm_match, catalog, 0, 0).status ==
			game::TargetFlowStatus::advanced);
		CHECK(confirm_flow.resolve_target_choice(
			confirm_match, catalog, 0, rules::Target{ rules::TargetKind::permanent, 10 }).status ==
			game::TargetFlowStatus::advanced);
		REQUIRE(confirm_flow.awaiting_x());
		CHECK(confirm_flow.state().max_x == 1);
		confirm_flow.adjust_x(1);
		CHECK(confirm_flow.state().chosen_x == 1);
		const game::TargetFlowResult committed = confirm_flow.confirm_x(confirm_match, catalog, 0);
		CHECK(committed.status == game::TargetFlowStatus::committed_spell);
		for (int land_id = 1; land_id <= 4; ++land_id)
		{
			const rules::Permanent* land_perm = rules::find_permanent(confirm_match, land_id);
			REQUIRE(land_perm != nullptr);
			CHECK(land_perm->tapped);
		}
		REQUIRE(confirm_match.stack.size() == 1u);
		CHECK(confirm_match.stack.front().chosen_x == 1);
		CHECK(confirm_match.stack.front().target.kind == rules::TargetKind::permanent);
		CHECK(confirm_match.stack.front().target.id == 10);

		// Drag target detection + hit test.
		CHECK(flow.hand_card_needs_drag_target(match, catalog, 0, 1));
		const game::DuelLayoutRects layout = game::compute_duel_layout_rects(512.0f);
		const std::vector<game::BoardSlotHit> opp_hits = {{
			false, "ward_bear", { 10 }, labrador::RectangleF(20.0f, layout.opp_creature_y, 60.0f, 58.0f)
		}};
		const auto legal = rules::legal_targets_for_card(match, catalog, 0, *catalog.find("bolt"));
		const auto hit = game::DuelTargetFlow::hit_test_legal_target(
			labrador::Vector2F(50.0f, layout.opp_creature_y + 20.0f), layout, opp_hits, {}, legal);
		REQUIRE(hit.has_value());
		CHECK(hit->kind == rules::TargetKind::permanent);
		CHECK(hit->id == 10);
		const auto miss = game::DuelTargetFlow::hit_test_legal_target(
			labrador::Vector2F(200.0f, 200.0f), layout, opp_hits, {}, legal);
		CHECK_FALSE(miss.has_value());
	}

	SUBCASE("ResumeSnapshot v2 rejects corrupted next_instance_id, duplicate blockers, absurd life, and bad limited_run")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = pack.id;
		game::DuelResumeContext& ctx = snap.duel_context.emplace();
		ctx.kind = game::DuelResumeKind::campaign;
		if (!pack.clubs.empty())
		{
			ctx.club_id = pack.clubs.front().id;
			if (!pack.clubs.front().npcs.empty())
			{
				ctx.npc = pack.clubs.front().npcs.front();
			}
		}
		rules::MatchState& ms = snap.match_state.emplace();
		ms.phase = rules::Phase::main_1;
		ms.turn_number = 1;
		ms.active_player = 0;
		ms.priority_player = 0;
		ms.players[0].life = 20;
		ms.players[1].life = 20;
		ms.battlefield.push_back(make_perm(5, pack.cards.front().id, 0));
		ms.next_instance_id = 6;
		CHECK_NOTHROW(game::validate_resume_snapshot(snap, pack));

		// next_instance_id <= max perm ID must fail.
		game::ResumeSnapshot bad_id = snap;
		bad_id.match_state->next_instance_id = 5;
		CHECK_THROWS(game::validate_resume_snapshot(bad_id, pack));

		// Absurd player life must fail.
		game::ResumeSnapshot bad_life = snap;
		bad_life.match_state->players[0].life = -99999;
		CHECK_THROWS(game::validate_resume_snapshot(bad_life, pack));

		// Duplicate blocker ID must fail.
		game::ResumeSnapshot bad_blk = snap;
		bad_blk.match_state->battlefield.push_back(make_perm(6, pack.cards.front().id, 1));
		bad_blk.match_state->next_instance_id = 7;
		bad_blk.match_state->combat.attackers = { 5 };
		bad_blk.match_state->combat.blocks = { rules::BlockAssignment{ 6, 5 }, rules::BlockAssignment{ 6, 5 } };
		CHECK_THROWS(game::validate_resume_snapshot(bad_blk, pack));

		// Invalid limited_run wins must fail.
		game::ResumeSnapshot bad_lim = snap;
		bad_lim.duel_context->kind = game::DuelResumeKind::limited;
		world::LimitedRunState run;
		run.stage = world::LimitedStage::gauntlet;
		run.wins = 99;
		bad_lim.limited_run = run;
		CHECK_THROWS(game::validate_resume_snapshot(bad_lim, pack));
	}

	SUBCASE("ResumeSnapshot v2 round-trips PendingLandFetch continuation fields and graveyard_ids")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = pack.id;
		game::DuelResumeContext& ctx = snap.duel_context.emplace();
		ctx.kind = game::DuelResumeKind::campaign;
		if (!pack.clubs.empty())
		{
			ctx.club_id = pack.clubs.front().id;
			if (!pack.clubs.front().npcs.empty())
			{
				ctx.npc = pack.clubs.front().npcs.front();
			}
		}
		rules::MatchState& ms = snap.match_state.emplace();
		ms.phase = rules::Phase::main_1;
		ms.turn_number = 2;
		ms.active_player = 0;
		ms.priority_player = 0;
		ms.players[0].life = 18;
		ms.players[1].life = 20;
		ms.players[0].library = { "demo_plains" };
		ms.players[0].graveyard = { pack.cards.front().id };
		ms.players[0].graveyard_ids = { 12 };
		ms.next_instance_id = 13;
		rules::PendingLandFetch fetch;
		fetch.player = 0;
		fetch.available_colors = { rules::ManaColor::white };
		fetch.after_effects = { rules::SpellEffect{ rules::EffectKind::draw_cards, 1, 0, 0, rules::EffectTarget::self, {} } };
		fetch.after_target = rules::Target{ rules::TargetKind::player, 0 };
		fetch.after_source_permanent_id = 0;
		fetch.after_source_label = "Scout";
		fetch.after_target_card_id = pack.cards.front().id;
		ms.set_pending_choice(fetch);

		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot parsed = game::parse_resume_snapshot(json, "test_resume.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(parsed, pack));
		REQUIRE(parsed.match_state.has_value());
		REQUIRE(parsed.match_state->players[0].graveyard_ids == std::vector<int>{ 12 });
		const rules::PendingLandFetch* rt_fetch = parsed.match_state->pending_land_fetch();
		REQUIRE(rt_fetch != nullptr);
		CHECK(rt_fetch->after_effects.size() == 1u);
		CHECK(rt_fetch->after_target.kind == rules::TargetKind::player);
		CHECK(rt_fetch->after_source_label == "Scout");
		CHECK(rt_fetch->after_target_card_id == pack.cards.front().id);
	}

	SUBCASE("world::claim_bounty triggers evaluate_achievements when passed pack")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		world::CampaignSave save;
		save.active_bounties.resize(1);
		save.active_bounties[0].id = "b_test";
		save.active_bounties[0].kind = world::BountyKind::win_duels;
		save.active_bounties[0].label = "Win 1 duel";
		save.active_bounties[0].target_value = 1;
		save.active_bounties[0].progress = 1;
		save.active_bounties[0].reward_currency = 40;
		save.active_bounties[0].completed = true;
		save.bounties_completed = 0;

		const world::BountyClaimResult res = world::claim_bounty(save, 0, &pack);
		CHECK(res.claimed);
		CHECK(save.bounties_completed == 1);
		CHECK(save.currency >= 40);
		CHECK(std::find(save.unlocked_achievement_ids.begin(), save.unlocked_achievement_ids.end(), "bounty_hunter") !=
			save.unlocked_achievement_ids.end());
	}
}

namespace
{
	struct ScopedAccessibilityFlags
	{
		bool prev_hc = false;
		bool prev_lt = false;

		ScopedAccessibilityFlags()
			: prev_hc(game::high_contrast_mode())
			, prev_lt(game::large_text_mode())
		{
		}

		~ScopedAccessibilityFlags()
		{
			game::set_high_contrast_mode(this->prev_hc);
			game::set_large_text_mode(this->prev_lt);
		}

		ScopedAccessibilityFlags(const ScopedAccessibilityFlags&) = delete;
		ScopedAccessibilityFlags& operator=(const ScopedAccessibilityFlags&) = delete;
	};

	bool rects_overlap_x(
		const labrador::RectangleF& a,
		const labrador::RectangleF& b,
		float eps = 0.01f) noexcept
	{
		return a.x < (b.x + b.width - eps) && b.x < (a.x + a.width - eps);
	}

	bool same_colour(const labrador::Colour& a, const labrador::Colour& b) noexcept
	{
		return a.r == doctest::Approx(b.r) &&
			a.g == doctest::Approx(b.g) &&
			a.b == doctest::Approx(b.b) &&
			a.a == doctest::Approx(b.a);
	}

	float approx_luminance(const labrador::Colour& c) noexcept
	{
		return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
	}

	std::string strip_whitespace_and_newlines(std::string_view text)
	{
		std::string out;
		out.reserve(text.size());
		std::size_t idx = 0;
		while (idx < text.size())
		{
			const std::size_t cp_start = idx;
			const char32_t cp = labrador::next_utf8_code_point(text, idx);
			if (!game::is_utf8_whitespace(cp))
			{
				out.append(text.substr(cp_start, idx - cp_start));
			}
		}
		return out;
	}

	std::vector<std::string> split_lines(std::string_view text)
	{
		std::vector<std::string> lines;
		std::size_t start = 0;
		while (start <= text.size())
		{
			const std::size_t nl = text.find('\n', start);
			if (nl == std::string_view::npos)
			{
				lines.emplace_back(text.substr(start));
				break;
			}
			lines.emplace_back(text.substr(start, nl - start));
			start = nl + 1;
		}
		return lines;
	}

	void press_single_key(
		labrador::Keyboard& keyboard,
		game::UiInput& ui_input,
		labrador::Key key,
		game::UiInputSnapshot& out_snap)
	{
		keyboard.on_key_down(key);
		keyboard.poll();
		out_snap = ui_input.update(0.016f, &keyboard, nullptr, false);
		keyboard.on_key_up(key);
		keyboard.poll();
		(void)ui_input.update(0.016f, &keyboard, nullptr, false);
	}

	int active_ai_actor(const rules::MatchState& match) noexcept
	{
		if (match.phase == rules::Phase::mulligan)
		{
			return (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0) ? 0 : 1;
		}
		if (const std::optional<int> cp = match.pending_choice_player(); cp.has_value())
		{
			return *cp;
		}
		if (!match.pending_triggers.empty())
		{
			return match.pending_triggers.front().controller;
		}
		if (match.phase == rules::Phase::combat_blockers && !match.combat.blockers_declared)
		{
			return 1 - match.active_player;
		}
		if (match.phase == rules::Phase::combat_blockers && !match.combat.blocker_order_declared)
		{
			return match.active_player;
		}
		return match.priority_player;
	}
}

TEST_CASE("duel_modals: PagedListModal math, safe-area centering on 288x512 & 288x640, PEEK toggle, wheel paging, and DuelModalHost")
{
	SUBCASE("safe vertical centering and fixed overlay bounds at 288x512 and 288x640")
	{
		struct SafeCase
		{
			float view_height;
			float safe_top;
			float safe_bottom;
		};
		constexpr std::array<SafeCase, 4> cases = {{
			{ 512.0f, 0.0f, 0.0f },
			{ 512.0f, 20.0f, 24.0f },
			{ 640.0f, 0.0f, 0.0f },
			{ 640.0f, 30.0f, 34.0f },
		}};

		for (const SafeCase& tc : cases)
		{
			const float usable_h = tc.view_height - tc.safe_top - tc.safe_bottom;
			const float y = game::modal_centered_y(200.0f, tc.view_height, tc.safe_top, tc.safe_bottom);
			CHECK(y == doctest::Approx(tc.safe_top + std::floor((usable_h - 200.0f) * 0.5f)));
			CHECK(y >= tc.safe_top - 0.001f);
			CHECK(y + 200.0f <= tc.view_height - tc.safe_bottom + 0.001f);

			// Oversized frame clamps strictly to safe_top.
			CHECK(game::modal_centered_y(900.0f, tc.view_height, tc.safe_top, tc.safe_bottom) ==
				doctest::Approx(tc.safe_top));

			const labrador::RectangleF centered =
				game::centered_modal_rect(252.0f, 286.0f, tc.view_height, tc.safe_top, tc.safe_bottom);
			CHECK(centered.x == doctest::Approx(18.0f));
			CHECK(centered.y >= tc.safe_top - 0.001f);
			CHECK(centered.y + centered.height <= tc.view_height - tc.safe_bottom + 0.001f);

			auto check_safe = [&tc](const labrador::RectangleF& rect)
			{
				CHECK(rect.width > 0.0f);
				CHECK(rect.height > 0.0f);
				CHECK(rect.x >= -0.001f);
				CHECK(rect.x + rect.width <= game::logical_width + 0.01f);
				CHECK(rect.y >= tc.safe_top - 0.01f);
				CHECK(rect.y + rect.height <= tc.view_height - tc.safe_bottom + 0.01f);
			};

			const game::ModalChoiceLayout modal = game::compute_modal_choice_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(modal.frame);
			check_safe(modal.peek_btn);
			check_safe(modal.cancel_btn);
			check_safe(modal.option_rect(0, 3));
			check_safe(modal.option_rect(2, 3));

			const game::XStepperLayout stepper = game::compute_x_stepper_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(stepper.frame);
			for (int c = 0; c <= game::DuelModalHost::x_cursor_peek; ++c)
			{
				check_safe(stepper.cursor_rect(c));
			}

			const game::LandFetchLayout fetch = game::compute_land_fetch_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(fetch.frame);
			check_safe(fetch.peek_btn);
			check_safe(fetch.pip_rect(0, 5));
			check_safe(fetch.pip_rect(4, 5));

			const game::ScryOverlayLayout scry = game::compute_scry_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(scry.frame);
			check_safe(scry.peek_btn);
			check_safe(scry.keep_btn);
			check_safe(scry.bottom_btn);

			const game::MulliganOverlayLayout mull = game::compute_mulligan_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(mull.frame);
			check_safe(mull.keep_btn);
			check_safe(mull.redraw_btn);
			check_safe(mull.card_rect(0));
			check_safe(mull.card_rect(6));
			check_safe(mull.hint_rect);

			const game::HelpOverlayLayout help = game::compute_help_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(help.frame);
			check_safe(help.close_btn);

			const game::MenuOverlayLayout menu = game::compute_menu_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(menu.frame);
			for (const labrador::RectangleF& btn : menu.buttons)
			{
				check_safe(btn);
			}

			const game::MenuConfirmLayout confirm = game::compute_menu_confirm_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(confirm.frame);
			check_safe(confirm.yes_btn);
			check_safe(confirm.cancel_btn);

			const game::ResultOverlayLayout result = game::compute_result_overlay_layout(tc.view_height, tc.safe_top, tc.safe_bottom);
			check_safe(result.frame);
			check_safe(result.rematch_btn);
			check_safe(result.hall_btn);
			check_safe(result.solo_exit_btn);

			const game::DuelLayoutRects duel_layout = game::compute_duel_layout_rects(tc.view_height, tc.safe_top, tc.safe_bottom);
			const game::ChoicePeekBannerLayout peek_banner = game::compute_choice_peek_banner_layout(duel_layout);
			check_safe(peek_banner.banner);
			check_safe(peek_banner.show_btn);
			CHECK(peek_banner.banner.y >= duel_layout.bottom_bar.y - 0.001f);
			CHECK(peek_banner.banner.y + peek_banner.banner.height <=
				duel_layout.bottom_bar.y + duel_layout.bottom_bar.height + 0.001f);
		}
	}

	SUBCASE("PagedListModal range math, clamping, tap/callback dispatch, wheel paging, and Action Log focus cycle")
	{
		CHECK(game::paged_list_total_pages(0, 6) == 1);
		CHECK(game::paged_list_total_pages(6, 6) == 1);
		CHECK(game::paged_list_total_pages(13, 6) == 3);
		CHECK(game::paged_list_total_pages(10, 0) == 1);

		const auto empty_range = game::compute_paged_list_range(0, 6, 3);
		CHECK(empty_range.pages == 1);
		CHECK(empty_range.page == 0);
		CHECK(empty_range.start == 0u);
		CHECK(empty_range.count == 0);

		const auto first_clamped = game::compute_paged_list_range(13, 6, -4);
		CHECK(first_clamped.pages == 3);
		CHECK(first_clamped.page == 0);
		CHECK(first_clamped.start == 0u);
		CHECK(first_clamped.count == 6);

		const auto mid_range = game::compute_paged_list_range(13, 6, 1);
		CHECK(mid_range.page == 1);
		CHECK(mid_range.start == 6u);
		CHECK(mid_range.count == 6);

		const auto last_clamped = game::compute_paged_list_range(13, 6, 99);
		CHECK(last_clamped.page == 2);
		CHECK(last_clamped.start == 12u);
		CHECK(last_clamped.count == 1);

		game::PagedListModalSpec spec;
		spec.title = "GRAVEYARD";
		spec.subtitle = "Select a card";
		spec.tab_you_label = "YOU";
		spec.tab_opp_label = "OPP";
		spec.item_count = 13;
		spec.per_page = 6;
		spec.has_tabs = true;
		spec.rows_interactive = true;
		spec.view_height = 512.0f;

		const game::PagedListModalLayout layout = game::compute_paged_list_layout(spec);
		game::PagedListModalState state;
		state.page = 99;
		state.cursor = 99;
		game::clamp_paged_list_state(spec, state);
		CHECK(state.page == 2);
		CHECK(state.cursor == 0);

		// Wheel paging: negative scrolls forward, positive scrolls back, clamped at edges.
		state.page = 0;
		state.cursor = 3;
		CHECK_FALSE(game::handle_paged_list_wheel(spec, state, 0.0f));
		CHECK_FALSE(game::handle_paged_list_wheel(spec, state, 1.0f));
		CHECK(game::handle_paged_list_wheel(spec, state, -1.0f));
		CHECK(state.page == 1);
		CHECK(state.cursor == 0);
		CHECK(game::handle_paged_list_wheel(spec, state, -1.0f));
		CHECK(state.page == 2);
		CHECK_FALSE(game::handle_paged_list_wheel(spec, state, -1.0f));
		CHECK(game::handle_paged_list_wheel(spec, state, 1.0f));
		CHECK(state.page == 1);

		// Single-page wheel paging is a no-op and prev/next focus clamps to close.
		game::PagedListModalSpec single_spec = spec;
		single_spec.item_count = 4;
		single_spec.has_tabs = false;
		game::PagedListModalState single_state;
		single_state.focus = game::PagedListFocus::tab_you;
		game::clamp_paged_list_state(single_spec, single_state);
		CHECK(single_state.focus == game::PagedListFocus::close);
		single_state.focus = game::PagedListFocus::next;
		game::clamp_paged_list_state(single_spec, single_state);
		CHECK(single_state.focus == game::PagedListFocus::close);
		CHECK_FALSE(game::handle_paged_list_wheel(single_spec, single_state, -1.0f));

		// Tap handling + callback dispatch.
		auto center_of = [](const labrador::RectangleF& r) noexcept
		{
			return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
		};
		std::size_t selected_item = 999u;
		int switched_owner = -1;
		int changed_page = -1;
		bool closed_fired = false;
		game::PagedListCallbacks cbs;
		cbs.on_row = [&](std::size_t idx) { selected_item = idx; };
		cbs.on_tab = [&](int owner) { switched_owner = owner; };
		cbs.on_page = [&](int page) { changed_page = page; };
		cbs.on_close = [&]() { closed_fired = true; };

		state.owner = 0;
		state.page = 0;
		state.cursor = 0;
		const auto tab_act = game::handle_paged_list_tap(spec, state, center_of(layout.tab_opp_btn));
		CHECK(tab_act.kind == game::PagedListActionKind::tab_changed);
		game::invoke_paged_list_callbacks(tab_act, cbs);
		CHECK(switched_owner == 1);
		CHECK(state.owner == 1);

		const auto next_act = game::handle_paged_list_tap(spec, state, center_of(layout.next_btn));
		CHECK(next_act.kind == game::PagedListActionKind::page_changed);
		game::invoke_paged_list_callbacks(next_act, cbs);
		CHECK(changed_page == 1);
		CHECK(state.page == 1);

		const auto row_act = game::handle_paged_list_tap(spec, state, center_of(layout.row_rect(1)));
		CHECK(row_act.kind == game::PagedListActionKind::row_selected);
		game::invoke_paged_list_callbacks(row_act, cbs);
		CHECK(selected_item == 7u);

		const auto outside_act = game::handle_paged_list_tap(spec, state, labrador::Vector2F(1.0f, 1.0f));
		CHECK(outside_act.kind == game::PagedListActionKind::closed);
		game::invoke_paged_list_callbacks(outside_act, cbs);
		CHECK(closed_fired);

		// Action Log (rows_interactive = false) cycles prev / next / close cleanly via keyboard nav.
		game::PagedListModalSpec log_spec;
		log_spec.title = "ACTION LOG";
		log_spec.item_count = 15;
		log_spec.per_page = 5;
		log_spec.has_tabs = false;
		log_spec.rows_interactive = false;
		game::PagedListModalState log_state;
		log_state.focus = game::PagedListFocus::row;
		game::clamp_paged_list_state(log_spec, log_state);
		CHECK(log_state.focus == game::PagedListFocus::close);

		labrador::Keyboard keyboard;
		keyboard.set_focused(true);
		game::UiInput ui_input;
		game::UiInputSnapshot snap;

		press_single_key(keyboard, ui_input, labrador::Key::right, snap);
		CHECK(game::handle_paged_list_nav(log_spec, log_state, snap).kind == game::PagedListActionKind::cursor_moved);
		CHECK(log_state.focus == game::PagedListFocus::prev);
		CHECK(game::paged_list_focus_rect(log_spec, log_state).has_value());

		press_single_key(keyboard, ui_input, labrador::Key::right, snap);
		CHECK(game::handle_paged_list_nav(log_spec, log_state, snap).kind == game::PagedListActionKind::cursor_moved);
		CHECK(log_state.focus == game::PagedListFocus::next);

		press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
		const auto log_page = game::handle_paged_list_nav(log_spec, log_state, snap);
		CHECK(log_page.kind == game::PagedListActionKind::page_changed);
		CHECK(log_page.page == 1);
		CHECK(log_state.page == 1);

		press_single_key(keyboard, ui_input, labrador::Key::right, snap);
		CHECK(game::handle_paged_list_nav(log_spec, log_state, snap).kind == game::PagedListActionKind::cursor_moved);
		CHECK(log_state.focus == game::PagedListFocus::close);
	}

	SUBCASE("DuelModalHost stack semantics, X-stepper defaults, and PEEK toggle/hold lifecycle")
	{
		game::DuelModalHost host;
		CHECK(host.empty());
		CHECK(host.top_kind() == game::DuelModalKind::none);

		// Utility modals replace each other cleanly.
		host.open_graveyard(0);
		CHECK(host.depth() == 1u);
		CHECK(host.top_kind() == game::DuelModalKind::graveyard);
		host.open_log();
		CHECK(host.depth() == 1u);
		CHECK(host.top_kind() == game::DuelModalKind::log);
		CHECK_FALSE(host.has(game::DuelModalKind::graveyard));

		// Menu and Inspector stack above utility modals.
		host.open_menu(game::MenuConfirmAction::concede, 1);
		CHECK(host.depth() == 2u);
		CHECK(host.top_kind() == game::DuelModalKind::menu);
		game::InspectorModalData insp;
		insp.card_id = "demo_card";
		host.open_inspector(std::move(insp));
		CHECK(host.depth() == 3u);
		CHECK(host.top_kind() == game::DuelModalKind::inspector);
		REQUIRE(host.top_as<game::InspectorModalData>() != nullptr);
		CHECK(host.top_as<game::InspectorModalData>()->card_id == "demo_card");

		host.pop();
		CHECK(host.top_kind() == game::DuelModalKind::menu);
		host.close_kind(game::DuelModalKind::log);
		CHECK_FALSE(host.has(game::DuelModalKind::log));
		CHECK(host.depth() == 1u);

		// Choice overlay sync & PEEK toggle / press-and-hold.
		host.sync_choice_overlay(game::ChoiceOverlayKind::x_stepper);
		CHECK(host.active_choice_overlay() == game::ChoiceOverlayKind::x_stepper);
		CHECK(host.prompt_cursors().x_stepper == game::DuelModalHost::x_cursor_cast);
		CHECK_FALSE(host.peek_active());

		host.toggle_peek();
		CHECK(host.peek_active());
		CHECK_FALSE(host.peek_holding());
		host.toggle_peek();
		CHECK_FALSE(host.peek_active());

		host.set_peek(true, true);
		CHECK(host.peek_active());
		CHECK(host.peek_holding());
		CHECK(host.release_peek_hold());
		CHECK_FALSE(host.peek_active());
		CHECK_FALSE(host.peek_holding());
		CHECK_FALSE(host.release_peek_hold());

		// Switching choice overlay clears peek state.
		host.toggle_peek();
		REQUIRE(host.peek_active());
		host.sync_choice_overlay(game::ChoiceOverlayKind::scry);
		CHECK_FALSE(host.peek_active());
		CHECK_FALSE(host.peek_holding());

		host.reset_all();
		CHECK(host.empty());
		CHECK(host.active_choice_overlay() == game::ChoiceOverlayKind::none);
		CHECK_FALSE(host.peek_active());
	}
}

TEST_CASE("duel_layout: hand focus-spread, >10-card two-tier fan clamping inside [4, 284], and 512px banner clearance")
{
	CHECK(game::duel_hand_tier_count(0) == 1);
	CHECK(game::duel_hand_tier_count(10) == 1);
	CHECK(game::duel_hand_tier_count(11) == 2);
	CHECK(game::duel_hand_tier_count(24) == 2);

	struct HandViewCase
	{
		float view_height;
		float safe_top;
		float safe_bottom;
	};
	constexpr std::array<HandViewCase, 3> views = {{
		{ 512.0f, 0.0f, 0.0f },
		{ 640.0f, 0.0f, 0.0f },
		{ 512.0f, 18.0f, 16.0f },
	}};

	SUBCASE("single-tier 6..10 card focus-spread keeps full 48px selected card clear inside [4, 284]")
	{
		for (const HandViewCase& vc : views)
		{
			const game::DuelLayoutRects layout =
				game::compute_duel_layout_rects(vc.view_height, vc.safe_top, vc.safe_bottom);
			const float banner_bottom = layout.tutorial_banner_rect.y + layout.tutorial_banner_rect.height;

			for (std::size_t n = 6; n <= 10; ++n)
			{
				for (std::size_t sel = 0; sel < n; ++sel)
				{
					const auto cards = game::compute_duel_hand_rects(n, vc.view_height, sel, vc.safe_top, vc.safe_bottom);
					REQUIRE(cards.size() == n);

					for (std::size_t i = 0; i < n; ++i)
					{
						CHECK(cards[i].width == doctest::Approx(game::duel_hand_card_width));
						CHECK(cards[i].height == doctest::Approx(game::duel_hand_card_height));
						CHECK(cards[i].x >= 3.99f);
						CHECK(cards[i].x + cards[i].width <= game::logical_width - 3.99f);
						CHECK(cards[i].y >= layout.hand_area.y - 0.01f);
						CHECK(cards[i].y + cards[i].height <= layout.bottom_bar.y + 0.01f);
						if (i > 0)
						{
							CHECK(cards[i - 1].x <= cards[i].x + 0.01f);
						}
						if (i != sel)
						{
							CHECK_FALSE(rects_overlap_x(cards[i], cards[sel]));
						}
					}
					if (vc.safe_top == 0.0f && vc.safe_bottom == 0.0f)
					{
						CHECK(cards[sel].y >= banner_bottom - 0.01f);
					}
				}
			}
		}
	}

	SUBCASE("two-tier >10 card fan clamps every card strictly inside [4, 284] with tier clearance")
	{
		constexpr std::array<std::size_t, 5> large_hands = {{ 11u, 12u, 16u, 20u, 24u }};
		for (const HandViewCase& vc : views)
		{
			const game::DuelLayoutRects layout =
				game::compute_duel_layout_rects(vc.view_height, vc.safe_top, vc.safe_bottom);
			const float banner_bottom = layout.tutorial_banner_rect.y + layout.tutorial_banner_rect.height;

			for (const std::size_t n : large_hands)
			{
				const std::size_t top_count = (n + 1u) / 2u;
				const std::array<std::size_t, 6> sample_sels = {{
					0u,
					top_count / 2u,
					top_count - 1u,
					top_count,
					top_count + (n - top_count) / 2u,
					n - 1u,
				}};
				for (const std::size_t sel : sample_sels)
				{
					const auto cards = game::compute_duel_hand_rects(n, vc.view_height, sel, vc.safe_top, vc.safe_bottom);
					REQUIRE(cards.size() == n);

					const bool sel_in_top = sel < top_count;
					const std::size_t tier_begin = sel_in_top ? 0u : top_count;
					const std::size_t tier_end = sel_in_top ? top_count : n;

					for (std::size_t i = 0; i < n; ++i)
					{
						CHECK(cards[i].width == doctest::Approx(game::duel_hand_card_width));
						CHECK(cards[i].height == doctest::Approx(game::duel_hand_card_height));
						CHECK(cards[i].x >= 3.99f);
						CHECK(cards[i].x + cards[i].width <= game::logical_width - 3.99f);
						CHECK(cards[i].y >= layout.hand_area.y - 0.01f);
						CHECK(cards[i].y + cards[i].height <= layout.bottom_bar.y + 0.01f);
						if (i >= tier_begin && i < tier_end && i != sel)
						{
							CHECK_FALSE(rects_overlap_x(cards[i], cards[sel]));
						}
					}
					for (std::size_t i = 1; i < top_count; ++i)
					{
						CHECK(cards[i - 1].x <= cards[i].x + 0.01f);
					}
					for (std::size_t i = top_count + 1u; i < n; ++i)
					{
						CHECK(cards[i - 1].x <= cards[i].x + 0.01f);
					}
					if (vc.safe_top == 0.0f && vc.safe_bottom == 0.0f)
					{
						CHECK(cards[sel].y >= banner_bottom - 0.01f);
					}
				}
			}
		}
	}
}

TEST_CASE("DesktopPrefs JSON round-trip, validation/clamping, parse_startup_args, and ScalingMode::aspect_fit view math")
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

		const game::DesktopPrefs clamped_json =
			game::parse_desktop_prefs(R"({"client_width":64,"client_height":50000})", "clamped.json");
		CHECK(clamped_json.client_width == game::min_desktop_client_width);
		CHECK(clamped_json.client_height == game::max_desktop_client_height);

		// Unknown key rejected.
		CHECK_THROWS_AS(
			game::parse_desktop_prefs(R"({"unknown_pref":true})", "bad_key.json"),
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
		const char* argv[] = { "ManaClub", "--smoke-test", "--packs-dir", "C:/packs/custom" };
		const game::StartupArgs a1 = game::parse_startup_args(4, argv);
		CHECK(a1.smoke_test);
		CHECK(a1.packs_dir == "C:/packs/custom");

		const char* argv_eq[] = { "ManaClub", "--packs-dir=/opt/my_packs" };
		const game::StartupArgs a2 = game::parse_startup_args(2, argv_eq);
		CHECK_FALSE(a2.smoke_test);
		CHECK(a2.packs_dir == "/opt/my_packs");

		const char* argv_missing[] = { "ManaClub", "--packs-dir" };
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_missing), std::invalid_argument);
		const char* argv_empty[] = { "ManaClub", "--packs-dir=" };
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_empty), std::invalid_argument);

		// Quoted path with spaces, trailing backslash before quote, and non-ASCII BMP characters.
		const game::StartupArgs w1 = game::parse_startup_args(
			L"\"ManaClub.exe\" --smoke-test --packs-dir \"C:\\my packs\\caf\u00E9 \u2605\\\\\"");
		CHECK(w1.smoke_test);
		CHECK(w1.packs_dir == "C:\\my packs\\caf\xC3\xA9 \xE2\x98\x85\\");

		const game::StartupArgs w2 = game::parse_startup_args(
			L"ManaClub.exe --packs-dir=\"D:\\extra packs\"");
		CHECK_FALSE(w2.smoke_test);
		CHECK(w2.packs_dir == "D:\\extra packs");

		const char* argv_gc[] = {
			"ManaClub", "--golden-check", "--golden-dir", "tests/golden", "--golden-report", "out/report.json"
		};
		const game::StartupArgs agc = game::parse_startup_args(6, argv_gc);
		CHECK(agc.golden_check);
		CHECK_FALSE(agc.golden_update);
		CHECK(agc.golden_dir == "tests/golden");
		CHECK(agc.golden_report == "out/report.json");

		const char* argv_gu_eq[] = {
			"ManaClub", "--golden-update", "--golden-dir=/tmp/gold", "--golden-report=/tmp/rep.json"
		};
		const game::StartupArgs agu = game::parse_startup_args(4, argv_gu_eq);
		CHECK_FALSE(agu.golden_check);
		CHECK(agu.golden_update);
		CHECK(agu.golden_dir == "/tmp/gold");
		CHECK(agu.golden_report == "/tmp/rep.json");

		const char* argv_gd_missing[] = { "ManaClub", "--golden-dir" };
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_gd_missing), std::invalid_argument);
		const char* argv_gd_empty[] = { "ManaClub", "--golden-dir=" };
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_gd_empty), std::invalid_argument);
		const char* argv_gd_empty_val[] = { "ManaClub", "--golden-dir", "" };
		CHECK_THROWS_AS(game::parse_startup_args(3, argv_gd_empty_val), std::invalid_argument);

		const char* argv_gr_missing[] = { "ManaClub", "--golden-report" };
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_gr_missing), std::invalid_argument);
		const char* argv_gr_empty[] = { "ManaClub", "--golden-report=" };
		CHECK_THROWS_AS(game::parse_startup_args(2, argv_gr_empty), std::invalid_argument);
		const char* argv_gr_empty_val[] = { "ManaClub", "--golden-report", "" };
		CHECK_THROWS_AS(game::parse_startup_args(3, argv_gr_empty_val), std::invalid_argument);

		const char* argv_conflict[] = { "ManaClub", "--golden-check", "--golden-update" };
		CHECK_THROWS_AS(game::parse_startup_args(3, argv_conflict), std::invalid_argument);

		const game::StartupArgs w_gold = game::parse_startup_args(
			L"ManaClub.exe --golden-check --golden-dir \"C:\\my goldens\" --golden-report=\"C:\\rep\\g.json\"");
		CHECK(w_gold.golden_check);
		CHECK_FALSE(w_gold.golden_update);
		CHECK(w_gold.golden_dir == "C:\\my goldens");
		CHECK(w_gold.golden_report == "C:\\rep\\g.json");
	}

	SUBCASE("compute_portrait_view ScalingMode::aspect_fit fills proportionally and adapts height up to 640")
	{
		// Exact 1x baseline.
		const auto v1 = game::compute_portrait_view(labrador::Vector2F(288.0f, 512.0f), game::ScalingMode::aspect_fit);
		CHECK(v1.scaling_mode == game::ScalingMode::aspect_fit);
		CHECK(v1.effective_scale == doctest::Approx(1.0f));
		CHECK(v1.integer_scale == 1);
		CHECK(v1.logical_h == doctest::Approx(512.0f));
		CHECK(v1.viewport.pixel_rect() == labrador::RectangleI(0, 0, 288, 512));
		CHECK(v1.camera.scale == doctest::Approx(1.0f));

		// Fractional 1.5x fills 432x768 without integer pillarboxing.
		const auto v_frac = game::compute_portrait_view(labrador::Vector2F(432.0f, 768.0f), game::ScalingMode::aspect_fit);
		CHECK(v_frac.effective_scale == doctest::Approx(1.5f));
		CHECK(v_frac.integer_scale == 1);
		CHECK(v_frac.logical_h == doctest::Approx(512.0f));
		CHECK(v_frac.viewport.pixel_rect() == labrador::RectangleI(0, 0, 432, 768));

		const auto v_int = game::compute_portrait_view(labrador::Vector2F(432.0f, 768.0f), game::ScalingMode::integer_pixel);
		CHECK(v_int.effective_scale == doctest::Approx(1.0f));
		CHECK(v_int.viewport.pixel_rect().width == 288);

		// Tall mobile screen expands adaptive height to 640.
		const auto v_tall = game::compute_portrait_view(labrador::Vector2F(360.0f, 800.0f), game::ScalingMode::aspect_fit);
		CHECK(v_tall.effective_scale == doctest::Approx(1.25f));
		CHECK(v_tall.logical_h == doctest::Approx(640.0f));
		CHECK(v_tall.viewport.pixel_rect() == labrador::RectangleI(0, 0, 360, 800));

		// Extra-tall screen (< 9:20) caps logical height at 640 and letterboxes at scale_w (1.25x).
		const auto v_ultra_tall = game::compute_portrait_view(labrador::Vector2F(360.0f, 900.0f), game::ScalingMode::aspect_fit);
		CHECK(v_ultra_tall.logical_h == doctest::Approx(640.0f));
		CHECK(v_ultra_tall.effective_scale == doctest::Approx(1.25f));
		CHECK(v_ultra_tall.camera.scale == doctest::Approx(1.25f));
		CHECK(v_ultra_tall.viewport.pixel_rect() == labrador::RectangleI(0, 50, 360, 800));

		// Wide desktop screen scales to height and pillarboxes symmetrically.
		const auto v_wide = game::compute_portrait_view(labrador::Vector2F(1920.0f, 1080.0f), game::ScalingMode::aspect_fit);
		const float expected_scale = 1080.0f / 512.0f;
		const int expected_w = static_cast<int>(std::floor(288.0f * expected_scale));
		const int expected_x = static_cast<int>(std::floor((1920.0f - static_cast<float>(expected_w)) * 0.5f));
		CHECK(v_wide.effective_scale == doctest::Approx(expected_scale));
		CHECK(v_wide.logical_h == doctest::Approx(512.0f));
		CHECK(v_wide.viewport.pixel_rect() == labrador::RectangleI(expected_x, 0, expected_w, 1080));
	}
}

TEST_CASE("ui_theme high-contrast palette override, large_text tier routing, and wrap_utf8_text overflow wrapping")
{
	ScopedAccessibilityFlags scoped_a11y;

	SUBCASE("high-contrast mode overrides build_palette and maximizes text/background contrast")
	{
		world::PaletteInfo info;
		info.bg_hex = "404858";
		info.panel_hex = "505868";
		info.border_hex = "606878";
		info.accent_hex = "808898";
		info.text_hex = "707888";

		game::set_high_contrast_mode(false);
		const game::PaletteColours normal = game::build_palette(info);
		const float normal_sep = std::abs(approx_luminance(normal.text) - approx_luminance(normal.bg));

		game::set_high_contrast_mode(true);
		CHECK(game::high_contrast_mode());
		const game::PaletteColours hc_built = game::build_palette(info);
		const game::PaletteColours hc_direct = game::apply_high_contrast(normal);
		CHECK(same_colour(hc_built.bg, hc_direct.bg));
		CHECK(same_colour(hc_built.panel, hc_direct.panel));
		CHECK(same_colour(hc_built.border, hc_direct.border));
		CHECK(same_colour(hc_built.accent, hc_direct.accent));
		CHECK(same_colour(hc_built.text, hc_direct.text));
		CHECK(same_colour(hc_built.danger, hc_direct.danger));
		CHECK(same_colour(hc_built.success, hc_direct.success));

		const float hc_sep = std::abs(approx_luminance(hc_built.text) - approx_luminance(hc_built.bg));
		CHECK(hc_sep > normal_sep + 0.5f);

		game::set_high_contrast_mode(false);
		const game::PaletteColours restored = game::build_palette(info);
		CHECK(same_colour(restored.bg, normal.bg));
		CHECK(same_colour(restored.text, normal.text));
	}

	SUBCASE("large_text mode routes small -> mono -> title while leaving title and unknown handles unchanged")
	{
		labrador::RenderResources resources;
		resources.add_font("s1", make_fixed_width_test_font(6, 8));
		resources.add_font("m1", make_fixed_width_test_font(8, 10));
		resources.add_font("t1", make_fixed_width_test_font(10, 12));
		resources.add_font("other", make_fixed_width_test_font(7, 9));

		game::UiFontScaleMap map;
		map.small_fonts[0] = resources.resolve_sprite_font("s1");
		map.mono_fonts[0] = resources.resolve_sprite_font("m1");
		map.title_fonts[0] = resources.resolve_sprite_font("t1");
		const labrador::FontHandle other = resources.resolve_sprite_font("other");
		ScopedFontScaleMap scoped_map(map);

		game::set_large_text_mode(false);
		CHECK_FALSE(game::large_text_mode());
		CHECK(game::route_accessible_font(map.small_fonts[0]) == map.small_fonts[0]);
		CHECK(game::route_accessible_font(map.mono_fonts[0]) == map.mono_fonts[0]);
		CHECK(game::route_accessible_font(map.title_fonts[0]) == map.title_fonts[0]);

		game::set_large_text_mode(true);
		CHECK(game::large_text_mode());
		CHECK(game::route_accessible_font(map.small_fonts[0]) == map.mono_fonts[0]);
		CHECK(game::route_accessible_font(map.mono_fonts[0]) == map.title_fonts[0]);
		CHECK(game::route_accessible_font(map.title_fonts[0]) == map.title_fonts[0]);
		CHECK(game::route_accessible_font(other) == other);
		CHECK_FALSE(game::route_accessible_font(labrador::FontHandle{}).valid());

		// Missing target tier falls back cleanly to base_font.
		game::UiFontScaleMap partial_map;
		partial_map.small_fonts[0] = map.small_fonts[0];
		partial_map.mono_fonts[0] = map.mono_fonts[0];
		game::set_ui_font_scale_map(partial_map);
		CHECK(game::route_accessible_font(map.small_fonts[0]) == map.mono_fonts[0]);
		CHECK(game::route_accessible_font(map.mono_fonts[0]) == map.mono_fonts[0]);
	}

	SUBCASE("wrap_utf8_text breaks long words and multi-byte UTF-8 safely without slicing code points")
	{
		labrador::RenderResources resources;
		resources.add_font("w1", make_fixed_width_test_font(6, 8));
		resources.add_font("w2", make_fixed_width_test_font(11, 16));
		resources.add_font("w3", make_fixed_width_test_font(17, 24));
		resources.add_font("w4", make_fixed_width_test_font(23, 32));

		game::UiFontScaleMap map;
		map.small_fonts = {{
			resources.resolve_sprite_font("w1"),
			resources.resolve_sprite_font("w2"),
			resources.resolve_sprite_font("w3"),
			resources.resolve_sprite_font("w4"),
		}};
		ScopedFontScaleMap scoped_map(map);
		const labrador::FontHandle base = map.small_fonts[0];

		CHECK(game::wrap_utf8_text(resources, base, "", 30.0f).empty());
		CHECK(game::wrap_utf8_text(resources, base, "abc", 0.0f) == "abc");
		CHECK(game::wrap_utf8_text(resources, base, "abc", std::numeric_limits<float>::quiet_NaN()) == "abc");

		const std::string unspaced_utf8 =
			"A\xC3\xA9\xCE\xA9\xE2\x98\x85\xF0\x9F\x98\x80"
			"B\xC3\xA9\xCE\xA9\xE2\x98\x85\xF0\x9F\x98\x80";
		const std::string wrapped_mixed =
			"Hi\xC2\xA0" + unspaced_utf8 + "\nEnd\xE3\x80\x80word";

		for (const float scale : { 1.0f, 1.5f, 2.25f })
		{
			const std::string wrapped = game::wrap_utf8_text(resources, base, wrapped_mixed, 24.0f, scale);
			CHECK(is_valid_utf8_prefix_of_codepoints(wrapped));
			CHECK(strip_whitespace_and_newlines(wrapped) == strip_whitespace_and_newlines(wrapped_mixed));
			for (const std::string& line : split_lines(wrapped))
			{
				CHECK(game::measure_ui_text(resources, base, line, scale).x <= 24.001f);
			}
		}

		// Max width smaller than a single glyph still advances one code point per line.
		const std::string tight_in = "A\xC3\xA9\xE2\x98\x85\xF0\x9F\x98\x80";
		const std::string tight_out = game::wrap_utf8_text(resources, base, tight_in, 2.0f, 1.0f);
		CHECK(is_valid_utf8_prefix_of_codepoints(tight_out));
		CHECK(split_lines(tight_out).size() == 4u);
		CHECK(strip_whitespace_and_newlines(tight_out) == tight_in);
	}
}

TEST_CASE("step_ai_budgeted parity sanity against choose_ai_action on demo pack")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	REQUIRE(pack.starter_deck_ids.size() >= 2u);

	rules::CardCatalog catalog;
	for (const rules::CardDef& card : pack.cards)
	{
		catalog.add(card);
	}
	const world::DeckDef* deck_def_0 = world::find_deck(pack, pack.starter_deck_ids[0]);
	const world::DeckDef* deck_def_1 = world::find_deck(pack, pack.starter_deck_ids[1]);
	REQUIRE(deck_def_0 != nullptr);
	REQUIRE(deck_def_1 != nullptr);

	const std::vector<std::string> deck_0 = world::expand_deck(*deck_def_0);
	const std::vector<std::string> deck_1 = world::expand_deck(*deck_def_1);

	for (const rules::AiDifficulty diff : {
			rules::AiDifficulty::rookie,
			rules::AiDifficulty::veteran,
			rules::AiDifficulty::master })
	{
		rules::MatchState ref_state = rules::create_match_with_mulligan(
			deck_0, deck_1, 0x6C0DA1u, 0, pack.max_creature_slots, pack.max_support_slots);
		rules::MatchState bud_state = ref_state;

		bool saw_post_mulligan = false;
		bool saw_combat = false;
		bool saw_multi_tick = false;
		int max_turn_seen = ref_state.turn_number;

		for (int ply = 0; ply < 80 && !ref_state.winner.has_value() && !ref_state.is_draw; ++ply)
		{
			const int actor = active_ai_actor(ref_state);
			REQUIRE(active_ai_actor(bud_state) == actor);

			const rules::AiDecision expected =
				rules::choose_ai_action(ref_state, catalog, actor, diff);
			const bool ref_acted =
				rules::apply_ai_decision(ref_state, catalog, actor, expected);

			rules::AiThinkJob job;
			std::string bud_summary;
			bool complete = false;
			bool bud_acted = false;
			int ticks = 0;
			while (!complete && ticks < 2048)
			{
				bud_acted = rules::step_ai_budgeted(
					bud_state, catalog, actor, job, 1, &bud_summary, diff, &complete);
				++ticks;
			}
			REQUIRE(complete);
			if (ticks > 1)
			{
				saw_multi_tick = true;
			}
			if (ref_state.phase != rules::Phase::mulligan)
			{
				saw_post_mulligan = true;
			}
			if (ref_state.phase == rules::Phase::combat_attackers ||
				ref_state.phase == rules::Phase::combat_blockers ||
				ref_state.phase == rules::Phase::combat_damage)
			{
				saw_combat = true;
			}
			max_turn_seen = std::max(max_turn_seen, ref_state.turn_number);

			CHECK(bud_acted == ref_acted);
			CHECK(bud_summary == expected.summary);
			CHECK(bud_state.is_draw == ref_state.is_draw);
			CHECK(bud_state.winner == ref_state.winner);
			CHECK(bud_state.turn_number == ref_state.turn_number);
			CHECK(bud_state.phase == ref_state.phase);
			CHECK(bud_state.active_player == ref_state.active_player);
			CHECK(bud_state.priority_player == ref_state.priority_player);
			CHECK(bud_state.players[0].life == ref_state.players[0].life);
			CHECK(bud_state.players[1].life == ref_state.players[1].life);
			CHECK(bud_state.players[0].hand.size() == ref_state.players[0].hand.size());
			CHECK(bud_state.players[1].hand.size() == ref_state.players[1].hand.size());
			CHECK(bud_state.players[0].library.size() == ref_state.players[0].library.size());
			CHECK(bud_state.players[1].library.size() == ref_state.players[1].library.size());
			CHECK(bud_state.battlefield.size() == ref_state.battlefield.size());
			CHECK(bud_state.stack.size() == ref_state.stack.size());

			if (saw_post_mulligan && saw_combat && saw_multi_tick && max_turn_seen >= 2 && ply >= 20)
			{
				break;
			}
		}

		CHECK(saw_post_mulligan);
		CHECK(max_turn_seen >= 2);
		if (diff != rules::AiDifficulty::rookie)
		{
			CHECK(saw_multi_tick);
		}
	}
}

namespace
{
	struct ScopedAllAccessibilityFlags
	{
		bool prev_cb = false;
		bool prev_hc = false;
		bool prev_lt = false;

		ScopedAllAccessibilityFlags()
			: prev_cb(game::colorblind_mode())
			, prev_hc(game::high_contrast_mode())
			, prev_lt(game::large_text_mode())
		{
		}

		~ScopedAllAccessibilityFlags()
		{
			game::set_colorblind_mode(this->prev_cb);
			game::set_high_contrast_mode(this->prev_hc);
			game::set_large_text_mode(this->prev_lt);
		}

		ScopedAllAccessibilityFlags(const ScopedAllAccessibilityFlags&) = delete;
		ScopedAllAccessibilityFlags& operator=(const ScopedAllAccessibilityFlags&) = delete;
	};

	struct ScopedTempDesktopPrefsDir
	{
		std::filesystem::path dir;
		std::string dir_utf8;
		std::filesystem::path primary;
		std::filesystem::path backup;

		ScopedTempDesktopPrefsDir()
		{
			static std::uint64_t counter = 0;
			const std::uint64_t tick = static_cast<std::uint64_t>(
				std::chrono::steady_clock::now().time_since_epoch().count());
			const std::string name =
				"manaclub_test_prefs_" + std::to_string(tick) + "_" + std::to_string(++counter);
			this->dir = std::filesystem::temp_directory_path() / name;
			std::error_code ec;
			std::filesystem::remove_all(this->dir, ec);
			std::filesystem::create_directories(this->dir, ec);
			this->dir_utf8 = labrador::path_to_utf8(this->dir);
			this->primary = labrador::path_from_utf8(game::desktop_prefs_path(this->dir_utf8));
			this->backup = labrador::path_from_utf8(game::desktop_prefs_path(this->dir_utf8) + ".bak");
		}

		~ScopedTempDesktopPrefsDir()
		{
			std::error_code ec;
			std::filesystem::remove_all(this->dir, ec);
		}

		ScopedTempDesktopPrefsDir(const ScopedTempDesktopPrefsDir&) = delete;
		ScopedTempDesktopPrefsDir& operator=(const ScopedTempDesktopPrefsDir&) = delete;
	};

	std::unique_ptr<labrador::Font> make_drawable_test_font(
		labrador::TextureHandle atlas,
		int advance_w,
		int line_h)
	{
		std::vector<labrador::Glyph> glyphs;
		glyphs.reserve(96);
		for (char32_t cp = 32; cp <= 126; ++cp)
		{
			labrador::Glyph g;
			g.character = cp;
			g.subrect = labrador::RectangleI(0, 0, advance_w, line_h);
			g.x_offset = 0.0f;
			g.y_offset = 0.0f;
			g.x_advance = 0.0f;
			glyphs.push_back(g);
		}
		auto font = std::make_unique<labrador::Font>(
			atlas,
			std::move(glyphs),
			static_cast<float>(line_h));
		font->set_stand_in('?');
		return font;
	}

	bool try_init_null_renderer(
		labrador::Renderer& renderer,
		labrador::RenderResources& resources,
		labrador::FontHandle& out_mono,
		labrador::FontHandle& out_small)
	{
		try
		{
			renderer.create_device(nullptr, 288, 512, 1);
		}
		catch (const std::invalid_argument&)
		{
			return false;
		}
		if (renderer.device_info().kind != labrador::RenderDeviceKind::null_device)
		{
			return false;
		}
		renderer.set_resources(&resources);
		labrador::add_white_texture(renderer, resources);
		resources.add_font("w3c_mono", make_drawable_test_font(resources.white_texture(), 6, 10));
		resources.add_font("w3c_small", make_drawable_test_font(resources.white_texture(), 5, 8));
		out_mono = resources.resolve_sprite_font("w3c_mono");
		out_small = resources.resolve_sprite_font("w3c_small");
		return true;
	}

	rules::ActivatedAbilityDef make_mana_ability(
		int amount,
		std::optional<rules::ManaColor> mana_color,
		bool tap = true,
		bool sacrifice_self = false)
	{
		rules::ActivatedAbilityDef ab;
		ab.tap = tap;
		ab.sacrifice_self = sacrifice_self;
		rules::SpellEffect ab_eff;
		ab_eff.kind = rules::EffectKind::add_mana;
		ab_eff.amount = amount;
		ab_eff.mana_color = mana_color;
		ab.effects.push_back(std::move(ab_eff));
		return ab;
	}

	const game::DuelLandBadge* find_land_badge(
		const std::vector<game::DuelLandBadge>& badges,
		rules::ManaColor color,
		bool is_colorless = false) noexcept
	{
		for (const game::DuelLandBadge& b : badges)
		{
			if (is_colorless)
			{
				if (b.is_colorless)
				{
					return &b;
				}
			}
			else if (!b.is_colorless && b.color == color)
			{
				return &b;
			}
		}
		return nullptr;
	}
}

TEST_CASE("DesktopPrefs json_codec round-trip, depth guard, backup rotation, and .bak corruption recovery")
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

	const game::DesktopPrefs loaded_second = game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.empty());
	CHECK(loaded_second.client_width == 576);
	CHECK(loaded_second.scaling_mode == game::ScalingMode::integer_pixel);

	// Corrupt primary -> recovers first from .bak with warning.
	write_text_file(temp_prefs.primary, "{not valid json");
	const game::DesktopPrefs recovered_corrupt = game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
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
	const game::DesktopPrefs recovered_unknown_key = game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.find("restored backup") != std::string::npos);
	CHECK(recovered_unknown_key.client_width == 864);
	CHECK(recovered_unknown_key.fullscreen);

	// Missing primary with valid .bak restores backup with missing-file warning.
	std::error_code rm_ec;
	std::filesystem::remove(temp_prefs.primary, rm_ec);
	CHECK(game::desktop_prefs_exists(temp_prefs.dir_utf8));
	const game::DesktopPrefs recovered_missing = game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.find("missing") != std::string::npos);
	CHECK(warning.find("restored backup") != std::string::npos);
	CHECK(recovered_missing.client_width == 864);
	CHECK(recovered_missing.scaling_mode == game::ScalingMode::aspect_fit);

	// Both primary and .bak unreadable -> returns defaults with warning.
	write_text_file(temp_prefs.primary, "{bad primary");
	write_text_file(temp_prefs.backup, "{bad backup");
	const game::DesktopPrefs fallback_defaults = game::load_desktop_prefs(temp_prefs.dir_utf8, &warning);
	CHECK(warning.find("defaults") != std::string::npos);
	CHECK(fallback_defaults.client_width == game::default_desktop_client_width);
	CHECK(fallback_defaults.client_height == game::default_desktop_client_height);
	CHECK_FALSE(fallback_defaults.fullscreen);
	CHECK(fallback_defaults.vsync);
	CHECK(fallback_defaults.scaling_mode == game::ScalingMode::integer_pixel);
}

TEST_CASE("DuelHud non-land mana producer totals respect summoning sickness, tap state, haste, and colorblind shapes")
{
	ScopedAllAccessibilityFlags scoped_a11y;
	const game::DuelLayoutRects layout = game::compute_duel_layout_rects(512.0f);

	rules::CardCatalog catalog;
	catalog.add(make_tf_land("hud_forest", "Forest", rules::ManaColor::green));

	{
		rules::CardDef dork = make_tf_creature("hud_dork", "Mana Dork", "G", 1, 1);
		dork.activated_abilities.push_back(make_mana_ability(1, rules::ManaColor::green));
		catalog.add(dork);
	}
	{
		rules::CardDef haste_dork = make_tf_creature("hud_haste_dork", "Hasty Dork", "1R", 1, 1);
		haste_dork.keywords.add(rules::Keyword::haste);
		haste_dork.activated_abilities.push_back(make_mana_ability(1, rules::ManaColor::red));
		catalog.add(haste_dork);
	}
	{
		rules::CardDef rock;
		rock.id = "hud_rock";
		rock.name = "Colorless Rock";
		rock.type = rules::CardType::artifact;
		rock.activated_abilities.push_back(make_mana_ability(2, std::nullopt));
		catalog.add(rock);
	}
	{
		rules::CardDef treasure;
		treasure.id = "hud_treasure";
		treasure.name = "Treasure";
		treasure.type = rules::CardType::artifact;
		treasure.is_token = true;
		treasure.activated_abilities.push_back(make_mana_ability(1, rules::ManaColor::blue, true, true));
		catalog.add(treasure);
	}

	SUBCASE("non-land mana producer totals and badges respect summoning sickness, haste, and tap state")
	{
		// Summoning-sick non-haste dork: counted in total, excluded from untapped.
		rules::MatchState match = make_tf_match();
		const int dork_id = add_tf_perm(match, 0, "hud_dork", false, true);
		auto totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 1);
		CHECK(totals.untapped == 0);
		CHECK(totals.non_land_total == 1);
		CHECK(totals.non_land_untapped == 0);
		CHECK(totals.colorless_total == 0);
		CHECK(totals.colorless_untapped == 0);

		auto badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		const auto* g_badge = find_land_badge(badges, rules::ManaColor::green);
		REQUIRE(g_badge != nullptr);
		CHECK(g_badge->total == 1);
		CHECK(g_badge->untapped == 0);
		CHECK(g_badge->has_non_land);
		CHECK_FALSE(g_badge->is_colorless);

		// Clearing summoning sickness makes the dork available.
		rules::find_permanent(match, dork_id)->summoning_sick = false;
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.untapped == 1);
		CHECK(totals.non_land_untapped == 1);
		badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		g_badge = find_land_badge(badges, rules::ManaColor::green);
		REQUIRE(g_badge != nullptr);
		CHECK(g_badge->untapped == 1);

		// Tapping the dork drops untapped back to 0 while keeping total at 1.
		rules::find_permanent(match, dork_id)->tapped = true;
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 1);
		CHECK(totals.untapped == 0);
		CHECK(totals.non_land_total == 1);
		CHECK(totals.non_land_untapped == 0);

		// Summoning-sick Haste dork remains available until tapped.
		const int haste_id = add_tf_perm(match, 0, "hud_haste_dork", false, true);
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 2);
		CHECK(totals.untapped == 1);
		CHECK(totals.non_land_total == 2);
		CHECK(totals.non_land_untapped == 1);
		badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		const auto* r_badge = find_land_badge(badges, rules::ManaColor::red);
		REQUIRE(r_badge != nullptr);
		CHECK(r_badge->total == 1);
		CHECK(r_badge->untapped == 1);
		CHECK(r_badge->has_non_land);

		rules::find_permanent(match, haste_id)->tapped = true;
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.untapped == 0);
		CHECK(totals.non_land_untapped == 0);

		// Non-creature artifact mana rock ignores summoning sickness and tracks colorless yield.
		const int rock_id = add_tf_perm(match, 0, "hud_rock", false, true);
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 4);
		CHECK(totals.untapped == 2);
		CHECK(totals.non_land_total == 4);
		CHECK(totals.non_land_untapped == 2);
		CHECK(totals.colorless_total == 2);
		CHECK(totals.colorless_untapped == 2);
		badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		const auto* c_badge = find_land_badge(badges, rules::ManaColor::white, true);
		REQUIRE(c_badge != nullptr);
		CHECK(c_badge->is_colorless);
		CHECK(c_badge->has_non_land);
		CHECK(c_badge->total == 2);
		CHECK(c_badge->untapped == 2);
		CHECK_FALSE(c_badge->shortfall_pulse);

		rules::find_permanent(match, rock_id)->tapped = true;
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.colorless_total == 2);
		CHECK(totals.colorless_untapped == 0);
		CHECK(totals.untapped == 0);

		// Combine land + non-land treasure token and verify opponent badge flags too.
		add_tf_perm(match, 0, "hud_forest", false, false);
		add_tf_perm(match, 0, "hud_treasure", false, true);
		totals = game::compute_duel_land_totals(match, catalog, 0);
		CHECK(totals.total == 6);           // 1 forest + 1 dork + 1 haste dork + 2 rock + 1 treasure
		CHECK(totals.untapped == 2);        // 1 forest + 1 treasure
		CHECK(totals.non_land_total == 5);
		CHECK(totals.non_land_untapped == 1);

		badges = game::compute_duel_land_badges(match, catalog, 0, 0, layout);
		g_badge = find_land_badge(badges, rules::ManaColor::green);
		REQUIRE(g_badge != nullptr);
		CHECK(g_badge->total == 2);
		CHECK(g_badge->untapped == 1);
		CHECK(g_badge->has_non_land);
		const auto* u_badge = find_land_badge(badges, rules::ManaColor::blue);
		REQUIRE(u_badge != nullptr);
		CHECK(u_badge->total == 1);
		CHECK(u_badge->untapped == 1);
		CHECK(u_badge->has_non_land);

		// Land-only opponent keeps has_non_land == false.
		add_tf_perm(match, 1, "hud_forest", false, false);
		const auto opp_badges = game::compute_duel_land_badges(match, catalog, 1, 0, layout);
		const auto* opp_g = find_land_badge(opp_badges, rules::ManaColor::green);
		REQUIRE(opp_g != nullptr);
		CHECK_FALSE(opp_g->has_non_land);
		CHECK(opp_g->total == 1);
		CHECK(opp_g->untapped == 1);
	}

	SUBCASE("8-pip phase timeline distinguishes FS and M2 cleanly within 288px")
	{
		REQUIRE(game::duel_phase_pip_count == 8u);
		constexpr std::array<const char*, 8> expected_labels = {{
			"UP", "M1", "AT", "BK", "FS", "DM", "M2", "EN",
		}};
		constexpr std::array<rules::Phase, 8> expected_phases = {{
			rules::Phase::upkeep,
			rules::Phase::main_1,
			rules::Phase::combat_attackers,
			rules::Phase::combat_blockers,
			rules::Phase::combat_first_strike_damage,
			rules::Phase::combat_damage,
			rules::Phase::main_2,
			rules::Phase::end,
		}};
		for (std::size_t i = 0; i < game::duel_phase_pip_count; ++i)
		{
			CHECK(std::string_view(game::duel_phase_pip_label(i)) == expected_labels[i]);
			CHECK(game::duel_phase_pip_phase(i) == expected_phases[i]);
		}

		for (const float vh : { 512.0f, 640.0f })
		{
			for (const bool lh : { false, true })
			{
				const game::DuelLayoutRects r = game::compute_duel_layout_rects(vh, 0.0f, 0.0f, lh);
				const auto pips = game::duel_phase_pip_rects(r);
				const auto hits = game::duel_phase_pip_hit_rects(r);
				for (std::size_t i = 0; i < pips.size(); ++i)
				{
					check_rect_in_bounds(pips[i], vh);
					check_rect_in_bounds(hits[i], vh);
					CHECK(hits[i].height >= 20.0f);
					CHECK_FALSE(rects_overlap(pips[i], r.stack_badge_rect));
				}
				check_pairwise_disjoint(std::vector<labrador::RectangleF>(pips.begin(), pips.end()));
			}
		}
	}

	SUBCASE("colorblind mana pills (>3 mana) and priority indicator emit distinct shape geometry")
	{
		// Declare RenderResources before Renderer so it outlives the Renderer.
		labrador::RenderResources resources;
		labrador::Renderer renderer;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		if (!try_init_null_renderer(renderer, resources, mono_font, small_font))
		{
			MESSAGE("[SKIP-NON-NULL] Skipping null-renderer draw geometry check on non-null backend");
			return;
		}

		const game::PaletteColours pal;

		auto render_land_strip = [&](const game::DuelHudLandStripModel& model)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_land_strip(list, resources, small_font, layout, pal, model);
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};

		auto render_center_bar = [&](const game::DuelHudCenterBarModel& model)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_center_bar(list, resources, mono_font, small_font, layout, pal, model);
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};

		// Colored polygon-shaped pills (U/B/R) produce triangles only in colorblind/high-contrast mode.
		for (const rules::ManaColor poly_color : {
				rules::ManaColor::blue,
				rules::ManaColor::black,
				rules::ManaColor::red })
		{
			rules::ManaPool pool;
			pool.add(poly_color, 4);
			game::DuelHudLandStripModel strip;
			strip.mana_pool = &pool;

			game::set_colorblind_mode(false);
			game::set_high_contrast_mode(false);
			const auto normal_stats = render_land_strip(strip);
			CHECK(normal_stats.primitive_triangles == 0u);

			game::set_colorblind_mode(true);
			const auto cb_stats = render_land_strip(strip);
			CHECK(cb_stats.primitive_triangles > 0u);

			game::set_colorblind_mode(false);
			game::set_high_contrast_mode(true);
			const auto hc_stats = render_land_strip(strip);
			CHECK(hc_stats.primitive_triangles > 0u);
		}

		// Rect-based colorblind pills (W/G/C) emit extra border/motif quads under both
		// colorblind_mode and high_contrast_mode.
		for (const int kind : { 0, 1, 2 })
		{
			rules::ManaPool pool;
			if (kind == 0) pool.add(rules::ManaColor::white, 4);
			else if (kind == 1) pool.add(rules::ManaColor::green, 4);
			else pool.add_colorless(4);
			game::DuelHudLandStripModel strip;
			strip.mana_pool = &pool;

			game::set_colorblind_mode(false);
			game::set_high_contrast_mode(false);
			const auto normal_stats = render_land_strip(strip);
			CHECK(normal_stats.primitive_triangles == 0u);

			game::set_colorblind_mode(true);
			game::set_high_contrast_mode(false);
			const auto cb_stats = render_land_strip(strip);
			CHECK(cb_stats.primitive_triangles == 0u);
			CHECK(cb_stats.sprite_quads > normal_stats.sprite_quads);

			game::set_colorblind_mode(false);
			game::set_high_contrast_mode(true);
			const auto hc_stats = render_land_strip(strip);
			CHECK(hc_stats.primitive_triangles == 0u);
			CHECK(hc_stats.sprite_quads > normal_stats.sprite_quads);
		}

		// Overflow pill branch (> max_slots) emits extra outline/top-bottom bars under high contrast.
		std::vector<game::DuelLandBadge> six_badges(6u);
		for (std::size_t i = 0; i < 6u; ++i)
		{
			six_badges[i].rect = labrador::RectangleF(6.0f + static_cast<float>(i) * 28.0f, layout.player_land_y, 24.0f, 26.0f);
			six_badges[i].total = 1;
			six_badges[i].untapped = 1;
			six_badges[i].is_colorless = (i == 5u);
			six_badges[i].color = (i < 5u) ? static_cast<rules::ManaColor>(i) : rules::ManaColor::white;
		}
		rules::ManaPool overflow_pool;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			overflow_pool.add(static_cast<rules::ManaColor>(c), 1);
		}
		overflow_pool.add_colorless(1);
		game::DuelHudLandStripModel overflow_strip;
		overflow_strip.player_lands = six_badges;
		overflow_strip.mana_pool = &overflow_pool;
		overflow_strip.has_any_dual = true;
		overflow_strip.has_undo = true;
		game::set_colorblind_mode(false);
		game::set_high_contrast_mode(false);
		const auto overflow_normal = render_land_strip(overflow_strip);
		game::set_high_contrast_mode(true);
		const auto overflow_hc = render_land_strip(overflow_strip);
		CHECK(overflow_hc.sprite_quads > overflow_normal.sprite_quads);

		// Priority indicator: player priority draws diamond polygons; opponent priority draws square rects.
		game::set_colorblind_mode(false);
		game::set_high_contrast_mode(false);
		game::DuelHudCenterBarModel center;
		center.phase = rules::Phase::combat_first_strike_damage;
		center.status_line = "FS";
		center.player_has_priority = true;
		const auto plr_prio_stats = render_center_bar(center);
		CHECK(plr_prio_stats.primitive_triangles == 4u);

		center.phase = rules::Phase::main_2;
		center.status_line = "M2";
		center.player_has_priority = false;
		const auto opp_prio_normal = render_center_bar(center);
		CHECK(opp_prio_normal.primitive_triangles == 0u);

		game::set_colorblind_mode(true);
		const auto opp_prio_cb = render_center_bar(center);
		CHECK(opp_prio_cb.primitive_triangles == 0u);
		CHECK(opp_prio_cb.sprite_quads > opp_prio_normal.sprite_quads);
	}
}

TEST_CASE("DuelModals rules_help includes HASTE, keeps modal open on tab confirm, and handles tabs/paging/wheel")
{
	const auto labels = game::rules_help_tab_labels();
	REQUIRE(labels.size() == static_cast<std::size_t>(game::rules_help_tab_count));
	CHECK(std::string_view(labels[0]) == "KWD");
	CHECK(std::string_view(labels[1]) == "TURN");
	CHECK(std::string_view(labels[2]) == "CTRL");
	CHECK(std::string_view(labels[3]) == "MODE");

	// HASTE row must be present in the KWD tab.
	bool found_haste = false;
	for (const game::RulesHelpRow& row : game::rules_help_rows_for_tab(0))
	{
		if (std::string_view(row.tag) == "HASTE")
		{
			found_haste = true;
			CHECK(std::string_view(row.text).find("Haste") != std::string_view::npos);
			break;
		}
	}
	CHECK(found_haste);

	for (int t = 0; t < game::rules_help_tab_count; ++t)
	{
		const auto rows = game::rules_help_rows_for_tab(t);
		CHECK_FALSE(rows.empty());
		CHECK(game::rules_help_pages_for_tab(t) >= 1);
		for (const game::RulesHelpRow& row : rows)
		{
			CHECK(row.tag != nullptr);
			CHECK(row.text != nullptr);
			CHECK(row.tag[0] != '\0');
			CHECK(row.text[0] != '\0');
		}
	}
	CHECK(game::rules_help_pages_for_tab(0) == 3); // 18 rows at 8 per page

	// Layout and compatibility shim stay within safe bounds at 288x512 and 288x640.
	constexpr std::array<std::array<float, 3>, 4> views = {{
		{ 512.0f, 0.0f, 0.0f },
		{ 512.0f, 20.0f, 24.0f },
		{ 640.0f, 0.0f, 0.0f },
		{ 640.0f, 30.0f, 34.0f },
	}};
	for (const auto& v : views)
	{
		const game::RulesHelpLayout hl = game::compute_rules_help_layout(v[0], v[1], v[2]);
		const game::HelpOverlayLayout shim = game::compute_help_overlay_layout(v[0], v[1], v[2]);
		CHECK(shim.frame.y == doctest::Approx(hl.frame.y));
		CHECK(shim.frame.height == doctest::Approx(hl.frame.height));
		CHECK(shim.close_btn.y == doctest::Approx(hl.close_btn.y));
		CHECK(hl.frame.y >= v[1] - 0.01f);
		CHECK(hl.frame.y + hl.frame.height <= v[0] - v[2] + 0.01f);
		for (int t = 0; t < game::rules_help_tab_count; ++t)
		{
			check_rect_in_bounds(hl.tab_rects[static_cast<std::size_t>(t)], v[0]);
		}
		for (int r = 0; r < game::rules_help_rows_per_page; ++r)
		{
			check_rect_in_bounds(hl.row_rect(r), v[0]);
		}
		check_rect_in_bounds(hl.prev_btn, v[0]);
		check_rect_in_bounds(hl.next_btn, v[0]);
		check_rect_in_bounds(hl.page_label_rect, v[0]);
		check_rect_in_bounds(hl.close_btn, v[0]);
		CHECK(hl.cursor_rect(game::rules_help_cursor_prev).x == doctest::Approx(hl.prev_btn.x));
		CHECK(hl.cursor_rect(game::rules_help_cursor_next).x == doctest::Approx(hl.next_btn.x));
		CHECK(hl.cursor_rect(game::rules_help_cursor_close).x == doctest::Approx(hl.close_btn.x));
	}

	labrador::Keyboard keyboard;
	keyboard.set_focused(true);
	game::UiInput ui_input;
	game::UiInputSnapshot snap;

	// Confirm while focused on a tab stays open instead of closing (same tab, page>0, and other tab).
	game::DuelModalHost host;
	host.open_graveyard(0);
	game::RulesHelpModalData& state = host.open_rules_help();
	CHECK(host.top_kind() == game::DuelModalKind::rules_help);
	CHECK_FALSE(host.has(game::DuelModalKind::graveyard));
	CHECK(state.tab == 0);
	CHECK(state.page == 0);
	CHECK(state.cursor == 0);

	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::none);
	CHECK(state.tab == 0);
	CHECK(state.page == 0);

	state.page = 1;
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 0);
	CHECK(state.page == 0);

	state.cursor = 2;
	state.page = 1;
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 2);
	CHECK(state.page == 0);

	// Left/Right on tabs wraps cleanly; Up/Down jumps between tabs and CLOSE.
	press_single_key(keyboard, ui_input, labrador::Key::right, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 3);
	CHECK(state.cursor == 3);

	press_single_key(keyboard, ui_input, labrador::Key::right, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 0);
	CHECK(state.cursor == 0);

	press_single_key(keyboard, ui_input, labrador::Key::down, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::cursor_moved);
	CHECK(state.cursor == game::rules_help_cursor_close);

	// Step to NEXT and confirm pages forward; PREV pages back; confirm on CLOSE closes.
	press_single_key(keyboard, ui_input, labrador::Key::left, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::cursor_moved);
	CHECK(state.cursor == game::rules_help_cursor_next);
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::page_changed);
	CHECK(state.page == 1);

	press_single_key(keyboard, ui_input, labrador::Key::left, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::cursor_moved);
	CHECK(state.cursor == game::rules_help_cursor_prev);
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::page_changed);
	CHECK(state.page == 0);

	// LB/RB (Q/E) tab shortcuts cycle tabs cleanly from footer cursor.
	press_single_key(keyboard, ui_input, labrador::Key::e, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 1);
	CHECK(state.cursor == 1);
	press_single_key(keyboard, ui_input, labrador::Key::q, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 0);
	CHECK(state.cursor == 0);

	// Wheel paging clamps strictly to [0, pages - 1].
	CHECK_FALSE(game::handle_rules_help_wheel(state, 0.0f));
	CHECK_FALSE(game::handle_rules_help_wheel(state, 1.0f));
	CHECK(game::handle_rules_help_wheel(state, -1.0f));
	CHECK(state.page == 1);
	CHECK(game::handle_rules_help_wheel(state, -1.0f));
	CHECK(state.page == 2);
	CHECK_FALSE(game::handle_rules_help_wheel(state, -1.0f));
	CHECK(game::handle_rules_help_wheel(state, 1.0f));
	CHECK(state.page == 1);

	// Tap handling: re-tapping active tab at page 0 returns cursor_moved (not closed).
	const game::RulesHelpLayout hl = game::compute_rules_help_layout(512.0f);
	auto center_of = [](const labrador::RectangleF& r) noexcept
	{
		return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
	};
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.tab_rects[1])) == game::RulesHelpAction::tab_changed);
	CHECK(state.tab == 1);
	CHECK(state.page == 0);
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.tab_rects[1])) == game::RulesHelpAction::cursor_moved);
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.next_btn)) == game::RulesHelpAction::page_changed);
	CHECK(state.page == 1);
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.prev_btn)) == game::RulesHelpAction::page_changed);
	CHECK(state.page == 0);
	CHECK(game::handle_rules_help_tap(hl, state, center_of(hl.close_btn)) == game::RulesHelpAction::closed);
	CHECK(game::handle_rules_help_tap(hl, state, labrador::Vector2F(0.0f, 0.0f)) == game::RulesHelpAction::closed);

	// Confirm on CLOSE and cancel both close the overlay.
	state.cursor = game::rules_help_cursor_close;
	press_single_key(keyboard, ui_input, labrador::Key::enter, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::closed);
	press_single_key(keyboard, ui_input, labrador::Key::escape, snap);
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::closed);
	press_single_key(keyboard, ui_input, labrador::Key::x, snap); // alt_y
	CHECK(game::handle_rules_help_nav(state, snap) == game::RulesHelpAction::closed);

	// Support modal host payload lifecycle (artifact-token stacking itself stays internal to duel_state.cpp).
	game::SupportModalData& sup = host.open_support(0);
	CHECK(host.top_kind() == game::DuelModalKind::support);
	CHECK_FALSE(host.has(game::DuelModalKind::rules_help));
	CHECK(sup.list.owner == 0);
	CHECK(sup.list.focus == game::PagedListFocus::row);

	game::PagedListModalSpec sup_spec;
	sup_spec.title = "SUPPORTS";
	sup_spec.tab_you_label = "YOU";
	sup_spec.tab_opp_label = "OPP";
	sup_spec.item_count = 8;
	sup_spec.per_page = 6;
	sup_spec.has_tabs = true;
	sup_spec.rows_interactive = true;

	press_single_key(keyboard, ui_input, labrador::Key::z, snap); // alt_x
	const auto inspect_act = game::handle_paged_list_nav(sup_spec, sup.list, snap);
	CHECK(inspect_act.kind == game::PagedListActionKind::row_inspect);
	CHECK(inspect_act.item_index == 0u);
}

TEST_CASE("DuelVfxState new Wave 3A signatures and reduce_motion gating")
{
	SUBCASE("spawn_combat_lunge normalizes direction, clamps distance, and honors reduce_motion")
	{
		game::DuelVfxState vfx;
		const labrador::Vector2F from(20.0f, 300.0f);
		const labrador::Vector2F to(20.0f, 100.0f);

		// Suppressed under reduce_motion.
		vfx.spawn_combat_lunge(1, from, to, 14.0f, 0.24f, true);
		CHECK(vfx.lunge_offset(1, false).y == doctest::Approx(0.0f));

		// Degenerate / invalid inputs are ignored safely.
		vfx.spawn_combat_lunge(2, from, from, 12.0f, 0.22f, false);
		vfx.spawn_combat_lunge(3, from, to, 0.0f, 0.22f, false);
		vfx.spawn_combat_lunge(4, from, to, 12.0f, 0.0f, false);
		vfx.spawn_combat_lunge(5, from, to, std::numeric_limits<float>::quiet_NaN(), 0.22f, false);
		CHECK(vfx.lunge_offset(2, false).y == doctest::Approx(0.0f));
		CHECK(vfx.lunge_offset(3, false).y == doctest::Approx(0.0f));
		CHECK(vfx.lunge_offset(4, false).y == doctest::Approx(0.0f));
		CHECK(vfx.lunge_offset(5, false).y == doctest::Approx(0.0f));

		// Valid lunge clamps distance to 24 px and peaks at midpoint (t = 0.5).
		vfx.spawn_combat_lunge(7, from, to, 80.0f, 0.20f, false);
		vfx.update(0.10f, false);
		const labrador::Vector2F mid = vfx.lunge_offset(7, false);
		CHECK(mid.x == doctest::Approx(0.0f).epsilon(0.01f));
		CHECK(mid.y == doctest::Approx(-24.0f).epsilon(0.05f));
		CHECK(vfx.lunge_offset(7, true).y == doctest::Approx(0.0f));

		vfx.update(0.15f, false);
		CHECK(vfx.lunge_offset(7, false).y == doctest::Approx(0.0f));
	}

	SUBCASE("projectile, lifelink, and damage streams clamp counts, stagger, and suppress under reduce_motion")
	{
		game::DuelVfxState vfx;
		const labrador::Vector2F src(40.0f, 320.0f);
		const labrador::Vector2F dst(140.0f, 40.0f);
		const labrador::Colour col(96, 226, 134);

		vfx.spawn_projectile_stream(src, dst, col, 4, 0.26f, 5.0f, 0.05f, true);
		vfx.spawn_lifelink_stream(src, dst, col, 3, true);
		vfx.spawn_damage_stream(src, dst, col, 2, true);
		CHECK(vfx.active_projectile_count() == 0u);
		CHECK(vfx.active_particle_count() == 0u);

		// Count clamps cleanly to [1, 6].
		vfx.spawn_projectile_stream(src, dst, col, 99, 0.20f, 5.0f, 0.05f, false);
		CHECK(vfx.active_projectile_count() == 6u);
		// After 0.22s the first orb expired while staggered trailing orbs remain alive.
		vfx.update(0.22f, false);
		CHECK(vfx.active_projectile_count() > 0u);
		CHECK(vfx.active_projectile_count() < 6u);

		vfx.reset();
		CHECK(vfx.active_projectile_count() == 0u);
		vfx.spawn_projectile_stream(src, dst, col, 0, 0.20f, 5.0f, 0.05f, false);
		CHECK(vfx.active_projectile_count() == 1u);

		vfx.reset();
		vfx.spawn_lifelink_stream(src, dst, col, 3, false);
		CHECK(vfx.active_projectile_count() == 3u);
		CHECK(vfx.active_particle_count() == 5u);

		vfx.reset();
		vfx.spawn_damage_stream(src, dst, labrador::Colour(236, 92, 72), 2, false);
		CHECK(vfx.active_projectile_count() == 2u);
	}

	SUBCASE("Saga flip, exile implosion, death burst, and counterspell shatter honor reduce_motion and reset")
	{
		game::DuelVfxState vfx;
		const labrador::Vector2F center(144.0f, 220.0f);

		// Reduced motion suppresses Saga flip, exile, death burst, card flight, and clash ring.
		vfx.spawn_saga_flip(center, "CH II", labrador::Colour(238, 226, 192), labrador::Colour(248, 210, 92), 0.44f, true);
		vfx.spawn_exile_implosion(center, 0.36f, true);
		vfx.spawn_death_burst(center, true);
		vfx.spawn_card_flight(center, labrador::Vector2F(40.0f, 40.0f), labrador::Colour::white, "TST", 0.22f, 18.0f, true);
		vfx.spawn_clash_ring(center, labrador::Colour::white, 0.24f, 26.0f, true);
		CHECK(vfx.active_saga_flip_count() == 0u);
		CHECK(vfx.active_exile_count() == 0u);
		CHECK(vfx.active_particle_count() == 0u);
		CHECK(vfx.active_flight_count() == 0u);
		CHECK(vfx.active_clash_count() == 0u);

		// Counterspell shatter keeps readable COUNTERED text under reduce_motion while skipping X shatter & shards.
		vfx.spawn_counter_shatter(center, true);
		CHECK(vfx.active_text_count() == 1u);
		CHECK(vfx.active_counter_shatter_count() == 0u);
		CHECK(vfx.active_particle_count() == 0u);

		vfx.reset();
		CHECK(vfx.active_text_count() == 0u);

		// Normal mode spawns full Saga flip with midpoint sparkle burst.
		vfx.spawn_saga_flip(center, "CHAPTER", labrador::Colour(238, 226, 192), labrador::Colour(248, 210, 92), 0.40f, false);
		CHECK(vfx.active_saga_flip_count() == 1u);
		CHECK(vfx.active_particle_count() == 0u);
		vfx.update(0.15f, false);
		CHECK(vfx.active_particle_count() == 0u);
		vfx.update(0.10f, false); // crosses midpoint (0.25 / 0.40 >= 0.5)
		CHECK(vfx.active_particle_count() == 10u);
		vfx.update(0.60f, false);
		CHECK(vfx.active_saga_flip_count() == 0u);
		CHECK(vfx.active_particle_count() == 0u);

		// Exile implosion vs death burst emit distinct state.
		vfx.spawn_exile_implosion(center, 0.36f, false);
		CHECK(vfx.active_exile_count() == 1u);
		CHECK(vfx.active_particle_count() == 0u);
		vfx.spawn_death_burst(center, false);
		CHECK(vfx.active_particle_count() == 14u); // 8 smoke + 6 ember

		// Normal counterspell shatter spawns X shatter + red/cyan shards + text.
		vfx.spawn_counter_shatter(center, false, 0.38f);
		CHECK(vfx.active_counter_shatter_count() == 1u);
		CHECK(vfx.active_text_count() == 1u);
		CHECK(vfx.active_particle_count() == 24u);

		// Switching reduce_motion on purges active motion overlays cleanly.
		vfx.spawn_saga_flip(center, "II", labrador::Colour(238, 226, 192), labrador::Colour(248, 210, 92), 0.44f, false);
		vfx.spawn_card_flight(center, labrador::Vector2F(40.0f, 40.0f), labrador::Colour::white, "ABC", 0.22f, 18.0f, false);
		vfx.spawn_clash_ring(center, labrador::Colour::white, 0.24f, 26.0f, false);
		vfx.update(0.016f, true);
		CHECK(vfx.active_saga_flip_count() == 0u);
		CHECK(vfx.active_exile_count() == 0u);
		CHECK(vfx.active_counter_shatter_count() == 0u);
		CHECK(vfx.active_flight_count() == 0u);
		CHECK(vfx.active_clash_count() == 0u);
	}

	SUBCASE("null renderer draw emits shatter polygons only when reduce_motion is false")
	{
		labrador::RenderResources resources;
		labrador::Renderer renderer;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		if (!try_init_null_renderer(renderer, resources, mono_font, small_font))
		{
			MESSAGE("[SKIP-NON-NULL] Skipping null-renderer VFX draw check on non-null backend");
			return;
		}
		const game::PaletteColours pal;
		game::DuelVfxState vfx;
		const labrador::Vector2F center(144.0f, 220.0f);
		vfx.spawn_saga_flip(center, "I", labrador::Colour(238, 226, 192), labrador::Colour(248, 210, 92), 0.44f, false);
		vfx.spawn_exile_implosion(center, 0.36f, false);
		vfx.spawn_counter_shatter(center, false, 0.38f);
		vfx.update(0.05f, false);

		renderer.begin_frame();
		renderer.set_view_count(1);
		{
			labrador::DrawList list = renderer.view(0);
			vfx.draw(list, resources, small_font, mono_font, pal, false);
		}
		renderer.submit();
		const labrador::RenderFrameStats normal_stats = renderer.frame_stats();
		renderer.end_frame();
		CHECK(normal_stats.primitive_triangles > 0u);
		CHECK(normal_stats.sprite_quads > 0u);

		renderer.begin_frame();
		renderer.set_view_count(1);
		{
			labrador::DrawList list = renderer.view(0);
			vfx.draw(list, resources, small_font, mono_font, pal, true);
		}
		renderer.submit();
		const labrador::RenderFrameStats reduced_stats = renderer.frame_stats();
		renderer.end_frame();
		CHECK(reduced_stats.primitive_triangles == 0u);
		CHECK(reduced_stats.sprite_quads > 0u); // COUNTERED text box still rendered
	}
}

TEST_CASE("CardFrameDescriptor and CardFrameStyle grammar cover multicolor, dual, artifact, enchantment, Saga, and rarity")
{
	ScopedAllAccessibilityFlags scoped_a11y;
	game::set_colorblind_mode(false);
	game::set_high_contrast_mode(false);
	const game::PaletteColours pal;

	auto make_card = [](std::string id, rules::CardType type, rules::CardRarity rarity = rules::CardRarity::common)
	{
		rules::CardDef def;
		def.id = std::move(id);
		def.name = def.id;
		def.type = type;
		def.rarity = rarity;
		if (type == rules::CardType::creature)
		{
			def.power = 2;
			def.toughness = 2;
		}
		return def;
	};

	rules::CardDef mono_creature = make_card("mono", rules::CardType::creature, rules::CardRarity::common);
	mono_creature.color = rules::ManaColor::red;
	mono_creature.cost.colored[rules::color_index(rules::ManaColor::red)] = 1;

	rules::CardDef multi_spell = make_card("multi", rules::CardType::sorcery, rules::CardRarity::rare);
	multi_spell.cost.colored[rules::color_index(rules::ManaColor::white)] = 1;
	multi_spell.cost.colored[rules::color_index(rules::ManaColor::blue)] = 1;

	rules::CardDef dual_land = make_card("dual", rules::CardType::land, rules::CardRarity::uncommon);
	dual_land.produces_colors = { rules::ManaColor::blue, rules::ManaColor::black };

	rules::CardDef generic_land = make_card("wastes", rules::CardType::land, rules::CardRarity::common);

	rules::CardDef artifact_card = make_card("artifact", rules::CardType::artifact, rules::CardRarity::uncommon);
	artifact_card.is_equipment = true;
	artifact_card.cost.generic = 2;

	rules::CardDef enchant_card = make_card("enchant", rules::CardType::enchantment, rules::CardRarity::common);
	enchant_card.color = rules::ManaColor::green;
	enchant_card.cost.colored[rules::color_index(rules::ManaColor::green)] = 1;

	rules::CardDef aura_card = make_card("aura", rules::CardType::enchantment, rules::CardRarity::uncommon);
	aura_card.is_aura = true;
	aura_card.color = rules::ManaColor::white;
	aura_card.cost.colored[rules::color_index(rules::ManaColor::white)] = 1;

	rules::CardDef saga_card = make_card("saga", rules::CardType::enchantment, rules::CardRarity::rare);
	saga_card.color = rules::ManaColor::black;
	saga_card.cost.colored[rules::color_index(rules::ManaColor::black)] = 2;
	saga_card.saga_chapters.push_back(rules::SagaChapterDef{});
	saga_card.saga_chapters.push_back(rules::SagaChapterDef{});

	rules::CardDef plain_common = make_card("plain_c", rules::CardType::creature, rules::CardRarity::common);
	rules::CardDef plain_uncommon = make_card("plain_u", rules::CardType::creature, rules::CardRarity::uncommon);
	rules::CardDef plain_rare = make_card("plain_r", rules::CardType::creature, rules::CardRarity::rare);

	SUBCASE("build_card_frame_descriptor classifies WUBRG, dual, artifact, enchantment, Saga, and rarity")
	{
		const auto mono_desc = game::build_card_frame_descriptor(mono_creature, pal);
		CHECK(mono_desc.color_count == 1u);
		CHECK(mono_desc.is_creature);
		CHECK_FALSE(mono_desc.is_multicolor);
		CHECK_FALSE(mono_desc.is_dual_land);
		CHECK(mono_desc.primary_colour == mono_desc.secondary_colour);

		const auto multi_desc = game::build_card_frame_descriptor(multi_spell, pal);
		CHECK(multi_desc.color_count == 2u);
		CHECK(multi_desc.is_multicolor);
		CHECK(multi_desc.is_instant_or_sorcery);
		CHECK_FALSE(multi_desc.is_dual_land);
		CHECK(multi_desc.primary_colour != multi_desc.secondary_colour);
		CHECK(multi_desc.rarity == rules::CardRarity::rare);

		game::set_high_contrast_mode(true);
		CHECK(game::card_accent_colour(multi_spell, pal) == pal.accent);
		game::set_high_contrast_mode(false);

		const auto dual_desc = game::build_card_frame_descriptor(dual_land, pal);
		CHECK(dual_desc.is_land);
		CHECK(dual_desc.is_dual_land);
		CHECK_FALSE(dual_desc.is_multicolor);
		CHECK_FALSE(dual_desc.is_generic_land);
		CHECK(dual_desc.color_count == 2u);
		CHECK(dual_desc.primary_colour != dual_desc.secondary_colour);

		const auto gen_desc = game::build_card_frame_descriptor(generic_land, pal);
		CHECK(gen_desc.is_land);
		CHECK(gen_desc.is_generic_land);
		CHECK(gen_desc.color_count == 0u);

		const auto art_desc = game::build_card_frame_descriptor(artifact_card, pal);
		CHECK(art_desc.is_artifact);
		CHECK(art_desc.is_equipment);
		CHECK(art_desc.color_count == 0u);

		const auto ench_desc = game::build_card_frame_descriptor(enchant_card, pal);
		CHECK(ench_desc.is_enchantment);
		CHECK_FALSE(ench_desc.is_aura);
		CHECK_FALSE(ench_desc.is_saga);

		const auto aura_desc = game::build_card_frame_descriptor(aura_card, pal);
		CHECK(aura_desc.is_enchantment);
		CHECK(aura_desc.is_aura);
		CHECK_FALSE(aura_desc.is_saga);

		const auto saga_desc = game::build_card_frame_descriptor(saga_card, pal);
		CHECK(saga_desc.is_enchantment);
		CHECK(saga_desc.is_saga);
		CHECK_FALSE(saga_desc.is_aura);

		CHECK(game::rarity_colour(rules::CardRarity::common, pal) !=
			game::rarity_colour(rules::CardRarity::uncommon, pal));
		CHECK(game::rarity_colour(rules::CardRarity::uncommon, pal) !=
			game::rarity_colour(rules::CardRarity::rare, pal));
	}

	SUBCASE("CardFrameStyle hooks and grammar draw geometry differ across types, rarities, and foil tilt")
	{
		labrador::RenderResources resources;
		labrador::Renderer renderer;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		if (!try_init_null_renderer(renderer, resources, mono_font, small_font))
		{
			MESSAGE("[SKIP-NON-NULL] Skipping null-renderer CardFrameStyle draw check on non-null backend");
			return;
		}

		rules::Permanent perm;
		perm.instance_id = 1;
		perm.card_id = plain_common.id;
		perm.controller = 0;

		const labrador::RectangleF compact_rect(8.0f, 100.0f, 56.0f, 56.0f);
		const labrador::RectangleF hand_rect(8.0f, 360.0f, 64.0f, 92.0f);

		struct HookGuard
		{
			game::CardVisualHooks prev;
			~HookGuard() { game::set_card_visual_hooks(prev); }
		} hook_guard{ game::card_visual_hooks() };

		std::vector<game::CardFrameStyle> seen_styles;
		auto capture_frame = [](
			labrador::DrawList&,
			const labrador::RenderResources&,
			const labrador::RectangleF&,
			const rules::CardDef&,
			game::CardFrameStyle style,
			const labrador::Colour&,
			const labrador::Colour&,
			const void* ctx) -> bool
		{
			static_cast<std::vector<game::CardFrameStyle>*>(const_cast<void*>(ctx))->push_back(style);
			return false;
		};
		game::CardVisualHooks hooks;
		hooks.draw_card_frame = capture_frame;
		hooks.card_frame_ctx = &seen_styles;
		game::set_card_visual_hooks(hooks);

		renderer.begin_frame();
		renderer.set_view_count(1);
		{
			labrador::DrawList list = renderer.view(0);
			game::draw_compact_creature_tile(list, resources, small_font, compact_rect, perm, plain_common, pal, game::TileHighlight::normal);
			game::draw_hand_card_tile(list, resources, small_font, hand_rect, plain_common, pal, false, false);
			game::draw_card_inspector_overlay(list, resources, mono_font, mono_font, small_font, plain_common, &perm, "", "", pal);
		}
		renderer.submit();
		renderer.end_frame();

		REQUIRE(seen_styles.size() == 3u);
		CHECK(seen_styles[0] == game::CardFrameStyle::compact_tile);
		CHECK(seen_styles[1] == game::CardFrameStyle::hand_tile);
		CHECK(seen_styles[2] == game::CardFrameStyle::inspector);

		game::set_card_visual_hooks(hook_guard.prev);

		auto draw_inspector = [&](const rules::CardDef& def, const rules::Permanent* p = nullptr, bool foiled = false, const labrador::Vector2F& tilt = {})
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			{
				labrador::DrawList list = renderer.view(0);
				game::draw_card_inspector_overlay(
					list, resources, mono_font, mono_font, small_font,
					def, p, "Rules text.", "", pal, false, "Close", nullptr, {}, nullptr, nullptr, {},
					game::logical_height, 0.0f, true, foiled, 0.6f, false, tilt);
			}
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};

		auto draw_hand = [&](const rules::CardDef& def)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			{
				labrador::DrawList list = renderer.view(0);
				game::draw_hand_card_tile(list, resources, small_font, hand_rect, def, pal, false, false);
			}
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};

		// Uncommon rivets and Rare filigree + inspector crest diamonds add measurable geometry.
		// Rarity gems emit 16 tris (common 10-gons), 4 tris (uncommon diamonds), and 4+4=8 tris (rare stars + 2 gold crests).
		const auto insp_c = draw_inspector(plain_common);
		const auto insp_u = draw_inspector(plain_uncommon);
		const auto insp_r = draw_inspector(plain_rare);
		CHECK(insp_u.sprite_quads > insp_c.sprite_quads);
		CHECK(insp_r.sprite_quads > insp_c.sprite_quads);
		CHECK(insp_c.primitive_triangles == 16u);
		CHECK(insp_u.primitive_triangles == 4u);
		CHECK(insp_r.primitive_triangles == 8u);

		// Artifact double-bezel, Enchantment dotted inner border, and Saga chapter rail add quads.
		const auto insp_art = draw_inspector(artifact_card);
		const auto insp_ench = draw_inspector(enchant_card);
		rules::Permanent saga_perm;
		saga_perm.instance_id = 2;
		saga_perm.card_id = saga_card.id;
		saga_perm.saga_lore_counters = 1;
		const auto insp_saga = draw_inspector(saga_card, &saga_perm);
		CHECK(insp_art.sprite_quads > insp_c.sprite_quads);
		CHECK(insp_ench.sprite_quads > insp_c.sprite_quads);
		CHECK(insp_saga.sprite_quads > insp_c.sprite_quads);

		// Multicolor & dual-land split header bars emit extra quads compared to mono-color tiles.
		rules::CardDef mono_land = make_card("mono_l", rules::CardType::land, rules::CardRarity::uncommon);
		mono_land.name = dual_land.name;
		mono_land.produces_colors = { rules::ManaColor::blue };
		CHECK(draw_hand(multi_spell).sprite_quads > draw_hand(plain_common).sprite_quads);
		CHECK(draw_hand(dual_land).sprite_quads > draw_hand(mono_land).sprite_quads);
		CHECK(draw_hand(saga_card).sprite_quads > draw_hand(plain_common).sprite_quads);

		// Reactive foil shimmer: reduce_motion emits static trim (0 triangles); tilted & NaN/Inf inputs
		// verify finite clamping and tilt-dependent band clipping.
		auto draw_foil = [&](bool reduce_motion, const labrador::Vector2F& tilt)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			{
				labrador::DrawList list = renderer.view(0);
				game::draw_foil_shimmer(list, hand_rect, 0.8f, reduce_motion, tilt);
			}
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};
		const auto foil_reduced = draw_foil(true, labrador::Vector2F(0.6f, -0.4f));
		const auto foil_normal = draw_foil(false, labrador::Vector2F(0.0f, 0.0f));
		const auto foil_tilted = draw_foil(false, labrador::Vector2F(0.75f, -0.5f));
		const auto foil_nan = draw_foil(false, labrador::Vector2F(
			std::numeric_limits<float>::quiet_NaN(),
			std::numeric_limits<float>::infinity()));
		CHECK(foil_reduced.primitive_triangles == 0u);
		CHECK(foil_reduced.sprite_quads == 2u);
		CHECK(foil_normal.primitive_triangles == 2u);
		CHECK(foil_normal.sprite_quads == 2u);
		CHECK(foil_tilted.primitive_triangles == 4u);
		CHECK(foil_tilted.sprite_quads == 2u);
		CHECK(foil_tilted.primitive_triangles != foil_normal.primitive_triangles);
		CHECK(foil_nan.primitive_triangles == foil_normal.primitive_triangles);
		CHECK(foil_nan.sprite_quads == foil_normal.sprite_quads);
	}
}

TEST_CASE("6-Lesson Interactive Academy presets are pack-agnostic, deterministic, and fall back cleanly")
{
	const auto& ids = game::all_academy_lesson_ids();
	const auto& world_lessons = world::all_lessons();
	REQUIRE(ids.size() == 6u);
	REQUIRE(world_lessons.size() == 6u);

	std::set<std::string> seen_ids;
	std::set<std::string> seen_npc_ids;
	for (std::size_t i = 0; i < ids.size(); ++i)
	{
		const std::string_view key = game::to_string(ids[i]);
		CHECK(key == world_lessons[i].id);
		CHECK(seen_ids.insert(std::string(key)).second);
		const auto parsed = game::parse_academy_lesson_id(key);
		REQUIRE(parsed.has_value());
		CHECK(*parsed == ids[i]);

		const std::string npc_id = game::academy_lesson_npc_id(ids[i]);
		CHECK(game::is_tutorial_npc_id(npc_id));
		CHECK(seen_npc_ids.insert(npc_id).second);
	}
	CHECK_FALSE(game::parse_academy_lesson_id("nonexistent_lesson").has_value());

	SUBCASE("demo pack builds all 6 Academy presets deterministically with live matches and hints")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		const rules::CardCatalog catalog(pack.cards);
		const auto presets = game::build_all_academy_lessons(pack);
		REQUIRE(presets.size() == 6u);

		for (std::size_t i = 0; i < presets.size(); ++i)
		{
			const game::AcademyLessonPreset& p = presets[i];
			CHECK(p.id == ids[i]);
			CHECK(p.lesson_id == world_lessons[i].id);
			CHECK_FALSE(p.title.empty());
			CHECK_FALSE(p.featured_card_ids.empty());
			CHECK_FALSE(p.used_fallback);
			for (const std::string& cid : p.featured_card_ids)
			{
				CHECK(catalog.find(cid) != nullptr);
			}

			// Determinism check.
			const game::AcademyLessonPreset repeat = game::build_academy_lesson(pack, p.id);
			CHECK(repeat.seed == p.seed);
			CHECK(repeat.goal == p.goal);
			CHECK(repeat.featured_card_ids == p.featured_card_ids);
			CHECK(repeat.puzzle_def.player.life == p.puzzle_def.player.life);
			CHECK(repeat.puzzle_def.opponent.life == p.puzzle_def.opponent.life);

			// Live MatchState + hint generation.
			game::AcademyLessonPreset built;
			const rules::MatchState match = game::create_academy_lesson_match(pack, p.id, built);
			CHECK_FALSE(rules::match_over(match));
			CHECK(match.players[0].life == built.puzzle_def.player.life);
			CHECK(match.players[1].life == built.puzzle_def.opponent.life);

			const std::string hint = game::academy_lesson_hint_for_state(
				p.id, built, match, catalog, false, false);
			CHECK_FALSE(hint.empty());

			if (p.id == game::AcademyLessonId::stack_instants)
			{
				CHECK(p.goal == rules::PuzzleGoal::survive);
				CHECK_FALSE(p.puzzle_def.starting_stack.empty());
				CHECK_FALSE(match.stack.empty());
			}
			else if (p.id == game::AcademyLessonId::sagas_triggers)
			{
				CHECK_FALSE(p.puzzle_def.player.battlefield.empty());
			}
		}

		// Academy completion tracking is idempotent.
		world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
		const std::string first_lesson = std::string(game::to_string(ids[0]));
		CHECK_FALSE(world::is_lesson_completed(save, first_lesson));
		CHECK(world::mark_lesson_completed(save, first_lesson) > 0);
		CHECK(world::is_lesson_completed(save, first_lesson));
		CHECK(world::mark_lesson_completed(save, first_lesson) == 0);

		// Deterministic solvability and state-specific hint transitions for all 6 demo lessons.
		auto resolve_stack = [&](rules::MatchState& m)
		{
			for (int step = 0; step < 32 && !m.stack.empty() && !rules::match_over(m); ++step)
			{
				REQUIRE(rules::pass_priority(m, catalog, m.priority_player));
			}
			CHECK(m.stack.empty());
		};
		auto find_owned_creature = [&](const rules::MatchState& m) -> int
		{
			for (const rules::Permanent& perm : m.battlefield)
			{
				const rules::CardDef* def = catalog.find(perm.card_id);
				if (perm.controller == 0 && def != nullptr && def->type == rules::CardType::creature)
				{
					return perm.instance_id;
				}
			}
			return 0;
		};
		auto swing_all_this_turn = [&](rules::MatchState& m)
		{
			const int start_turn = m.turn_number;
			for (int step = 0; step < 64 && !rules::match_over(m) && m.turn_number == start_turn; ++step)
			{
				if (rules::needs_attacker_declaration(m) && m.active_player == 0)
				{
					std::vector<int> atk;
					for (const rules::Permanent& perm : m.battlefield)
					{
						if (perm.controller == 0 && rules::can_attack(m, perm, catalog))
						{
							atk.push_back(perm.instance_id);
						}
					}
					REQUIRE(rules::declare_attackers(m, catalog, 0, atk));
					continue;
				}
				REQUIRE(rules::pass_priority(m, catalog, m.priority_player));
			}
		};

		// 1. basics_combat: play/attack lethal within turn_limit (1).
		{
			game::AcademyLessonPreset bp;
			rules::MatchState m = game::create_academy_lesson_match(pack, game::AcademyLessonId::basics_combat, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("land") != std::string::npos);
			swing_all_this_turn(m);
			CHECK(rules::match_over(m));
			CHECK(m.winner == 0);
			CHECK(m.turn_number <= bp.turn_limit);
		}

		// 2. stack_instants: respond with instant, verify LIFO/RESOLVE/survive hints, survive turn 1.
		{
			game::AcademyLessonPreset bp;
			rules::MatchState m = game::create_academy_lesson_match(pack, game::AcademyLessonId::stack_instants, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("Cast your instant") != std::string::npos);
			const int creature_id = find_owned_creature(m);
			REQUIRE(creature_id != 0);
			REQUIRE_FALSE(m.players[0].hand.empty());
			rules::CastOptions opts;
			opts.target = rules::Target{ rules::TargetKind::permanent, creature_id };
			REQUIRE(rules::cast_spell(m, catalog, 0, 0, opts));
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("RESOLVE") != std::string::npos);
			resolve_stack(m);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("PASS to survive") != std::string::npos);
			const std::vector<int> no_attackers;
			for (int step = 0; step < 64 && !rules::match_over(m) && m.turn_number <= bp.turn_limit; ++step)
			{
				if (rules::needs_attacker_declaration(m) && m.active_player == 0)
				{
					REQUIRE(rules::declare_attackers(m, catalog, 0, no_attackers));
					continue;
				}
				REQUIRE(rules::pass_priority(m, catalog, m.priority_player));
			}
			CHECK(m.turn_number > bp.turn_limit);
			CHECK(m.players[0].life > 0);
			CHECK_FALSE(m.winner.has_value());
		}

		// 3. equipment_auras: Aura -> Equip hints and lethal attack within turn_limit (1).
		{
			game::AcademyLessonPreset bp;
			rules::MatchState m = game::create_academy_lesson_match(pack, game::AcademyLessonId::equipment_auras, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("Cast your Aura") != std::string::npos);
			const int creature_id = find_owned_creature(m);
			REQUIRE(creature_id != 0);
			std::size_t aura_idx = 0u;
			bool found_aura = false;
			for (std::size_t idx = 0u; idx < m.players[0].hand.size(); ++idx)
			{
				const rules::CardDef* cd = catalog.find(m.players[0].hand[idx]);
				if (cd != nullptr && cd->is_aura)
				{
					aura_idx = idx;
					found_aura = true;
					break;
				}
			}
			REQUIRE(found_aura);
			rules::CastOptions aura_opts;
			aura_opts.target = rules::Target{ rules::TargetKind::permanent, creature_id };
			REQUIRE(rules::cast_spell(m, catalog, 0, aura_idx, aura_opts));
			resolve_stack(m);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("Equip your creature") != std::string::npos);
			int equip_id = 0;
			for (const rules::Permanent& perm : m.battlefield)
			{
				const rules::CardDef* cd = catalog.find(perm.card_id);
				if (perm.controller == 0 && cd != nullptr && cd->is_equipment)
				{
					equip_id = perm.instance_id;
					break;
				}
			}
			REQUIRE(equip_id != 0);
			REQUIRE(rules::activate_equip(m, catalog, 0, equip_id, creature_id));
			resolve_stack(m);
			swing_all_this_turn(m);
			CHECK(rules::match_over(m));
			CHECK(m.winner == 0);
			CHECK(m.turn_number <= bp.turn_limit);
		}

		// 4. modal_cycling: modal mode 0 -> cycle hint -> cycle -> lethal attack within turn_limit (2).
		{
			game::AcademyLessonPreset bp;
			rules::MatchState m = game::create_academy_lesson_match(pack, game::AcademyLessonId::modal_cycling, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("modal spell") != std::string::npos);
			const int creature_id = find_owned_creature(m);
			REQUIRE(creature_id != 0);
			std::size_t modal_idx = 0u;
			bool found_modal = false;
			for (std::size_t idx = 0u; idx < m.players[0].hand.size(); ++idx)
			{
				const rules::CardDef* cd = catalog.find(m.players[0].hand[idx]);
				if (cd != nullptr && cd->modal_options.size() >= 2u)
				{
					modal_idx = idx;
					found_modal = true;
					break;
				}
			}
			REQUIRE(found_modal);
			rules::CastOptions modal_opts;
			modal_opts.chosen_mode = 0;
			modal_opts.target = rules::Target{ rules::TargetKind::permanent, creature_id };
			REQUIRE(rules::cast_spell(m, catalog, 0, modal_idx, modal_opts));
			resolve_stack(m);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("Cycle card") != std::string::npos);
			std::size_t cycle_idx = 0u;
			bool found_cycle = false;
			for (std::size_t idx = 0u; idx < m.players[0].hand.size(); ++idx)
			{
				const rules::CardDef* cd = catalog.find(m.players[0].hand[idx]);
				if (cd != nullptr && cd->cycling_cost.has_value() && rules::can_cycle_card(m, catalog, 0, idx))
				{
					cycle_idx = idx;
					found_cycle = true;
					break;
				}
			}
			REQUIRE(found_cycle);
			REQUIRE(rules::cycle_card(m, catalog, 0, cycle_idx));
			swing_all_this_turn(m);
			CHECK(rules::match_over(m));
			CHECK(m.winner == 0);
			CHECK(m.turn_number <= bp.turn_limit);
		}

		// 5. graveyard_flashback: Flashback hint -> cast from graveyard -> lethal attack within turn_limit (1).
		{
			game::AcademyLessonPreset bp;
			rules::MatchState m = game::create_academy_lesson_match(pack, game::AcademyLessonId::graveyard_flashback, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("Flashback") != std::string::npos);
			REQUIRE_FALSE(m.players[0].graveyard.empty());
			rules::CastOptions fb_opts;
			fb_opts.target = rules::Target{ rules::TargetKind::player, 1 };
			REQUIRE(rules::cast_flashback(m, catalog, 0, 0, fb_opts));
			resolve_stack(m);
			swing_all_this_turn(m);
			CHECK(rules::match_over(m));
			CHECK(m.winner == 0);
			CHECK(m.turn_number <= bp.turn_limit);
		}

		// 6. sagas_triggers: Cast Saga hint -> Advance turn hint -> win within turn_limit (3).
		{
			game::AcademyLessonPreset bp;
			rules::MatchState m = game::create_academy_lesson_match(pack, game::AcademyLessonId::sagas_triggers, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("Cast Saga") != std::string::npos);
			std::size_t saga_idx = 0u;
			bool found_saga = false;
			for (std::size_t idx = 0u; idx < m.players[0].hand.size(); ++idx)
			{
				const rules::CardDef* cd = catalog.find(m.players[0].hand[idx]);
				if (cd != nullptr && rules::is_saga(*cd))
				{
					saga_idx = idx;
					found_saga = true;
					break;
				}
			}
			REQUIRE(found_saga);
			REQUIRE(rules::cast_spell(m, catalog, 0, saga_idx));
			resolve_stack(m);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false).find("Advance turn") != std::string::npos);
			for (int turn_idx = 0; turn_idx < bp.turn_limit && !rules::match_over(m); ++turn_idx)
			{
				swing_all_this_turn(m);
				for (int step = 0; step < 64 && !rules::match_over(m) && m.active_player != 0; ++step)
				{
					REQUIRE(rules::pass_priority(m, catalog, m.priority_player));
				}
				if (!rules::match_over(m) && !m.stack.empty())
				{
					resolve_stack(m);
				}
			}
			CHECK(rules::match_over(m));
			CHECK(m.winner == 0);
			CHECK(m.turn_number <= bp.turn_limit);
		}
	}

	SUBCASE("minimal synthetic pack triggers graceful fallbacks without throwing")
	{
		world::PackData mini;
		mini.id = "mini_test";
		mini.display_name = "Mini";

		rules::CardDef land;
		land.id = "mini_plains";
		land.name = "Plain";
		land.type = rules::CardType::land;
		land.produces_colors = { rules::ManaColor::white };
		mini.cards.push_back(land);

		rules::CardDef creature;
		creature.id = "mini_knight";
		creature.name = "Knight";
		creature.type = rules::CardType::creature;
		creature.color = rules::ManaColor::white;
		creature.cost.colored[rules::color_index(rules::ManaColor::white)] = 1;
		creature.power = 2;
		creature.toughness = 2;
		mini.cards.push_back(creature);

		const rules::CardCatalog mini_catalog(mini.cards);
		const auto presets = game::build_all_academy_lessons(mini);
		REQUIRE(presets.size() == 6u);
		for (const game::AcademyLessonPreset& p : presets)
		{
			if (p.id != game::AcademyLessonId::basics_combat)
			{
				CHECK(p.used_fallback);
				CHECK_FALSE(p.fallback_note.empty());
			}
			game::AcademyLessonPreset built;
			rules::MatchState match = game::create_academy_lesson_match(mini, p.id, built);
			CHECK_FALSE(rules::match_over(match));
			if (p.goal == rules::PuzzleGoal::survive)
			{
				const std::vector<int> no_attackers;
				for (int step = 0; step < 64 && !rules::match_over(match) && match.turn_number <= built.turn_limit; ++step)
				{
					if (rules::needs_attacker_declaration(match) && match.active_player == 0)
					{
						REQUIRE(rules::declare_attackers(match, mini_catalog, 0, no_attackers));
						continue;
					}
					REQUIRE(rules::pass_priority(match, mini_catalog, match.priority_player));
				}
				CHECK(match.turn_number > built.turn_limit);
				CHECK(match.players[0].life > 0);
			}
			else
			{
				for (int step = 0; step < 64 && !rules::match_over(match) && match.turn_number <= built.turn_limit; ++step)
				{
					if (rules::needs_attacker_declaration(match) && match.active_player == 0)
					{
						std::vector<int> atk;
						for (const rules::Permanent& perm : match.battlefield)
						{
							if (perm.controller == 0 && rules::can_attack(match, perm, mini_catalog))
							{
								atk.push_back(perm.instance_id);
							}
						}
						REQUIRE(rules::declare_attackers(match, mini_catalog, 0, atk));
						continue;
					}
					REQUIRE(rules::pass_priority(match, mini_catalog, match.priority_player));
				}
				CHECK(rules::match_over(match));
				CHECK(match.winner == 0);
				CHECK(match.turn_number <= built.turn_limit);
			}
		}
	}
}

TEST_CASE("Hub visitors, secret challengers, ambient lines, and authored ClubProps place safely")
{
	const world::PackData demo = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);

	SUBCASE("build_hub_room places Club Scout and Card Trader on reachable non-overlapping tiles")
	{
		world::CampaignSave save = world::make_new_game_save(demo, demo.starter_deck_ids.front());
		const game::ClubRoom hub = game::build_hub_room(demo, save);

		CHECK(hub.stations.size() == 9u);
		REQUIRE(hub.visitors.size() == 2u);

		std::set<world::HubVisitorKind> kinds;
		std::set<std::pair<int, int>> occupied;
		for (const game::RoomStation& st : hub.stations)
		{
			occupied.insert({ st.pos.x, st.pos.y });
		}
		occupied.insert({ hub.spawn.x, hub.spawn.y });
		occupied.insert({ hub.door_bottom.x, hub.door_bottom.y });
		occupied.insert({ hub.door_left.x, hub.door_left.y });
		occupied.insert({ hub.door_right.x, hub.door_right.y });

		for (const game::RoomVisitorPlacement& v : hub.visitors)
		{
			kinds.insert(v.kind);
			CHECK(game::in_room_bounds(v.pos));
			CHECK(occupied.insert({ v.pos.x, v.pos.y }).second);
			CHECK_FALSE(game::is_walkable(hub, v.pos));
			CHECK(game::visitor_at(hub, v.pos) == &v);

			const auto adj = game::find_adjacent_walkable(hub, v.pos, hub.spawn);
			REQUIRE(adj.has_value());
			if (*adj != hub.spawn)
			{
				const auto path = game::find_path(hub, hub.spawn, *adj);
				CHECK_FALSE(path.empty());
			}
			if (v.kind == world::HubVisitorKind::card_trader)
			{
				CHECK(v.trader_offer.has_value());
			}
		}
		CHECK(kinds.count(world::HubVisitorKind::club_scout) == 1u);
		CHECK(kinds.count(world::HubVisitorKind::card_trader) == 1u);

		// Club Scout pulses alert once champion is defeated and Master League is not yet entered.
		save.champion_defeated = true;
		save.master_league_tier = 0;
		const game::ClubRoom hub_post_champ = game::build_hub_room(demo, save);
		bool scout_pulsing = false;
		for (const game::RoomVisitorPlacement& v : hub_post_champ.visitors)
		{
			if (v.kind == world::HubVisitorKind::club_scout)
			{
				scout_pulsing = v.pulse_alert;
			}
		}
		CHECK(scout_pulsing);
	}

	SUBCASE("secret challengers stay hidden until unlocked, preserve dais, honor secret_slot, and map ClubProps")
	{
		world::PackData pack = demo;
		REQUIRE(pack.clubs.size() >= 2u);
		world::ClubDef& club = pack.clubs[0];

		const std::string visible_boss_id = [&]()
		{
			for (const world::NpcDef& n : club.npcs)
			{
				if (n.role == world::NpcRole::leader || n.role == world::NpcRole::champion)
				{
					return n.id;
				}
			}
			return std::string{};
		}();
		REQUIRE_FALSE(visible_boss_id.empty());

		world::NpcDef secret;
		secret.id = "test_secret_duelist";
		secret.name = "Hidden Challenger";
		secret.title = "Secret";
		secret.deck_id = pack.starter_deck_ids.front();
		secret.role = world::NpcRole::champion; // must not displace visible boss on dais
		secret.ambient_lines = { "Echo one.", "Echo two." };
		world::NpcUnlockCondition cond;
		cond.min_badges = 2;
		cond.hidden_until_unlocked = true;
		secret.unlock_condition = cond;
		secret.secret_slot = world::RoomNpcSlotDef{ 6, 2, world::FacingDirection::left };
		club.npcs.push_back(secret);

		world::ClubProp authored_prop;
		authored_prop.id = "test_chalk";
		authored_prop.kind = world::ClubPropKind::chalkboard;
		authored_prop.x = 6;
		authored_prop.y = 1;
		authored_prop.label = "Match Notes";
		authored_prop.tip_line = "Watch mana.";
		authored_prop.solid = false;
		club.props.push_back(authored_prop);

		world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());

		// Locked: secret NPC is hidden and dais holds the visible club boss.
		const game::ClubRoom locked_room = game::build_club_room(pack, save, 0);
		bool saw_secret = false;
		bool dais_is_visible_boss = false;
		for (const game::RoomNpcPlacement& p : locked_room.npcs)
		{
			if (!p.is_rival && club.npcs[p.npc_index].id == secret.id)
			{
				saw_secret = true;
			}
			if (p.pos == game::GridPos{ 4, 2 } && !p.is_rival && club.npcs[p.npc_index].id == visible_boss_id)
			{
				dais_is_visible_boss = true;
			}
		}
		CHECK_FALSE(saw_secret);
		CHECK(dais_is_visible_boss);

		// Authored ClubProp is placed and mapped cleanly.
		CHECK(game::map_club_prop_kind(world::ClubPropKind::bookshelf) == game::RoomPropKind::bookshelf);
		CHECK(game::map_club_prop_kind(world::ClubPropKind::chalkboard) == game::RoomPropKind::rule_board);
		CHECK(game::map_club_prop_kind(world::ClubPropKind::banner) == game::RoomPropKind::banner);
		CHECK(game::map_club_prop_kind(world::ClubPropKind::sign) == game::RoomPropKind::signpost);
		bool found_authored_prop = false;
		for (const game::RoomProp& prop : locked_room.props)
		{
			if (prop.id == "test_chalk")
			{
				found_authored_prop = true;
				CHECK(prop.kind == game::RoomPropKind::rule_board);
				CHECK_FALSE(prop.blocks_movement);
				CHECK(prop.pos == game::GridPos{ 6, 1 });
			}
		}
		CHECK(found_authored_prop);

		// Unlocked: secret champion requires both condition badges AND prior club NPCs defeated.
		save.earned_badge_club_ids.push_back(pack.clubs[0].id);
		save.earned_badge_club_ids.push_back(pack.clubs[1].id);
		for (const world::NpcDef& n : club.npcs)
		{
			if (n.id != secret.id)
			{
				save.defeated_npc_ids.push_back(n.id);
			}
		}
		const game::ClubRoom unlocked_room = game::build_club_room(pack, save, 0);
		const game::RoomNpcPlacement* placed_secret = nullptr;
		for (const game::RoomNpcPlacement& p : unlocked_room.npcs)
		{
			if (!p.is_rival && club.npcs[p.npc_index].id == secret.id)
			{
				placed_secret = &p;
				break;
			}
		}
		REQUIRE(placed_secret != nullptr);
		CHECK(placed_secret->is_secret);
		CHECK(placed_secret->pulse_alert);
		CHECK(placed_secret->pos == game::GridPos{ 6, 2 });
		CHECK(placed_secret->facing == game::FacingDir::left);
		CHECK_FALSE(placed_secret->ambient_line.empty());
		const auto adj = game::find_adjacent_walkable(unlocked_room, placed_secret->pos, unlocked_room.spawn);
		REQUIRE(adj.has_value());

		// Defeated secret challenger clears pulse_alert.
		save.defeated_npc_ids.push_back(secret.id);
		const game::ClubRoom defeated_room = game::build_club_room(pack, save, 0);
		for (const game::RoomNpcPlacement& p : defeated_room.npcs)
		{
			if (!p.is_rival && club.npcs[p.npc_index].id == secret.id)
			{
				CHECK_FALSE(p.pulse_alert);
			}
		}

		// Blocked/out-of-bounds secret_slot falls back safely to a reachable tile.
		club.npcs.back().secret_slot = world::RoomNpcSlotDef{ 0, 0, world::FacingDirection::down };
		const game::ClubRoom fallback_room = game::build_club_room(pack, save, 0);
		const game::RoomNpcPlacement* fallback_secret = nullptr;
		for (const game::RoomNpcPlacement& p : fallback_room.npcs)
		{
			if (!p.is_rival && club.npcs[p.npc_index].id == secret.id)
			{
				fallback_secret = &p;
				break;
			}
		}
		REQUIRE(fallback_secret != nullptr);
		CHECK(fallback_secret->pos != game::GridPos{ 0, 0 });
		CHECK(game::find_adjacent_walkable(fallback_room, fallback_secret->pos, fallback_room.spawn).has_value());
	}
}

TEST_CASE("SandboxConfig creation invariants and Spectator HUD setup helpers")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const rules::CardCatalog catalog(pack.cards);
	const world::DeckDef* starter = world::find_deck(pack, pack.starter_deck_ids.front());
	REQUIRE(starter != nullptr);

	std::vector<std::string> deck;
	for (const world::DeckEntry& entry : starter->entries)
	{
		for (int i = 0; i < entry.count; ++i)
		{
			deck.push_back(entry.card_id);
		}
	}
	REQUIRE(deck.size() >= 20u);

	SUBCASE("create_sandbox_match honors life, opening hand, starting lands, skip_mulligan, goldfish, and determinism")
	{
		rules::SandboxConfig cfg;
		cfg.deck_0 = deck;
		cfg.deck_1 = deck;
		cfg.seed = 424242;
		cfg.starting_life = 30;
		cfg.opening_hand_size = 5;
		cfg.starting_lands_0 = 2;
		cfg.starting_lands_1 = 1;
		cfg.skip_mulligan = true;
		cfg.goldfish_ai = true;
		cfg.starting_player = 1;
		cfg.max_creature_slots = 5;
		cfg.max_support_slots = 4;
		cfg.overrides.sides[0].starting_life = 17;

		const rules::MatchState m1 = rules::create_sandbox_match(cfg, catalog);
		const rules::MatchState m2 = rules::create_sandbox_match(cfg, catalog);

		CHECK(m1.players[0].life == 17); // side override wins over shared starting_life
		CHECK(m1.players[1].life == 30);
		CHECK(m1.players[0].hand.size() == 5u);
		CHECK(m1.players[1].hand.size() == 5u);
		CHECK(m1.phase == rules::Phase::main_1);
		CHECK(m1.config.goldfish_mode);
		CHECK(m1.starting_player == 1);
		CHECK(m1.config.max_creature_slots == 5);
		CHECK(m1.config.max_support_slots == 4);
		CHECK(m1.players[0].hand == m2.players[0].hand);
		CHECK(m1.players[1].hand == m2.players[1].hand);
		CHECK(m1.rng_state == m2.rng_state);

		int lands0 = 0;
		int lands1 = 0;
		for (const rules::Permanent& perm : m1.battlefield)
		{
			const rules::CardDef* def = catalog.find(perm.card_id);
			if (def != nullptr && def->type == rules::CardType::land)
			{
				if (perm.controller == 0) ++lands0;
				else if (perm.controller == 1) ++lands1;
			}
		}
		CHECK(lands0 == 2);
		CHECK(lands1 == 1);

		cfg.skip_mulligan = false;
		const rules::MatchState mull = rules::create_sandbox_match(cfg, catalog);
		CHECK(mull.phase == rules::Phase::mulligan);
	}

	SUBCASE("create_sandbox_match rejects out-of-range parameters loudly")
	{
		rules::SandboxConfig base;
		base.deck_0 = deck;
		base.deck_1 = deck;

		auto bad = base; bad.starting_player = 2;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::out_of_range);
		bad = base; bad.max_creature_slots = 0;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base; bad.max_support_slots = 0;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base; bad.starting_life = 0;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base; bad.opening_hand_size = -1;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base; bad.opening_hand_size = 8;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base; bad.starting_lands_0 = -1;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base; bad.starting_lands_1 = -1;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
	}

	SUBCASE("Spectator HUD models and Survive banner emit distinct geometry across flag toggles")
	{
		// Pure helper checks run on all backends (not skipped on non-null renderers).
		const game::DuelLayoutRects layout = game::compute_duel_layout_rects(game::logical_height);
		CHECK(game::duel_puzzle_undo_rect(layout, true).width > 0.0f);
		CHECK(game::duel_player_avatar_rect(layout).width > 0.0f);

		labrador::RenderResources resources;
		labrador::Renderer renderer;
		labrador::FontHandle mono_font;
		labrador::FontHandle small_font;
		if (!try_init_null_renderer(renderer, resources, mono_font, small_font))
		{
			MESSAGE("[SKIP-NON-NULL] Skipping null-renderer spectator HUD check on non-null backend");
			return;
		}
		const game::PaletteColours pal;

		auto render_top = [&](const game::DuelHudTopBarModel& m)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_top_bar(list, resources, mono_font, small_font, nullptr, layout, pal, m);
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};
		auto render_center = [&](const game::DuelHudCenterBarModel& m)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_center_bar(list, resources, mono_font, small_font, layout, pal, m);
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};
		auto render_plr = [&](const game::DuelHudPlayerBarModel& m)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_player_bar(list, resources, mono_font, small_font, layout, pal, m);
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};
		auto render_banner = [&](const game::DuelHudBannerModel& m)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_banner_strip(list, resources, small_font, layout, pal, m);
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};
		auto render_bottom = [&](const game::DuelHudBottomBarModel& m)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_bottom_bar(list, resources, mono_font, small_font, layout, pal, m);
			renderer.submit();
			const labrador::RenderFrameStats stats = renderer.frame_stats();
			renderer.end_frame();
			return stats;
		};

		// Top bar: opponent_emblem_count and modifier_short_tag add badge/text quads.
		game::DuelHudTopBarModel top;
		top.opponent_name = "AI Seat 1";
		top.spectator_mode = true;
		const auto top_plain = render_top(top);
		top.opponent_emblem_count = 2;
		const auto top_emb = render_top(top);
		CHECK(top_emb.sprite_quads > top_plain.sprite_quads);
		top.modifier_short_tag = "2 MODS";
		const auto top_mod = render_top(top);
		CHECK(top_mod.sprite_quads > top_emb.sprite_quads);

		// Center bar: spectator_mode switches owner label "YOU"/"OPP" (3 chars) to "S0"/"S1" (2 chars).
		game::DuelHudCenterBarModel center;
		center.turn_number = 2;
		center.player_active = true;
		center.phase = rules::Phase::main_1;
		center.status_line = "AI";
		center.spectator_mode = false;
		const auto center_normal = render_center(center);
		center.spectator_mode = true;
		const auto center_spec = render_center(center);
		CHECK(center_spec.sprite_quads < center_normal.sprite_quads);

		// Player bar: draw_portrait_box renders 2-char initials ("YO"/"S0"), so default
		// fallback quad counts match; verify the exact "YOU" vs "S0" string via draw_avatar_chip.
		// player_emblem_count adds emblem badge quads.
		game::DuelHudPlayerBarModel plr;
		plr.equipped_avatar_id = "default_avatar";
		plr.player_name = "";
		plr.spectator_mode = false;
		const auto plr_normal = render_plr(plr);
		plr.spectator_mode = true;
		const auto plr_spec = render_plr(plr);
		CHECK(plr_normal.sprite_quads > 0u);
		CHECK(plr_spec.sprite_quads == plr_normal.sprite_quads);
		plr.player_emblem_count = 1;
		const auto plr_emb = render_plr(plr);
		CHECK(plr_emb.sprite_quads > plr_spec.sprite_quads);

		struct AvatarFallbackCapture
		{
			mutable std::string last_fallback;
		};
		AvatarFallbackCapture fallback_cap;
		plr.player_emblem_count = 0;
		plr.avatar_chip_ctx = &fallback_cap;
		plr.draw_avatar_chip = [](
			labrador::DrawList&,
			const labrador::RenderResources&,
			labrador::FontHandle,
			const game::PackAssets*,
			std::string_view,
			std::string_view fallback_name,
			const labrador::RectangleF&,
			const game::PaletteColours&,
			const void* ctx)
		{
			static_cast<const AvatarFallbackCapture*>(ctx)->last_fallback =
				std::string(fallback_name);
		};
		plr.spectator_mode = false;
		(void)render_plr(plr);
		CHECK(fallback_cap.last_fallback == "YOU");
		plr.spectator_mode = true;
		(void)render_plr(plr);
		CHECK(fallback_cap.last_fallback == "S0");

		// Banner strip: Survive ("SURVIVE 1", 9 chars) vs Lethal ("WIN IN 1", 8 chars).
		game::DuelHudBannerModel banner;
		banner.puzzle_mode = true;
		banner.puzzle_turns_left = 1;
		banner.puzzle_difficulty_label = "MED";
		banner.puzzle_is_survive = false;
		const auto banner_lethal = render_banner(banner);
		banner.puzzle_is_survive = true;
		const auto banner_survive = render_banner(banner);
		CHECK(banner_survive.sprite_quads > banner_lethal.sprite_quads);

		// Bottom bar labels aligned with DuelState's real spectator wiring:
		// left = PAUSE/PLAY, mid = STEP, ctrl = 1x/2x/4x, primary = PEEK HANDS/HIDE HANDS.
		game::DuelHudBottomBarModel bot;
		bot.left_visible = true;
		bot.left_label = "PAUSE";
		bot.mid_visible = true;
		bot.mid_label = "STEP";
		bot.ctrl_label = "2x";
		bot.primary_label = "PEEK HANDS";
		bot.primary_small_font = true;
		const auto bot_peek = render_bottom(bot);
		bot.left_label = "PLAY";
		bot.primary_label = "HIDE HANDS";
		const auto bot_hide = render_bottom(bot);
		CHECK(bot_peek.sprite_quads > bot_hide.sprite_quads);
	}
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
	} guard{ temp_dir };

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
		CHECK(read_file(empty_dir / "manaclub.log.1").find("keep_existing_backup") != std::string::npos);
	}

	SUBCASE("record_fatal_error honors explicit pack_id, active-pack fallback, and <unknown> fallback")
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

	SUBCASE("line sanitization truncates >4096 bytes and scrubs NUL, CRLF, controls, and home paths")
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
			MESSAGE("[SKIP-ENV] Directory symlink creation unavailable on this host: ", sym_ec.message());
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
		snap.lines = { "[DIAG] sample_one", "[FATAL] sample_two" };

		const std::string report = game::format_diagnostics_report(snap);
		CHECK(report.find("demo") != std::string::npos);
		CHECK(report.find("Windows") != std::string::npos);
		CHECK(report.find("v9") != std::string::npos);
		CHECK(report.find("v4") != std::string::npos);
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
			out.insert(
				out.end(),
				data.begin() + static_cast<std::ptrdiff_t>(offset),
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

	void append_png_chunk(
		std::vector<std::uint8_t>& out,
		const char type[4],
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

	std::vector<std::uint8_t> make_rgba_png(
		std::uint32_t width,
		std::uint32_t height,
		const std::vector<std::uint8_t>& rgba_pixels)
	{
		std::vector<std::uint8_t> png = { 137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u };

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
			scanlines.insert(
				scanlines.end(),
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

	std::vector<std::uint8_t> build_zip_archive(
		const std::vector<ZipTestEntry>& entries,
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
			const std::vector<std::uint8_t> payload = e.raw_payload_override.has_value()
				? *e.raw_payload_override
				: ((e.method == 8u) ? deflate_fixed_huffman(e.data) : e.data);
			const std::uint32_t crc = e.crc_override.has_value()
				? *e.crc_override
				: (e.data.empty() ? 0u : test_crc32(e.data));

			WrittenMeta meta;
			meta.local_offset = e.local_offset_override.value_or(static_cast<std::uint32_t>(zip.size()));
			meta.crc = crc;
			meta.comp_size = e.comp_size_override.value_or(static_cast<std::uint32_t>(payload.size()));
			meta.uncomp_size = e.uncomp_size_override.value_or(static_cast<std::uint32_t>(e.data.size()));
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
			append_u16_le(zip, 0u); // comment len
			append_u16_le(zip, e.disk_start_override.value_or(0u)); // disk start
			append_u16_le(zip, 0u); // internal attr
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
		const std::uint16_t entry_count = opts.total_entries_override.value_or(
			static_cast<std::uint16_t>(entries.size()));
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
		std::vector<std::uint8_t> png = { 137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u };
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

	std::vector<ZipTestEntry> make_minimal_pack_entries(
		const std::string& pack_id,
		const std::string& display_name,
		const std::string& prefix = "",
		bool deflate_some = false)
	{
		const std::string pack_json =
			R"({
  "schema_version": 1,
  "id": ")" + pack_id + R"(",
  "display_name": ")" + display_name + R"(",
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
			ZipTestEntry{ prefix + "pack.json", to_bytes(pack_json), alt_method },
			ZipTestEntry{ prefix + "palette.json", to_bytes(palette_json), 0u },
			ZipTestEntry{ prefix + "cards.json", to_bytes(cards_json), alt_method },
			ZipTestEntry{ prefix + "decks.json", to_bytes(decks_json), 0u },
			ZipTestEntry{ prefix + "clubs.json", to_bytes(clubs_json), alt_method },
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
			if (name.rfind(".staging_", 0u) == 0u ||
				name.rfind(".old_", 0u) == 0u ||
				name.rfind(".incoming_", 0u) == 0u)
			{
				return true;
			}
		}
		return false;
	}

	struct TempDirGuard
	{
		std::filesystem::path dir;
		explicit TempDirGuard(const std::string& label)
			: dir(std::filesystem::temp_directory_path() / label)
		{
			std::error_code ec;
			std::filesystem::remove_all(this->dir, ec);
			std::filesystem::create_directories(this->dir, ec);
		}
		~TempDirGuard()
		{
			std::error_code ec;
			std::filesystem::remove_all(this->dir, ec);
		}
	};
}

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
			20u, 24u, 36u, 255u,
			242u, 193u, 78u, 255u,
			242u, 193u, 78u, 255u,
			20u, 24u, 36u, 255u,
		};
		entries.push_back(ZipTestEntry{
			"art/tiny.png", make_rgba_png(2u, 2u, two_color_rgba), 8u });

		const std::vector<std::uint8_t> archive = build_zip_archive(entries);
		const game::ZipImportResult res =
			game::import_pack_zip_bytes(archive, packs_root_utf8);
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
		entries.push_back(ZipTestEntry{
			"my_wrapper/", {}, 0u, 0u, 0x0314u, (0x4000u << 16u) });
		const std::vector<ZipTestEntry> pack_entries =
			make_minimal_pack_entries("zip_wrap_pack", "Zip Wrap Pack", "my_wrapper/", true);
		entries.insert(entries.end(), pack_entries.begin(), pack_entries.end());

		const std::filesystem::path zip_path = tmp.dir / "wrapped.zip";
		{
			const std::vector<std::uint8_t> archive = build_zip_archive(entries);
			std::ofstream out(zip_path, std::ios::binary | std::ios::trunc);
			out.write(
				reinterpret_cast<const char*>(archive.data()),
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

TEST_CASE("zip_import rejects path traversal, disallowed extensions, >256-color PNGs, bad manifests, and demo collisions")
{
	TempDirGuard tmp("manaclub_zip_reject_test");
	const std::filesystem::path packs_root = tmp.dir / "packs";
	std::error_code ec;
	std::filesystem::create_directories(packs_root, ec);
	const std::string packs_root_utf8 = labrador::path_to_utf8(packs_root);

	SUBCASE("path traversal entries rejected with zero files written")
	{
		for (const std::string bad_path : { "../evil.json", "/abs.json", "a\\..\\b.json" })
		{
			std::vector<ZipTestEntry> entries =
				make_minimal_pack_entries("trav_pack", "Trav Pack");
			entries.push_back(ZipTestEntry{ bad_path, to_bytes("{}"), 0u });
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
		for (const std::string bad_name : { "payload.exe", "script.js", "page.html", "readme.txt" })
		{
			std::vector<ZipTestEntry> entries =
				make_minimal_pack_entries("ext_pack", "Ext Pack");
			entries.push_back(ZipTestEntry{ bad_name, to_bytes("data"), 0u });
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
		entries.push_back(ZipTestEntry{
			"art/too_many_colors.png", make_rgba_png(dim, dim, rgba), 0u });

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
			build_zip_archive(builtin_entries), packs_root_utf8, { "custom_builtin" });
		CHECK_FALSE(res_builtin.ok);
		CHECK(res_builtin.error.find("custom_builtin") != std::string::npos);
		CHECK_FALSE(has_dot_temp_dirs(packs_root));
	}

	SUBCASE("archive security guards reject bad CRC, symlinks, encryption, unsupported method, and manifest count")
	{
		// CRC-32 mismatch
		auto bad_crc = make_minimal_pack_entries("crc_pack", "CRC Pack");
		bad_crc[0].crc_override = 0xDEADBEEFu;
		const auto res_crc = game::import_pack_zip_bytes(build_zip_archive(bad_crc), packs_root_utf8);
		CHECK_FALSE(res_crc.ok);
		CHECK(res_crc.error.find("CRC-32") != std::string::npos);

		// Symlink entry (Unix S_IFLNK)
		auto sym_entries = make_minimal_pack_entries("sym_pack", "Sym Pack");
		sym_entries[0].external_attr = (0xA000u << 16u);
		const auto res_sym = game::import_pack_zip_bytes(build_zip_archive(sym_entries), packs_root_utf8);
		CHECK_FALSE(res_sym.ok);
		CHECK(res_sym.error.find("Symlink") != std::string::npos);

		// Encrypted flag
		auto enc_entries = make_minimal_pack_entries("enc_pack", "Enc Pack");
		enc_entries[0].flags = 0x0001u;
		const auto res_enc = game::import_pack_zip_bytes(build_zip_archive(enc_entries), packs_root_utf8);
		CHECK_FALSE(res_enc.ok);
		CHECK(res_enc.error.find("Encrypted") != std::string::npos);

		// Unsupported compression method
		auto method_entries = make_minimal_pack_entries("meth_pack", "Meth Pack");
		method_entries[0].method = 99u;
		const auto res_method = game::import_pack_zip_bytes(build_zip_archive(method_entries), packs_root_utf8);
		CHECK_FALSE(res_method.ok);
		CHECK(res_method.error.find("Unsupported compression") != std::string::npos);

		// Missing pack.json
		const std::vector<ZipTestEntry> missing_manifest = {
			ZipTestEntry{ "palette.json", to_bytes("{}"), 0u },
		};
		const auto res_no_manifest =
			game::import_pack_zip_bytes(build_zip_archive(missing_manifest), packs_root_utf8);
		CHECK_FALSE(res_no_manifest.ok);
		CHECK(res_no_manifest.error.find("missing pack.json") != std::string::npos);

		// Duplicate pack.json
		auto dup_manifest = make_minimal_pack_entries("dup_pack", "Dup Pack");
		dup_manifest.push_back(ZipTestEntry{ "sub/pack.json", dup_manifest[0].data, 0u });
		const auto res_dup =
			game::import_pack_zip_bytes(build_zip_archive(dup_manifest), packs_root_utf8);
		CHECK_FALSE(res_dup.ok);
		CHECK(res_dup.error.find("multiple pack.json") != std::string::npos);

		CHECK_FALSE(has_dot_temp_dirs(packs_root));
	}

	SUBCASE("archive-bomb, ZIP64, multi-disk, cap, header-mismatch, wrapper, duplicate, and PNG guards")
	{
		// Deflated uncomp_size mismatch (both larger and smaller than inflated output).
		auto deflate_mismatch = make_minimal_pack_entries("def_mm", "Deflate MM", "", true);
		deflate_mismatch[0].uncomp_size_override = static_cast<std::uint32_t>(deflate_mismatch[0].data.size() + 1u);
		const auto res_def_mm = game::import_pack_zip_bytes(build_zip_archive(deflate_mismatch), packs_root_utf8);
		CHECK_FALSE(res_def_mm.ok);
		CHECK(res_def_mm.error.find("does not match") != std::string::npos);

		// STORE comp_size != uncomp_size mismatch.
		auto store_mismatch = make_minimal_pack_entries("sto_mm", "Store MM");
		store_mismatch[1].uncomp_size_override = static_cast<std::uint32_t>(store_mismatch[1].data.size() + 2u);
		const auto res_sto_mm = game::import_pack_zip_bytes(build_zip_archive(store_mismatch), packs_root_utf8);
		CHECK_FALSE(res_sto_mm.ok);
		CHECK(res_sto_mm.error.find("mismatched") != std::string::npos);

		// Overlapping local-header/payload intervals.
		auto overlap_entries = make_minimal_pack_entries("ovlp_pack", "Overlap");
		overlap_entries[1].local_offset_override = 0u;
		const auto res_ovlp = game::import_pack_zip_bytes(build_zip_archive(overlap_entries), packs_root_utf8);
		CHECK_FALSE(res_ovlp.ok);
		CHECK(res_ovlp.error.find("overlapping") != std::string::npos);

		// ZIP64 locator immediately preceding EOCD.
		const auto z64_loc = make_minimal_pack_entries("z64_loc", "Z64 Loc");
		ZipArchiveOptions z64_loc_opts;
		z64_loc_opts.prepend_zip64_locator = true;
		const auto res_z64_loc = game::import_pack_zip_bytes(build_zip_archive(z64_loc, z64_loc_opts), packs_root_utf8);
		CHECK_FALSE(res_z64_loc.ok);
		CHECK(res_z64_loc.error.find("ZIP64") != std::string::npos);

		// ZIP64 EOCD sentinel (total_entries == 0xFFFF).
		ZipArchiveOptions z64_sent_opts;
		z64_sent_opts.total_entries_override = 0xFFFFu;
		const auto res_z64_sent = game::import_pack_zip_bytes(build_zip_archive(z64_loc, z64_sent_opts), packs_root_utf8);
		CHECK_FALSE(res_z64_sent.ok);
		CHECK(res_z64_sent.error.find("ZIP64") != std::string::npos);

		// ZIP64 central-directory extra field (header ID 0x0001).
		auto z64_extra = make_minimal_pack_entries("z64_ex", "Z64 Extra");
		z64_extra[0].cd_extra = { 0x01u, 0x00u, 0x00u, 0x00u };
		const auto res_z64_ex = game::import_pack_zip_bytes(build_zip_archive(z64_extra), packs_root_utf8);
		CHECK_FALSE(res_z64_ex.ok);
		CHECK(res_z64_ex.error.find("ZIP64") != std::string::npos);

		// Multi-disk EOCD and entry rejection.
		ZipArchiveOptions md_opts;
		md_opts.disk_num = 1u;
		const auto res_md_eocd = game::import_pack_zip_bytes(build_zip_archive(z64_loc, md_opts), packs_root_utf8);
		CHECK_FALSE(res_md_eocd.ok);
		CHECK(res_md_eocd.error.find("Multi-disk") != std::string::npos);
		auto md_entry = make_minimal_pack_entries("md_ent", "MD Entry");
		md_entry[0].disk_start_override = 1u;
		const auto res_md_ent = game::import_pack_zip_bytes(build_zip_archive(md_entry), packs_root_utf8);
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
			many_entries.push_back(ZipTestEntry{ "f" + std::to_string(idx) + ".json", {}, 0u });
		}
		const auto res_many = game::import_pack_zip_bytes(build_zip_archive(many_entries), packs_root_utf8);
		CHECK_FALSE(res_many.ok);
		CHECK(res_many.error.find("1024") != std::string::npos);

		// Per-entry uncompressed cap (>8 MiB header claim).
		auto big_entry = make_minimal_pack_entries("big_ent", "Big Ent");
		big_entry[0].uncomp_size_override = static_cast<std::uint32_t>(game::max_zip_entry_uncompressed_bytes + 1u);
		const auto res_big_ent = game::import_pack_zip_bytes(build_zip_archive(big_entry), packs_root_utf8);
		CHECK_FALSE(res_big_ent.ok);
		CHECK(res_big_ent.error.find("8 MiB") != std::string::npos);

		// Total uncompressed cap (>32 MiB cumulative header claim: 5 * 7 MiB = 35 MiB).
		auto big_total = make_minimal_pack_entries("big_tot", "Big Tot");
		for (ZipTestEntry& e : big_total)
		{
			e.uncomp_size_override = 7u * 1024u * 1024u;
		}
		const auto res_big_tot = game::import_pack_zip_bytes(build_zip_archive(big_total), packs_root_utf8);
		CHECK_FALSE(res_big_tot.ok);
		CHECK(res_big_tot.error.find("32 MiB") != std::string::npos);

		// Compression ratio bomb guard (>200:1 on >64 KiB declared uncompressed).
		auto ratio_bomb = make_minimal_pack_entries("bomb_pack", "Bomb", "", true);
		ratio_bomb[0].uncomp_size_override = 100u * 1024u;
		ratio_bomb[0].comp_size_override = 10u;
		ratio_bomb[0].raw_payload_override = std::vector<std::uint8_t>(10u, 0u);
		const auto res_ratio = game::import_pack_zip_bytes(build_zip_archive(ratio_bomb), packs_root_utf8);
		CHECK_FALSE(res_ratio.ok);
		CHECK(res_ratio.error.find("compression ratio") != std::string::npos);

		// Local-header encrypted flag & method mismatch.
		auto lh_enc = make_minimal_pack_entries("lh_enc", "LH Enc");
		lh_enc[0].lh_flags_override = 0x0001u;
		const auto res_lh_enc = game::import_pack_zip_bytes(build_zip_archive(lh_enc), packs_root_utf8);
		CHECK_FALSE(res_lh_enc.ok);
		CHECK(res_lh_enc.error.find("Encrypted") != std::string::npos);

		auto lh_meth = make_minimal_pack_entries("lh_meth", "LH Meth");
		lh_meth[0].lh_method_override = 8u;
		const auto res_lh_meth = game::import_pack_zip_bytes(build_zip_archive(lh_meth), packs_root_utf8);
		CHECK_FALSE(res_lh_meth.ok);
		CHECK(res_lh_meth.error.find("method mismatch") != std::string::npos);

		// Case-insensitive duplicate path.
		auto ci_dup = make_minimal_pack_entries("ci_dup", "CI Dup");
		ci_dup.push_back(ZipTestEntry{ "Palette.json", ci_dup[1].data, 0u });
		const auto res_ci_dup = game::import_pack_zip_bytes(build_zip_archive(ci_dup), packs_root_utf8);
		CHECK_FALSE(res_ci_dup.ok);
		CHECK(res_ci_dup.error.find("duplicate") != std::string::npos);

		// Files outside single top-level wrapper directory.
		auto outside_wrap = make_minimal_pack_entries("wrap_mix", "Wrap Mix", "wrap/");
		outside_wrap.push_back(ZipTestEntry{ "stray.json", to_bytes("{}"), 0u });
		const auto res_outside = game::import_pack_zip_bytes(build_zip_archive(outside_wrap), packs_root_utf8);
		CHECK_FALSE(res_outside.ok);
		CHECK(res_outside.error.find("outside wrapper") != std::string::npos);

		// Deeply nested pack.json (>1 directory level).
		auto deep_manifest = make_minimal_pack_entries("deep_pack", "Deep Pack", "a/b/");
		const auto res_deep = game::import_pack_zip_bytes(build_zip_archive(deep_manifest), packs_root_utf8);
		CHECK_FALSE(res_deep.ok);
		CHECK(res_deep.error.find("single top-level") != std::string::npos);

		// PNG rejections: empty, corrupt bytes, 0-dimension, >4096 dim, >4 MP, corrupt IDAT.
		auto add_png_and_import = [&](const std::string& pid, const std::vector<std::uint8_t>& png_bytes)
		{
			auto pe = make_minimal_pack_entries(pid, pid);
			pe.push_back(ZipTestEntry{ "art/bad.png", png_bytes, 0u });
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
			MESSAGE("[SKIP-ENV] Directory symlink creation unavailable on this host: ", sym_ec.message());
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
				const auto res_sym_stage = game::validate_and_commit_staged_pack(
					sym_stage_utf8, packs_root_utf8);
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
			labrador::path_to_utf8(tmp.dir / "does_not_exist.zip"), packs_root_utf8).ok);
		CHECK_FALSE(game::import_pack_zip_file(
			labrador::path_to_utf8(tmp.dir), packs_root_utf8).ok);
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
		const auto res_big_file = game::import_pack_zip_file(
			labrador::path_to_utf8(big_zip), packs_root_utf8);
		CHECK_FALSE(res_big_file.ok);
		CHECK(res_big_file.error.find("exceeds maximum size") != std::string::npos);

		// Negative tests for validate_and_commit_staged_pack().
		CHECK_FALSE(game::validate_and_commit_staged_pack("", packs_root_utf8).ok);
		CHECK_FALSE(game::validate_and_commit_staged_pack(
			labrador::path_to_utf8(packs_root / ".missing_stage"), packs_root_utf8).ok);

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
	v1.push_back(ZipTestEntry{ "old_marker.json", to_bytes("{}"), 0u });
	const game::ZipImportResult res_v1 =
		game::import_pack_zip_bytes(build_zip_archive(v1), packs_root_utf8);
	INFO(res_v1.error);
	REQUIRE(res_v1.ok);
	CHECK(std::filesystem::exists(packs_root / "reimport_pack" / "old_marker.json"));
	CHECK(read_text_file(packs_root / "reimport_pack" / "pack.json").find("Version One") != std::string::npos);

	// Failing re-import must keep v1 intact with zero leftover temp dirs.
	auto bad_v2 = make_minimal_pack_entries("reimport_pack", "Broken Two");
	bad_v2[0].data = to_bytes(R"({"schema_version":1,"id":"reimport_pack","bogus_field":1})");
	const game::ZipImportResult res_bad =
		game::import_pack_zip_bytes(build_zip_archive(bad_v2), packs_root_utf8);
	CHECK_FALSE(res_bad.ok);
	CHECK(std::filesystem::exists(packs_root / "reimport_pack" / "old_marker.json"));
	CHECK(read_text_file(packs_root / "reimport_pack" / "pack.json").find("Version One") != std::string::npos);
	CHECK_FALSE(has_dot_temp_dirs(packs_root));

	// Valid re-import replaces cleanly and leaves zero .staging_* or .old_* dirs.
	const auto v2 = make_minimal_pack_entries("reimport_pack", "Version Two", "", true);
	const game::ZipImportResult res_v2 =
		game::import_pack_zip_bytes(build_zip_archive(v2), packs_root_utf8);
	INFO(res_v2.error);
	REQUIRE(res_v2.ok);
	CHECK(res_v2.pack_id == "reimport_pack");
	CHECK_FALSE(std::filesystem::exists(packs_root / "reimport_pack" / "old_marker.json"));
	CHECK(read_text_file(packs_root / "reimport_pack" / "pack.json").find("Version Two") != std::string::npos);
	CHECK_FALSE(has_dot_temp_dirs(packs_root));

	// Direct validate_and_commit_staged_pack accepts trailing separators.
	const std::filesystem::path staged = packs_root / ".incoming_trailing";
	std::error_code ec;
	std::filesystem::create_directories(staged, ec);
	for (const ZipTestEntry& entry : make_minimal_pack_entries("trailing_pack", "Trailing Pack"))
	{
		std::ofstream out(staged / entry.name, std::ios::binary | std::ios::trunc);
		out.write(
			reinterpret_cast<const char*>(entry.data.data()),
			static_cast<std::streamsize>(entry.data.size()));
	}
	const game::ZipImportResult res_trailing = game::validate_and_commit_staged_pack(
		labrador::path_to_utf8(staged) + "/.",
		packs_root_utf8 + "/./");
	INFO(res_trailing.error);
	REQUIRE(res_trailing.ok);
	CHECK(res_trailing.pack_id == "trailing_pack");
	CHECK_FALSE(std::filesystem::exists(staged));
	CHECK(std::filesystem::exists(packs_root / "trailing_pack" / "pack.json"));
	CHECK_FALSE(has_dot_temp_dirs(packs_root));
}

TEST_CASE("create_tutorial_match and tutorial_hint_for_pack integrate demo tutorial.json and fallbacks")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	REQUIRE(pack.has_tutorial);
	const rules::CardCatalog catalog(pack.cards);

	game::TutorialDuelSetup setup;
	rules::MatchState tut_match = game::create_tutorial_match(pack, setup);
	CHECK(setup.lesson == game::TutorialLesson::basics);
	CHECK(tut_match.phase == rules::Phase::main_1);
	CHECK(tut_match.active_player == 0);
	CHECK(tut_match.priority_player == 0);
	CHECK(tut_match.turn_number == 1);
	CHECK(tut_match.config.max_creature_slots == std::max(1, pack.max_creature_slots));
	CHECK(tut_match.config.max_support_slots == std::max(1, pack.max_support_slots));
	CHECK(tut_match.players[0].life == pack.tutorial.player.life);
	CHECK(tut_match.players[1].life == pack.tutorial.opponent.life);
	CHECK(tut_match.players[0].hand == pack.tutorial.player.hand);

	std::string inv_err;
	CHECK(rules::check_match_invariants(tut_match, catalog, &inv_err));

	std::vector<std::string> p0_board;
	std::vector<std::string> p1_board;
	for (const rules::Permanent& perm : tut_match.battlefield)
	{
		if (perm.controller == 0)
		{
			p0_board.push_back(perm.card_id);
		}
		else if (perm.controller == 1)
		{
			p1_board.push_back(perm.card_id);
		}
	}
	std::vector<std::string> expected_p0_board;
	std::vector<std::string> expected_p1_board;
	for (const world::PuzzlePermanentSetup& ps : pack.tutorial.player.battlefield)
	{
		expected_p0_board.push_back(ps.card_id);
	}
	for (const world::PuzzlePermanentSetup& os : pack.tutorial.opponent.battlefield)
	{
		expected_p1_board.push_back(os.card_id);
	}
	CHECK(p0_board == expected_p0_board);
	CHECK(p1_board == expected_p1_board);

	// Declarative targeting and Main 1 land hints take precedence in turn 1.
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, true, false) ==
		"Tap a glowing target to finish your spell.");
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"Tap a land twice to build your mana.");
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, true) ==
		"Tap PLAY for a land, or CAST a spell.");

	// Play demo_mountain so Main 1 advances to castable-spell hints.
	const auto find_hand_slot = [](const rules::MatchState& state, std::string_view card_id) -> std::size_t
	{
		const auto& hand = state.players[0].hand;
		for (std::size_t idx = 0u; idx < hand.size(); ++idx)
		{
			if (hand[idx] == card_id)
			{
				return idx;
			}
		}
		return hand.size();
	};

	const std::size_t mountain_idx = find_hand_slot(tut_match, "demo_mountain");
	const rules::CardDef* mountain_def = world::find_card(pack, "demo_mountain");
	REQUIRE(mountain_idx < tut_match.players[0].hand.size());
	REQUIRE(mountain_def != nullptr);
	REQUIRE(rules::play_land(tut_match, catalog, 0, mountain_idx, *mountain_def));
	CHECK(rules::check_match_invariants(tut_match, catalog, &inv_err));
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"Tap a glowing card to cast with mana.");
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, true) ==
		"Tap CAST to spend mana and play it.");

	// Cast demo_cinder_bolt onto opponent; caster retains priority until passing (CR 117.3c).
	const std::size_t bolt_idx = find_hand_slot(tut_match, "demo_cinder_bolt");
	REQUIRE(bolt_idx < tut_match.players[0].hand.size());
	REQUIRE(rules::cast_spell(
		tut_match, catalog, 0, bolt_idx, rules::Target{ rules::TargetKind::player, 1 }));
	CHECK(tut_match.stack.size() == 1u);
	CHECK(tut_match.priority_player == 0);
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"Respond with an instant, or tap RESOLVE.");

	// Respond while retaining priority by spending remaining W mana on demo_rally_guard,
	// so no castable instant remains while the stack has 2 spells.
	int ward_guard_id = -1;
	for (const rules::Permanent& perm : tut_match.battlefield)
	{
		if (perm.controller == 0 && perm.card_id == "demo_ward_guard")
		{
			ward_guard_id = perm.instance_id;
			break;
		}
	}
	REQUIRE(ward_guard_id >= 0);
	const std::size_t rally_idx = find_hand_slot(tut_match, "demo_rally_guard");
	REQUIRE(rally_idx < tut_match.players[0].hand.size());
	REQUIRE(rules::cast_spell(
		tut_match, catalog, 0, rally_idx, rules::Target{ rules::TargetKind::permanent, ward_guard_id }));
	CHECK(tut_match.stack.size() == 2u);
	CHECK(tut_match.priority_player == 0);
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"Last spell resolves first. Tap RESOLVE.");

	// Pass priority to opponent so opponent-priority hint is verified before resolving.
	REQUIRE(rules::pass_priority(tut_match, catalog, 0));
	REQUIRE(tut_match.priority_player == 1);
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"Opponent is taking their turn...");

	// Resolve stack and advance to combat_attackers to verify attacker hints.
	int advance_guard = 0;
	while (!rules::match_over(tut_match) &&
		tut_match.phase != rules::Phase::combat_attackers &&
		advance_guard < 32)
	{
		REQUIRE(rules::pass_priority(tut_match, catalog, tut_match.priority_player));
		++advance_guard;
	}
	REQUIRE(tut_match.phase == rules::Phase::combat_attackers);
	CHECK(rules::check_match_invariants(tut_match, catalog, &inv_err));
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"Tap ready units, then hit ATTACK.");

	for (rules::Permanent& perm : tut_match.battlefield)
	{
		if (perm.controller == 0 && perm.card_id == "demo_ward_guard")
		{
			perm.tapped = true;
		}
	}
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"No attackers ready. Tap NO ATK to continue.");

	// Pending choices, opponent priority, unmatched states, and match_over fall back cleanly.
	tut_match.phase = rules::Phase::main_1;
	tut_match.active_player = 0;
	tut_match.priority_player = 0;
	rules::PendingScry scry_prompt;
	scry_prompt.player = 0;
	scry_prompt.cards = { "demo_plains" };
	tut_match.set_pending_choice(scry_prompt);
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"Keep card on top or send under deck");

	tut_match.clear_pending_choice();
	tut_match.priority_player = 1;
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"Opponent is taking their turn...");

	tut_match.priority_player = 0;
	tut_match.phase = rules::Phase::main_2;
	tut_match.players[0].hand.clear();
	tut_match.players[0].mana_pool = {};
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"Tap PASS to move to the next step");

	tut_match.winner = 0;
	CHECK(game::tutorial_hint_for_pack(pack, tut_match, catalog, false, false) ==
		"You won! Tap CONTINUE to return.");

	// Pack without tutorial.json falls back to mulligan practice duel and default hints.
	world::PackData no_tut_pack = pack;
	no_tut_pack.has_tutorial = false;
	no_tut_pack.tutorial = {};
	game::TutorialDuelSetup no_tut_setup;
	const rules::MatchState no_tut_match = game::create_tutorial_match(no_tut_pack, no_tut_setup);
	CHECK(no_tut_setup.lesson == game::TutorialLesson::basics);
	CHECK(no_tut_match.phase == rules::Phase::mulligan);
	CHECK(no_tut_match.players[0].hand.size() == 7u);
	CHECK(no_tut_match.players[1].hand.size() == 7u);
	CHECK(game::tutorial_hint_for_pack(no_tut_pack, no_tut_match, catalog, false, false) ==
		"KEEP to start, or MULL to redraw hand");

	// Lesson 2 ignores Lesson 1 tutorial.json board and starts in mulligan.
	game::TutorialDuelSetup lesson2_setup;
	const rules::MatchState lesson2_match =
		game::create_tutorial_match(pack, game::TutorialLesson::keywords_and_blocking, lesson2_setup);
	CHECK(lesson2_setup.lesson == game::TutorialLesson::keywords_and_blocking);
	CHECK(lesson2_match.phase == rules::Phase::mulligan);
	CHECK(lesson2_match.players[0].hand.size() == 7u);
	CHECK(lesson2_match.players[1].hand.size() == 7u);
}

TEST_CASE("zip_import deterministic adversarial fuzz corpus never throws, leaks temp dirs, or corrupts packs")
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
	for (const std::vector<std::uint8_t>* base_zip : { &valid_store, &valid_deflate })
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
		std::vector<std::uint8_t> mutated =
			((iter & 1u) == 0u) ? valid_store : valid_deflate;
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
				mutated.insert(
					mutated.begin() + static_cast<std::ptrdiff_t>(pos),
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

TEST_CASE("apply_puzzle_turn_limit enforces lethal timeout and survive victory including empty library")
{
	SUBCASE("turn within limit leaves match active")
	{
		rules::MatchState m;
		m.turn_number = 2;
		m.players[0].life = 10;
		m.players[1].life = 10;
		CHECK_FALSE(game::apply_puzzle_turn_limit(m, rules::PuzzleGoal::lethal, 2, 0));
		CHECK_FALSE(rules::match_over(m));
		CHECK_FALSE(game::apply_puzzle_turn_limit(m, rules::PuzzleGoal::survive, 2, 0));
		CHECK_FALSE(rules::match_over(m));
	}

	SUBCASE("already decided match is not overwritten")
	{
		rules::MatchState m;
		m.turn_number = 5;
		m.winner = 0;
		m.players[0].life = 0;
		m.players[1].life = 10;
		CHECK_FALSE(game::apply_puzzle_turn_limit(m, rules::PuzzleGoal::lethal, 2, 0));
		CHECK(m.winner == 0);
	}

	SUBCASE("lethal timeout awards win to opponent")
	{
		rules::MatchState m;
		m.turn_number = 3;
		m.players[0].life = 20;
		m.players[1].life = 1;
		CHECK(game::apply_puzzle_turn_limit(m, rules::PuzzleGoal::lethal, 2, 0));
		CHECK(m.winner == 1);
	}

	SUBCASE("survive timeout awards win to human iff life > 0 (respecting human_seat)")
	{
		rules::MatchState alive;
		alive.turn_number = 3;
		alive.players[0].life = 5;
		alive.players[1].life = 20;
		CHECK(game::apply_puzzle_turn_limit(alive, rules::PuzzleGoal::survive, 2, 0));
		CHECK(alive.winner == 0);

		rules::MatchState dead;
		dead.turn_number = 3;
		dead.players[0].life = 0;
		dead.players[1].life = 20;
		CHECK(game::apply_puzzle_turn_limit(dead, rules::PuzzleGoal::survive, 2, 0));
		CHECK(dead.winner == 1);

		rules::MatchState seat1;
		seat1.turn_number = 3;
		seat1.players[0].life = 20;
		seat1.players[1].life = 1;
		CHECK(game::apply_puzzle_turn_limit(seat1, rules::PuzzleGoal::survive, 2, 1));
		CHECK(seat1.winner == 1);
	}

	SUBCASE("survive puzzle with empty library avoids draw-loss past turn_limit and wins")
	{
		rules::CardCatalog catalog;
		rules::PuzzleSpec spec;
		spec.goal = rules::PuzzleGoal::survive;
		spec.turn_limit = 1;
		spec.starting_phase = rules::Phase::end;
		spec.active_player = 1;
		spec.player.life = 1;
		spec.opponent.life = 20;
		// Empty libraries on both sides: advancing past turn 1 must NOT trigger empty-draw loss.
		rules::MatchState m = rules::create_puzzle_match(spec, catalog);
		for (int step = 0; step < 12 && m.turn_number <= spec.turn_limit && !rules::match_over(m); ++step)
		{
			rules::pass_priority(m, catalog, m.priority_player);
		}
		CHECK_FALSE(rules::match_over(m));
		CHECK(m.turn_number > spec.turn_limit);
		CHECK(game::apply_puzzle_turn_limit(m, spec.goal, spec.turn_limit, 0));
		CHECK(m.winner == 0);
	}
}

TEST_CASE("PointerTracker delivers sub-frame mouse clicks and same-frame up+down transitions")
{
	const labrador::Viewport viewport(0.0f, 0.0f, 288.0f, 512.0f);
	const labrador::Camera camera(0.0f, 0.0f, 1.0f);
	game::set_pointer_unwarp(nullptr, nullptr);

	SUBCASE("down and up between polls emits press then tap_released pinned to press_pos")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(80, 120));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_press = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_press.pressed);
		CHECK(frame_press.held);
		CHECK_FALSE(frame_press.released);
		CHECK_FALSE(frame_press.tap_released);
		CHECK(frame_press.pos.x == doctest::Approx(80.0f));
		CHECK(frame_press.pos.y == doctest::Approx(120.0f));
		CHECK(frame_press.press_pos.x == doctest::Approx(80.0f));
		CHECK(frame_press.press_pos.y == doctest::Approx(120.0f));

		// Post-release cursor motion must not shift or cancel the sub-frame tap.
		mouse.on_move(labrador::Vector2I(250, 480));
		mouse.poll();
		const auto frame_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(frame_rel.pressed);
		CHECK_FALSE(frame_rel.held);
		CHECK(frame_rel.released);
		CHECK(frame_rel.tap_released);
		CHECK_FALSE(frame_rel.drag_released);
		CHECK(frame_rel.pos.x == doctest::Approx(80.0f));
		CHECK(frame_rel.pos.y == doctest::Approx(120.0f));
		CHECK(frame_rel.drag_step.x == doctest::Approx(0.0f));
		CHECK(frame_rel.drag_step.y == doctest::Approx(0.0f));

		mouse.poll();
		const auto frame_idle = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(frame_idle.pressed);
		CHECK_FALSE(frame_idle.held);
		CHECK_FALSE(frame_idle.released);
		CHECK_FALSE(frame_idle.tap_released);
		CHECK(frame_idle.pos.x == doctest::Approx(250.0f));
		CHECK(frame_idle.pos.y == doctest::Approx(480.0f));
	}

	SUBCASE("same-frame up+down while active finishes release then delivers deferred press")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(50, 60));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto first_down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(first_down.pressed);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.on_move(labrador::Vector2I(140, 200));
		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_rel.released);
		CHECK(frame_rel.tap_released);
		CHECK_FALSE(frame_rel.pressed);
		CHECK(frame_rel.pos.x == doctest::Approx(50.0f));
		CHECK(frame_rel.pos.y == doctest::Approx(60.0f));

		mouse.poll();
		const auto frame_next_down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_next_down.pressed);
		CHECK(frame_next_down.held);
		CHECK_FALSE(frame_next_down.released);
		CHECK(frame_next_down.pos.x == doctest::Approx(140.0f));
		CHECK(frame_next_down.pos.y == doctest::Approx(200.0f));
		CHECK(frame_next_down.press_pos.x == doctest::Approx(140.0f));
		CHECK(frame_next_down.press_pos.y == doctest::Approx(200.0f));

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_next_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_next_rel.released);
		CHECK(frame_next_rel.tap_released);
		CHECK(frame_next_rel.pos.x == doctest::Approx(140.0f));
		CHECK(frame_next_rel.pos.y == doctest::Approx(200.0f));
	}

	SUBCASE("same-frame up+down+up while active delivers release, deferred press, and deferred release")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(30, 40));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.on_move(labrador::Vector2I(160, 240));
		mouse.on_button_down(labrador::MouseButton::left);
		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_rel.released);
		CHECK(frame_rel.tap_released);
		CHECK_FALSE(frame_rel.pressed);
		CHECK(frame_rel.pos.x == doctest::Approx(30.0f));
		CHECK(frame_rel.pos.y == doctest::Approx(40.0f));

		mouse.poll();
		const auto frame_sub_press = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_sub_press.pressed);
		CHECK(frame_sub_press.held);
		CHECK_FALSE(frame_sub_press.released);
		CHECK(frame_sub_press.pos.x == doctest::Approx(160.0f));
		CHECK(frame_sub_press.pos.y == doctest::Approx(240.0f));

		mouse.poll();
		const auto frame_sub_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_sub_rel.released);
		CHECK(frame_sub_rel.tap_released);
		CHECK(frame_sub_rel.pos.x == doctest::Approx(160.0f));
		CHECK(frame_sub_rel.pos.y == doctest::Approx(240.0f));

		mouse.poll();
		const auto frame_idle = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(frame_idle.pressed);
		CHECK_FALSE(frame_idle.held);
		CHECK_FALSE(frame_idle.released);
	}

	SUBCASE("deferred press followed immediately by release still completes tap")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(50, 60));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.on_move(labrador::Vector2I(120, 180));
		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_rel.released);
		CHECK(frame_rel.tap_released);

		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto frame_press = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_press.pressed);
		CHECK(frame_press.held);
		CHECK_FALSE(frame_press.released);
		CHECK(frame_press.pos.x == doctest::Approx(120.0f));
		CHECK(frame_press.pos.y == doctest::Approx(180.0f));

		mouse.poll();
		const auto frame_tap = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(frame_tap.released);
		CHECK(frame_tap.tap_released);
		CHECK(frame_tap.pos.x == doctest::Approx(120.0f));
		CHECK(frame_tap.pos.y == doctest::Approx(180.0f));
	}
}

TEST_CASE("PointerSnapshot::drag_step tracks per-frame delta separately from cumulative drag_delta")
{
	const labrador::Viewport viewport(0.0f, 0.0f, 288.0f, 512.0f);
	const labrador::Camera camera(0.0f, 0.0f, 1.0f);
	game::set_pointer_unwarp(nullptr, nullptr);

	SUBCASE("mouse drag keeps drag_step zero while held stationary past threshold")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		mouse.set_focused(true);
		mouse.on_move(labrador::Vector2I(100, 200));
		mouse.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		mouse.on_button_down(labrador::MouseButton::left);
		mouse.poll();
		const auto down = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(down.drag_step.x == doctest::Approx(0.0f));
		CHECK(down.drag_step.y == doctest::Approx(0.0f));

		mouse.on_move(labrador::Vector2I(112, 200));
		mouse.poll();
		const auto d0 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(d0.drag_started);
		CHECK(d0.dragging);
		CHECK(d0.drag_delta.x == doctest::Approx(12.0f));
		CHECK(d0.drag_delta.y == doctest::Approx(0.0f));
		CHECK(d0.drag_step.x == doctest::Approx(12.0f));
		CHECK(d0.drag_step.y == doctest::Approx(0.0f));

		mouse.on_move(labrador::Vector2I(112, 175));
		mouse.poll();
		const auto d1 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK_FALSE(d1.drag_started);
		CHECK(d1.dragging);
		CHECK(d1.drag_delta.x == doctest::Approx(12.0f));
		CHECK(d1.drag_delta.y == doctest::Approx(-25.0f));
		CHECK(d1.drag_step.x == doctest::Approx(0.0f));
		CHECK(d1.drag_step.y == doctest::Approx(-25.0f));

		mouse.poll();
		const auto still = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(still.dragging);
		CHECK(still.drag_delta.x == doctest::Approx(12.0f));
		CHECK(still.drag_delta.y == doctest::Approx(-25.0f));
		CHECK(still.drag_step.x == doctest::Approx(0.0f));
		CHECK(still.drag_step.y == doctest::Approx(0.0f));

		mouse.on_move(labrador::Vector2I(118, 170));
		mouse.on_button_up(labrador::MouseButton::left);
		mouse.poll();
		const auto rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(rel.drag_released);
		CHECK(rel.drag_delta.x == doctest::Approx(18.0f));
		CHECK(rel.drag_delta.y == doctest::Approx(-30.0f));
		CHECK(rel.drag_step.x == doctest::Approx(6.0f));
		CHECK(rel.drag_step.y == doctest::Approx(-5.0f));
	}

	SUBCASE("touch drag reports per-frame drag_step and cumulative drag_delta")
	{
		labrador::Mouse mouse;
		labrador::Touch touch;
		game::PointerTracker tracker;

		touch.set_focused(true);
		touch.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		touch.on_down(7u, labrador::Vector2I(60, 400));
		touch.poll();
		(void)tracker.update(0.016f, mouse, touch, camera, viewport);

		touch.on_move(7u, labrador::Vector2I(60, 388));
		touch.poll();
		const auto t0 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(t0.drag_started);
		CHECK(t0.drag_delta.y == doctest::Approx(-12.0f));
		CHECK(t0.drag_step.y == doctest::Approx(-12.0f));

		touch.poll();
		const auto t_still = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(t_still.dragging);
		CHECK(t_still.drag_delta.y == doctest::Approx(-12.0f));
		CHECK(t_still.drag_step.x == doctest::Approx(0.0f));
		CHECK(t_still.drag_step.y == doctest::Approx(0.0f));

		touch.on_move(7u, labrador::Vector2I(70, 370));
		touch.poll();
		const auto t1 = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(t1.dragging);
		CHECK(t1.drag_delta.x == doctest::Approx(10.0f));
		CHECK(t1.drag_delta.y == doctest::Approx(-30.0f));
		CHECK(t1.drag_step.x == doctest::Approx(10.0f));
		CHECK(t1.drag_step.y == doctest::Approx(-18.0f));

		touch.on_up(7u, labrador::Vector2I(70, 370));
		touch.poll();
		const auto t_rel = tracker.update(0.016f, mouse, touch, camera, viewport);
		CHECK(t_rel.drag_released);
		CHECK(t_rel.drag_delta.x == doctest::Approx(10.0f));
		CHECK(t_rel.drag_delta.y == doctest::Approx(-30.0f));
		CHECK(t_rel.drag_step.x == doctest::Approx(0.0f));
		CHECK(t_rel.drag_step.y == doctest::Approx(0.0f));
	}
}

TEST_CASE("effective_tap_released and effective_tap_pos honor tap_only_mode")
{
	game::PointerSnapshot idle;
	idle.pos = labrador::Vector2F(40.0f, 50.0f);
	idle.press_pos = labrador::Vector2F(10.0f, 20.0f);
	CHECK_FALSE(game::effective_tap_released(idle, false));
	CHECK_FALSE(game::effective_tap_released(idle, true));
	CHECK(game::effective_tap_pos(idle, false).x == doctest::Approx(40.0f));
	CHECK(game::effective_tap_pos(idle, true).x == doctest::Approx(40.0f));

	game::PointerSnapshot clean_tap;
	clean_tap.released = true;
	clean_tap.tap_released = true;
	clean_tap.pos = labrador::Vector2F(22.0f, 33.0f);
	clean_tap.press_pos = labrador::Vector2F(19.0f, 30.0f);
	CHECK(game::effective_tap_released(clean_tap, false));
	CHECK(game::effective_tap_released(clean_tap, true));
	CHECK(game::effective_tap_pos(clean_tap, false).x == doctest::Approx(22.0f));
	CHECK(game::effective_tap_pos(clean_tap, false).y == doctest::Approx(33.0f));
	CHECK(game::effective_tap_pos(clean_tap, true).x == doctest::Approx(22.0f));
	CHECK(game::effective_tap_pos(clean_tap, true).y == doctest::Approx(33.0f));

	game::PointerSnapshot drifted_drag;
	drifted_drag.released = true;
	drifted_drag.drag_released = true;
	drifted_drag.tap_released = false;
	drifted_drag.pos = labrador::Vector2F(90.0f, 140.0f);
	drifted_drag.press_pos = labrador::Vector2F(20.0f, 30.0f);
	CHECK_FALSE(game::effective_tap_released(drifted_drag, false));
	CHECK(game::effective_tap_released(drifted_drag, true));
	CHECK(game::effective_tap_pos(drifted_drag, false).x == doctest::Approx(90.0f));
	CHECK(game::effective_tap_pos(drifted_drag, false).y == doctest::Approx(140.0f));
	CHECK(game::effective_tap_pos(drifted_drag, true).x == doctest::Approx(20.0f));
	CHECK(game::effective_tap_pos(drifted_drag, true).y == doctest::Approx(30.0f));
}

TEST_CASE("demo_prism_coil exposes both Charge and Discharge and targets non-creature permanents")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const rules::CardCatalog catalog(pack.cards);
	const rules::CardDef* coil_def = catalog.find("demo_prism_coil");
	REQUIRE(coil_def != nullptr);
	REQUIRE(coil_def->activated_abilities.size() == 2u);

	rules::MatchState match = make_tf_match();
	match.players[0].library = { "demo_plains", "demo_plains", "demo_plains" };
	match.players[1].library = { "demo_plains", "demo_plains", "demo_plains" };
	const int plains_id = add_tf_perm(match, 0, "demo_plains");
	(void)add_tf_perm(match, 0, "demo_ward_guard");
	const int coil_id = add_tf_perm(match, 0, "demo_prism_coil");
	rules::Permanent* coil = rules::find_permanent(match, coil_id);
	REQUIRE(coil != nullptr);
	coil->charge_counters = 2;

	// Both Charge [0] and Discharge [1] are simultaneously legal at >= 2 charge counters.
	CHECK(rules::can_activate_ability(match, catalog, 0, coil_id, 0u));
	CHECK(rules::can_activate_ability(match, catalog, 0, coil_id, 1u));

	auto contains_perm_target = [](const std::vector<rules::Target>& list, int id) noexcept
	{
		return std::find(
			list.begin(), list.end(), rules::Target{ rules::TargetKind::permanent, id }) != list.end();
	};

	auto resolve_stack = [&](rules::MatchState& state)
	{
		int guard = 0;
		while (!state.stack.empty() && guard < 8)
		{
			REQUIRE(rules::pass_priority(state, catalog, state.priority_player));
			++guard;
		}
		REQUIRE(state.stack.empty());
	};

	// Charge [0] opens support picker with non-creature targeting enabled and targets self or land.
	game::DuelTargetFlow flow;
	const game::TargetFlowResult charge_begin = flow.begin_ability(match, catalog, 0, coil_id, 0u);
	CHECK(charge_begin.status == game::TargetFlowStatus::open_support_picker);
	CHECK(charge_begin.clear_hand_selection);
	CHECK(charge_begin.close_support_modal);
	CHECK(flow.support_target_mode());
	CHECK_FALSE(flow.support_only_target_mode());
	CHECK(flow.land_target_mode());
	CHECK(flow.preferred_support_tab() == 0);

	const std::vector<rules::Target> charge_targets = flow.legal_targets(match, catalog, 0);
	CHECK(contains_perm_target(charge_targets, coil_id));
	CHECK(contains_perm_target(charge_targets, plains_id));

	SUBCASE("Charge targets self and Discharge subsequently deals 3 damage")
	{
		const game::TargetFlowResult charge_commit =
			flow.resolve_target_choice(match, catalog, 0, rules::Target{ rules::TargetKind::permanent, coil_id });
		CHECK(charge_commit.status == game::TargetFlowStatus::committed_ability);
		resolve_stack(match);
		coil = rules::find_permanent(match, coil_id);
		REQUIRE(coil != nullptr);
		CHECK(coil->charge_counters == 3);

		coil->tapped = false;
		const game::TargetFlowResult discharge_begin = flow.begin_ability(match, catalog, 0, coil_id, 1u);
		CHECK(discharge_begin.status == game::TargetFlowStatus::advanced);
		CHECK(discharge_begin.clear_hand_selection);
		CHECK_FALSE(flow.support_target_mode());
		const game::TargetFlowResult discharge_commit =
			flow.resolve_target_choice(match, catalog, 0, rules::Target{ rules::TargetKind::player, 1 });
		CHECK(discharge_commit.status == game::TargetFlowStatus::committed_ability);
		resolve_stack(match);
		coil = rules::find_permanent(match, coil_id);
		REQUIRE(coil != nullptr);
		CHECK(coil->charge_counters == 1);
		CHECK(match.players[1].life == 17);
	}

	SUBCASE("Charge targets non-creature land permanent cleanly")
	{
		const game::TargetFlowResult charge_commit =
			flow.resolve_target_choice(match, catalog, 0, rules::Target{ rules::TargetKind::permanent, plains_id });
		CHECK(charge_commit.status == game::TargetFlowStatus::committed_ability);
		resolve_stack(match);
		const rules::Permanent* plains = rules::find_permanent(match, plains_id);
		REQUIRE(plains != nullptr);
		CHECK(plains->charge_counters == 1);
	}
}

TEST_CASE("demo_prism_relic and equal-yield exclusive producers map per-color and colorless ability indices")
{
	SUBCASE("demo_prism_relic exposes distinct indices for W/U/B/R/G and floats the requested color")
	{
		const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
		const rules::CardCatalog catalog(pack.cards);
		const rules::CardDef* relic_def = catalog.find("demo_prism_relic");
		REQUIRE(relic_def != nullptr);
		REQUIRE(relic_def->activated_abilities.size() == 5u);

		rules::MatchState match = make_tf_match();
		const int relic_id = add_tf_perm(match, 0, "demo_prism_relic");

		const rules::OpenManaSummary open = rules::compute_open_mana(match, catalog, 0);
		REQUIRE(open.producers.size() == 1u);
		const rules::OpenManaProducer& prod = open.producers[0];
		CHECK(open.non_land_mana == 1);
		CHECK(prod.is_ability);
		CHECK(prod.amount == 1);
		CHECK(prod.colors.size() == rules::mana_color_count);

		constexpr std::array<rules::ManaColor, 5> ordered_colors = {{
			rules::ManaColor::white,
			rules::ManaColor::blue,
			rules::ManaColor::black,
			rules::ManaColor::red,
			rules::ManaColor::green,
		}};
		for (std::size_t idx = 0u; idx < ordered_colors.size(); ++idx)
		{
			const rules::ManaColor mc = ordered_colors[idx];
			const std::optional<std::size_t> ab_idx = prod.color_ability_indices[rules::color_index(mc)];
			REQUIRE(ab_idx.has_value());
			CHECK(*ab_idx == idx);

			rules::MatchState probe = match;
			REQUIRE(rules::activate_ability(probe, catalog, 0, relic_id, *ab_idx));
			for (std::size_t c = 0u; c < rules::mana_color_count; ++c)
			{
				CHECK(probe.players[0].mana_pool.colored[c] == (c == idx ? 1 : 0));
			}
			CHECK(probe.players[0].mana_pool.colorless == 0);
		}
	}

	SUBCASE("equal-yield exclusive colorless and colored abilities track colorless_ability_index")
	{
		rules::CardDef rock;
		rock.id = "test_wc_rock";
		rock.name = "Test WC Rock";
		rock.cost = rules::parse_mana_cost("2");
		rock.type = rules::CardType::artifact;

		rules::ActivatedAbilityDef white_ab;
		white_ab.label = "+W";
		white_ab.tap = true;
		rules::SpellEffect w_eff;
		w_eff.kind = rules::EffectKind::add_mana;
		w_eff.amount = 1;
		w_eff.mana_color = rules::ManaColor::white;
		white_ab.effects.push_back(std::move(w_eff));
		rock.activated_abilities.push_back(white_ab);

		rules::ActivatedAbilityDef colorless_ab;
		colorless_ab.label = "+C";
		colorless_ab.tap = true;
		rules::SpellEffect c_eff;
		c_eff.kind = rules::EffectKind::add_mana;
		c_eff.amount = 1;
		colorless_ab.effects.push_back(std::move(c_eff));
		rock.activated_abilities.push_back(colorless_ab);

		rules::CardCatalog catalog;
		catalog.add(rock);

		rules::MatchState match = make_tf_match();
		const int rock_id = add_tf_perm(match, 0, "test_wc_rock");

		const rules::OpenManaSummary open = rules::compute_open_mana(match, catalog, 0);
		REQUIRE(open.producers.size() == 1u);
		const rules::OpenManaProducer& prod = open.producers[0];
		CHECK(open.non_land_mana == 1);
		CHECK(open.colorless_sources == 1);
		CHECK(prod.colorless_amount == 1);
		REQUIRE(prod.color_ability_indices[rules::color_index(rules::ManaColor::white)].has_value());
		CHECK(*prod.color_ability_indices[rules::color_index(rules::ManaColor::white)] == 0u);
		REQUIRE(prod.colorless_ability_index.has_value());
		CHECK(*prod.colorless_ability_index == 1u);

		REQUIRE(rules::activate_ability(match, catalog, 0, rock_id, *prod.colorless_ability_index));
		CHECK(match.players[0].mana_pool.colorless == 1);
		CHECK(match.players[0].mana_pool.colored[rules::color_index(rules::ManaColor::white)] == 0);
	}
}

TEST_CASE("demo starter decks and basic-land decks satisfy win_with_color bounties and quests")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const rules::CardCatalog catalog(pack.cards);

	auto compute_deck_colors = [&catalog](const std::vector<std::string>& card_ids)
	{
		std::array<bool, rules::mana_color_count> colors{};
		for (const std::string& cid : card_ids)
		{
			const rules::CardDef* cdef = catalog.find(cid);
			if (cdef == nullptr)
			{
				continue;
			}
			const rules::ManaColorFlags cflags = rules::card_color_flags(*cdef);
			for (std::size_t ci = 0u; ci < rules::mana_color_count; ++ci)
			{
				if (cflags.has(static_cast<rules::ManaColor>(ci)))
				{
					colors[ci] = true;
				}
			}
			if (cdef->color.has_value())
			{
				colors[rules::color_index(*cdef->color)] = true;
			}
			for (const rules::ManaColor mc : rules::card_mana_colors(*cdef))
			{
				colors[rules::color_index(mc)] = true;
			}
		}
		return colors;
	};

	const world::DeckDef* ember = world::find_deck(pack, "ember_vanguard");
	const world::DeckDef* tide = world::find_deck(pack, "tide_scholars");
	const world::DeckDef* dusk = world::find_deck(pack, "dusk_grove");
	REQUIRE(ember != nullptr);
	REQUIRE(tide != nullptr);
	REQUIRE(dusk != nullptr);

	const auto ember_colors = compute_deck_colors(world::expand_deck(*ember));
	CHECK(ember_colors[rules::color_index(rules::ManaColor::white)]);
	CHECK(ember_colors[rules::color_index(rules::ManaColor::red)]);

	const auto tide_colors = compute_deck_colors(world::expand_deck(*tide));
	CHECK(tide_colors[rules::color_index(rules::ManaColor::blue)]);
	CHECK(tide_colors[rules::color_index(rules::ManaColor::white)]);

	const auto dusk_colors = compute_deck_colors(world::expand_deck(*dusk));
	CHECK(dusk_colors[rules::color_index(rules::ManaColor::black)]);
	CHECK(dusk_colors[rules::color_index(rules::ManaColor::green)]);

	// Basic lands set "produces" (not "produces_colors") and must still contribute color.
	const auto forest_colors = compute_deck_colors({ "demo_forest" });
	CHECK(forest_colors[rules::color_index(rules::ManaColor::green)]);
	CHECK_FALSE(forest_colors[rules::color_index(rules::ManaColor::white)]);
	CHECK_FALSE(forest_colors[rules::color_index(rules::ManaColor::blue)]);
	CHECK_FALSE(forest_colors[rules::color_index(rules::ManaColor::black)]);
	CHECK_FALSE(forest_colors[rules::color_index(rules::ManaColor::red)]);

	// Activate demo_bty_white_win and demo_bty_red_win from pack.pack_bounties.
	world::CampaignSave save = world::make_new_game_save(pack, "ember_vanguard");
	save.active_bounties.clear();
	for (const world::BountyTemplateDef& tpl : pack.pack_bounties)
	{
		if (tpl.id == "demo_bty_white_win" || tpl.id == "demo_bty_red_win")
		{
			world::ActiveBounty active;
			active.id = tpl.id;
			active.kind = tpl.kind;
			active.label = tpl.label;
			active.target_value = tpl.target_value;
			active.reward_currency = tpl.reward_currency;
			active.template_id = tpl.id;
			active.predicate = tpl.predicate;
			save.active_bounties.push_back(std::move(active));
		}
	}
	REQUIRE(save.active_bounties.size() == 2u);
	save.earned_badge_club_ids = { "founders_hall" };

	world::BountyMatchReport wr_report;
	wr_report.won = true;
	wr_report.deck_colors = ember_colors;
	(void)world::apply_post_duel_progression(save, pack, wr_report, true);
	(void)world::apply_post_duel_progression(save, pack, wr_report, true);
	int checked_color_bounties = 0;
	for (const world::ActiveBounty& ab : save.active_bounties)
	{
		if (ab.template_id != "demo_bty_white_win" && ab.template_id != "demo_bty_red_win")
		{
			continue;
		}
		INFO(ab.id);
		CHECK(ab.progress == 2);
		CHECK(ab.completed);
		++checked_color_bounties;
	}
	CHECK(checked_color_bounties == 2);

	world::BountyMatchReport bg_report;
	bg_report.won = true;
	bg_report.deck_colors = dusk_colors;
	(void)world::apply_post_duel_progression(save, pack, bg_report, true);
	CHECK(save.quest_progress["q_verdant_bloom"] == 1);

	world::BountyMatchReport basic_green_report;
	basic_green_report.won = true;
	basic_green_report.deck_colors = forest_colors;
	const auto quest_res = world::apply_post_duel_progression(save, pack, basic_green_report, true);
	CHECK(std::find(
		quest_res.quests.newly_completed_ids.begin(),
		quest_res.quests.newly_completed_ids.end(),
		"q_verdant_bloom") != quest_res.quests.newly_completed_ids.end());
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
	CHECK_THROWS_AS((void)game::desktop_prefs_path(std::string("bad\0dir", 7u)), std::invalid_argument);

	std::string default_warn;
	CHECK_NOTHROW((void)game::load_desktop_prefs(&default_warn));
}

TEST_CASE("MulliganOverlayLayout::card_rect adapts cleanly for 9..20 cards without colliding with buttons")
{
	auto rects_overlap = [](const labrador::RectangleF& a, const labrador::RectangleF& b) noexcept
	{
		return a.x < b.x + b.width &&
			a.x + a.width > b.x &&
			a.y < b.y + b.height &&
			a.y + a.height > b.y;
	};

	struct ViewportCase
	{
		float view_height;
		float safe_top;
		float safe_bottom;
	};
	constexpr std::array<ViewportCase, 5> viewports = {{
		{ 512.0f, 0.0f, 0.0f },
		{ 560.0f, 0.0f, 0.0f },
		{ 640.0f, 0.0f, 0.0f },
		{ 512.0f, 20.0f, 24.0f },
		{ 640.0f, 24.0f, 28.0f },
	}};

	// Classic 4x2 grid stays unchanged for opening hands of 1..8 cards.
	{
		const game::MulliganOverlayLayout mull = game::compute_mulligan_overlay_layout(512.0f, 0.0f, 0.0f);
		for (std::size_t idx = 0; idx < 7u; ++idx)
		{
			const labrador::RectangleF expected(
				mull.frame.x + 12.0f + static_cast<float>(idx % 4u) * 58.0f,
				mull.frame.y + 70.0f + static_cast<float>(idx / 4u) * 102.0f,
				52.0f,
				94.0f);
			const labrador::RectangleF actual = mull.card_rect(idx);
			CHECK(actual.x == doctest::Approx(expected.x));
			CHECK(actual.y == doctest::Approx(expected.y));
			CHECK(actual.width == doctest::Approx(expected.width));
			CHECK(actual.height == doctest::Approx(expected.height));
		}
		for (std::size_t count = 1u; count <= 8u; ++count)
		{
			for (std::size_t idx = 0; idx < count; ++idx)
			{
				const labrador::RectangleF r = mull.card_rect(idx, count);
				CHECK(r.width == doctest::Approx(52.0f));
				CHECK(r.height == doctest::Approx(94.0f));
				CHECK_FALSE(rects_overlap(r, mull.keep_btn));
				CHECK_FALSE(rects_overlap(r, mull.redraw_btn));
			}
		}
	}

	constexpr std::array<std::size_t, 13> adaptive_counts = {{
		9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u, 20u, 25u
	}};
	for (const ViewportCase& vp : viewports)
	{
		const game::MulliganOverlayLayout mull =
			game::compute_mulligan_overlay_layout(vp.view_height, vp.safe_top, vp.safe_bottom);
		const float band_top = mull.subheader_rect.y + mull.subheader_rect.height;
		const float band_bottom = std::min(mull.keep_btn.y, mull.redraw_btn.y);

		for (const std::size_t count : adaptive_counts)
		{
			std::vector<labrador::RectangleF> cards;
			cards.reserve(count);
			for (std::size_t idx = 0; idx < count; ++idx)
			{
				const labrador::RectangleF r = mull.card_rect(idx, count);
				CHECK(r.width > 0.0f);
				CHECK(r.height > 0.0f);
				CHECK(r.x >= mull.frame.x - 0.001f);
				CHECK(r.x + r.width <= mull.frame.x + mull.frame.width + 0.001f);
				CHECK(r.y >= band_top - 0.001f);
				CHECK(r.y + r.height <= band_bottom + 0.001f);
				CHECK(r.x >= 0.0f);
				CHECK(r.x + r.width <= game::logical_width + 0.001f);
				CHECK(r.y >= vp.safe_top - 0.001f);
				CHECK(r.y + r.height <= vp.view_height - vp.safe_bottom + 0.001f);
				CHECK_FALSE(rects_overlap(r, mull.header_rect));
				CHECK_FALSE(rects_overlap(r, mull.subheader_rect));
				CHECK_FALSE(rects_overlap(r, mull.keep_btn));
				CHECK_FALSE(rects_overlap(r, mull.redraw_btn));
				for (const labrador::RectangleF& prev : cards)
				{
					CHECK_FALSE(rects_overlap(r, prev));
				}
				cards.push_back(r);
			}

			// Verify expected adaptive column counts for schema-valid hands 9..20.
			if (count <= 12u)
			{
				CHECK(cards[0].y == doctest::Approx(cards[3].y));
				CHECK(cards[4].y > cards[0].y + cards[0].height);
			}
			else if (count <= 20u)
			{
				CHECK(cards[0].y == doctest::Approx(cards[4].y));
				CHECK(cards[5].y > cards[0].y + cards[0].height);
			}
		}
	}
}

TEST_CASE("AudioManager tracks custom BGM override stems across lazy load, rebind, and reset")
{
	const std::filesystem::path audio_dir =
		std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	// Declare AudioDevice before AudioResources so streams are destroyed before device.
	labrador::AudioDevice device;
	labrador::AudioResources resources;
	auto load_stream = [&](const char* stem)
	{
		const auto stream_h = device.open_music_stream(
			labrador::path_to_utf8(audio_dir / (std::string(stem) + ".ogg")));
		resources.add_music(stem, std::make_unique<labrador::MusicStream>(&device, stream_h));
		return resources.resolve_music(stem);
	};

	const auto club = load_stream("club_bgm");
	const auto duel = load_stream("duel_bgm");
	const auto boss = load_stream("boss_bgm");
	const auto cup = load_stream("cup_bgm");
	labrador::MusicStream* boss_ptr = resources.music(boss);
	labrador::MusicStream* cup_ptr = resources.music(cup);
	REQUIRE(boss_ptr != nullptr);
	REQUIRE(cup_ptr != nullptr);

	game::AudioManager audio;
	audio.init(&device, &resources);
	audio.apply_settings(0.8f, 0.7f, false, false);
	audio.bind_music(club, duel);
	CHECK(audio.desired_override_stem().empty());
	CHECK_FALSE(audio.desired_override_handle().valid());

	// Pre-gesture override request retains both handle and stem until unlocked.
	audio.request_music(cup, game::BgmTrack::duel, "cup_bgm");
	CHECK(audio.desired_track() == game::BgmTrack::duel);
	CHECK(audio.desired_override_handle() == cup);
	CHECK(audio.desired_override_stem() == "cup_bgm");
	CHECK(cup_ptr->state() == labrador::SoundState::stopped);

	audio.notify_user_gesture();
	CHECK(cup_ptr->state() == labrador::SoundState::playing);

	// Unloaded stripped override stem must remain tracked so WebGL2 lazy polling fetches it.
	audio.request_music({}, game::BgmTrack::duel, "boss_bgm");
	CHECK(audio.desired_track() == game::BgmTrack::duel);
	CHECK_FALSE(audio.desired_override_handle().valid());
	CHECK(audio.desired_override_stem() == "boss_bgm");

	// Rebinding once loaded starts the override stream while keeping the tracked stem.
	audio.request_music(boss, game::BgmTrack::duel, "boss_bgm");
	CHECK(audio.desired_track() == game::BgmTrack::duel);
	CHECK(audio.desired_override_handle() == boss);
	CHECK(audio.desired_override_stem() == "boss_bgm");
	CHECK(boss_ptr->state() == labrador::SoundState::playing);

	// Empty stem clears the override stem while allowing a valid handle.
	audio.request_music(club, game::BgmTrack::club, "");
	CHECK(audio.desired_override_stem().empty());
	CHECK(audio.desired_override_handle() == club);

	// request_bgm clears both override handle and override stem.
	audio.request_music(boss, game::BgmTrack::duel, "boss_bgm");
	audio.request_bgm(game::BgmTrack::duel);
	CHECK(audio.desired_track() == game::BgmTrack::duel);
	CHECK_FALSE(audio.desired_override_handle().valid());
	CHECK(audio.desired_override_stem().empty());

	// reset_bgm_state clears track, override handle, and override stem.
	audio.request_music(boss, game::BgmTrack::duel, "boss_bgm");
	audio.reset_bgm_state();
	CHECK(audio.desired_track() == game::BgmTrack::none);
	CHECK_FALSE(audio.desired_override_handle().valid());
	CHECK(audio.desired_override_stem().empty());
	CHECK(boss_ptr->state() == labrador::SoundState::stopped);
}

#if !defined(__EMSCRIPTEN__)
namespace
{
	std::unique_ptr<labrador::Application> make_headless_pack_assets_app()
	{
		static std::uint64_t class_counter = 0;
		++class_counter;
		labrador::ApplicationOptions opts;
		opts.window_class_name =
			L"ManaClubGameTestsPackAssets" + std::to_wstring(class_counter);
		opts.window_title = L"ManaClubGameTests";
		opts.client_size = labrador::Vector2I(320, 200);
		opts.visible = false;
		auto app = std::make_unique<labrador::Application>(opts);
		app->initialize();
		return app;
	}

	void copy_pack_asset_file(
		const std::filesystem::path& src,
		const std::filesystem::path& dst)
	{
		write_text_file(dst, read_text_file(src));
	}

	world::PackData make_minimal_badges_pack(const std::string& id)
	{
		world::PackData pack;
		pack.id = id;
		pack.art_sheets.badges = "badges";
		world::ClubDef club;
		club.id = "c_founders";
		club.badge_art = "badge_founders";
		pack.clubs.push_back(std::move(club));
		return pack;
	}

	std::string make_single_frame_sheet_json(const std::string& frame_name, int w, int h)
	{
		return "{\n"
			"  \"sprite_frames\": [\n"
			"    {\n"
			"      \"name\": \"" + frame_name + "\",\n"
			"      \"position\": { \"x\": 0, \"y\": 0 },\n"
			"      \"size\": { \"w\": " + std::to_string(w) + ", \"h\": " + std::to_string(h) + " }\n"
			"    }\n"
			"  ],\n"
			"  \"animation_strips\": []\n"
			"}\n";
	}
}

TEST_CASE("PackAssets loads demo assets, resolves fallbacks, and guards invalid draw calls")
{
	auto app = make_headless_pack_assets_app();
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	game::PackAssets assets;
	assets.load(*app, MANACLUB_DEMO_PACK_DIR, pack);

	REQUIRE_FALSE(pack.cards.empty());
	REQUIRE_FALSE(pack.clubs.empty());
	REQUIRE_FALSE(pack.clubs.front().npcs.empty());

	const std::string first_card_key = !pack.cards.front().art.empty()
		? pack.cards.front().art
		: pack.cards.front().id;
	const std::string first_npc_key = !pack.clubs.front().npcs.front().portrait.empty()
		? pack.clubs.front().npcs.front().portrait
		: pack.clubs.front().npcs.front().id;
	const std::string first_badge_key = !pack.clubs.front().badge_art.empty()
		? pack.clubs.front().badge_art
		: pack.clubs.front().id;

	CHECK(assets.has_card_art(first_card_key));
	REQUIRE(assets.find_card_art(first_card_key) != nullptr);
	CHECK(assets.find_card_art(first_card_key)->valid());
	CHECK(assets.has_portrait(first_npc_key));
	REQUIRE(assets.find_portrait(first_npc_key) != nullptr);
	CHECK(assets.has_badge(first_badge_key));
	REQUIRE(assets.find_badge(first_badge_key) != nullptr);
	CHECK(assets.has_overworld_sprite("player_down_0"));
	REQUIRE(assets.find_overworld_sprite("player_down_0") != nullptr);
	CHECK_FALSE(assets.has_card_art("does_not_exist"));
	CHECK(assets.find_card_art("does_not_exist") == nullptr);
	CHECK_FALSE(assets.has_card_back("default"));
	CHECK_FALSE(assets.has_card_frame("missing_frame"));

	// All 6 demo BGM stems resolve and round-trip through stem lookup.
	CHECK(assets.club_bgm().valid());
	CHECK(assets.duel_bgm().valid());
	CHECK(assets.boss_bgm().valid());
	CHECK(assets.cup_bgm().valid());
	CHECK(assets.puzzle_bgm().valid());
	CHECK(assets.victory_bgm().valid());
	CHECK(assets.music_for_stem(pack.audio.club_bgm) == assets.club_bgm());
	CHECK(assets.music_for_stem(pack.audio.duel_bgm) == assets.duel_bgm());
	CHECK(assets.music_for_stem(pack.audio.boss_bgm) == assets.boss_bgm());
	CHECK(assets.music_for_stem(pack.audio.cup_bgm) == assets.cup_bgm());
	CHECK(assets.music_for_stem(pack.audio.puzzle_bgm) == assets.puzzle_bgm());
	CHECK(assets.music_for_stem(pack.audio.victory_bgm) == assets.victory_bgm());
	CHECK(assets.stem_for_music(assets.club_bgm()) == pack.audio.club_bgm);
	CHECK(assets.stem_for_music(assets.victory_bgm()) == pack.audio.victory_bgm);
	CHECK_FALSE(assets.music_for_stem("missing_stem").valid());
	CHECK(assets.stem_for_music({}).empty());

	// Desktop builds do not queue or poll lazy WebGL2 HTTP BGM fetches.
	CHECK_FALSE(assets.is_lazy_music_pending("duel_bgm"));
	CHECK_FALSE(assets.poll_lazy_audio(*app, game::BgmTrack::duel, "boss_bgm"));

	labrador::DrawList empty_list;
	game::PackAssets::CachedFrame invalid_frame;
	CHECK_FALSE(game::PackAssets::draw_cached_frame(
		empty_list, invalid_frame, labrador::RectangleF(0.0f, 0.0f, 16.0f, 16.0f)));

	if (app->renderer()->device_info().kind == labrador::RenderDeviceKind::null_device)
	{
		labrador::Renderer* renderer = app->renderer();
		const labrador::RenderResources& resources = *app->render_resources();
		const labrador::RectangleF dst(0.0f, 0.0f, 24.0f, 24.0f);
		renderer->begin_frame();
		renderer->set_view_count(1);
		labrador::DrawList list = renderer->view(0);
		CHECK(assets.draw_card_art(list, resources, first_card_key, dst));
		CHECK(assets.draw_portrait(list, resources, first_npc_key, dst));
		CHECK(assets.draw_badge(list, resources, first_badge_key, dst));
		CHECK(assets.draw_overworld_sprite(list, resources, "player_down_0", dst));
		CHECK_FALSE(assets.draw_card_art(list, resources, "missing_card", dst));
		CHECK_FALSE(assets.draw_card_back(list, resources, "", dst));
		CHECK_FALSE(assets.draw_card_frame(list, resources, "missing_frame", dst));
		renderer->submit();
		CHECK(renderer->frame_stats().sprite_quads == 4u);
		renderer->end_frame();
	}
	else
	{
		MESSAGE("[SKIP-NON-NULL] Skipping null-renderer PackAssets draw call count check");
	}
}

TEST_CASE("PackAssets supports custom card_back/card_frames, shared sheets, and missing-asset fallbacks")
{
	TempDirGuard tmp("manaclub_pack_assets_custom");
	const std::filesystem::path demo_art = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "art";
	const std::filesystem::path art_dir = tmp.dir / "art";
	copy_pack_asset_file(demo_art / "badges.png", art_dir / "shared_ui.png");
	write_text_file(art_dir / "shared_ui.json", make_single_frame_sheet_json("default", 24, 24));
	copy_pack_asset_file(demo_art / "badges.png", art_dir / "badges.png");
	copy_pack_asset_file(demo_art / "badges.json", art_dir / "badges.json");

	world::PackData pack;
	pack.id = "custom_assets";
	pack.icon = "badge_citadel";
	pack.art_sheets.card_art = "badges";
	pack.art_sheets.portraits = "badges";
	pack.art_sheets.badges = "badges";
	pack.art_sheets.overworld = "badges";
	pack.art_sheets.card_back = "shared_ui";
	pack.art_sheets.card_frames = "shared_ui";
	pack.audio.club_bgm = "missing_club";
	pack.audio.duel_bgm = "missing_duel";

	rules::CardDef card;
	card.id = "badge_founders"; // art empty -> falls back to card.id
	pack.cards.push_back(card);

	world::ClubDef club;
	club.id = "badge_verdant"; // badge_art empty -> falls back to club.id
	world::RoomLayoutDef room;
	room.floor_tile_key = "badge_spire";
	room.table_tile_key = "badge_vault";
	club.room = room;
	world::ClubProp prop;
	prop.id = "p_banner";
	prop.sprite_key = "badge_bastion";
	club.props.push_back(prop);
	world::NpcDef npc;
	npc.id = "badge_spire"; // portrait empty -> falls back to npc.id
	club.npcs.push_back(npc);
	pack.clubs.push_back(club);

	world::CosmeticDef avatar;
	avatar.id = "av_1";
	avatar.kind = world::CosmeticKind::avatar;
	avatar.art_key = "badge_citadel";
	pack.cosmetics.push_back(avatar);

	world::CosmeticDef playmat;
	playmat.id = "mat_1";
	playmat.kind = world::CosmeticKind::playmat;
	playmat.art_key = "badge_founders";
	pack.cosmetics.push_back(playmat);

	auto app = make_headless_pack_assets_app();
	game::PackAssets assets;
	REQUIRE_NOTHROW(assets.load(*app, labrador::path_to_utf8(tmp.dir), pack));

	CHECK(assets.has_card_art("badge_founders"));
	CHECK(assets.has_portrait("badge_spire"));
	CHECK(assets.has_portrait("badge_citadel"));
	CHECK(assets.has_badge("badge_verdant"));
	CHECK(assets.has_badge("badge_citadel"));
	CHECK(assets.has_overworld_sprite("badge_spire"));
	CHECK(assets.has_overworld_sprite("badge_vault"));
	CHECK(assets.has_overworld_sprite("badge_bastion"));
	CHECK(assets.has_overworld_sprite("badge_founders"));
	CHECK(assets.has_card_back("default"));
	CHECK(assets.has_card_frame("default"));
	CHECK_FALSE(assets.club_bgm().valid());
	CHECK_FALSE(assets.duel_bgm().valid());
	CHECK_FALSE(assets.club_room_bgm(pack.clubs.front()).valid());

	if (app->renderer()->device_info().kind == labrador::RenderDeviceKind::null_device)
	{
		labrador::Renderer* renderer = app->renderer();
		const labrador::RenderResources& resources = *app->render_resources();
		renderer->begin_frame();
		renderer->set_view_count(1);
		labrador::DrawList list = renderer->view(0);
		CHECK(assets.draw_card_back(list, resources, "", labrador::RectangleF(0.0f, 0.0f, 24.0f, 24.0f)));
		CHECK(assets.draw_card_frame(list, resources, "default", labrador::RectangleF(0.0f, 0.0f, 24.0f, 24.0f)));
		renderer->submit();
		CHECK(renderer->frame_stats().sprite_quads == 2u);
		renderer->end_frame();
	}

	// Missing sprite sheet stems degrade gracefully without throwing.
	pack.art_sheets.card_back = "missing_back_sheet";
	pack.art_sheets.card_frames = "missing_frame_sheet";
	REQUIRE_NOTHROW(assets.load(*app, labrador::path_to_utf8(tmp.dir), pack));
	CHECK_FALSE(assets.has_card_back("default"));
	CHECK_FALSE(assets.has_card_frame("default"));
}

TEST_CASE("PackAssets ping-pong reload releases obsolete handles and survives repeated swaps")
{
	TempDirGuard tmp("manaclub_pack_assets_pingpong");
	const std::filesystem::path demo_art = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "art";
	const std::filesystem::path demo_audio = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	copy_pack_asset_file(demo_art / "badges.png", tmp.dir / "art" / "badges.png");
	copy_pack_asset_file(demo_art / "badges.json", tmp.dir / "art" / "badges.json");
	copy_pack_asset_file(demo_audio / "club_bgm.ogg", tmp.dir / "audio" / "club_bgm.ogg");
	copy_pack_asset_file(demo_audio / "duel_bgm.ogg", tmp.dir / "audio" / "duel_bgm.ogg");

	auto app = make_headless_pack_assets_app();
	game::PackAssets assets;
	const std::string pack_dir = labrador::path_to_utf8(tmp.dir);

	world::PackData pack_a = make_minimal_badges_pack("pp_test");
	pack_a.audio.club_bgm = "club_bgm";
	pack_a.audio.duel_bgm = "duel_bgm";
	assets.load(*app, pack_dir, pack_a);

	const game::PackAssets::CachedFrame* frame_a = assets.find_badge("badge_founders");
	REQUIRE(frame_a != nullptr);
	const labrador::TextureHandle tex_a = frame_a->texture;
	const labrador::RenderResources::SpriteSheetHandle sheet_a = frame_a->sheet;
	const labrador::AudioResources::MusicHandle club_a = assets.club_bgm();
	const labrador::AudioResources::MusicHandle duel_a = assets.duel_bgm();
	REQUIRE(club_a.valid());
	REQUIRE(duel_a.valid());

	// Reload into inactive slot B (dropping duel_bgm).
	world::PackData pack_b = make_minimal_badges_pack("pp_test");
	pack_b.audio.club_bgm = "club_bgm";
	assets.load(*app, pack_dir, pack_b);

	const game::PackAssets::CachedFrame* frame_b = assets.find_badge("badge_founders");
	REQUIRE(frame_b != nullptr);
	const labrador::TextureHandle tex_b = frame_b->texture;
	const labrador::RenderResources::SpriteSheetHandle sheet_b = frame_b->sheet;
	const labrador::AudioResources::MusicHandle club_b = assets.club_bgm();
	CHECK(tex_b != tex_a);
	CHECK(sheet_b != sheet_a);
	CHECK(club_b != club_a);
	CHECK_FALSE(assets.duel_bgm().valid());

	CHECK_THROWS_AS((void)app->render_resources()->texture_size(tex_a), std::out_of_range);
	CHECK_THROWS_AS((void)app->render_resources()->sprite_sheet(sheet_a), std::out_of_range);
	CHECK_THROWS_AS((void)app->audio_resources()->music(club_a), std::out_of_range);
	CHECK_THROWS_AS((void)app->audio_resources()->music(duel_a), std::out_of_range);
	CHECK_NOTHROW((void)app->render_resources()->texture_size(tex_b));
	CHECK_NOTHROW((void)app->render_resources()->sprite_sheet(sheet_b));
	CHECK_NOTHROW((void)app->audio_resources()->music(club_b));

	// Third load returns to slot A and releases slot B handles.
	assets.load(*app, pack_dir, pack_a);
	const game::PackAssets::CachedFrame* frame_a2 = assets.find_badge("badge_founders");
	REQUIRE(frame_a2 != nullptr);
	CHECK(frame_a2->texture == tex_a);
	CHECK(frame_a2->sheet == sheet_a);
	CHECK(assets.club_bgm() == club_a);
	CHECK(assets.duel_bgm() == duel_a);
	CHECK_NOTHROW((void)app->render_resources()->texture_size(tex_a));
	CHECK_NOTHROW((void)app->audio_resources()->music(duel_a));
	CHECK_THROWS_AS((void)app->render_resources()->texture_size(tex_b), std::out_of_range);
	CHECK_THROWS_AS((void)app->render_resources()->sprite_sheet(sheet_b), std::out_of_range);
	CHECK_THROWS_AS((void)app->audio_resources()->music(club_b), std::out_of_range);
}

TEST_CASE("PackAssets rolls back staged resources on mid-load errors and preserves live assets")
{
	TempDirGuard tmp("manaclub_pack_assets_rollback");
	const std::filesystem::path demo_art = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "art";
	const std::filesystem::path demo_audio = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	const std::filesystem::path good_dir = tmp.dir / "good";
	copy_pack_asset_file(demo_art / "badges.png", good_dir / "art" / "badges.png");
	copy_pack_asset_file(demo_art / "badges.json", good_dir / "art" / "badges.json");
	copy_pack_asset_file(demo_audio / "club_bgm.ogg", good_dir / "audio" / "club_bgm.ogg");

	auto app = make_headless_pack_assets_app();
	game::PackAssets assets;
	world::PackData live_pack = make_minimal_badges_pack("rb_live");
	live_pack.audio.club_bgm = "club_bgm";
	assets.load(*app, labrador::path_to_utf8(good_dir), live_pack);

	const game::PackAssets::CachedFrame* live_frame = assets.find_badge("badge_founders");
	REQUIRE(live_frame != nullptr);
	const labrador::TextureHandle live_tex = live_frame->texture;
	const labrador::RenderResources::SpriteSheetHandle live_sheet = live_frame->sheet;
	const labrador::AudioResources::MusicHandle live_club = assets.club_bgm();
	const labrador::Vector2I live_size = app->render_resources()->texture_size(live_tex);

	auto check_live_intact = [&]()
	{
		CHECK(assets.has_badge("badge_founders"));
		CHECK_FALSE(assets.has_card_art("ok_frame"));
		CHECK(assets.club_bgm() == live_club);
		CHECK_FALSE(assets.music_for_stem("aaa_ok").valid());
		CHECK(app->render_resources()->texture_size(live_tex) == live_size);
		CHECK_NOTHROW((void)app->render_resources()->sprite_sheet(live_sheet));
		CHECK_NOTHROW((void)app->audio_resources()->music(live_club));
	};

	SUBCASE("pre-validation rejects invalid frame dimensions and unknown keys")
	{
		const std::filesystem::path bad_json_dir = tmp.dir / "bad_json";
		copy_pack_asset_file(demo_art / "badges.png", bad_json_dir / "art" / "alpha_ok.png");
		write_text_file(
			bad_json_dir / "art" / "alpha_ok.json",
			make_single_frame_sheet_json("ok_frame", 0, 16));
		world::PackData bad_pack = make_minimal_badges_pack("rb_bad_json");
		bad_pack.art_sheets.card_art = "alpha_ok";
		bad_pack.art_sheets.badges.clear();
		CHECK_THROWS_AS(
			assets.load(*app, labrador::path_to_utf8(bad_json_dir), bad_pack),
			std::runtime_error);
		check_live_intact();

		write_text_file(
			bad_json_dir / "art" / "alpha_ok.json",
			"{ \"sprite_frames\": [], \"animation_strips\": [], \"unexpected\": 1 }");
		CHECK_THROWS_AS(
			assets.load(*app, labrador::path_to_utf8(bad_json_dir), bad_pack),
			std::runtime_error);
		check_live_intact();
	}

	SUBCASE("corrupt PNG after staging valid sheet rolls back and allows later valid reload")
	{
		const std::filesystem::path bad_png_dir = tmp.dir / "bad_png";
		copy_pack_asset_file(demo_art / "badges.png", bad_png_dir / "art" / "alpha_ok.png");
		write_text_file(
			bad_png_dir / "art" / "alpha_ok.json",
			make_single_frame_sheet_json("ok_frame", 24, 24));
		write_text_file(bad_png_dir / "art" / "zeta_bad.png", "not a png");
		write_text_file(
			bad_png_dir / "art" / "zeta_bad.json",
			make_single_frame_sheet_json("bad_frame", 16, 16));

		world::PackData bad_pack;
		bad_pack.id = "rb_bad_png";
		bad_pack.art_sheets.card_art = "alpha_ok";
		bad_pack.art_sheets.badges = "zeta_bad";
		CHECK_THROWS_AS(
			assets.load(*app, labrador::path_to_utf8(bad_png_dir), bad_pack),
			std::runtime_error);
		check_live_intact();

		// Valid reload into the same inactive parity succeeds cleanly afterward.
		world::PackData recovery_pack;
		recovery_pack.id = "rb_recover_png";
		recovery_pack.art_sheets.card_art = "alpha_ok";
		rules::CardDef card;
		card.id = "ok_frame";
		recovery_pack.cards.push_back(card);
		REQUIRE_NOTHROW(assets.load(*app, labrador::path_to_utf8(bad_png_dir), recovery_pack));
		CHECK(assets.has_card_art("ok_frame"));
		CHECK_FALSE(assets.has_badge("badge_founders"));
		CHECK_THROWS_AS((void)app->render_resources()->texture_size(live_tex), std::out_of_range);
	}

	SUBCASE("corrupt OGG after staging valid sheet and music rolls back cleanly")
	{
		const std::filesystem::path bad_ogg_dir = tmp.dir / "bad_ogg";
		copy_pack_asset_file(demo_art / "badges.png", bad_ogg_dir / "art" / "alpha_ok.png");
		write_text_file(
			bad_ogg_dir / "art" / "alpha_ok.json",
			make_single_frame_sheet_json("ok_frame", 24, 24));
		copy_pack_asset_file(demo_audio / "club_bgm.ogg", bad_ogg_dir / "audio" / "aaa_ok.ogg");
		write_text_file(bad_ogg_dir / "audio" / "zzz_bad.ogg", "not an ogg stream");

		world::PackData bad_pack;
		bad_pack.id = "rb_bad_ogg";
		bad_pack.art_sheets.card_art = "alpha_ok";
		bad_pack.audio.club_bgm = "aaa_ok";
		bad_pack.audio.duel_bgm = "zzz_bad";
		CHECK_THROWS_AS(
			assets.load(*app, labrador::path_to_utf8(bad_ogg_dir), bad_pack),
			std::runtime_error);
		check_live_intact();

		world::PackData recovery_pack;
		recovery_pack.id = "rb_recover_ogg";
		recovery_pack.art_sheets.card_art = "alpha_ok";
		recovery_pack.audio.club_bgm = "aaa_ok";
		rules::CardDef card;
		card.id = "ok_frame";
		recovery_pack.cards.push_back(card);
		REQUIRE_NOTHROW(assets.load(*app, labrador::path_to_utf8(bad_ogg_dir), recovery_pack));
		CHECK(assets.has_card_art("ok_frame"));
		CHECK(assets.music_for_stem("aaa_ok").valid());
		CHECK_THROWS_AS((void)app->audio_resources()->music(live_club), std::out_of_range);
	}
}

TEST_CASE("PackAssets release_all and destructor release all handles idempotently")
{
	TempDirGuard tmp("manaclub_pack_assets_release");
	const std::filesystem::path demo_art = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "art";
	const std::filesystem::path demo_audio = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	copy_pack_asset_file(demo_art / "badges.png", tmp.dir / "art" / "badges.png");
	copy_pack_asset_file(demo_art / "badges.json", tmp.dir / "art" / "badges.json");
	copy_pack_asset_file(demo_audio / "club_bgm.ogg", tmp.dir / "audio" / "club_bgm.ogg");
	copy_pack_asset_file(demo_audio / "duel_bgm.ogg", tmp.dir / "audio" / "duel_bgm.ogg");

	auto app = make_headless_pack_assets_app();
	world::PackData pack = make_minimal_badges_pack("rel_test");
	pack.audio.club_bgm = "club_bgm";
	pack.audio.duel_bgm = "duel_bgm";
	const std::string pack_dir = labrador::path_to_utf8(tmp.dir);

	{
		game::PackAssets assets;
		assets.load(*app, pack_dir, pack);
		const game::PackAssets::CachedFrame* frame = assets.find_badge("badge_founders");
		REQUIRE(frame != nullptr);
		const labrador::TextureHandle tex = frame->texture;
		const labrador::RenderResources::SpriteSheetHandle sheet = frame->sheet;
		const labrador::AudioResources::MusicHandle club = assets.club_bgm();
		const labrador::AudioResources::MusicHandle duel = assets.duel_bgm();

		assets.release_all();
		CHECK_FALSE(assets.has_badge("badge_founders"));
		CHECK(assets.find_badge("badge_founders") == nullptr);
		CHECK_FALSE(assets.club_bgm().valid());
		CHECK_FALSE(assets.duel_bgm().valid());
		CHECK_FALSE(assets.music_for_stem("club_bgm").valid());
		CHECK_FALSE(assets.is_lazy_music_pending("duel_bgm"));
		CHECK(assets.club_room_bgm_stem(pack.clubs.front()).empty());
		CHECK_THROWS_AS((void)app->render_resources()->texture_size(tex), std::out_of_range);
		CHECK_THROWS_AS((void)app->render_resources()->sprite_sheet(sheet), std::out_of_range);
		CHECK_THROWS_AS((void)app->audio_resources()->music(club), std::out_of_range);
		CHECK_THROWS_AS((void)app->audio_resources()->music(duel), std::out_of_range);

		// Calling release_all() repeatedly must remain a safe no-op.
		CHECK_NOTHROW(assets.release_all());
	}

	labrador::TextureHandle scoped_tex;
	labrador::RenderResources::SpriteSheetHandle scoped_sheet;
	labrador::AudioResources::MusicHandle scoped_club;
	{
		game::PackAssets scoped_assets;
		scoped_assets.load(*app, pack_dir, pack);
		const game::PackAssets::CachedFrame* frame = scoped_assets.find_badge("badge_founders");
		REQUIRE(frame != nullptr);
		scoped_tex = frame->texture;
		scoped_sheet = frame->sheet;
		scoped_club = scoped_assets.club_bgm();
	}
	CHECK_THROWS_AS((void)app->render_resources()->texture_size(scoped_tex), std::out_of_range);
	CHECK_THROWS_AS((void)app->render_resources()->sprite_sheet(scoped_sheet), std::out_of_range);
	CHECK_THROWS_AS((void)app->audio_resources()->music(scoped_club), std::out_of_range);
}

TEST_CASE("PackAssets device-loss restore replays active textures and ignores released instances")
{
	TempDirGuard tmp("manaclub_pack_assets_restore");
	const std::filesystem::path demo_art = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "art";
	copy_pack_asset_file(demo_art / "badges.png", tmp.dir / "art" / "badges.png");
	copy_pack_asset_file(demo_art / "badges.json", tmp.dir / "art" / "badges.json");
	copy_pack_asset_file(demo_art / "overworld.png", tmp.dir / "art" / "sheet_v2.png");
	write_text_file(
		tmp.dir / "art" / "sheet_v2.json",
		make_single_frame_sheet_json("badge_founders", 16, 16));

	auto app = make_headless_pack_assets_app();
	const std::string pack_dir = labrador::path_to_utf8(tmp.dir);
	labrador::TextureHandle tex_v1;
	labrador::TextureHandle tex_v2;
	{
		game::PackAssets assets;
		world::PackData pack_v1 = make_minimal_badges_pack("restore_v1");
		assets.load(*app, pack_dir, pack_v1);
		const game::PackAssets::CachedFrame* frame_v1 = assets.find_badge("badge_founders");
		REQUIRE(frame_v1 != nullptr);
		tex_v1 = frame_v1->texture;
		const labrador::Vector2I size_v1 = app->render_resources()->texture_size(tex_v1);

		app->render_resources()->release_device_resources();
		CHECK_THROWS_AS((void)app->render_resources()->texture_size(tex_v1), std::out_of_range);
		REQUIRE_NOTHROW(app->resource_loader()->reload_device_resources());
		CHECK(app->render_resources()->texture_size(tex_v1) == size_v1);

		world::PackData pack_v2 = make_minimal_badges_pack("restore_v2");
		pack_v2.art_sheets.badges = "sheet_v2";
		assets.load(*app, pack_dir, pack_v2);
		const game::PackAssets::CachedFrame* frame_v2 = assets.find_badge("badge_founders");
		REQUIRE(frame_v2 != nullptr);
		tex_v2 = frame_v2->texture;
		const labrador::Vector2I size_v2 = app->render_resources()->texture_size(tex_v2);
		CHECK(tex_v2 != tex_v1);

		app->render_resources()->release_device_resources();
		REQUIRE_NOTHROW(app->resource_loader()->reload_device_resources());
		CHECK(app->render_resources()->texture_size(tex_v2) == size_v2);
		CHECK_THROWS_AS((void)app->render_resources()->texture_size(tex_v1), std::out_of_range);

		assets.release_all();
		app->render_resources()->release_device_resources();
		REQUIRE_NOTHROW(app->resource_loader()->reload_device_resources());
		CHECK_THROWS_AS((void)app->render_resources()->texture_size(tex_v2), std::out_of_range);
	}

	// Reload after PackAssets destruction must remain a safe no-op.
	REQUIRE_NOTHROW(app->resource_loader()->reload_device_resources());
}

TEST_CASE("PackAssets rejects invalid slugs and symlinked art/audio paths")
{
	TempDirGuard tmp("manaclub_pack_assets_security");
	const std::filesystem::path pack_root = tmp.dir / "pack";
	std::error_code ec;
	std::filesystem::create_directories(pack_root, ec);
	const std::string pack_dir = labrador::path_to_utf8(pack_root);

	auto app = make_headless_pack_assets_app();
	game::PackAssets assets;

	// Invalid asset slugs fail loudly before touching disk resources.
	{
		world::PackData bad = make_minimal_badges_pack("slug_test");
		bad.art_sheets.badges = "../escape";
		CHECK_THROWS_AS(assets.load(*app, pack_dir, bad), std::runtime_error);

		bad = make_minimal_badges_pack("slug_test");
		bad.audio.club_bgm = "BadSlug";
		CHECK_THROWS_AS(assets.load(*app, pack_dir, bad), std::runtime_error);

		bad = make_minimal_badges_pack("slug_test");
		bad.clubs.front().room_bgm = "a/b";
		CHECK_THROWS_AS(assets.load(*app, pack_dir, bad), std::runtime_error);

		bad = make_minimal_badges_pack("slug_test");
		bad.clubs.front().duel_bgm = "club..bad";
		CHECK_THROWS_AS(assets.load(*app, pack_dir, bad), std::runtime_error);

		bad = make_minimal_badges_pack("slug_test");
		world::RoomLayoutDef room;
		room.floor_tile_key = "../tile";
		bad.clubs.front().room = room;
		CHECK_THROWS_AS(assets.load(*app, pack_dir, bad), std::runtime_error);

		bad = make_minimal_badges_pack("slug_test");
		world::RoomLayoutDef room_table;
		room_table.table_tile_key = "UPPER_BAD";
		bad.clubs.front().room = room_table;
		CHECK_THROWS_AS(assets.load(*app, pack_dir, bad), std::runtime_error);

		bad = make_minimal_badges_pack("slug_test");
		world::NpcDef npc;
		npc.id = "npc_1";
		npc.duel_bgm = "../npc";
		bad.clubs.front().npcs.push_back(npc);
		CHECK_THROWS_AS(assets.load(*app, pack_dir, bad), std::runtime_error);

		bad = make_minimal_badges_pack("slug_test");
		world::RivalArcDef arc;
		arc.id = "arc_1";
		world::RivalStageDef stage;
		stage.id = "stage_1";
		stage.duel_bgm = "bad/stage";
		arc.stages.push_back(stage);
		bad.rival_arcs.push_back(arc);
		CHECK_THROWS_AS(assets.load(*app, pack_dir, bad), std::runtime_error);

		bad = make_minimal_badges_pack("slug_test");
		bad.has_tutorial = true;
		bad.tutorial.tutor_npc.duel_bgm = "bad tutor";
		CHECK_THROWS_AS(assets.load(*app, pack_dir, bad), std::runtime_error);
	}

	const std::filesystem::path outside_art = tmp.dir / "outside_art";
	const std::filesystem::path outside_audio = tmp.dir / "outside_audio";
	const std::filesystem::path demo_art = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "art";
	const std::filesystem::path demo_audio = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	copy_pack_asset_file(demo_art / "badges.png", outside_art / "badges.png");
	copy_pack_asset_file(demo_art / "badges.json", outside_art / "badges.json");
	copy_pack_asset_file(demo_audio / "club_bgm.ogg", outside_audio / "club_bgm.ogg");

	std::error_code dir_sym_ec;
	const std::filesystem::path sym_art_root = tmp.dir / "pack_sym_art";
	std::filesystem::create_directories(sym_art_root, ec);
	std::filesystem::create_directory_symlink(outside_art, sym_art_root / "art", dir_sym_ec);
	if (dir_sym_ec)
	{
		MESSAGE("[SKIP-ENV] Directory symlink creation unavailable on this host: ", dir_sym_ec.message());
	}
	else
	{
		const world::PackData pack = make_minimal_badges_pack("sym_art_dir");
		CHECK_THROWS_AS(
			assets.load(*app, labrador::path_to_utf8(sym_art_root), pack),
			std::runtime_error);

		const std::filesystem::path sym_audio_root = tmp.dir / "pack_sym_audio";
		std::filesystem::create_directories(sym_audio_root, ec);
		std::error_code audio_dir_sym_ec;
		std::filesystem::create_directory_symlink(
			outside_audio, sym_audio_root / "audio", audio_dir_sym_ec);
		REQUIRE_FALSE(audio_dir_sym_ec);
		world::PackData audio_pack;
		audio_pack.id = "sym_audio_dir";
		audio_pack.audio.club_bgm = "club_bgm";
		CHECK_THROWS_AS(
			assets.load(*app, labrador::path_to_utf8(sym_audio_root), audio_pack),
			std::runtime_error);
	}

	const std::filesystem::path sym_file_root = tmp.dir / "pack_sym_files";
	std::filesystem::create_directories(sym_file_root / "art", ec);
	std::filesystem::create_directories(sym_file_root / "audio", ec);
	copy_pack_asset_file(demo_art / "badges.json", sym_file_root / "art" / "badges.json");
	std::error_code file_sym_ec;
	std::filesystem::create_symlink(
		outside_art / "badges.png", sym_file_root / "art" / "badges.png", file_sym_ec);
	if (file_sym_ec)
	{
		MESSAGE("[SKIP-ENV] File symlink creation unavailable on this host: ", file_sym_ec.message());
	}
	else
	{
		std::error_code ogg_sym_ec;
		std::filesystem::create_symlink(
			outside_audio / "club_bgm.ogg", sym_file_root / "audio" / "club_bgm.ogg", ogg_sym_ec);
		REQUIRE_FALSE(ogg_sym_ec);

		world::PackData pack = make_minimal_badges_pack("sym_files");
		pack.audio.club_bgm = "club_bgm";
		REQUIRE_NOTHROW(assets.load(*app, labrador::path_to_utf8(sym_file_root), pack));
		CHECK_FALSE(assets.has_badge("badge_founders"));
		CHECK_FALSE(assets.club_bgm().valid());
	}
}

TEST_CASE("PackAssets resolves club, NPC, rival-stage, and tutorial BGM overrides and stripped stems")
{
	TempDirGuard tmp("manaclub_pack_assets_bgm");
	const std::filesystem::path demo_audio = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	const std::filesystem::path audio_dir = tmp.dir / "audio";
	for (const char* name : {
		"club_bgm", "duel_bgm", "boss_bgm", "cup_bgm", "puzzle_bgm", "victory_bgm"
	})
	{
		copy_pack_asset_file(demo_audio / (std::string(name) + ".ogg"), audio_dir / (std::string(name) + ".ogg"));
	}
	copy_pack_asset_file(demo_audio / "club_bgm.ogg", audio_dir / "club_room_alt.ogg");
	copy_pack_asset_file(demo_audio / "duel_bgm.ogg", audio_dir / "club_duel_alt.ogg");
	copy_pack_asset_file(demo_audio / "boss_bgm.ogg", audio_dir / "npc_duel_alt.ogg");
	copy_pack_asset_file(demo_audio / "cup_bgm.ogg", audio_dir / "rival_duel_alt.ogg");
	copy_pack_asset_file(demo_audio / "puzzle_bgm.ogg", audio_dir / "tutor_duel_alt.ogg");

	world::PackData pack;
	pack.id = "bgm_overrides";
	pack.audio.club_bgm = "club_bgm";
	pack.audio.duel_bgm = "duel_bgm";
	pack.audio.boss_bgm = "boss_bgm";
	pack.audio.cup_bgm = "cup_bgm";
	pack.audio.puzzle_bgm = "puzzle_bgm";
	pack.audio.victory_bgm = "victory_bgm";

	world::ClubDef club_default;
	club_default.id = "c_default";
	world::NpcDef npc_plain;
	npc_plain.id = "n_plain";
	club_default.npcs.push_back(npc_plain);
	pack.clubs.push_back(club_default);

	world::ClubDef club_custom;
	club_custom.id = "c_custom";
	club_custom.room_bgm = "club_room_alt";
	club_custom.duel_bgm = "club_duel_alt";
	world::NpcDef npc_custom;
	npc_custom.id = "n_custom";
	npc_custom.duel_bgm = "npc_duel_alt";
	world::NpcDef npc_missing;
	npc_missing.id = "n_missing";
	npc_missing.duel_bgm = "missing_npc_bgm";
	club_custom.npcs.push_back(npc_custom);
	club_custom.npcs.push_back(npc_missing);
	pack.clubs.push_back(club_custom);

	world::ClubDef club_missing;
	club_missing.id = "c_missing";
	club_missing.room_bgm = "missing_room_bgm";
	club_missing.duel_bgm = "boss_bgm"; // stripped BGM stem reused as club duel override
	world::NpcDef npc_stripped;
	npc_stripped.id = "n_stripped";
	npc_stripped.duel_bgm = "cup_bgm"; // stripped BGM stem reused as NPC duel override
	club_missing.npcs.push_back(npc_stripped);
	pack.clubs.push_back(club_missing);

	world::RivalArcDef arc;
	arc.id = "arc_1";
	world::RivalStageDef stage_custom;
	stage_custom.id = "s_custom";
	stage_custom.duel_bgm = "rival_duel_alt";
	world::RivalStageDef stage_stripped;
	stage_stripped.id = "s_stripped";
	stage_stripped.duel_bgm = "puzzle_bgm"; // stripped BGM stem reused as rival override
	world::RivalStageDef stage_missing;
	stage_missing.id = "s_missing";
	stage_missing.duel_bgm = "missing_rival_bgm";
	arc.stages.push_back(stage_custom);
	arc.stages.push_back(stage_stripped);
	arc.stages.push_back(stage_missing);
	pack.rival_arcs.push_back(arc);

	pack.has_tutorial = true;
	pack.tutorial.tutor_npc.duel_bgm = "tutor_duel_alt";

	auto app = make_headless_pack_assets_app();
	game::PackAssets assets;
	assets.load(*app, labrador::path_to_utf8(tmp.dir), pack);

	const world::ClubDef& c_default = pack.clubs[0];
	const world::ClubDef& c_custom = pack.clubs[1];
	const world::ClubDef& c_missing = pack.clubs[2];

	CHECK(assets.club_room_bgm(c_default) == assets.club_bgm());
	CHECK(assets.club_room_bgm_stem(c_default).empty());
	CHECK_FALSE(assets.club_duel_bgm(c_default).valid());
	CHECK(assets.club_duel_bgm_stem(c_default).empty());
	CHECK_FALSE(assets.npc_duel_bgm(c_default, c_default.npcs[0]).valid());
	CHECK(assets.npc_duel_bgm_stem(c_default, c_default.npcs[0]).empty());

	CHECK(assets.club_room_bgm(c_custom) == assets.music_for_stem("club_room_alt"));
	CHECK(assets.club_room_bgm_stem(c_custom) == "club_room_alt");
	CHECK(assets.club_duel_bgm(c_custom) == assets.music_for_stem("club_duel_alt"));
	CHECK(assets.club_duel_bgm_stem(c_custom) == "club_duel_alt");
	CHECK(assets.npc_duel_bgm(c_custom, c_custom.npcs[0]) == assets.music_for_stem("npc_duel_alt"));
	CHECK(assets.npc_duel_bgm_stem(c_custom, c_custom.npcs[0]) == "npc_duel_alt");
	CHECK(assets.npc_duel_bgm(c_custom, c_custom.npcs[1]) == assets.music_for_stem("club_duel_alt"));
	CHECK(assets.npc_duel_bgm_stem(c_custom, c_custom.npcs[1]) == "club_duel_alt");

	// Missing club room override falls back to pack club_bgm; stripped stems resolve cleanly.
	CHECK(assets.club_room_bgm(c_missing) == assets.club_bgm());
	CHECK(assets.club_room_bgm_stem(c_missing).empty());
	CHECK(assets.club_duel_bgm(c_missing) == assets.boss_bgm());
	CHECK(assets.club_duel_bgm_stem(c_missing) == "boss_bgm");
	CHECK(assets.npc_duel_bgm(c_missing, c_missing.npcs[0]) == assets.cup_bgm());
	CHECK(assets.npc_duel_bgm_stem(c_missing, c_missing.npcs[0]) == "cup_bgm");

	CHECK(assets.rival_stage_duel_bgm(pack.rival_arcs[0].stages[0]) == assets.music_for_stem("rival_duel_alt"));
	CHECK(assets.rival_stage_duel_bgm_stem(pack.rival_arcs[0].stages[0]) == "rival_duel_alt");
	CHECK(assets.rival_stage_duel_bgm(pack.rival_arcs[0].stages[1]) == assets.puzzle_bgm());
	CHECK(assets.rival_stage_duel_bgm_stem(pack.rival_arcs[0].stages[1]) == "puzzle_bgm");
	CHECK_FALSE(assets.rival_stage_duel_bgm(pack.rival_arcs[0].stages[2]).valid());
	CHECK(assets.rival_stage_duel_bgm_stem(pack.rival_arcs[0].stages[2]).empty());

	CHECK(assets.music_for_stem("tutor_duel_alt").valid());
	CHECK(assets.stem_for_music(assets.music_for_stem("tutor_duel_alt")) == "tutor_duel_alt");
}
#endif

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
	const auto out = game::apply_tournament_post_duel(
		save, pack, legacy, cup_mods, rules::DuelModifier::none, 1, tel);
	CHECK(out.round_summary.tournament_won_now);
	CHECK(save.modifier_cups_won == 1);
	CHECK(out.primary_toast.text.find("MOD CUP CHAMP!") != std::string::npos);
}

TEST_CASE("DesktopPrefs schema_version defaults legacy files, serializes v1, and rejects unsupported versions")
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
