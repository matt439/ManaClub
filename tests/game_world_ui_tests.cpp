#include "tests/game_test_helpers.h"

using namespace manaclub;
using namespace manaclub::game_test;

TEST_CASE(
	"Hub room contains all 10 interactive stations orthogonally adjacent and reachable via BFS")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());
	const game::ClubRoom hub = game::build_hub_room(pack, save);

	CHECK(hub.is_hub);
	CHECK(hub.spawn == game::GridPos{4, 6});
	CHECK(game::is_walkable(hub, hub.spawn));
	CHECK(hub.stations.size() == 10);

	std::set<game::RoomStationKind> kinds;
	std::map<game::RoomStationKind, game::GridPos> positions;
	for (const game::RoomStation& st : hub.stations)
	{
		kinds.insert(st.kind);
		positions.insert_or_assign(st.kind, st.pos);

		// Confirm at least one orthogonal neighbor is walkable.
		constexpr std::array<game::GridPos, 4> ortho = {{{0, -1}, {0, 1}, {-1, 0}, {1, 0}}};
		bool has_walkable_neighbor = false;
		for (const game::GridPos d : ortho)
		{
			if (game::is_walkable(hub, game::GridPos{st.pos.x + d.x, st.pos.y + d.y}))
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
	CHECK(kinds.count(game::RoomStationKind::spire) == 1);

	CHECK(positions[game::RoomStationKind::trophy_plinth] == game::GridPos{4, 1});
	CHECK(positions[game::RoomStationKind::shop] == game::GridPos{2, 1});
	CHECK(positions[game::RoomStationKind::deck_pc] == game::GridPos{6, 1});
	CHECK(positions[game::RoomStationKind::limited] == game::GridPos{1, 3});
	CHECK(positions[game::RoomStationKind::puzzles] == game::GridPos{7, 3});
	CHECK(positions[game::RoomStationKind::tournament] == game::GridPos{2, 5});
	CHECK(positions[game::RoomStationKind::club_directory] == game::GridPos{6, 5});
	CHECK(positions[game::RoomStationKind::bounties] == game::GridPos{1, 6});
	CHECK(positions[game::RoomStationKind::skirmish] == game::GridPos{7, 6});
	CHECK(positions[game::RoomStationKind::spire] == game::GridPos{3, 3});

	// Verify ZERO trapped 1x1 pockets: every walkable tile in the Hub must be
	// reachable from spawn via orthogonal BFS (including {2, 6}).
	CHECK(game::is_walkable(hub, game::GridPos{2, 6}));
	std::set<std::pair<int, int>> visited;
	std::vector<game::GridPos> queue;
	visited.insert({hub.spawn.x, hub.spawn.y});
	queue.push_back(hub.spawn);
	for (std::size_t q = 0; q < queue.size(); ++q)
	{
		const game::GridPos cur = queue[q];
		constexpr std::array<game::GridPos, 4> ortho = {{{0, -1}, {0, 1}, {-1, 0}, {1, 0}}};
		for (const game::GridPos d : ortho)
		{
			const game::GridPos next{cur.x + d.x, cur.y + d.y};
			if (game::is_walkable(hub, next) && visited.insert({next.x, next.y}).second)
			{
				queue.push_back(next);
			}
		}
	}
	for (int y = 0; y < game::overworld_room_height; ++y)
	{
		for (int x = 0; x < game::overworld_room_width; ++x)
		{
			const game::GridPos pos{x, y};
			if (game::is_walkable(hub, pos))
			{
				CHECK(visited.count({pos.x, pos.y}) == 1u);
			}
		}
	}

	// Verify no two station label boxes overlap (mirroring ClubOverworldState layout).
	std::vector<labrador::RectangleF> label_rects;
	label_rects.reserve(hub.stations.size());
	for (const game::RoomStation& st : hub.stations)
	{
		const float rx = static_cast<float>(st.pos.x) * game::overworld_tile_px;
		const float ry = static_cast<float>(st.pos.y) * game::overworld_tile_px;
		const float lbl_y = (ry < 42.0f) ? (ry + 22.0f) : (ry - 8.0f);
		label_rects.push_back(labrador::RectangleF(rx - 6.0f, lbl_y, 44.0f, 11.0f));
	}
	check_pairwise_disjoint(label_rects);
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
	const std::filesystem::path audio_dir = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	labrador::AudioDevice device;
	labrador::AudioResources resources;
	const auto club_stream_h =
		device.open_music_stream(labrador::path_to_utf8(audio_dir / "club_bgm.ogg"));
	const auto duel_stream_h =
		device.open_music_stream(labrador::path_to_utf8(audio_dir / "duel_bgm.ogg"));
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

	for (const rules::AiDifficulty diff :
		 {rules::AiDifficulty::rookie, rules::AiDifficulty::veteran, rules::AiDifficulty::master})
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
			const bool ref_acted = rules::apply_ai_decision(ref_state, catalog, actor, expected);

			rules::AiThinkJob job;
			std::string bud_summary;
			bool complete = false;
			bool bud_acted = false;
			int ticks = 0;
			while (!complete && ticks < 2048)
			{
				bud_acted = rules::step_ai_budgeted(bud_state, catalog, actor, job, 1, &bud_summary,
													diff, &complete);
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

			if (saw_post_mulligan && saw_combat && saw_multi_tick && max_turn_seen >= 2 &&
				ply >= 20)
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

TEST_CASE(
	"6-Lesson Interactive Academy presets are pack-agnostic, deterministic, and fall back cleanly")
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

			const std::string hint =
				game::academy_lesson_hint_for_state(p.id, built, match, catalog, false, false);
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
				if (perm.controller == 0 && def != nullptr &&
					def->type == rules::CardType::creature)
				{
					return perm.instance_id;
				}
			}
			return 0;
		};
		auto swing_all_this_turn = [&](rules::MatchState& m)
		{
			const int start_turn = m.turn_number;
			for (int step = 0; step < 64 && !rules::match_over(m) && m.turn_number == start_turn;
				 ++step)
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
			rules::MatchState m =
				game::create_academy_lesson_match(pack, game::AcademyLessonId::basics_combat, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("land") != std::string::npos);
			swing_all_this_turn(m);
			CHECK(rules::match_over(m));
			CHECK(m.winner == 0);
			CHECK(m.turn_number <= bp.turn_limit);
		}

		// 2. stack_instants: respond with instant, verify LIFO/RESOLVE/survive hints, survive
		// turn 1.
		{
			game::AcademyLessonPreset bp;
			rules::MatchState m =
				game::create_academy_lesson_match(pack, game::AcademyLessonId::stack_instants, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("Cast your instant") != std::string::npos);
			const int creature_id = find_owned_creature(m);
			REQUIRE(creature_id != 0);
			REQUIRE_FALSE(m.players[0].hand.empty());
			rules::CastOptions opts;
			opts.target = rules::Target{rules::TargetKind::permanent, creature_id};
			REQUIRE(rules::cast_spell(m, catalog, 0, 0, opts));
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("RESOLVE") != std::string::npos);
			resolve_stack(m);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("PASS to survive") != std::string::npos);
			const std::vector<int> no_attackers;
			for (int step = 0; step < 64 && !rules::match_over(m) && m.turn_number <= bp.turn_limit;
				 ++step)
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
			rules::MatchState m =
				game::create_academy_lesson_match(pack, game::AcademyLessonId::equipment_auras, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("Cast your Aura") != std::string::npos);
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
			aura_opts.target = rules::Target{rules::TargetKind::permanent, creature_id};
			REQUIRE(rules::cast_spell(m, catalog, 0, aura_idx, aura_opts));
			resolve_stack(m);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("Equip your creature") != std::string::npos);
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

		// 4. modal_cycling: modal mode 0 -> cycle hint -> cycle -> lethal attack within turn_limit
		// (2).
		{
			game::AcademyLessonPreset bp;
			rules::MatchState m =
				game::create_academy_lesson_match(pack, game::AcademyLessonId::modal_cycling, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("modal spell") != std::string::npos);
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
			modal_opts.target = rules::Target{rules::TargetKind::permanent, creature_id};
			REQUIRE(rules::cast_spell(m, catalog, 0, modal_idx, modal_opts));
			resolve_stack(m);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("Cycle card") != std::string::npos);
			std::size_t cycle_idx = 0u;
			bool found_cycle = false;
			for (std::size_t idx = 0u; idx < m.players[0].hand.size(); ++idx)
			{
				const rules::CardDef* cd = catalog.find(m.players[0].hand[idx]);
				if (cd != nullptr && cd->cycling_cost.has_value() &&
					rules::can_cycle_card(m, catalog, 0, idx))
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

		// 5. graveyard_flashback: Flashback hint -> cast from graveyard -> lethal attack within
		// turn_limit (1).
		{
			game::AcademyLessonPreset bp;
			rules::MatchState m = game::create_academy_lesson_match(
				pack, game::AcademyLessonId::graveyard_flashback, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("Flashback") != std::string::npos);
			REQUIRE_FALSE(m.players[0].graveyard.empty());
			rules::CastOptions fb_opts;
			fb_opts.target = rules::Target{rules::TargetKind::player, 1};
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
			rules::MatchState m =
				game::create_academy_lesson_match(pack, game::AcademyLessonId::sagas_triggers, bp);
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("Cast Saga") != std::string::npos);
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
			CHECK(game::academy_lesson_hint_for_state(bp.id, bp, m, catalog, false, false)
					  .find("Advance turn") != std::string::npos);
			for (int turn_idx = 0; turn_idx < bp.turn_limit && !rules::match_over(m); ++turn_idx)
			{
				swing_all_this_turn(m);
				for (int step = 0; step < 64 && !rules::match_over(m) && m.active_player != 0;
					 ++step)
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
		land.produces_colors = {rules::ManaColor::white};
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
				for (int step = 0; step < 64 && !rules::match_over(match) &&
								   match.turn_number <= built.turn_limit;
					 ++step)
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
				for (int step = 0; step < 64 && !rules::match_over(match) &&
								   match.turn_number <= built.turn_limit;
					 ++step)
				{
					if (rules::needs_attacker_declaration(match) && match.active_player == 0)
					{
						std::vector<int> atk;
						for (const rules::Permanent& perm : match.battlefield)
						{
							if (perm.controller == 0 &&
								rules::can_attack(match, perm, mini_catalog))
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

		CHECK(hub.stations.size() == 10u);
		REQUIRE(hub.visitors.size() == 2u);

		std::set<world::HubVisitorKind> kinds;
		std::set<std::pair<int, int>> occupied;
		for (const game::RoomStation& st : hub.stations)
		{
			occupied.insert({st.pos.x, st.pos.y});
		}
		occupied.insert({hub.spawn.x, hub.spawn.y});
		occupied.insert({hub.door_bottom.x, hub.door_bottom.y});
		occupied.insert({hub.door_left.x, hub.door_left.y});
		occupied.insert({hub.door_right.x, hub.door_right.y});

		for (const game::RoomVisitorPlacement& v : hub.visitors)
		{
			kinds.insert(v.kind);
			CHECK(game::in_room_bounds(v.pos));
			CHECK(occupied.insert({v.pos.x, v.pos.y}).second);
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

	SUBCASE("secret challengers stay hidden until unlocked, preserve dais, honor secret_slot, and "
			"map ClubProps")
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
		secret.ambient_lines = {"Echo one.", "Echo two."};
		world::NpcUnlockCondition cond;
		cond.min_badges = 2;
		cond.hidden_until_unlocked = true;
		secret.unlock_condition = cond;
		secret.secret_slot = world::RoomNpcSlotDef{6, 2, world::FacingDirection::left};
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
			if (p.pos == game::GridPos{4, 2} && !p.is_rival &&
				club.npcs[p.npc_index].id == visible_boss_id)
			{
				dais_is_visible_boss = true;
			}
		}
		CHECK_FALSE(saw_secret);
		CHECK(dais_is_visible_boss);

		// Authored ClubProp is placed and mapped cleanly.
		CHECK(game::map_club_prop_kind(world::ClubPropKind::bookshelf) ==
			  game::RoomPropKind::bookshelf);
		CHECK(game::map_club_prop_kind(world::ClubPropKind::chalkboard) ==
			  game::RoomPropKind::rule_board);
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
				CHECK(prop.pos == game::GridPos{6, 1});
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
		CHECK(placed_secret->pos == game::GridPos{6, 2});
		CHECK(placed_secret->facing == game::FacingDir::left);
		CHECK_FALSE(placed_secret->ambient_line.empty());
		const auto adj =
			game::find_adjacent_walkable(unlocked_room, placed_secret->pos, unlocked_room.spawn);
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
		club.npcs.back().secret_slot = world::RoomNpcSlotDef{0, 0, world::FacingDirection::down};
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
		CHECK(fallback_secret->pos != game::GridPos{0, 0});
		CHECK(game::find_adjacent_walkable(fallback_room, fallback_secret->pos, fallback_room.spawn)
				  .has_value());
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

	SUBCASE("create_sandbox_match honors life, opening hand, starting lands, skip_mulligan, "
			"goldfish, and determinism")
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
				if (perm.controller == 0)
					++lands0;
				else if (perm.controller == 1)
					++lands1;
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

		auto bad = base;
		bad.starting_player = 2;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::out_of_range);
		bad = base;
		bad.max_creature_slots = 0;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base;
		bad.max_support_slots = 0;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base;
		bad.starting_life = 0;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base;
		bad.opening_hand_size = -1;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base;
		bad.opening_hand_size = 8;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base;
		bad.starting_lands_0 = -1;
		CHECK_THROWS_AS((void)rules::create_sandbox_match(bad, catalog), std::invalid_argument);
		bad = base;
		bad.starting_lands_1 = -1;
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
			MESSAGE(
				"[SKIP-NON-NULL] Skipping null-renderer spectator HUD check on non-null backend");
			return;
		}
		const game::PaletteColours pal;

		auto render_top = [&](const game::DuelHudTopBarModel& m)
		{
			renderer.begin_frame();
			renderer.set_view_count(1);
			labrador::DrawList list = renderer.view(0);
			game::draw_duel_top_bar(list, resources, mono_font, small_font, nullptr, layout, pal,
									m);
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

		// Center bar: spectator_mode switches owner label "YOU"/"OPP" (3 chars) to "S0"/"S1" (2
		// chars).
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
		plr.draw_avatar_chip = [](labrador::DrawList&, const labrador::RenderResources&,
								  labrador::FontHandle, const game::PackAssets*, std::string_view,
								  std::string_view fallback_name, const labrador::RectangleF&,
								  const game::PaletteColours&, const void* ctx)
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

TEST_CASE(
	"create_tutorial_match and tutorial_hint_for_pack integrate demo tutorial.json and fallbacks")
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
	const auto find_hand_slot = [](const rules::MatchState& state,
								   std::string_view card_id) -> std::size_t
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
	REQUIRE(rules::cast_spell(tut_match, catalog, 0, bolt_idx,
							  rules::Target{rules::TargetKind::player, 1}));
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
	REQUIRE(rules::cast_spell(tut_match, catalog, 0, rally_idx,
							  rules::Target{rules::TargetKind::permanent, ward_guard_id}));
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
	while (!rules::match_over(tut_match) && tut_match.phase != rules::Phase::combat_attackers &&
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
	scry_prompt.cards = {"demo_plains"};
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
	const rules::MatchState lesson2_match = game::create_tutorial_match(
		pack, game::TutorialLesson::keywords_and_blocking, lesson2_setup);
	CHECK(lesson2_setup.lesson == game::TutorialLesson::keywords_and_blocking);
	CHECK(lesson2_match.phase == rules::Phase::mulligan);
	CHECK(lesson2_match.players[0].hand.size() == 7u);
	CHECK(lesson2_match.players[1].hand.size() == 7u);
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
	const auto forest_colors = compute_deck_colors({"demo_forest"});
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
	save.earned_badge_club_ids = {"founders_hall"};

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
	CHECK(std::find(quest_res.quests.newly_completed_ids.begin(),
					quest_res.quests.newly_completed_ids.end(),
					"q_verdant_bloom") != quest_res.quests.newly_completed_ids.end());
}

TEST_CASE("AudioManager tracks custom BGM override stems across lazy load, rebind, and reset")
{
	const std::filesystem::path audio_dir = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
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
	opts.window_class_name = L"ManaClubGameTestsPackAssets" + std::to_wstring(class_counter);
	opts.window_title = L"ManaClubGameTests";
	opts.client_size = labrador::Vector2I(320, 200);
	opts.visible = false;
	auto app = std::make_unique<labrador::Application>(opts);
	app->initialize();
	return app;
}

void copy_pack_asset_file(const std::filesystem::path& src, const std::filesystem::path& dst)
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
		   "      \"name\": \"" +
		   frame_name +
		   "\",\n"
		   "      \"position\": { \"x\": 0, \"y\": 0 },\n"
		   "      \"size\": { \"w\": " +
		   std::to_string(w) + ", \"h\": " + std::to_string(h) +
		   " }\n"
		   "    }\n"
		   "  ],\n"
		   "  \"animation_strips\": []\n"
		   "}\n";
}
} // namespace

TEST_CASE("PackAssets loads demo assets, resolves fallbacks, and guards invalid draw calls")
{
	auto app = make_headless_pack_assets_app();
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	game::PackAssets assets;
	assets.load(*app, MANACLUB_DEMO_PACK_DIR, pack);

	REQUIRE_FALSE(pack.cards.empty());
	REQUIRE_FALSE(pack.clubs.empty());
	REQUIRE_FALSE(pack.clubs.front().npcs.empty());

	const std::string first_card_key =
		!pack.cards.front().art.empty() ? pack.cards.front().art : pack.cards.front().id;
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

TEST_CASE(
	"PackAssets supports custom card_back/card_frames, shared sheets, and missing-asset fallbacks")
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
		CHECK(assets.draw_card_back(list, resources, "",
									labrador::RectangleF(0.0f, 0.0f, 24.0f, 24.0f)));
		CHECK(assets.draw_card_frame(list, resources, "default",
									 labrador::RectangleF(0.0f, 0.0f, 24.0f, 24.0f)));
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
	const std::filesystem::path demo_audio =
		std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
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
	const std::filesystem::path demo_audio =
		std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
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
		write_text_file(bad_json_dir / "art" / "alpha_ok.json",
						make_single_frame_sheet_json("ok_frame", 0, 16));
		world::PackData bad_pack = make_minimal_badges_pack("rb_bad_json");
		bad_pack.art_sheets.card_art = "alpha_ok";
		bad_pack.art_sheets.badges.clear();
		CHECK_THROWS_AS(assets.load(*app, labrador::path_to_utf8(bad_json_dir), bad_pack),
						std::runtime_error);
		check_live_intact();

		write_text_file(bad_json_dir / "art" / "alpha_ok.json",
						"{ \"sprite_frames\": [], \"animation_strips\": [], \"unexpected\": 1 }");
		CHECK_THROWS_AS(assets.load(*app, labrador::path_to_utf8(bad_json_dir), bad_pack),
						std::runtime_error);
		check_live_intact();
	}

	SUBCASE("corrupt PNG after staging valid sheet rolls back and allows later valid reload")
	{
		const std::filesystem::path bad_png_dir = tmp.dir / "bad_png";
		copy_pack_asset_file(demo_art / "badges.png", bad_png_dir / "art" / "alpha_ok.png");
		write_text_file(bad_png_dir / "art" / "alpha_ok.json",
						make_single_frame_sheet_json("ok_frame", 24, 24));
		write_text_file(bad_png_dir / "art" / "zeta_bad.png", "not a png");
		write_text_file(bad_png_dir / "art" / "zeta_bad.json",
						make_single_frame_sheet_json("bad_frame", 16, 16));

		world::PackData bad_pack;
		bad_pack.id = "rb_bad_png";
		bad_pack.art_sheets.card_art = "alpha_ok";
		bad_pack.art_sheets.badges = "zeta_bad";
		CHECK_THROWS_AS(assets.load(*app, labrador::path_to_utf8(bad_png_dir), bad_pack),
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
		write_text_file(bad_ogg_dir / "art" / "alpha_ok.json",
						make_single_frame_sheet_json("ok_frame", 24, 24));
		copy_pack_asset_file(demo_audio / "club_bgm.ogg", bad_ogg_dir / "audio" / "aaa_ok.ogg");
		write_text_file(bad_ogg_dir / "audio" / "zzz_bad.ogg", "not an ogg stream");

		world::PackData bad_pack;
		bad_pack.id = "rb_bad_ogg";
		bad_pack.art_sheets.card_art = "alpha_ok";
		bad_pack.audio.club_bgm = "aaa_ok";
		bad_pack.audio.duel_bgm = "zzz_bad";
		CHECK_THROWS_AS(assets.load(*app, labrador::path_to_utf8(bad_ogg_dir), bad_pack),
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
	const std::filesystem::path demo_audio =
		std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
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
	write_text_file(tmp.dir / "art" / "sheet_v2.json",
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
	const std::filesystem::path demo_audio =
		std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	copy_pack_asset_file(demo_art / "badges.png", outside_art / "badges.png");
	copy_pack_asset_file(demo_art / "badges.json", outside_art / "badges.json");
	copy_pack_asset_file(demo_audio / "club_bgm.ogg", outside_audio / "club_bgm.ogg");

	std::error_code dir_sym_ec;
	const std::filesystem::path sym_art_root = tmp.dir / "pack_sym_art";
	std::filesystem::create_directories(sym_art_root, ec);
	std::filesystem::create_directory_symlink(outside_art, sym_art_root / "art", dir_sym_ec);
	if (dir_sym_ec)
	{
		MESSAGE("[SKIP-ENV] Directory symlink creation unavailable on this host: ",
				dir_sym_ec.message());
	}
	else
	{
		const world::PackData pack = make_minimal_badges_pack("sym_art_dir");
		CHECK_THROWS_AS(assets.load(*app, labrador::path_to_utf8(sym_art_root), pack),
						std::runtime_error);

		const std::filesystem::path sym_audio_root = tmp.dir / "pack_sym_audio";
		std::filesystem::create_directories(sym_audio_root, ec);
		std::error_code audio_dir_sym_ec;
		std::filesystem::create_directory_symlink(outside_audio, sym_audio_root / "audio",
												  audio_dir_sym_ec);
		REQUIRE_FALSE(audio_dir_sym_ec);
		world::PackData audio_pack;
		audio_pack.id = "sym_audio_dir";
		audio_pack.audio.club_bgm = "club_bgm";
		CHECK_THROWS_AS(assets.load(*app, labrador::path_to_utf8(sym_audio_root), audio_pack),
						std::runtime_error);
	}

	const std::filesystem::path sym_file_root = tmp.dir / "pack_sym_files";
	std::filesystem::create_directories(sym_file_root / "art", ec);
	std::filesystem::create_directories(sym_file_root / "audio", ec);
	copy_pack_asset_file(demo_art / "badges.json", sym_file_root / "art" / "badges.json");
	std::error_code file_sym_ec;
	std::filesystem::create_symlink(outside_art / "badges.png",
									sym_file_root / "art" / "badges.png", file_sym_ec);
	if (file_sym_ec)
	{
		MESSAGE("[SKIP-ENV] File symlink creation unavailable on this host: ",
				file_sym_ec.message());
	}
	else
	{
		std::error_code ogg_sym_ec;
		std::filesystem::create_symlink(outside_audio / "club_bgm.ogg",
										sym_file_root / "audio" / "club_bgm.ogg", ogg_sym_ec);
		REQUIRE_FALSE(ogg_sym_ec);

		world::PackData pack = make_minimal_badges_pack("sym_files");
		pack.audio.club_bgm = "club_bgm";
		REQUIRE_NOTHROW(assets.load(*app, labrador::path_to_utf8(sym_file_root), pack));
		CHECK_FALSE(assets.has_badge("badge_founders"));
		CHECK_FALSE(assets.club_bgm().valid());
	}
}

TEST_CASE(
	"PackAssets resolves club, NPC, rival-stage, and tutorial BGM overrides and stripped stems")
{
	TempDirGuard tmp("manaclub_pack_assets_bgm");
	const std::filesystem::path demo_audio =
		std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	const std::filesystem::path audio_dir = tmp.dir / "audio";
	for (const char* name :
		 {"club_bgm", "duel_bgm", "boss_bgm", "cup_bgm", "puzzle_bgm", "victory_bgm"})
	{
		copy_pack_asset_file(demo_audio / (std::string(name) + ".ogg"),
							 audio_dir / (std::string(name) + ".ogg"));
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
	CHECK(assets.npc_duel_bgm(c_custom, c_custom.npcs[1]) ==
		  assets.music_for_stem("club_duel_alt"));
	CHECK(assets.npc_duel_bgm_stem(c_custom, c_custom.npcs[1]) == "club_duel_alt");

	// Missing club room override falls back to pack club_bgm; stripped stems resolve cleanly.
	CHECK(assets.club_room_bgm(c_missing) == assets.club_bgm());
	CHECK(assets.club_room_bgm_stem(c_missing).empty());
	CHECK(assets.club_duel_bgm(c_missing) == assets.boss_bgm());
	CHECK(assets.club_duel_bgm_stem(c_missing) == "boss_bgm");
	CHECK(assets.npc_duel_bgm(c_missing, c_missing.npcs[0]) == assets.cup_bgm());
	CHECK(assets.npc_duel_bgm_stem(c_missing, c_missing.npcs[0]) == "cup_bgm");

	CHECK(assets.rival_stage_duel_bgm(pack.rival_arcs[0].stages[0]) ==
		  assets.music_for_stem("rival_duel_alt"));
	CHECK(assets.rival_stage_duel_bgm_stem(pack.rival_arcs[0].stages[0]) == "rival_duel_alt");
	CHECK(assets.rival_stage_duel_bgm(pack.rival_arcs[0].stages[1]) == assets.puzzle_bgm());
	CHECK(assets.rival_stage_duel_bgm_stem(pack.rival_arcs[0].stages[1]) == "puzzle_bgm");
	CHECK_FALSE(assets.rival_stage_duel_bgm(pack.rival_arcs[0].stages[2]).valid());
	CHECK(assets.rival_stage_duel_bgm_stem(pack.rival_arcs[0].stages[2]).empty());

	CHECK(assets.music_for_stem("tutor_duel_alt").valid());
	CHECK(assets.stem_for_music(assets.music_for_stem("tutor_duel_alt")) == "tutor_duel_alt");
}
#endif

TEST_CASE("Demo Beat Sheets select in priority order and branching quests enforce exclusivity")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	REQUIRE_FALSE(pack.beat_sheets.empty());
	REQUIRE(pack.quests.size() >= 7u);

	world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());

	world::BeatContext ctx;
	ctx.badges_earned = world::earned_regular_badge_count(save, pack);
	ctx.champion_defeated = save.champion_defeated;
	ctx.spire_clears = save.spire_clears;
	ctx.story_flags = save.story_flags;
	ctx.completed_quest_ids = save.completed_quest_ids;

	// Hub entry picks the highest-priority unseen hub beat first.
	const world::BeatSheetDef* hub_beat =
		world::select_next_beat(pack.beat_sheets, "", save.seen_beat_ids, ctx);
	REQUIRE(hub_beat != nullptr);
	CHECK(hub_beat->id == "beat_hub_welcome");
	REQUIRE(hub_beat->steps.size() >= 2u);
	REQUIRE(hub_beat->steps[1].choices.size() == 2u);

	// Marking the beat seen removes it from future Hub selections.
	save.seen_beat_ids.push_back(hub_beat->id);
	world::set_story_flag(save, hub_beat->steps[1].choices[0].sets_story_flag, true);
	CHECK(world::has_story_flag(save, "flag_style_bold"));
	CHECK(world::select_next_beat(pack.beat_sheets, "", save.seen_beat_ids, ctx) == nullptr);

	// Branching quest pair enforces prerequisite before allowing either branch.
	CHECK_FALSE(world::apply_quest_branch_choice(save, pack, "q_branch_spire_oath",
												 "side_archivists", "flag_spire_archivists", 45,
												 "spire_pack", ""));

	// Satisfying prerequisite alone is still blocked until required_badges (2) are earned.
	save.completed_quest_ids.push_back("q_founders_warmup");
	CHECK_FALSE(world::apply_quest_branch_choice(save, pack, "q_branch_spire_oath",
												 "side_archivists", "flag_spire_archivists", 45,
												 "spire_pack", ""));

	// Earning 2 regular badges unlocks the choice, grants base (90) + choice (45) = 135 coins,
	// and locks out the exclusive sibling.
	int badges_added = 0;
	for (const world::ClubDef& club : pack.clubs)
	{
		if (club.is_champion)
		{
			continue;
		}
		save.earned_badge_club_ids.push_back(club.id);
		if (++badges_added == 2)
		{
			break;
		}
	}
	REQUIRE(world::earned_regular_badge_count(save, pack) == 2);
	const int coins_before = save.currency;
	CHECK(world::apply_quest_branch_choice(save, pack, "q_branch_spire_oath", "side_archivists",
										   "flag_spire_archivists", 45, "spire_pack", ""));
	CHECK(save.currency == coins_before + 90 + 45);
	CHECK(world::has_story_flag(save, "flag_spire_archivists"));
	CHECK(save.quest_branch_choices["q_branch_spire_oath"] == "side_archivists");
	CHECK_FALSE(world::apply_quest_branch_choice(save, pack, "q_branch_vault_pact", "seal_archive",
												 "flag_vault_sealed", 45, "dusk_pack", ""));
	CHECK_FALSE(world::has_story_flag(save, "flag_vault_sealed"));
}

TEST_CASE("AudioManager reconciles adaptive stems on same-handle fallback transitions")
{
	const std::filesystem::path audio_dir = std::filesystem::path(MANACLUB_DEMO_PACK_DIR) / "audio";
	labrador::AudioDevice device;
	labrador::AudioResources resources;
	auto load_stream = [&](const char* name, const char* file)
	{
		const auto sh = device.open_music_stream(labrador::path_to_utf8(audio_dir / file));
		resources.add_music(name, std::make_unique<labrador::MusicStream>(&device, sh));
		return resources.resolve_music(name);
	};
	const auto duel = load_stream("duel", "duel_bgm.ogg");
	const auto tension = load_stream("tension", "duel_tension_stem.ogg");
	const auto low_life = load_stream("low_life", "duel_low_life_stem.ogg");
	REQUIRE(resources.music(duel)->audible());
	REQUIRE(resources.music(tension)->audible());
	REQUIRE(resources.music(low_life)->audible());

	game::AudioManager audio;
	audio.init(&device, &resources);
	audio.notify_user_gesture();
	// Only club (unused) and duel bound: spire falls back to duel's handle.
	audio.bind_music({}, duel);
	audio.bind_adaptive_stems(game::BgmTrack::duel, tension, low_life);
	audio.set_adaptive_enabled(true);

	audio.request_bgm(game::BgmTrack::duel);
	audio.update(0.05f);
	CHECK(resources.music(duel)->state() == labrador::SoundState::playing);
	CHECK(resources.music(tension)->state() == labrador::SoundState::playing);
	CHECK(resources.music(low_life)->state() == labrador::SoundState::playing);

	// Switching from duel -> spire resolves to the exact same duel handle,
	// where spire has no adaptive stems bound; duel's stems must be stopped.
	audio.request_bgm(game::BgmTrack::spire);
	audio.update(0.05f);
	CHECK(resources.music(duel)->state() == labrador::SoundState::playing);
	CHECK(resources.music(tension)->state() != labrador::SoundState::playing);
	CHECK(resources.music(low_life)->state() != labrador::SoundState::playing);

	// Switching back spire -> duel must restart duel's adaptive stems cleanly.
	audio.request_bgm(game::BgmTrack::duel);
	audio.update(0.05f);
	CHECK(resources.music(duel)->state() == labrador::SoundState::playing);
	CHECK(resources.music(tension)->state() == labrador::SoundState::playing);
	CHECK(resources.music(low_life)->state() == labrador::SoundState::playing);
}

#if !defined(__EMSCRIPTEN__)
TEST_CASE("PackAssets loads demo DFC and MDFC back-face card_art sprites")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	std::size_t back_face_count = 0;
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.back_face.has_value() && !card.back_face->art.empty())
		{
			++back_face_count;
		}
	}
	REQUIRE(back_face_count >= 4u);

	std::unique_ptr<labrador::Application> app = make_headless_pack_assets_app();
	game::PackAssets assets;
	assets.load(*app, MANACLUB_DEMO_PACK_DIR, pack);
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.back_face.has_value() && !card.back_face->art.empty())
		{
			CHECK(assets.has_card_art(card.back_face->art));
		}
	}
	assets.release_all();
}
#endif
