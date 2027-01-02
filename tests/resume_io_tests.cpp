#include "game/replay_io.h"
#include "game/spire_io.h"
#include "tests/pack_loader_test_helpers.h"

using namespace manaclub;
using namespace manaclub::pack_loader_test;

TEST_CASE("resume_io round-trips mid-combat, pending prompts, secondary_target, and "
		  "LimitedRunState losslessly")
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
	ctx.player_deck_cards = {c_plains, c_guard};
	ctx.opp_deck_cards = {c_island, c_bolt};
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
	m.players[0].library = {c_plains, c_island};
	m.players[0].hand = {c_bolt};
	m.players[0].graveyard = {c_guard};
	m.players[0].mana_pool.colored[0] = 2;
	m.players[0].mana_pool.colorless = 1;
	m.players[1].life = 12;
	m.players[1].library = {c_island};
	m.players[1].hand = {c_guard};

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

	m.combat.attackers = {1};
	m.combat.blocks = {rules::BlockAssignment{2, 1}};
	m.combat.blocked_attackers = {1};
	m.combat.dealt_first_strike = {1};
	m.combat.attackers_declared = true;
	m.combat.blockers_declared = false;

	rules::StackItem item;
	item.stack_id = 4;
	item.card_id = c_bolt;
	item.controller = 0;
	item.target = rules::Target{rules::TargetKind::permanent, 1};
	item.secondary_target = rules::Target{rules::TargetKind::permanent, 2};
	item.kind = rules::StackItemKind::spell;
	m.stack.push_back(item);

	rules::PendingScry scry;
	scry.player = 0;
	scry.cards = {c_plains};
	scry.after_target = rules::Target{rules::TargetKind::permanent, 1};
	scry.after_secondary_target = rules::Target{rules::TargetKind::permanent, 2};
	m.set_pending_choice(scry);
	m.action_log = {"T4 combat"};
	snap.match_state = m;

	world::LimitedRunState run;
	run.format = world::LimitedFormat::draft;
	run.stage = world::LimitedStage::gauntlet;
	run.seed = 777ULL;
	run.player_pool = {c_plains, c_guard};
	run.pack_index = 2;
	run.pick_index = 3;
	run.seat_pools[0] = {c_plains};
	run.seat_pools[1] = {c_island};
	run.current_packs[0] = {c_bolt};
	run.player_deck = {world::DeckEntry{c_plains, 8}, world::DeckEntry{c_guard, 2}};
	world::LimitedMatchup round;
	round.round_index = 0;
	round.opponent_name = "Seat 2";
	round.deck = {c_island, c_bolt};
	round.ai_tier = rules::AiDifficulty::veteran;
	round.reward_currency = 40;
	round.completed = true;
	round.won = true;
	run.rounds.push_back(round);
	world::LimitedMatchup round2;
	round2.round_index = 1;
	round2.opponent_name = "Seat 3";
	round2.deck = {c_plains, c_guard};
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
	CHECK(lm.combat.attackers == std::vector<int>{1});
	REQUIRE(lm.combat.blocks.size() == 1);
	CHECK(lm.combat.blocks[0].blocker_id == 2);
	CHECK(lm.combat.blocks[0].attacker_id == 1);
	CHECK(lm.combat.blocked_attackers == std::vector<int>{1});
	CHECK(lm.combat.dealt_first_strike == std::vector<int>{1});
	REQUIRE(lm.stack.size() == 1);
	CHECK(lm.stack[0].target == rules::Target{rules::TargetKind::permanent, 1});
	CHECK(lm.stack[0].secondary_target == rules::Target{rules::TargetKind::permanent, 2});
	const rules::PendingScry* rt_scry = lm.pending_scry();
	REQUIRE(rt_scry != nullptr);
	CHECK(rt_scry->after_secondary_target == rules::Target{rules::TargetKind::permanent, 2});

	// Round-trip each remaining PendingChoice variant individually (exclusive std::variant).
	{
		game::ResumeSnapshot disc_snap = snap;
		rules::PendingDiscard disc;
		disc.player = 1;
		disc.remaining = 2;
		rules::SpellEffect disc_after_eff;
		disc_after_eff.kind = rules::EffectKind::draw_cards;
		disc_after_eff.amount = 1;
		disc.after_effects = {disc_after_eff};
		disc.after_target = rules::Target{rules::TargetKind::permanent, 1};
		disc.after_secondary_target = rules::Target{rules::TargetKind::permanent, 2};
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
		CHECK(rt_disc->after_target == rules::Target{rules::TargetKind::permanent, 1});
		CHECK(rt_disc->after_secondary_target == rules::Target{rules::TargetKind::permanent, 2});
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
		sac.after_effects = {sac_after_eff};
		sac.after_target = rules::Target{rules::TargetKind::permanent, 1};
		sac.after_secondary_target = rules::Target{rules::TargetKind::permanent, 2};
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
		CHECK(rt_sac->after_target == rules::Target{rules::TargetKind::permanent, 1});
		CHECK(rt_sac->after_secondary_target == rules::Target{rules::TargetKind::permanent, 2});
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
		fetch.available_colors = {rules::ManaColor::white, rules::ManaColor::blue};
		rules::SpellEffect after_eff;
		after_eff.kind = rules::EffectKind::draw_cards;
		after_eff.amount = 1;
		fetch.after_effects = {after_eff};
		fetch.after_target = rules::Target{rules::TargetKind::permanent, 1};
		fetch.after_secondary_target = rules::Target{rules::TargetKind::permanent, 2};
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
			  std::vector<rules::ManaColor>{rules::ManaColor::white, rules::ManaColor::blue});
		REQUIRE(rt_fetch->after_effects.size() == 1);
		CHECK(rt_fetch->after_effects[0].kind == rules::EffectKind::draw_cards);
		CHECK(rt_fetch->after_effects[0].amount == 1);
		CHECK(rt_fetch->after_target == rules::Target{rules::TargetKind::permanent, 1});
		CHECK(rt_fetch->after_secondary_target == rules::Target{rules::TargetKind::permanent, 2});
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
		trig_snap.match_state->pending_triggers = {pt};
		trig_snap.match_state->set_pending_choice(rules::PendingTriggerTarget{0, 0});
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
		CHECK_THROWS_AS(game::parse_resume_snapshot(bad_json, "test_resume_conflict.json"),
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

	CHECK_THROWS_AS(game::parse_resume_snapshot("{ not valid json", "corrupt.json"),
					std::runtime_error);
	CHECK_THROWS_AS(game::parse_resume_snapshot(
						R"({"schema_version":2,"pack_id":"demo","bogus":1})", "extra_key.json"),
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
	REQUIRE(game::current_resume_schema_version == 5);
	snap.pack_id = pack.id;

	rules::MatchState m;
	m.config.modifier = rules::DuelModifier::turbo_mana;
	m.stats.total_cyclings = {3, 1};
	m.stats.total_flashbacks = {2, 0};
	m.stats.total_saga_chapters = {4, 2};
	m.players[0].library = {c_plains};
	m.players[1].library = {c_plains};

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
	CHECK(rt.schema_version == game::current_resume_schema_version);
	REQUIRE(rt.match_state.has_value());
	const rules::MatchState& rm = *rt.match_state;
	CHECK(rm.config.modifier == rules::DuelModifier::turbo_mana);
	CHECK(rm.stats.total_cyclings == std::array<int, 2>{3, 1});
	CHECK(rm.stats.total_flashbacks == std::array<int, 2>{2, 0});
	CHECK(rm.stats.total_saga_chapters == std::array<int, 2>{4, 2});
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
		std::string contents((std::istreambuf_iterator<char>(save_in)),
							 std::istreambuf_iterator<char>());
		CHECK(contents == sentinel);
	}
}

TEST_CASE(
	"validate_resume_snapshot exhaustively rejects invalid invariants and round-trips tournament")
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
		m.players[0].library = {c_plains};
		m.players[1].library = {c_plains};
		rules::Permanent p1;
		p1.instance_id = 1;
		p1.card_id = c_guard;
		p1.controller = 0;
		rules::Permanent p2;
		p2.instance_id = 2;
		p2.card_id = c_guard;
		p2.controller = 1;
		m.battlefield = {p1, p2};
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
		ctx.player_deck_cards = {c_plains, c_guard};
		ctx.opp_deck_cards = {c_plains, c_bolt};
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

	auto expect_reject =
		[&](std::string_view label, auto mutator, std::string_view expected_substr = "")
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
	expect_reject("active_player_oob",
				  [](game::ResumeSnapshot& s) { s.match_state->active_player = 2; });
	expect_reject("priority_player_neg",
				  [](game::ResumeSnapshot& s) { s.match_state->priority_player = -1; });
	expect_reject("starting_player_oob",
				  [](game::ResumeSnapshot& s) { s.match_state->starting_player = 3; });
	expect_reject("winner_oob", [](game::ResumeSnapshot& s) { s.match_state->winner = 2; });
	expect_reject("turn_number_zero",
				  [](game::ResumeSnapshot& s) { s.match_state->turn_number = 0; });
	expect_reject("max_creature_slots_zero",
				  [](game::ResumeSnapshot& s) { s.match_state->config.max_creature_slots = 0; });
	expect_reject("max_support_slots_zero",
				  [](game::ResumeSnapshot& s) { s.match_state->config.max_support_slots = 0; });
	expect_reject("perm_controller_oob",
				  [](game::ResumeSnapshot& s) { s.match_state->battlefield[0].controller = 2; });
	expect_reject("perm_instance_id_zero",
				  [](game::ResumeSnapshot& s) { s.match_state->battlefield[0].instance_id = 0; });
	expect_reject("perm_duplicate_id",
				  [](game::ResumeSnapshot& s) { s.match_state->battlefield[1].instance_id = 1; });
	expect_reject("perm_attached_self",
				  [](game::ResumeSnapshot& s) { s.match_state->battlefield[0].attached_to = 1; });
	expect_reject("perm_attached_missing",
				  [](game::ResumeSnapshot& s) { s.match_state->battlefield[0].attached_to = 999; });
	expect_reject(
		"creature_slots_overflow",
		[](game::ResumeSnapshot& s)
		{
			s.match_state->config.max_creature_slots = 1;
			rules::Permanent extra = s.match_state->battlefield[0];
			extra.instance_id = 3;
			s.match_state->battlefield.push_back(extra);
			s.match_state->next_instance_id = 4;
		},
		"creature slots");
	expect_reject("combat_unknown_attacker",
				  [](game::ResumeSnapshot& s) { s.match_state->combat.attackers = {999}; });
	expect_reject("combat_dup_attacker",
				  [](game::ResumeSnapshot& s) { s.match_state->combat.attackers = {1, 1}; });
	expect_reject("combat_blocked_non_attacker",
				  [](game::ResumeSnapshot& s)
				  {
					  s.match_state->combat.attackers = {1};
					  s.match_state->combat.blocked_attackers = {2};
				  });
	expect_reject("combat_first_strike_unknown", [](game::ResumeSnapshot& s)
				  { s.match_state->combat.dealt_first_strike = {999}; });
	expect_reject(
		"combat_block_wrong_controller",
		[](game::ResumeSnapshot& s)
		{
			s.match_state->combat.attackers = {1};
			s.match_state->combat.blocked_attackers = {1};
			s.match_state->combat.blocks = {{1, 1}};
		},
		"not controlled by defending player");
	expect_reject(
		"combat_block_self",
		[](game::ResumeSnapshot& s)
		{
			s.match_state->battlefield.clear();
			s.match_state->next_instance_id = 3;
			s.match_state->combat.attackers = {1};
			s.match_state->combat.blocked_attackers = {1};
			s.match_state->combat.blocks = {{1, 1}};
		},
		"as blocker and attacker");
	expect_reject("stack_controller_oob",
				  [&](game::ResumeSnapshot& s)
				  {
					  rules::StackItem item;
					  item.stack_id = 1;
					  item.controller = 2;
					  item.card_id = c_bolt;
					  s.match_state->stack.push_back(item);
				  });
	expect_reject("stack_id_zero",
				  [&](game::ResumeSnapshot& s)
				  {
					  rules::StackItem item;
					  item.stack_id = 0;
					  item.controller = 0;
					  item.card_id = c_bolt;
					  s.match_state->stack.push_back(item);
				  });
	expect_reject("stack_dup_id",
				  [&](game::ResumeSnapshot& s)
				  {
					  rules::StackItem item;
					  item.stack_id = 1;
					  item.controller = 0;
					  item.card_id = c_bolt;
					  s.match_state->stack = {item, item};
				  });
	expect_reject("stack_unknown_token",
				  [&](game::ResumeSnapshot& s)
				  {
					  rules::StackItem item;
					  item.stack_id = 1;
					  item.controller = 0;
					  item.trigger_effect.token_card_id = "ghost_tok";
					  s.match_state->stack.push_back(item);
				  });
	expect_reject("trigger_controller_oob",
				  [&](game::ResumeSnapshot& s)
				  {
					  rules::PendingTrigger t;
					  t.controller = -1;
					  t.source_card_id = c_guard;
					  s.match_state->pending_triggers.push_back(t);
				  });
	expect_reject("scry_player_oob",
				  [&](game::ResumeSnapshot& s)
				  {
					  rules::PendingScry sc;
					  sc.player = 2;
					  sc.cards = {c_plains};
					  s.match_state->set_pending_choice(sc);
				  });
	expect_reject("scry_unknown_card",
				  [&](game::ResumeSnapshot& s)
				  {
					  rules::PendingScry sc;
					  sc.player = 0;
					  sc.cards = {"ghost_card"};
					  s.match_state->set_pending_choice(sc);
				  });
	expect_reject("discard_remaining_zero", [](game::ResumeSnapshot& s)
				  { s.match_state->set_pending_choice(rules::PendingDiscard{0, 0}); });
	expect_reject("discard_player_oob", [](game::ResumeSnapshot& s)
				  { s.match_state->set_pending_choice(rules::PendingDiscard{2, 1}); });
	expect_reject("discard_bad_after_source_id",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::PendingDiscard d;
					  d.player = 0;
					  d.remaining = 1;
					  d.after_source_permanent_id = -1;
					  s.match_state->set_pending_choice(d);
				  });
	expect_reject("discard_unknown_after_target_card",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::PendingDiscard d;
					  d.player = 0;
					  d.remaining = 1;
					  d.after_target_card_id = "ghost_card";
					  s.match_state->set_pending_choice(d);
				  });
	expect_reject("sacrifice_remaining_zero", [](game::ResumeSnapshot& s)
				  { s.match_state->set_pending_choice(rules::PendingSacrifice{0, 0}); });
	expect_reject("sacrifice_player_oob", [](game::ResumeSnapshot& s)
				  { s.match_state->set_pending_choice(rules::PendingSacrifice{-1, 1}); });
	expect_reject("sacrifice_bad_after_source_id",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::PendingSacrifice sc;
					  sc.player = 0;
					  sc.remaining = 1;
					  sc.after_source_permanent_id = -1;
					  s.match_state->set_pending_choice(sc);
				  });
	expect_reject("sacrifice_unknown_after_target_card",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::PendingSacrifice sc;
					  sc.player = 0;
					  sc.remaining = 1;
					  sc.after_target_card_id = "ghost_card";
					  s.match_state->set_pending_choice(sc);
				  });
	expect_reject("negative_survive_turn_limit",
				  [](game::ResumeSnapshot& s) { s.match_state->config.survive_turn_limit = -1; });
	expect_reject("land_fetch_empty_colors", [](game::ResumeSnapshot& s)
				  { s.match_state->set_pending_choice(rules::PendingLandFetch{0, {}}); });
	expect_reject("land_fetch_missing_basic_in_lib",
				  [&](game::ResumeSnapshot& s)
				  {
					  s.match_state->players[0].library = {
						  c_dual}; // nonbasic dual must NOT satisfy basic fetch
					  s.match_state->set_pending_choice(
						  rules::PendingLandFetch{0, {rules::ManaColor::white}});
				  });
	expect_reject("land_fetch_color_not_in_lib",
				  [](game::ResumeSnapshot& s)
				  {
					  s.match_state->set_pending_choice(
						  rules::PendingLandFetch{0, {rules::ManaColor::blue}});
				  });
	expect_reject("trigger_target_oob", [](game::ResumeSnapshot& s)
				  { s.match_state->set_pending_choice(rules::PendingTriggerTarget{0, 0}); });
	expect_reject("limited_unknown_pool_card",
				  [](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::deck_building;
					  run.player_pool = {"ghost_card"};
					  s.limited_run = run;
				  });
	expect_reject("limited_draft_bad_pack_index",
				  [&](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::drafting;
					  run.pack_index = world::draft_pack_count;
					  run.pick_index = 0;
					  for (auto& p : run.current_packs)
						  p = {c_plains};
					  s.limited_run = run;
				  });
	expect_reject("limited_draft_seat_mismatch",
				  [&](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::drafting;
					  run.current_packs[0] = {c_plains};
					  s.limited_run = run;
				  });
	expect_reject("limited_gauntlet_empty_rounds",
				  [](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::gauntlet;
					  s.limited_run = run;
				  });
	expect_reject("limited_gauntlet_round_oob",
				  [&](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::gauntlet;
					  world::LimitedMatchup r;
					  r.deck = {c_plains};
					  run.rounds = {r};
					  run.current_round = 1;
					  s.limited_run = run;
				  });
	expect_reject("tournament_empty_rounds",
				  [](game::ResumeSnapshot& s) { s.tournament = world::TournamentBracket{}; });
	expect_reject("tournament_bad_round_index",
				  [&](game::ResumeSnapshot& s)
				  {
					  auto b = world::generate_tournament_bracket(pack, 1ULL);
					  b.rounds[0].round_index = 5;
					  s.tournament = b;
				  });
	expect_reject("tournament_unknown_deck",
				  [&](game::ResumeSnapshot& s)
				  {
					  auto b = world::generate_tournament_bracket(pack, 1ULL);
					  b.rounds[0].deck_id = "ghost_deck";
					  s.tournament = b;
				  });
	expect_reject("tournament_unknown_club",
				  [&](game::ResumeSnapshot& s)
				  {
					  auto b = world::generate_tournament_bracket(pack, 1ULL);
					  b.rounds[0].club_id = "ghost_club";
					  s.tournament = b;
				  });
	expect_reject("tournament_ctx_round_mismatch",
				  [&](game::ResumeSnapshot& s)
				  {
					  auto b = world::generate_tournament_bracket(pack, 1ULL);
					  b.current_round = 0;
					  s.tournament = b;
					  game::DuelResumeContext ctx;
					  ctx.kind = game::DuelResumeKind::tournament;
					  ctx.round_index = 2;
					  s.duel_context = ctx;
				  });
	expect_reject("cup_modifier_invalid", [](game::ResumeSnapshot& s)
				  { s.cup_modifier = static_cast<rules::DuelModifier>(255); });
	expect_reject("duel_ctx_ai_tier_invalid",
				  [](game::ResumeSnapshot& s)
				  {
					  game::DuelResumeContext ctx;
					  ctx.ai_tier = static_cast<rules::AiDifficulty>(255);
					  s.duel_context = ctx;
				  });
	expect_reject("duel_ctx_unknown_player_card",
				  [](game::ResumeSnapshot& s)
				  {
					  game::DuelResumeContext ctx;
					  ctx.player_deck_cards = {"ghost_card"};
					  s.duel_context = ctx;
				  });
	expect_reject("duel_ctx_unknown_opp_card",
				  [](game::ResumeSnapshot& s)
				  {
					  game::DuelResumeContext ctx;
					  ctx.opp_deck_cards = {"ghost_card"};
					  s.duel_context = ctx;
				  });
	expect_reject("battlefield_over_max",
				  [&](game::ResumeSnapshot& s)
				  {
					  s.match_state->battlefield.clear();
					  for (int i = 1; i <= rules::max_total_battlefield_permanents + 1; ++i)
					  {
						  rules::Permanent p;
						  p.instance_id = i;
						  p.card_id = c_plains;
						  p.controller = i % 2;
						  s.match_state->battlefield.push_back(p);
					  }
				  });
	expect_reject("match_modifier_invalid", [](game::ResumeSnapshot& s)
				  { s.match_state->config.modifier = static_cast<rules::DuelModifier>(255); });
	expect_reject(
		"support_slots_overflow",
		[&](game::ResumeSnapshot& s)
		{
			std::string c_support;
			for (const auto& c : pack.cards)
			{
				if ((c.type == rules::CardType::artifact ||
					 c.type == rules::CardType::enchantment) &&
					!c.is_token && !c.is_aura && !c.is_equipment)
				{
					c_support = c.id;
					break;
				}
			}
			REQUIRE_FALSE(c_support.empty());
			s.match_state->config.max_support_slots = 1;
			rules::Permanent a;
			a.instance_id = 10;
			a.card_id = c_support;
			a.controller = 0;
			rules::Permanent b;
			b.instance_id = 11;
			b.card_id = c_support;
			b.controller = 0;
			s.match_state->battlefield = {a, b};
			s.match_state->next_instance_id = 12;
		},
		"support slots");
	expect_reject("combat_block_unknown_blocker",
				  [](game::ResumeSnapshot& s)
				  {
					  s.match_state->combat.attackers = {1};
					  s.match_state->combat.blocks = {{999, 1}};
				  });
	expect_reject(
		"combat_block_non_attacker",
		[](game::ResumeSnapshot& s)
		{
			s.match_state->combat.attackers = {1};
			s.match_state->combat.blocked_attackers = {1};
			s.match_state->combat.blocks = {{2, 2}};
		},
		"missing from blocked_attackers");
	expect_reject("stack_unknown_card_id",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::StackItem item;
					  item.stack_id = 1;
					  item.controller = 0;
					  item.card_id = "ghost_card";
					  s.match_state->stack.push_back(item);
				  });
	expect_reject("stack_unknown_target_card_id",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::StackItem item;
					  item.stack_id = 1;
					  item.controller = 0;
					  item.target_card_id = "ghost_card";
					  s.match_state->stack.push_back(item);
				  });
	expect_reject("stack_unknown_extra_token",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::StackItem item;
					  item.stack_id = 1;
					  item.controller = 0;
					  rules::SpellEffect eff;
					  eff.token_card_id = "ghost_tok";
					  item.extra_effects.push_back(eff);
					  s.match_state->stack.push_back(item);
				  });
	expect_reject("trigger_unknown_source",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::PendingTrigger t;
					  t.controller = 0;
					  t.source_card_id = "ghost_card";
					  s.match_state->pending_triggers.push_back(t);
				  });
	expect_reject("trigger_unknown_token",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::PendingTrigger t;
					  t.controller = 0;
					  t.effect.token_card_id = "ghost_tok";
					  s.match_state->pending_triggers.push_back(t);
				  });
	expect_reject("trigger_unknown_extra_token",
				  [](game::ResumeSnapshot& s)
				  {
					  rules::PendingTrigger t;
					  t.controller = 0;
					  rules::SpellEffect eff;
					  eff.token_card_id = "ghost_tok";
					  t.extra_effects.push_back(eff);
					  s.match_state->pending_triggers.push_back(t);
				  });
	expect_reject("scry_unknown_after_target_card",
				  [&](game::ResumeSnapshot& s)
				  {
					  rules::PendingScry sc;
					  sc.player = 0;
					  sc.cards = {c_plains};
					  sc.after_target_card_id = "ghost_card";
					  s.match_state->set_pending_choice(sc);
				  });
	expect_reject("scry_unknown_after_extra_token",
				  [&](game::ResumeSnapshot& s)
				  {
					  rules::PendingScry sc;
					  sc.player = 0;
					  sc.cards = {c_plains};
					  rules::SpellEffect eff;
					  eff.token_card_id = "ghost_tok";
					  sc.after_effects.push_back(eff);
					  s.match_state->set_pending_choice(sc);
				  });
	expect_reject("limited_unknown_seat_pool",
				  [](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::deck_building;
					  run.seat_pools[1] = {"ghost_card"};
					  s.limited_run = run;
				  });
	expect_reject("limited_unknown_pack_card",
				  [](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::deck_building;
					  run.current_packs[2] = {"ghost_card"};
					  s.limited_run = run;
				  });
	expect_reject("limited_unknown_player_deck_card",
				  [](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::deck_building;
					  run.player_deck = {{"ghost_card", 1}};
					  s.limited_run = run;
				  });
	expect_reject("limited_unknown_round_deck_card",
				  [](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::deck_building;
					  world::LimitedMatchup r;
					  r.deck = {"ghost_card"};
					  run.rounds = {r};
					  s.limited_run = run;
				  });
	expect_reject("limited_draft_bad_pick_index",
				  [&](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::drafting;
					  run.pack_index = 0;
					  run.pick_index = world::draft_pack_size;
					  for (auto& p : run.current_packs)
						  p = {c_plains};
					  s.limited_run = run;
				  });
	expect_reject("limited_draft_empty_pack",
				  [](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::drafting;
					  s.limited_run = run;
				  });
	expect_reject("limited_draft_oversized_pack",
				  [&](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::drafting;
					  std::vector<std::string> big(
						  static_cast<std::size_t>(world::draft_pack_size) + 1u, c_plains);
					  for (auto& p : run.current_packs)
						  p = big;
					  s.limited_run = run;
				  });
	expect_reject("limited_finished_round_oob",
				  [&](game::ResumeSnapshot& s)
				  {
					  world::LimitedRunState run;
					  run.stage = world::LimitedStage::finished;
					  world::LimitedMatchup r;
					  r.deck = {c_plains};
					  run.rounds = {r};
					  run.current_round = 2;
					  s.limited_run = run;
				  });
	expect_reject("tournament_negative_round",
				  [&](game::ResumeSnapshot& s)
				  {
					  auto b = world::generate_tournament_bracket(pack, 1ULL);
					  b.current_round = -1;
					  s.tournament = b;
				  });
	expect_reject("tournament_unfinished_round_oob",
				  [&](game::ResumeSnapshot& s)
				  {
					  auto b = world::generate_tournament_bracket(pack, 1ULL);
					  b.finished = false;
					  b.current_round = static_cast<int>(b.rounds.size());
					  s.tournament = b;
				  });
	expect_reject("tournament_finished_round_oob",
				  [&](game::ResumeSnapshot& s)
				  {
					  auto b = world::generate_tournament_bracket(pack, 1ULL);
					  b.finished = true;
					  b.current_round = static_cast<int>(b.rounds.size()) + 1;
					  s.tournament = b;
				  });
	expect_reject("tournament_negative_reward",
				  [&](game::ResumeSnapshot& s)
				  {
					  auto b = world::generate_tournament_bracket(pack, 1ULL);
					  b.rounds[0].reward_currency = -10;
					  s.tournament = b;
				  });
	expect_reject("tournament_invalid_ai_tier",
				  [&](game::ResumeSnapshot& s)
				  {
					  auto b = world::generate_tournament_bracket(pack, 1ULL);
					  b.rounds[0].ai_tier = static_cast<rules::AiDifficulty>(255);
					  s.tournament = b;
				  });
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
		game::codec::Field<MiniCodecDto, &MiniCodecDto::schema_version, 1>{"schema_version"},
		game::codec::Field<MiniCodecDto, &MiniCodecDto::name, 1>{"name"},
		game::codec::Field<MiniCodecDto, &MiniCodecDto::tags, 2>{
			"tags", game::codec::FieldPresence::optional_omit_default});
};
} // namespace

TEST_CASE("Wave 2B additive ResumeSnapshot v2 -> v3 migration, v3 combat/keeper/cube validation, "
		  "and json_codec")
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
	CHECK(migrated.schema_version == game::current_resume_schema_version);
	CHECK(migrated.pack_id == "demo");
	CHECK(migrated.cup_modifier == rules::DuelModifier::pauper);
	CHECK(migrated.pending_attackers.empty());
	CHECK(migrated.pending_blocks.empty());
	CHECK_NOTHROW(game::validate_resume_snapshot(migrated, pack));

	// v2 JSON must reject v3-only keys.
	CHECK_THROWS_AS(game::parse_resume_snapshot(
						R"({"schema_version":2,"pack_id":"demo","pending_attackers":[]})",
						"v2_with_v3key.json"),
					std::runtime_error);

	// v3 round-trip and negative validation of pending_attackers, pending_blocks, and cube_id.
	game::ResumeSnapshot s3;
	s3.schema_version = game::current_resume_schema_version;
	s3.pack_id = pack.id;
	s3.pending_attackers = {1};
	CHECK_THROWS_AS(game::validate_resume_snapshot(s3, pack),
					std::runtime_error); // requires match_state

	rules::MatchState m;
	m.active_player = 0;
	m.players[0].library = {c_plains};
	m.players[1].library = {c_plains};
	rules::Permanent p1;
	p1.instance_id = 1;
	p1.card_id = c_guard;
	p1.controller = 0;
	rules::Permanent p2;
	p2.instance_id = 2;
	p2.card_id = c_guard;
	p2.controller = 1;
	m.battlefield = {p1, p2};
	m.combat.attackers = {1};
	m.next_instance_id = 3;
	s3.match_state = m;
	s3.pending_attackers = {1};
	s3.pending_blocks = {{2, 1}};

	world::LimitedRunState krun;
	krun.format = world::LimitedFormat::sealed;
	krun.stage = world::LimitedStage::deck_building;
	krun.is_keeper = true;
	krun.pool_granted_to_collection = true;
	krun.player_pool = {c_guard};
	s3.limited_run = krun;

	const std::string j3 = game::serialize_resume_snapshot(s3);
	const game::ResumeSnapshot rt3 = game::parse_resume_snapshot(j3, "v3_full.json");
	CHECK_NOTHROW(game::validate_resume_snapshot(rt3, pack));
	CHECK(rt3.pending_attackers == std::vector<int>{1});
	REQUIRE(rt3.pending_blocks.size() == 1);
	CHECK(rt3.pending_blocks[0].blocker_id == 2);
	CHECK(rt3.pending_blocks[0].attacker_id == 1);
	REQUIRE(rt3.limited_run.has_value());
	CHECK(rt3.limited_run->is_keeper);
	CHECK(rt3.limited_run->pool_granted_to_collection);

	// Negative checks on pending_attackers / pending_blocks / unknown cube_id.
	auto bad = rt3;
	bad.pending_attackers = {2}; // wrong controller
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.pending_attackers = {1, 1}; // duplicate
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.pending_attackers = {999}; // unknown permanent
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.pending_blocks = {{1, 1}}; // self / wrong controller
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.pending_blocks = {{2, 2}}; // non-attacker target
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	bad = rt3;
	bad.limited_run->cube_id = "unknown_cube";
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);

	// Direct json_codec.h Field<Struct, MemberPtr, MinVersion> round-trip & version gating.
	constexpr auto v1_keys = game::codec::allowed_keys_for_version<1>(MiniCodecSchema::fields);
	constexpr auto v2_keys = game::codec::allowed_keys_for_version<2>(MiniCodecSchema::fields);
	CHECK(v1_keys.size() == 2);
	CHECK(v2_keys.size() == 3);

	MiniCodecDto src{2, "alpha", {7, 9}};
	labrador::JsonWriter w(true);
	w.begin_object();
	game::codec::write_fields<MiniCodecSchema>(w, src, 2);
	w.end_object();
	const labrador::JsonDocument doc = labrador::parse_json(w.finish(), "mini.json");
	CHECK_NOTHROW(
		(game::codec::reject_unknown_keys_for_version<1, 2, MiniCodecSchema>(doc.root(), 2)));
	CHECK_THROWS_AS(
		(game::codec::reject_unknown_keys_for_version<1, 2, MiniCodecSchema>(doc.root(), 1)),
		std::runtime_error);
	MiniCodecDto dst;
	game::codec::read_fields<MiniCodecSchema>(doc.root(), dst, 2);
	CHECK(dst.name == "alpha");
	CHECK(dst.tags == std::vector<int>{7, 9});
}

TEST_CASE("Wave 2C ResumeSnapshot v3 -> v4 additive migration, v4 full round-trip, and negative "
		  "validation")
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
	CHECK(mig.schema_version == game::current_resume_schema_version);
	CHECK(mig.cup_modifier == rules::DuelModifier::singleton);
	CHECK(mig.cup_modifiers.empty());
	CHECK_NOTHROW(game::validate_resume_snapshot(mig, pack));

	// v3 JSON must reject v4-only keys.
	CHECK_THROWS_AS(game::parse_resume_snapshot(
						R"({"schema_version":3,"pack_id":"demo","cup_modifiers":["peasant"]})",
						"v3_with_v4key.json"),
					std::runtime_error);

	// Full v4 round-trip covering counters, replacements, prevent_combat_damage, overrides,
	// emblems, goldfish, tournament v4.
	game::ResumeSnapshot s4;
	s4.schema_version = game::current_resume_schema_version;
	s4.pack_id = pack.id;
	s4.cup_modifiers.add(rules::ModifierFlag::peasant);
	s4.cup_modifiers.add(rules::ModifierFlag::tribal);

	rules::MatchState m;
	m.active_player = 0;
	m.players[0].library = {c_plains};
	m.players[1].library = {c_plains};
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
	emb.triggers.push_back({rules::TriggerEvent::at_upkeep, {{rules::EffectKind::gain_life, 1}}});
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
	p1.replacements.push_back({rules::ReplacementKind::prevent_next_damage, 2, true, true});
	m.battlefield = {p1};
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
	tb.entrants[0].opponent_seats = {1};
	tb.entrants[1].opponent_seats = {0};
	tb.bracket_matches[0].winner_seat = tb.bracket_matches[0].seat_a;
	tb.bracket_matches[0].completed = true;
	tb.bracket_matches[0].reward_currency = 77;
	s4.tournament = tb;

	const std::string j4 = game::serialize_resume_snapshot(s4);
	const game::ResumeSnapshot rt4 = game::parse_resume_snapshot(j4, "resume_v4.json");
	CHECK_NOTHROW(game::validate_resume_snapshot(rt4, pack));
	CHECK(rt4.schema_version == game::current_resume_schema_version);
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
	CHECK(
		rt4.match_state->config.overrides.sides[0].emblems[0].static_buffs[0].protection_colors.has(
			rules::ManaColor::red));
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
	CHECK(rt4.tournament->entrants[0].opponent_seats == std::vector<int>{1});
	CHECK(rt4.tournament->entrants[1].opponent_seats == std::vector<int>{0});
	REQUIRE(rt4.tournament->bracket_matches.size() == 7);
	CHECK(rt4.tournament->bracket_matches[0].match_index == tb.bracket_matches[0].match_index);
	CHECK(rt4.tournament->bracket_matches[0].round_index == tb.bracket_matches[0].round_index);
	CHECK(rt4.tournament->bracket_matches[0].slot_in_round == tb.bracket_matches[0].slot_in_round);
	CHECK(rt4.tournament->bracket_matches[0].seat_a == tb.bracket_matches[0].seat_a);
	CHECK(rt4.tournament->bracket_matches[0].seat_b == tb.bracket_matches[0].seat_b);
	CHECK(rt4.tournament->bracket_matches[0].winner_seat == tb.bracket_matches[0].seat_a);
	CHECK(rt4.tournament->bracket_matches[0].completed);
	CHECK(rt4.tournament->bracket_matches[0].is_player_match ==
		  tb.bracket_matches[0].is_player_match);
	CHECK(rt4.tournament->bracket_matches[0].reward_currency == 77);
	CHECK(rt4.tournament->bracket_matches[0].is_final == tb.bracket_matches[0].is_final);

	// Round-trip TournamentFormat::swiss_4 (4-round, 8-entrant Swiss league) with locked_modifiers
	// and loaner_deck_id.
	{
		rules::ModifierFlags swiss_mods;
		swiss_mods.add(rules::ModifierFlag::fast_start);
		world::TournamentBracket tb_swiss =
			world::generate_swiss_league(pack, 98765ULL, swiss_mods);
		tb_swiss.loaner_deck_id = alt_loaner_deck;
		game::ResumeSnapshot swiss_snap;
		swiss_snap.schema_version = game::current_resume_schema_version;
		swiss_snap.pack_id = pack.id;
		swiss_snap.tournament = tb_swiss;
		const std::string j_swiss = game::serialize_resume_snapshot(swiss_snap);
		const game::ResumeSnapshot rt_swiss =
			game::parse_resume_snapshot(j_swiss, "resume_v4_swiss.json");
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
	bad_v4(
		[](game::ResumeSnapshot& s)
		{
			s.match_state->config.modifiers.add(rules::ModifierFlag::pauper);
			s.match_state->config.modifiers.add(rules::ModifierFlag::peasant);
		});
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->battlefield[0].shield_counters = -1; });
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->battlefield[0].minus_one_counters = -1; });
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->battlefield[0].stun_counters = -1; });
	bad_v4([](game::ResumeSnapshot& s) { s.match_state->battlefield[0].charge_counters = -1; });
	bad_v4([](game::ResumeSnapshot& s)
		   { s.match_state->battlefield[0].replacements[0].amount = -1; });
	bad_v4([](game::ResumeSnapshot& s)
		   { s.match_state->config.overrides.sides[0].starting_life = 0; });
	bad_v4([](game::ResumeSnapshot& s)
		   { s.match_state->config.overrides.sides[0].starting_hand_size = -1; });
	bad_v4(
		[](game::ResumeSnapshot& s)
		{
			s.match_state->config.overrides.sides[0]
				.emblems[0]
				.triggers[0]
				.effects[0]
				.token_card_id = "ghost_tok";
		});
	bad_v4(
		[](game::ResumeSnapshot& s)
		{
			s.tournament->locked_modifiers.add(rules::ModifierFlag::pauper);
			s.tournament->locked_modifiers.add(rules::ModifierFlag::peasant);
		});
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->loaner_deck_id = "ghost_deck"; });
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->challenge_score = -5; });
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->entrants[0].omw_pct = 1.5; });
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->entrants[0].opponent_seats = {0}; });
	bad_v4(
		[](game::ResumeSnapshot& s)
		{
			s.tournament->bracket_matches[0].seat_a = 1;
			s.tournament->bracket_matches[0].seat_b = 1;
		});
	bad_v4([](game::ResumeSnapshot& s) { s.tournament->bracket_matches[0].winner_seat = 99; });
}

TEST_CASE("F022 resume_io v4 round-trips and validates source_card_id and is_spell on all 4 "
		  "pending choices")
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
				!rules::card_has_subtype(c, "Nonbasic") && rules::card_mana_colors(c).size() == 1)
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
		ctx.player_deck_cards = {basic_land_id};
		ctx.opp_deck_cards = {basic_land_id};
		snap.duel_context = ctx;

		rules::MatchState m;
		m.turn_number = 1;
		m.phase = rules::Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].library = {basic_land_id};
		m.players[1].library = {basic_land_id};
		m.players[0].hand = {basic_land_id};
		m.players[1].hand = {basic_land_id};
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
		scry.cards = {basic_land_id};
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
		fetch.available_colors = {colors.front()};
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

TEST_CASE("F0929 resume_io v4 round-trips is_title_defense and validates campaign-only invariant")
{
	TempPackDir dir("f0929_title_defense");
	write_base_v2_pack(dir);
	const world::PackData pack = game::load_pack_from_directory(dir.path().string());

	auto make_td_snap = [&](std::string_view pack_id, bool title_defense,
							game::DuelResumeKind kind) -> game::ResumeSnapshot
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
		ctx.player_deck_cards = {"land_w", "unit_common"};
		ctx.opp_deck_cards = {"land_w", "unit_common"};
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
		const game::ResumeSnapshot normal_rt =
			game::parse_resume_snapshot(normal_json, "norm_v4.json");
		CHECK_NOTHROW(game::validate_resume_snapshot(normal_rt, pack));
		REQUIRE(normal_rt.duel_context.has_value());
		CHECK_FALSE(normal_rt.duel_context->is_title_defense);

		// v3 rejects is_title_defense because it was added in schema_version 4.
		std::string v3_json = td_json;
		const std::size_t ver_pos = v3_json.find("\"schema_version\":5");
		REQUIRE(ver_pos != std::string::npos);
		v3_json.replace(ver_pos, std::string("\"schema_version\":5").size(),
						"\"schema_version\":3");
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
			 {game::DuelResumeKind::tournament, game::DuelResumeKind::limited})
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
		m.players[0].library = {"land_w"};
		m.players[1].library = {"land_w"};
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
		snap.match_state->next_instance_id = 3;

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
			if (i > 0)
				oversized_log.push_back(',');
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
		m.players[0].library = {c_plains};
		m.players[1].library = {c_plains};
		snap.match_state = std::move(m);
		return snap;
	};

	auto add_perm = [](rules::MatchState& m, int id, const std::string& card_id, int controller,
					   bool is_token = false, int attached_to = 0)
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

	SUBCASE(
		"duplicate unattached support tokens deduplicate to one slot alongside detached Equipment")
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

		// Attaching an Equipment does not excuse exceeding max_support_slots with non-equipment
		// supports.
		add_perm(*snap.match_state, 6, c_creature, 0);
		add_perm(*snap.match_state, 7, c_equip, 0, false, 6);
		CHECK_THROWS_AS(game::validate_resume_snapshot(snap, pack), std::runtime_error);
	}
}

TEST_CASE("F0253 save_resume_snapshot enforces size limit and protects .bak on failure, corrupt "
		  "primary, and pack_id mismatch")
{
	TempPackDir dir("f0253_resume_bak");
	write_base_v2_pack(dir);
	const world::PackData base_pack = game::load_pack_from_directory(dir.path().string());

	const std::string temp_id = make_unique_test_pack_id("f0253");
	ScopedResumeSnapshotCleanup res_cleanup(temp_id);
	world::PackData temp_pack = base_pack;
	temp_pack.id = temp_id;

	const std::filesystem::path primary_path = labrador::path_from_utf8(res_cleanup.primary_path());
	const std::filesystem::path bak_path =
		labrador::path_from_utf8(res_cleanup.primary_path() + ".bak");
	const std::filesystem::path corrupt_path =
		labrador::path_from_utf8(res_cleanup.primary_path() + ".corrupt");

	auto read_file_bytes = [](const std::filesystem::path& path) -> std::string
	{
		std::ifstream in(path, std::ios::binary);
		REQUIRE(in.is_open());
		return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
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
		ctx.player_deck_cards = {"land_w", "unit_common"};
		ctx.opp_deck_cards = {"land_w", "unit_common"};
		snap.duel_context = std::move(ctx);
		rules::MatchState m;
		m.turn_number = turn;
		m.phase = rules::Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].library = {"land_w"};
		m.players[1].library = {"land_w"};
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

	SUBCASE(
		"command_log is trimmed when combined serialized snapshot exceeds max_resume_json_bytes")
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

	SUBCASE(
		"corrupt primary and pack_id-mismatched primary are quarantined without clobbering .bak")
	{
		const std::string corrupt_bytes = "{ broken resume json";
		write_file_bytes(primary_path, corrupt_bytes);
		game::save_resume_snapshot(make_snap(temp_id, 3));

		CHECK(std::filesystem::exists(corrupt_path));
		CHECK(read_file_bytes(corrupt_path) == corrupt_bytes);
		CHECK(read_file_bytes(bak_path) == bak_v1_bytes);
		CHECK(game::parse_resume_snapshot(read_file_bytes(primary_path)).match_state->turn_number ==
			  3);

		std::error_code ec;
		std::filesystem::remove(corrupt_path, ec);

		const std::string wrong_pack_bytes =
			game::serialize_resume_snapshot(make_snap("other_pack_id", 7));
		write_file_bytes(primary_path, wrong_pack_bytes);
		game::save_resume_snapshot(make_snap(temp_id, 4));

		CHECK(std::filesystem::exists(corrupt_path));
		CHECK(read_file_bytes(corrupt_path) == wrong_pack_bytes);
		CHECK(read_file_bytes(bak_path) == bak_v1_bytes);
		CHECK(game::parse_resume_snapshot(read_file_bytes(primary_path)).match_state->turn_number ==
			  4);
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

TEST_CASE("F0044 F0046 F0125 F0126 resume_io v4 optional deferred spell, source_keywords, and "
		  "emblem metadata")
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
		ctx.player_deck_cards = {"land_w", "unit_common"};
		ctx.opp_deck_cards = {"land_w", "unit_uncommon"};
		snap.duel_context = std::move(ctx);

		rules::MatchState m;
		m.turn_number = 2;
		m.phase = rules::Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].library = {"land_w"};
		m.players[1].library = {"land_w"};
		m.players[0].hand = {"land_w", "spell_rare"};
		m.players[1].hand = {"land_w"};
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
		scry.cards = {"land_w"};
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
		replace_first(json_v3, "\"schema_version\":5", "\"schema_version\":3");
		replace_first(json_v3, ",\"record_log\":true", "");
		replace_first(json_v3, ",\"max_ally_slots\":2", "");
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
		CHECK_THROWS_AS(game::parse_resume_snapshot(bad_stack, "v3_stack_emblem.json"),
						std::runtime_error);

		std::string bad_trig = json_v3;
		replace_first(bad_trig, "\"source_card_id\":\"unit_uncommon\"",
					  "\"source_card_id\":\"unit_uncommon\",\"source_label\":\"X\"");
		CHECK_THROWS_AS(game::parse_resume_snapshot(bad_trig, "v3_trig_label.json"),
						std::runtime_error);

		std::string bad_scry_kw = json_v3;
		replace_first(bad_scry_kw, "\"player\":0,\"cards\"",
					  "\"player\":0,\"source_keywords\":[\"lifelink\"],\"cards\"");
		CHECK_THROWS_AS(game::parse_resume_snapshot(bad_scry_kw, "v3_scry_kw.json"),
						std::runtime_error);

		std::string bad_scry_defer = json_v3;
		replace_first(bad_scry_defer, "\"player\":0,\"cards\"",
					  "\"player\":0,\"defer_spell_move\":true,\"cards\"");
		CHECK_THROWS_AS(game::parse_resume_snapshot(bad_scry_defer, "v3_scry_defer.json"),
						std::runtime_error);
	}

	SUBCASE("StackItem and PendingTrigger round-trip source_keywords, is_emblem_source, "
			"source_label, and validate emblem invariants")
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
		const game::ResumeSnapshot rt =
			game::parse_resume_snapshot(json, "v4_stack_trigger_meta.json");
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
		expect_invalid([](game::ResumeSnapshot& s)
					   { s.match_state->stack[1].kind = rules::StackItemKind::spell; });
		expect_invalid([](game::ResumeSnapshot& s)
					   { s.match_state->stack[1].source_permanent_id = 1; });
		expect_invalid([](game::ResumeSnapshot& s)
					   { s.match_state->stack[1].card_id = "missing_emblem"; });
		expect_invalid([](game::ResumeSnapshot& s)
					   { s.match_state->pending_triggers[1].source_permanent_id = 1; });
		expect_invalid([](game::ResumeSnapshot& s)
					   { s.match_state->pending_triggers[1].source_card_id = "missing_emblem"; });
	}

	SUBCASE("all 4 pending choices round-trip source_keywords and deferred spell move and validate "
			"invariants")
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
				scry.cards = {"land_w"};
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
				fetch.available_colors = {rules::ManaColor::white};
				fetch.source_card_id = "spell_rare";
				fetch.is_spell = true;
				return fetch;
			},
			[](const rules::MatchState& m) { return m.pending_land_fetch(); });
	}
}

TEST_CASE("resume_io v5 round-trips all v5 fields, migrates v4 -> v5, and rejects invalid v5 data")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string c_plains = "demo_plains";
	const std::string c_island = "demo_island";
	const std::string c_guard = "demo_ward_guard";
	const std::string c_bolt = "demo_cinder_bolt";

	// Minimal v4 snapshot additively migrates to v5 with safe defaults.
	const std::string v4_json = R"({
  "schema_version": 4,
  "pack_id": "demo",
  "cup_modifier": "none"
})";
	const game::ResumeSnapshot mig = game::parse_resume_snapshot(v4_json, "resume_v4_mig.json");
	CHECK(mig.schema_version == 5);
	CHECK_NOTHROW(game::validate_resume_snapshot(mig, pack));

	game::ResumeSnapshot snap;
	snap.schema_version = game::current_resume_schema_version;
	snap.pack_id = pack.id;

	game::DuelResumeContext ctx;
	ctx.kind = game::DuelResumeKind::campaign;
	ctx.npc.id = "npc_test";
	ctx.npc.name = "Tester";
	ctx.npc.title = "T";
	ctx.npc.deck_id = "starter";
	ctx.player_deck_cards = {c_plains, c_guard};
	ctx.opp_deck_cards = {c_island, c_bolt};
	rules::AiProfile prof = rules::AiProfile::from_difficulty(rules::AiDifficulty::master);
	prof.search_beam_width = 6;
	prof.ismcts_determinizations = 5;
	ctx.ai_profile = prof;
	snap.duel_context = ctx;

	rules::MatchState m;
	m.active_player = 0;
	m.priority_player = 0;
	m.starting_player = 0;
	m.turn_number = 3;
	m.phase = rules::Phase::combat_attackers;
	m.next_instance_id = 10;
	m.next_stack_id = 5;
	m.config.max_ally_slots = 3;
	m.players[0].life = 18;
	m.players[0].library = {c_plains};
	m.players[0].adventure_exile = {c_bolt};
	m.players[1].life = 15;
	m.players[1].library = {c_island};
	m.players[1].adventure_exile = {c_guard};

	std::string c_dfc;
	for (const rules::CardDef& def : pack.cards)
	{
		if (def.multi_face_kind == rules::MultiFaceKind::transform_dfc)
		{
			c_dfc = def.id;
			break;
		}
	}
	REQUIRE_FALSE(c_dfc.empty());
	rules::Permanent atk;
	atk.instance_id = 1;
	atk.card_id = c_dfc;
	atk.controller = 0;
	atk.summoning_sick = false;
	atk.loyalty_counters = 3;
	atk.loyalty_activated_this_turn = true;
	atk.transformed = true;
	m.battlefield.push_back(atk);

	std::string c_ally;
	for (const rules::CardDef& def : pack.cards)
	{
		if (def.type == rules::CardType::ally)
		{
			c_ally = def.id;
			break;
		}
	}
	REQUIRE_FALSE(c_ally.empty());
	rules::Permanent opp_ally;
	opp_ally.instance_id = 2;
	opp_ally.card_id = c_ally;
	opp_ally.controller = 1;
	opp_ally.summoning_sick = false;
	m.battlefield.push_back(opp_ally);

	m.combat.attackers = {1};
	m.combat.attacker_ally_targets = {rules::AttackerTarget{1, 2}};

	rules::StackItem si;
	si.stack_id = 1;
	si.card_id = c_bolt;
	si.controller = 0;
	si.kind = rules::StackItemKind::spell;
	si.was_kicked = true;
	si.from_escape = true;
	si.cast_back_face = true;
	si.is_loyalty_ability = true;
	si.source_transformed = true;
	m.stack.push_back(si);

	rules::PendingScry scry;
	scry.player = 0;
	scry.cards = {c_plains};
	scry.defer_spell_move = true;
	scry.deferred_spell_card_id = c_bolt;
	scry.deferred_spell_controller = 0;
	scry.deferred_spell_cast_back_face = true;
	m.set_pending_choice(scry);

	m.next_command_seq = 2;
	rules::MatchCommand cmd;
	cmd.command_seq = 1;
	cmd.turn_number = 3;
	cmd.phase = rules::Phase::combat_attackers;
	cmd.kind = rules::CommandKind::declare_attackers;
	cmd.player = 0;
	cmd.attacker_ids = {1};
	cmd.attacker_ally_targets = {rules::AttackerTarget{1, 2}};
	cmd.cast_options.kicked = true;
	cmd.cast_options.cast_back_face = true;
	cmd.cast_options.delve_exile_indices = {0, 2};
	cmd.cast_options.escape_exile_indices = {1};
	cmd.cast_options.convoke_perm_ids = {1};
	m.command_log.push_back(cmd);
	snap.match_state = m;

	world::LimitedRunState run;
	run.format = world::LimitedFormat::draft;
	run.stage = world::LimitedStage::deck_building;
	run.seed = 42ULL;
	run.player_pool = {c_plains, c_guard};
	run.seat_memories[0].signal_weights = {1.5f, 0.0f, 0.5f, 0.0f, 2.0f};
	run.seat_memories[0].picked_weights = {2.0f, 0.0f, 1.0f, 0.0f, 0.0f};
	run.seat_memories[0].primary_color = 0;
	run.seat_memories[0].secondary_color = 2;
	run.seat_memories[0].picks_made = 5;
	snap.limited_run = run;

	const std::string json = game::serialize_resume_snapshot(snap);
	const game::ResumeSnapshot rt = game::parse_resume_snapshot(json, "resume_v5.json");
	CHECK_NOTHROW(game::validate_resume_snapshot(rt, pack));
	CHECK(rt.schema_version == 5);
	REQUIRE(rt.duel_context->ai_profile.has_value());
	CHECK(rt.duel_context->ai_profile->search_beam_width == 6);
	CHECK(rt.duel_context->ai_profile->ismcts_determinizations == 5);
	REQUIRE(rt.match_state.has_value());
	CHECK(rt.match_state->config.max_ally_slots == 3);
	CHECK(rt.match_state->players[0].adventure_exile == std::vector<std::string>{c_bolt});
	CHECK(rt.match_state->players[1].adventure_exile == std::vector<std::string>{c_guard});
	CHECK(rt.match_state->battlefield[0].loyalty_counters == 3);
	CHECK(rt.match_state->battlefield[0].loyalty_activated_this_turn);
	CHECK(rt.match_state->battlefield[0].transformed);
	REQUIRE(rt.match_state->combat.attacker_ally_targets.size() == 1);
	CHECK(rt.match_state->combat.attacker_ally_targets[0] == rules::AttackerTarget{1, 2});
	REQUIRE(rt.match_state->stack.size() == 1);
	CHECK(rt.match_state->stack[0].was_kicked);
	CHECK(rt.match_state->stack[0].from_escape);
	CHECK(rt.match_state->stack[0].cast_back_face);
	CHECK(rt.match_state->stack[0].is_loyalty_ability);
	CHECK(rt.match_state->stack[0].source_transformed);
	REQUIRE(rt.match_state->pending_scry() != nullptr);
	CHECK(rt.match_state->pending_scry()->deferred_spell_cast_back_face);
	REQUIRE(rt.match_state->command_log.size() == 1);
	CHECK(rt.match_state->command_log[0].attacker_ally_targets ==
		  std::vector<rules::AttackerTarget>{{1, 2}});
	CHECK(rt.match_state->command_log[0].cast_options.kicked);
	CHECK(rt.match_state->command_log[0].cast_options.cast_back_face);
	CHECK(rt.match_state->command_log[0].cast_options.delve_exile_indices ==
		  std::vector<std::size_t>{0, 2});
	CHECK(rt.match_state->command_log[0].cast_options.escape_exile_indices ==
		  std::vector<std::size_t>{1});
	CHECK(rt.match_state->command_log[0].cast_options.convoke_perm_ids == std::vector<int>{1});
	REQUIRE(rt.limited_run.has_value());
	CHECK(rt.limited_run->seat_memories[0].signal_weights[0] == doctest::Approx(1.5f));
	CHECK(rt.limited_run->seat_memories[0].picked_weights[2] == doctest::Approx(1.0f));
	CHECK(rt.limited_run->seat_memories[0].primary_color == 0);
	CHECK(rt.limited_run->seat_memories[0].secondary_color == 2);
	CHECK(rt.limited_run->seat_memories[0].picks_made == 5);

	// v4 rejects v5-only keys.
	std::string v4_bad = json;
	const std::size_t vpos = v4_bad.find("\"schema_version\":5");
	REQUIRE(vpos != std::string::npos);
	v4_bad.replace(vpos, 18, "\"schema_version\":4");
	CHECK_THROWS_AS(game::parse_resume_snapshot(v4_bad, "v4_with_v5_keys.json"),
					std::runtime_error);

	// Invalid v5 fields rejected by validate_resume_snapshot.
	{
		game::ResumeSnapshot bad = snap;
		bad.match_state->battlefield[0].loyalty_counters = -1;
		CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	}
	{
		game::ResumeSnapshot bad = snap;
		bad.match_state->config.max_ally_slots = 0;
		CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	}
	{
		game::ResumeSnapshot bad = snap;
		bad.match_state->combat.attacker_ally_targets[0].attacker_id = 999;
		CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	}
	{
		game::ResumeSnapshot bad = snap;
		bad.match_state->players[0].adventure_exile = {"nonexistent_card"};
		CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	}
	{
		game::ResumeSnapshot bad = snap;
		bad.limited_run->seat_memories[0].primary_color = 99;
		CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	}
	{
		game::ResumeSnapshot bad = snap;
		bad.limited_run->seat_memories[0].signal_weights[0] = -0.1f;
		CHECK_THROWS_AS(game::validate_resume_snapshot(bad, pack), std::runtime_error);
	}
}

TEST_CASE("replay_io round-trips, reconstructs deterministically, bounds, and enforces rolling cap")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const rules::CardCatalog catalog(pack.cards);
	REQUIRE(pack.starter_deck_ids.size() >= 2);
	const world::DeckDef* d0 = world::find_deck(pack, pack.starter_deck_ids[0]);
	const world::DeckDef* d1 = world::find_deck(pack, pack.starter_deck_ids[1]);
	REQUIRE(d0 != nullptr);
	REQUIRE(d1 != nullptr);

	const std::vector<std::string> deck_0 = world::expand_deck(*d0);
	const std::vector<std::string> deck_1 = world::expand_deck(*d1);

	rules::MatchState match = rules::create_match_with_mulligan(
		deck_0, deck_1, 1337ULL, 0, pack.max_creature_slots, pack.max_support_slots);
	for (int i = 0; i < 12 && !rules::match_over(match); ++i)
	{
		const int actor = pending_actor(match);
		REQUIRE(rules::step_ai(match, catalog, actor));
	}

	const std::string temp_pack_id = make_unique_test_pack_id("replay");
	world::PackData temp_pack = pack;
	temp_pack.id = temp_pack_id;

	game::ReplayEnvelope env;
	env.schema_version = 1;
	env.meta.schema_version = 1;
	env.meta.replay_id = "match_001";
	env.meta.pack_id = temp_pack_id;
	env.meta.timestamp_utc = 1000ULL;
	env.meta.mode = "campaign";
	env.meta.player_deck_name = d0->name;
	env.meta.opp_name = "Rival";
	env.meta.opp_deck_name = d1->name;
	env.meta.winner = match.winner;
	env.meta.is_draw = match.is_draw;
	env.meta.turn_count = match.turn_number;
	env.meta.command_count = match.command_log.size();
	env.deck_0 = deck_0;
	env.deck_1 = deck_1;
	env.seed = 1337ULL;
	env.starting_player = 0;
	env.with_mulligan = true;
	env.config = match.config;
	env.commands = match.command_log;

	const std::string json = game::serialize_replay_envelope(env);
	const game::ReplayEnvelope rt = game::parse_replay_envelope(json, "match_001.json");
	CHECK_NOTHROW(game::validate_replay_envelope(rt, temp_pack));

	// Deterministic replay reconstruction matches live match state exactly.
	const rules::MatchState initial = game::reconstruct_initial_match(rt);
	rules::MatchState replayed;
	const rules::ReplayResult rres =
		rules::replay_commands(initial, catalog, rt.commands, replayed, true);
	REQUIRE(rres.ok);
	CHECK(replayed.turn_number == match.turn_number);
	CHECK(replayed.phase == match.phase);
	CHECK(replayed.players[0].life == match.players[0].life);
	CHECK(replayed.players[1].life == match.players[1].life);
	CHECK(replayed.rng_state == match.rng_state);

	// Reject unknown keys, bad slugs, and oversized JSON.
	std::string bad_key = json;
	const std::size_t pos = bad_key.rfind('}');
	REQUIRE(pos != std::string::npos);
	bad_key.insert(pos, ",\"bogus\":1");
	CHECK_THROWS_AS(game::parse_replay_envelope(bad_key, "bad.json"), std::runtime_error);
	CHECK_THROWS_AS(game::replay_directory_path("../escape"), std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_replay_envelope(std::string(game::max_replay_json_bytes + 1u, ' '), "big.json"),
		std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_replay_envelope(std::string(game::max_replay_json_nesting_depth + 2u, '{') +
										std::string(game::max_replay_json_nesting_depth + 2u, '}'),
									"deep.json"),
		std::runtime_error);

	// Rolling cap of 10 replays evicts the oldest entries.
	const std::filesystem::path rdir =
		labrador::path_from_utf8(game::replay_directory_path(temp_pack_id));
	struct CleanupDir
	{
		std::filesystem::path p;
		~CleanupDir()
		{
			std::error_code ec;
			std::filesystem::remove_all(p, ec);
		}
	} dir_cleanup{rdir};

	for (int i = 1; i <= 12; ++i)
	{
		game::ReplayEnvelope slot = env;
		slot.meta.replay_id = "slot_" + std::to_string(i);
		slot.meta.timestamp_utc = static_cast<std::uint64_t>(1000 + i);
		REQUIRE(game::save_replay_envelope(slot));
	}
	const std::vector<game::ReplayMetadata> listed = game::list_saved_replays(temp_pack_id);
	REQUIRE(listed.size() == game::max_saved_replays_per_pack);
	CHECK(listed.front().replay_id == "slot_12");
	CHECK(listed.back().replay_id == "slot_3");

	std::string err;
	CHECK_FALSE(game::load_replay_envelope(temp_pack, "slot_1", &err).has_value());
	CHECK_FALSE(game::load_replay_envelope(temp_pack, "slot_2", &err).has_value());
	const std::optional<game::ReplayEnvelope> loaded =
		game::load_replay_envelope(temp_pack, "slot_12", &err);
	REQUIRE(loaded.has_value());
	CHECK(err.empty());
	CHECK(loaded->meta.replay_id == "slot_12");
	CHECK(game::delete_saved_replay(temp_pack_id, "slot_12"));
	CHECK_FALSE(game::delete_saved_replay(temp_pack_id, "slot_12"));
	CHECK(game::list_saved_replays(temp_pack_id).size() == 9u);
}

TEST_CASE("spire_io round-trips, validates, enforces bounds, and recovers from .bak")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string temp_pack_id = make_unique_test_pack_id("spire");
	world::PackData temp_pack = pack;
	temp_pack.id = temp_pack_id;

	const std::string path = game::spire_run_path(temp_pack_id);
	struct CleanupSpire
	{
		std::string id;
		std::string p;
		~CleanupSpire()
		{
			remove_file_and_sidecars(p);
		}
	} cleanup{temp_pack_id, path};
	remove_file_and_sidecars(path);

	CHECK_FALSE(game::spire_run_exists(temp_pack_id));

	const world::DeckDef* starter = world::find_deck(pack, pack.starter_deck_ids[0]);
	REQUIRE(starter != nullptr);
	world::SpireRunState run = world::start_spire_run(temp_pack, world::expand_deck(*starter),
													  98765ULL, temp_pack.spire_encounters, 6);
	run.spire_gold = 123;
	run.player_hp = 17;
	if (!world::default_spire_relics().empty())
	{
		run.relic_ids.push_back(world::default_spire_relics().front().id);
	}

	const std::string json = game::serialize_spire_run(run);
	const world::SpireRunState rt = game::parse_spire_run(json, "spire_rt.json");
	CHECK_NOTHROW(game::validate_spire_run(rt, temp_pack));
	CHECK(rt.seed == 98765ULL);
	CHECK(rt.spire_gold == 123);
	CHECK(rt.player_hp == 17);
	CHECK(rt.nodes.size() == run.nodes.size());

	// Bounds & strict validation.
	std::string bad_key = json;
	const std::size_t pos = bad_key.rfind('}');
	REQUIRE(pos != std::string::npos);
	bad_key.insert(pos, ",\"extra\":true");
	CHECK_THROWS_AS(game::parse_spire_run(bad_key, "bad_spire.json"), std::runtime_error);
	CHECK_THROWS_AS(game::spire_run_path("../bad"), std::runtime_error);
	CHECK_THROWS_AS(
		game::parse_spire_run(std::string(game::max_spire_run_json_bytes + 1u, ' '), "big.json"),
		std::runtime_error);
	{
		world::SpireRunState bad = run;
		bad.relic_ids.push_back("no_such_relic");
		CHECK_THROWS_AS(game::validate_spire_run(bad, temp_pack), std::runtime_error);
	}
	{
		world::SpireRunState bad = run;
		bad.deck_cards.push_back("no_such_card");
		CHECK_THROWS_AS(game::validate_spire_run(bad, temp_pack), std::runtime_error);
	}

	// Save, rotate to .bak, corrupt primary, recover from .bak, clear.
	game::save_spire_run(run);
	CHECK(game::spire_run_exists(temp_pack_id));

	world::SpireRunState updated = run;
	updated.spire_gold = 250;
	game::save_spire_run(updated);

	{
		std::ofstream out(labrador::path_from_utf8(path), std::ios::binary | std::ios::trunc);
		out << "{corrupt";
	}
	std::string err;
	const std::optional<world::SpireRunState> recovered = game::load_spire_run(temp_pack, &err);
	REQUIRE(recovered.has_value());
	CHECK_FALSE(err.empty());
	CHECK(recovered->spire_gold == 123);

	game::clear_spire_run(temp_pack_id);
	CHECK_FALSE(game::spire_run_exists(temp_pack_id));
}

TEST_CASE(
	"resume_io validates transformed flag, ally attack targets, Pending* ids, and command_log")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string c_plains = "demo_plains";
	const std::string c_creature = "demo_ward_guard";
	REQUIRE(world::find_card(pack, c_plains) != nullptr);
	const rules::CardDef* creature_def = world::find_card(pack, c_creature);
	REQUIRE(creature_def != nullptr);
	REQUIRE_FALSE(creature_def->back_face.has_value());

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
		m.players[0].life = 20;
		m.players[1].life = 20;
		m.players[0].library = {c_plains};
		m.players[1].library = {c_plains};
		snap.match_state = std::move(m);
		return snap;
	};
	auto add_perm = [](rules::MatchState& m, int id, const std::string& card_id, int controller)
	{
		rules::Permanent p;
		p.instance_id = id;
		p.card_id = card_id;
		p.controller = controller;
		m.battlefield.push_back(std::move(p));
		if (m.next_instance_id <= id)
		{
			m.next_instance_id = id + 1;
		}
	};
	auto require_rejects = [&](const game::ResumeSnapshot& snap, std::string_view needle)
	{
		try
		{
			game::validate_resume_snapshot(snap, pack);
			FAIL("expected validate_resume_snapshot to throw");
		}
		catch (const std::runtime_error& err)
		{
			CAPTURE(std::string(err.what()));
			CHECK(std::string(err.what()).find(needle) != std::string::npos);
		}
	};

	SUBCASE("transformed requires a back face")
	{
		game::ResumeSnapshot snap = make_snap();
		add_perm(*snap.match_state, 1, c_creature, 0);
		CHECK_NOTHROW(game::validate_resume_snapshot(snap, pack));
		snap.match_state->battlefield[0].transformed = true;
		require_rejects(snap, "back face");

		std::string dfc_id;
		std::string adventure_id;
		for (const rules::CardDef& def : pack.cards)
		{
			if (def.multi_face_kind == rules::MultiFaceKind::transform_dfc && dfc_id.empty())
			{
				dfc_id = def.id;
			}
			if (def.multi_face_kind == rules::MultiFaceKind::adventure && adventure_id.empty())
			{
				adventure_id = def.id;
			}
		}
		if (!dfc_id.empty())
		{
			snap.match_state->battlefield[0].card_id = dfc_id;
			CHECK_NOTHROW(game::validate_resume_snapshot(snap, pack));
		}
		if (!adventure_id.empty())
		{
			snap.match_state->battlefield[0].card_id = adventure_id;
			require_rejects(snap, "transformable back face");
		}
	}

	SUBCASE("attacker_ally_targets must reference an Ally during a combat phase")
	{
		game::ResumeSnapshot snap = make_snap();
		rules::MatchState& m = *snap.match_state;
		add_perm(m, 1, c_creature, 0);
		add_perm(m, 2, c_creature, 1);
		m.phase = rules::Phase::combat_attackers;
		m.combat.attackers = {1};
		m.combat.attackers_declared = true;
		m.combat.attacker_ally_targets = {rules::AttackerTarget{1, 2}};
		require_rejects(snap, "not an Ally");

		// Out of the combat phases, ally targets are rejected outright.
		m.phase = rules::Phase::main_2;
		require_rejects(snap, "combat phase");

		// A legal Ally target in a combat phase validates.
		const rules::CardDef* ally_def = nullptr;
		for (const rules::CardDef& def : pack.cards)
		{
			if (def.type == rules::CardType::ally)
			{
				ally_def = &def;
				break;
			}
		}
		if (ally_def != nullptr)
		{
			m.phase = rules::Phase::combat_attackers;
			m.battlefield[1].card_id = ally_def->id;
			CHECK_NOTHROW(game::validate_resume_snapshot(snap, pack));
		}
	}

	SUBCASE("Pending* source ids and stack targets are bounded by next ids")
	{
		game::ResumeSnapshot snap = make_snap();
		rules::MatchState& m = *snap.match_state;
		m.players[0].hand = {c_plains};
		rules::PendingDiscard discard;
		discard.player = 0;
		discard.remaining = 1;
		discard.after_source_permanent_id = 0;
		m.set_pending_choice(discard);
		CHECK_NOTHROW(game::validate_resume_snapshot(snap, pack));

		discard.after_source_permanent_id = 999;
		m.set_pending_choice(discard);
		require_rejects(snap, "after_source_permanent_id");
		m.clear_pending_choice();

		rules::StackItem item;
		item.controller = 0;
		item.stack_id = 1;
		item.card_id = c_plains;
		item.target.kind = rules::TargetKind::permanent;
		item.target.id = 999;
		m.stack.push_back(item);
		m.next_stack_id = 2;
		require_rejects(snap, "next_instance_id");
	}

	SUBCASE("command_log entries are fully validated")
	{
		game::ResumeSnapshot snap = make_snap();
		rules::MatchState& m = *snap.match_state;
		m.next_command_seq = 3;
		rules::MatchCommand cmd;
		cmd.command_seq = 1;
		cmd.turn_number = 1;
		m.command_log.push_back(cmd);
		CHECK_NOTHROW(game::validate_resume_snapshot(snap, pack));

		m.command_log[0].command_seq = 3;
		require_rejects(snap, "command_seq");
		m.command_log[0].command_seq = 1;

		m.command_log[0].turn_number = 0;
		require_rejects(snap, "turn_number");
		m.command_log[0].turn_number = 1;

		m.command_log[0].permanent_id = 500;
		require_rejects(snap, "out-of-bounds permanent id");
		m.command_log[0].permanent_id = 0;

		m.command_log[0].attacker_ids = {500};
		require_rejects(snap, "attacker_ids");
	}
}

TEST_CASE("replay_io honors starting_player when reconstructing a no-mulligan match")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	REQUIRE(pack.starter_deck_ids.size() >= 2);
	const world::DeckDef* d0 = world::find_deck(pack, pack.starter_deck_ids[0]);
	const world::DeckDef* d1 = world::find_deck(pack, pack.starter_deck_ids[1]);
	REQUIRE(d0 != nullptr);
	REQUIRE(d1 != nullptr);

	game::ReplayEnvelope env;
	env.schema_version = 1;
	env.deck_0 = world::expand_deck(*d0);
	env.deck_1 = world::expand_deck(*d1);
	env.seed = 4242ULL;
	env.starting_player = 1;
	env.with_mulligan = false;
	env.config.max_creature_slots = pack.max_creature_slots;
	env.config.max_support_slots = pack.max_support_slots;

	const rules::MatchState no_mull = game::reconstruct_initial_match(env);
	CHECK(no_mull.starting_player == 1);
	CHECK(no_mull.active_player == 1);
	CHECK(no_mull.priority_player == 1);
	CHECK(no_mull.phase == rules::Phase::main_1);
	CHECK(no_mull.turn_number == 1);
	CHECK(no_mull.players[0].mulligan_kept);
	CHECK(no_mull.players[1].mulligan_kept);

	env.starting_player = 0;
	const rules::MatchState p0 = game::reconstruct_initial_match(env);
	CHECK(p0.starting_player == 0);
	CHECK(p0.active_player == 0);

	env.starting_player = 1;
	env.with_mulligan = true;
	const rules::MatchState mull = game::reconstruct_initial_match(env);
	CHECK(mull.starting_player == 1);
	CHECK(mull.phase == rules::Phase::mulligan);
}

TEST_CASE("spire_io save refuses structurally invalid runs and keeps the verified .bak")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string temp_pack_id = make_unique_test_pack_id("spire_inv");
	world::PackData temp_pack = pack;
	temp_pack.id = temp_pack_id;
	const std::string path = game::spire_run_path(temp_pack_id);
	struct CleanupSpire
	{
		std::string p;
		~CleanupSpire()
		{
			remove_file_and_sidecars(p);
		}
	} cleanup{path};
	remove_file_and_sidecars(path);

	const world::DeckDef* starter = world::find_deck(pack, pack.starter_deck_ids[0]);
	REQUIRE(starter != nullptr);
	world::SpireRunState run = world::start_spire_run(temp_pack, world::expand_deck(*starter),
													  555ULL, temp_pack.spire_encounters, 6);
	game::save_spire_run(run);
	world::SpireRunState second = run;
	second.spire_gold = 77;
	game::save_spire_run(second);

	const std::string bak_path = path + ".bak";
	const auto read_all = [](const std::string& p)
	{
		std::ifstream in(labrador::path_from_utf8(p), std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	};
	const std::string primary_before = read_all(path);
	const std::string bak_before = read_all(bak_path);
	REQUIRE_FALSE(primary_before.empty());
	REQUIRE_FALSE(bak_before.empty());

	world::SpireRunState bad = second;
	bad.current_floor = bad.total_floors + 5;
	CHECK_THROWS_AS(game::save_spire_run(bad), std::runtime_error);
	bad = second;
	bad.player_hp = bad.max_hp + 1;
	CHECK_THROWS_AS(game::save_spire_run(bad), std::runtime_error);
	bad = second;
	bad.spire_gold = -1;
	CHECK_THROWS_AS(game::save_spire_run(bad), std::runtime_error);

	CHECK(read_all(path) == primary_before);
	CHECK(read_all(bak_path) == bak_before);
	game::clear_spire_run(temp_pack_id);
}