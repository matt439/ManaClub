#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "game/card_renderer.h"
#include "game/duel_layout.h"
#include "game/duel_vfx.h"
#include "game/overworld_map.h"
#include "game/pack_loader.h"
#include "game/resume_io.h"
#include "game/save_io.h"
#include "world/bounties.h"
#include "world/campaign.h"
#include "world/deck_code.h"
#include "world/modifiers.h"

#include <array>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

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

TEST_CASE("save_io exports v5 and migrates v1 through v4 backup JSONs cleanly")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::CampaignSave base = world::make_new_game_save(pack, pack.starter_deck_ids.front());
	base.currency = 321;
	base.skirmishes_played = 4;
	base.modifier_cups_won = 2;
	const std::string exported_v5 = game::serialize_campaign_save(base);
	CHECK(exported_v5.find("\"schema_version\": 5") != std::string::npos);

	const world::CampaignSave roundtrip = game::parse_campaign_save(exported_v5, "export_v5.json");
	CHECK(roundtrip.schema_version == 5);
	CHECK(roundtrip.currency == 321);
	CHECK(roundtrip.skirmishes_played == 4);
	CHECK(roundtrip.modifier_cups_won == 2);

	const std::array<std::string, 4> legacy_backups = {{
		R"({"schema_version":1,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":11,"wins":1,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[]})",
		R"({"schema_version":2,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":22,"wins":2,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false})",
		R"({"schema_version":3,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":33,"wins":3,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"lcd","reduce_motion":true,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[]})",
		R"({"schema_version":4,"pack_id":"demo","selected_deck_id":"ember_vanguard","currency":44,"wins":4,"losses":0,"draws":0,"defeated_npc_ids":[],"earned_badge_club_ids":[],"collection":{},"custom_decks":[],"active_deck_slot":0,"pending_bonus_boosters":[],"champion_defeated":false,"sfx_volume":0.7,"music_volume":0.5,"muted":false,"display_filter":"crt","reduce_motion":false,"tournaments_won":1,"best_tournament_round":4,"current_win_streak":2,"best_win_streak":3,"total_damage_dealt":50,"total_spells_cast":12,"total_creatures_summoned":9,"rematch_defeated_npc_ids":[],"ai_speed":"fast","solved_puzzle_ids":[],"limited_runs_completed":1,"limited_trophies":0,"best_limited_wins":2})"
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
		CHECK(migrated.active_bounties.size() == world::active_bounty_count);
		CHECK(migrated.custom_decks.size() == world::max_custom_deck_slots);
	}
}
