#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "engine/input/gamepad_reader.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/input/mouse.h"
#include "engine/input/scripted_gamepad_source.h"
#include "engine/input/touch.h"
#include "engine/audio/audio_resources.h"
#include "engine/audio/music_stream.h"
#include "engine/core/utf8.h"
#include "engine/render/font.h"
#include "engine/render/render_resources.h"
#include "game/audio_manager.h"
#include "game/card_renderer.h"
#include "game/duel_hud.h"
#include "game/duel_layout.h"
#include "game/duel_target_flow.h"
#include "game/duel_vfx.h"
#include "game/overworld_map.h"
#include "game/pack_loader.h"
#include "game/resume_io.h"
#include "game/save_io.h"
#include "game/screen_transition.h"
#include "game/session_model.h"
#include "game/ui_input.h"
#include "game/ui_theme.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/match.h"
#include "world/bounties.h"
#include "world/campaign.h"
#include "world/deck_code.h"
#include "world/modifiers.h"

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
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
		CHECK(!room.is_hub);
		CHECK(game::is_walkable(room, room.spawn));
		CHECK(room.npcs.size() == pack.clubs[i].npcs.size());
		for (const game::RoomNpcPlacement& npc : room.npcs)
		{
			const auto adj = game::find_adjacent_walkable(room, npc.pos, room.spawn);
			REQUIRE(adj.has_value());
			if (*adj != room.spawn)
			{
				const auto path = game::find_path(room, room.spawn, *adj);
				CHECK(!path.empty());
			}
		}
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
	CHECK(std::abs(vfx.lunge_offset(7, false).y) >= 0.0f);

	vfx.spawn_projectile(labrador::Vector2F(10.0f, 10.0f), labrador::Vector2F(100.0f, 100.0f), white, 0.2f);
	vfx.spawn_floating_text(labrador::Vector2F(50.0f, 50.0f), "-3", white, 0.5f);
	vfx.spawn_burst(labrador::Vector2F(50.0f, 50.0f), white, 6, 40.0f);
	vfx.show_phase_banner("COMBAT", white, 0.5f);

	CHECK(vfx.active_projectile_count() == 1);
	CHECK(vfx.active_text_count() == 1);
	CHECK(vfx.active_particle_count() == 6);
	CHECK(vfx.has_phase_banner());

	vfx.update(0.1f, false);
	CHECK(vfx.has_phase_banner());

	vfx.update(1.0f, false);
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
	fight_spell.effect.kind = rules::EffectKind::fight;
	CHECK(game::format_card_effect_hint(fight_spell) == "FGHT");

	rules::CardDef sac_spell;
	sac_spell.type = rules::CardType::sorcery;
	sac_spell.effect.kind = rules::EffectKind::opponent_sacrifices;
	sac_spell.effect.amount = 1;
	CHECK(game::format_card_effect_hint(sac_spell) == "SAC 1");

	rules::CardDef drain_spell;
	drain_spell.type = rules::CardType::sorcery;
	drain_spell.effect.kind = rules::EffectKind::drain_life;
	drain_spell.effect.amount = 3;
	CHECK(game::format_card_effect_hint(drain_spell) == "DRN 3");

	rules::CardDef fetch_spell;
	fetch_spell.type = rules::CardType::sorcery;
	fetch_spell.effect.kind = rules::EffectKind::fetch_basic_land;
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
	sac_snap.match_state->pending_sacrifice = rules::PendingSacrifice{ 0, 0 };
	CHECK_THROWS_AS(game::validate_resume_snapshot(sac_snap, pack), std::runtime_error);

	game::ResumeSnapshot empty_fetch;
	empty_fetch.schema_version = game::current_resume_schema_version;
	empty_fetch.pack_id = pack.id;
	empty_fetch.match_state.emplace();
	empty_fetch.match_state->pending_land_fetch = rules::PendingLandFetch{ 0, {} };
	CHECK_THROWS_AS(game::validate_resume_snapshot(empty_fetch, pack), std::runtime_error);

	game::ResumeSnapshot unmatched_fetch;
	unmatched_fetch.schema_version = game::current_resume_schema_version;
	unmatched_fetch.pack_id = pack.id;
	unmatched_fetch.match_state.emplace();
	unmatched_fetch.match_state->pending_land_fetch =
		rules::PendingLandFetch{ 0, { rules::ManaColor::white } };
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

TEST_CASE("save_io exports v8 and migrates v1 through v7 backup JSONs cleanly")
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
	const std::string exported_v8 = game::serialize_campaign_save(base);
	CHECK(exported_v8.find("\"schema_version\": 8") != std::string::npos);

	const world::CampaignSave roundtrip = game::parse_campaign_save(exported_v8, "export_v8.json");
	CHECK(roundtrip.schema_version == 8);
	CHECK(roundtrip.currency == 321);
	CHECK(roundtrip.skirmishes_played == 4);
	CHECK(roundtrip.modifier_cups_won == 2);
	CHECK(roundtrip.colorblind_mode);
	CHECK_FALSE(roundtrip.rumble_enabled);
	CHECK(roundtrip.bounty_streak == 3);
	CHECK(roundtrip.pity_uncommon == 2);
	CHECK(roundtrip.pity_rare == 4);

	const std::array<std::string, 7> legacy_backups = {{
		R"({"schema_version":1,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":11,"wins":1,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[]})",
		R"({"schema_version":2,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":22,"wins":2,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false})",
		R"({"schema_version":3,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":33,"wins":3,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"lcd","reduce_motion":true,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[]})",
		R"({"schema_version":4,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":44,"wins":4,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"crt","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"fast","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2})",
		R"({"schema_version":5,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":55,"wins":5,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0})",
		R"({"schema_version":6,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":66,"wins":6,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true})",
		R"({"schema_version":7,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":77,"wins":7,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"off","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"normal","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2,"unlocked_achievement_ids":[],"active_bounties":[],"bounty_rotation_seed":42,"bounty_reroll_available":true,"bounties_completed":0,"skirmishes_played":1,"modifier_cups_won":0,"colorblind_mode":false,"rumble_enabled":true,"bounty_streak":0,"pity_uncommon":0,"pity_rare":0})"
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
		CHECK(migrated.active_bounties.size() == world::active_bounty_count);
		CHECK(migrated.custom_decks.size() == world::max_custom_deck_slots);
	}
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
		card.produces = color;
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
				r.player_exile_rect, r.player_gy_btn_rect,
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
				r.player_exile_rect, r.player_gy_btn_rect,
				r.puzzle_hint_btn, r.puzzle_reset_btn,
				r.left_action_btn, r.mid_action_btn,
				r.cycle_left_btn, r.cycle_mid_btn,
				r.ctrl_btn, r.pass_btn,
			};
			for (const labrador::RectangleF& target : touch_targets)
			{
				CHECK(target.height >= game::min_touch_target_height);
			}

			// Minimum 4px gaps between adjacent buttons on shared rows.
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
		check_mirrored_x(rh.help_btn_rect, lh.help_btn_rect);
		check_mirrored_x(rh.log_btn_rect, lh.log_btn_rect);
		check_mirrored_x(rh.menu_btn_rect, lh.menu_btn_rect);
		check_mirrored_x(rh.stack_badge_rect, lh.stack_badge_rect);
		check_mirrored_x(rh.undo_tap_rect, lh.undo_tap_rect);
		check_mirrored_x(rh.player_life_rect, lh.player_life_rect);
		check_mirrored_x(rh.player_gy_btn_rect, lh.player_gy_btn_rect);
		check_mirrored_x(rh.puzzle_hint_btn, lh.puzzle_hint_btn);
		check_mirrored_x(rh.puzzle_reset_btn, lh.puzzle_reset_btn);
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
		bolt.effect = rules::SpellEffect{ rules::EffectKind::deal_damage, 3, 0, 0, rules::EffectTarget::any };
		catalog.add(bolt);
	}
	{
		rules::CardDef fb_bolt;
		fb_bolt.id = "t_fb_bolt";
		fb_bolt.name = "Test Flash Bolt";
		fb_bolt.cost = rules::parse_mana_cost("R");
		fb_bolt.flashback_cost = rules::parse_mana_cost("2R");
		fb_bolt.type = rules::CardType::sorcery;
		fb_bolt.effect = rules::SpellEffect{ rules::EffectKind::deal_damage, 2, 0, 0, rules::EffectTarget::any };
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
		opt0.effect = rules::SpellEffect{ rules::EffectKind::deal_damage, 2, 0, 0, rules::EffectTarget::creature };
		rules::ModalOption opt1;
		opt1.label = "Draw one";
		opt1.effect = rules::SpellEffect{ rules::EffectKind::draw_cards, 1 };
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
		flare.effect = eff;
		catalog.add(flare);
	}
	{
		rules::CardDef sac_draw;
		sac_draw.id = "t_sac_draw";
		sac_draw.name = "Test Sac Draw";
		sac_draw.cost = rules::parse_mana_cost("1B");
		sac_draw.type = rules::CardType::sorcery;
		sac_draw.additional_cost = rules::AdditionalCostDef{ rules::AdditionalCostKind::sacrifice_creature, 1 };
		sac_draw.effect = rules::SpellEffect{ rules::EffectKind::draw_cards, 2 };
		catalog.add(sac_draw);
	}
	{
		rules::CardDef disc_draw;
		disc_draw.id = "t_disc_draw";
		disc_draw.name = "Test Discard Draw";
		disc_draw.cost = rules::parse_mana_cost("1R");
		disc_draw.type = rules::CardType::sorcery;
		disc_draw.additional_cost = rules::AdditionalCostDef{ rules::AdditionalCostKind::discard_card, 1 };
		disc_draw.effect = rules::SpellEffect{ rules::EffectKind::draw_cards, 2 };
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
		s1.init(root.string(), true);
		CHECK(s1.active_pack_id == pack_a);
		CHECK_FALSE(s1.has_warning());
		CHECK_FALSE(s1.has_existing_save);
		CHECK_FALSE(s1.has_resume_snapshot);

		game::SessionModel s2;
		s2.init(root.string(), true);
		const std::uint64_t r1a = s1.next_rng_seed();
		const std::uint64_t r1b = s1.next_rng_seed();
		CHECK(r1a != r1b);
		CHECK(r1a == s2.next_rng_seed());
		CHECK(r1b == s2.next_rng_seed());

		game::SessionModel direct;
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
		s_corrupt.init(root.string(), false);
		CHECK(s_corrupt.active_pack_id == pack_a);
		REQUIRE(s_corrupt.has_warning());
		const std::string w_corrupt = s_corrupt.take_warning();
		CHECK(w_corrupt.find("active_pack.json") != std::string::npos);
		CHECK_FALSE(s_corrupt.has_warning());

		// Active pack pointing to quarantined pack skips it and warns.
		write_text_file(root / "active_pack.json", R"({"active_pack":"tst_sm_q"})");
		game::SessionModel s_q;
		s_q.init(root.string(), false);
		CHECK(s_q.active_pack_id == pack_a);
		const std::string w_q = s_q.take_warning();
		CHECK(w_q.find("quarantined") != std::string::npos);
		CHECK(w_q.find(pack_q) != std::string::npos);

		// Active pack pointing to manifest-valid pack with missing data files falls back and warns.
		write_text_file(root / "active_pack.json", R"({"active_pack":"tst_sm_bad"})");
		game::SessionModel s_bad;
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
		s_demo.init(root.string(), false);
		CHECK(s_demo.active_pack_id == "demo");
		CHECK(s_demo.has_warning());
	}

	SUBCASE("switch_pack is transactional and rejects unknown, quarantined, and broken packs")
	{
		write_text_file(root / "active_pack.json", R"({"active_pack":"tst_sm_a"})");
		game::SessionModel s;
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
		plains.produces = rules::ManaColor::white;
		catalog.add(plains);
		rules::CardDef island = plains;
		island.id = "island"; island.name = "Island";
		island.produces = rules::ManaColor::blue;
		catalog.add(island);
		rules::CardDef swamp = plains;
		swamp.id = "swamp"; swamp.name = "Swamp";
		swamp.produces = rules::ManaColor::black;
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
		mountain.produces = rules::ManaColor::red;
		catalog.add(mountain);

		rules::CardDef ward_bear;
		ward_bear.id = "ward_bear"; ward_bear.name = "Ward Bear"; ward_bear.type = rules::CardType::creature;
		ward_bear.power = 2; ward_bear.toughness = 2; ward_bear.ward_cost = 2;
		catalog.add(ward_bear);

		rules::CardDef x_burn;
		x_burn.id = "x_burn"; x_burn.name = "X Burn"; x_burn.type = rules::CardType::instant;
		x_burn.cost = rules::parse_mana_cost("R");
		x_burn.has_x_cost = true;
		x_burn.effect = rules::SpellEffect{ rules::EffectKind::deal_damage, 0, 0, 0, rules::EffectTarget::creature, {} };
		catalog.add(x_burn);

		rules::CardDef bolt;
		bolt.id = "bolt"; bolt.name = "Bolt"; bolt.type = rules::CardType::instant;
		bolt.cost = rules::parse_mana_cost("R");
		bolt.effect = rules::SpellEffect{ rules::EffectKind::deal_damage, 3, 0, 0, rules::EffectTarget::any, {} };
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
		ms.pending_land_fetch = fetch;

		const std::string json = game::serialize_resume_snapshot(snap);
		const game::ResumeSnapshot parsed = game::parse_resume_snapshot(json, "test_resume.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(parsed, pack));
		REQUIRE(parsed.match_state.has_value());
		REQUIRE(parsed.match_state->players[0].graveyard_ids == std::vector<int>{ 12 });
		REQUIRE(parsed.match_state->pending_land_fetch.has_value());
		CHECK(parsed.match_state->pending_land_fetch->after_effects.size() == 1u);
		CHECK(parsed.match_state->pending_land_fetch->after_target.kind == rules::TargetKind::player);
		CHECK(parsed.match_state->pending_land_fetch->after_source_label == "Scout");
		CHECK(parsed.match_state->pending_land_fetch->after_target_card_id == pack.cards.front().id);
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
