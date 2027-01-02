#include "tests/world_test_helpers.h"

#include <doctest/doctest.h>

#include "world/achievements.h"
#include "world/bounties.h"
#include "world/campaign.h"
#include "world/deck_code.h"
#include "world/limited.h"
#include "world/modifiers.h"
#include "world/pack.h"
#include "world/puzzle.h"
#include "world/tournament.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace manaclub;
using namespace manaclub::test_helpers;

TEST_CASE("sanitize_save migrates v1 saves and cleans invalid fields")
{
	const world::PackData pack = make_progression_pack();
	world::CampaignSave v1;
	v1.schema_version = 1;
	v1.pack_id = "old_id";
	v1.selected_deck_id = "starter_w";
	v1.currency = 175;
	v1.wins = 4;
	v1.losses = 2;
	v1.draws = 1;
	v1.defeated_npc_ids = {"c1_m1", "c1_m1", "ghost_npc", "ch_boss"};
	v1.earned_badge_club_ids = {"club_1", "club_1", "ghost_club"};
	v1.pending_bonus_boosters = {"ember_pack", "ember_pack", "ghost_pack"};
	v1.active_deck_slot = 99;
	v1.sfx_volume = std::numeric_limits<float>::quiet_NaN();
	v1.music_volume = 1.5f;

	world::sanitize_save(v1, pack);

	CHECK(v1.schema_version == world::current_save_schema_version);
	CHECK(v1.pack_id == pack.id);
	CHECK(v1.currency == 175);
	CHECK(v1.wins == 4);
	CHECK(v1.losses == 2);
	CHECK(v1.draws == 1);
	CHECK(v1.defeated_npc_ids.size() == 2);
	CHECK(v1.earned_badge_club_ids.size() == 1);
	CHECK(v1.pending_bonus_boosters.size() == 2); // duplicates preserved
	CHECK(v1.champion_defeated);
	CHECK(v1.custom_decks.size() == world::max_custom_deck_slots);
	CHECK(v1.custom_decks[0].name == "White Starter");
	CHECK(v1.active_deck_slot == 0); // reset to 0 on fresh migration
	CHECK(v1.collection.at("w_c") == 1);
	CHECK(v1.collection.find("plains") == v1.collection.end());
	CHECK(v1.sfx_volume == doctest::Approx(0.8f));
	CHECK(v1.music_volume == doctest::Approx(1.0f));

	// Second sanitize clamps out-of-range slot, negative volume, unknown/land collection entries.
	v1.active_deck_slot = -3;
	v1.music_volume = -0.5f;
	v1.collection["plains"] = 4;
	v1.collection["unknown"] = 2;
	v1.collection["w_c"] = 9;
	world::sanitize_save(v1, pack);
	CHECK(v1.active_deck_slot == 0);
	CHECK(v1.music_volume == doctest::Approx(0.0f));
	CHECK(v1.collection.find("plains") == v1.collection.end());
	CHECK(v1.collection.find("unknown") == v1.collection.end());
	CHECK(v1.collection.at("w_c") == 2);
}

TEST_CASE("club leader champion unlock gating and first-win bonus boosters")
{
	const world::PackData pack = make_progression_pack();
	world::CampaignSave save = world::make_default_save(pack);

	CHECK(world::is_club_unlocked(save, pack, "club_1"));
	CHECK_FALSE(world::is_club_unlocked(save, pack, "citadel"));
	CHECK_FALSE(world::is_champion_unlocked(save, pack));
	CHECK(world::is_npc_unlocked(save, pack, "club_1", "c1_m1"));
	CHECK(world::is_npc_unlocked(save, pack, "club_1", "c1_m2"));
	CHECK_FALSE(world::is_npc_unlocked(save, pack, "club_1", "c1_l1"));
	CHECK(world::is_booster_unlocked(save, pack, pack.boosters[0]));
	CHECK_FALSE(world::is_booster_unlocked(save, pack, pack.boosters[1]));

	// Beat first member -> grants bonus booster once.
	const auto m1 = world::apply_duel_result(save, pack, "club_1", "c1_m1", 1);
	CHECK(m1.first_npc_win);
	REQUIRE(m1.bonus_booster_id.has_value());
	CHECK(*m1.bonus_booster_id == "ember_pack");
	CHECK(save.pending_bonus_boosters.size() == 1);
	CHECK_FALSE(world::is_npc_unlocked(save, pack, "club_1", "c1_l1"));

	// Rematch does not re-grant bonus booster.
	const auto m1_rematch = world::apply_duel_result(save, pack, "club_1", "c1_m1", 1);
	CHECK_FALSE(m1_rematch.first_npc_win);
	CHECK_FALSE(m1_rematch.bonus_booster_id.has_value());
	CHECK(save.pending_bonus_boosters.size() == 1);

	// Beat second member -> unlocks leader.
	world::apply_duel_result(save, pack, "club_1", "c1_m2", 1);
	CHECK(world::is_npc_unlocked(save, pack, "club_1", "c1_l1"));
	CHECK_FALSE(world::has_club_badge(save, "club_1"));

	// Beat leader -> grants badge, unlocks citadel & tide_pack booster.
	const auto l1 = world::apply_duel_result(save, pack, "club_1", "c1_l1", 1);
	REQUIRE(l1.new_badge_name.has_value());
	CHECK(*l1.new_badge_name == "First Crest");
	REQUIRE(l1.bonus_booster_id.has_value());
	CHECK(*l1.bonus_booster_id == "tide_pack");
	CHECK(world::earned_regular_badge_count(save, pack) == 1);
	CHECK(world::is_club_unlocked(save, pack, "citadel"));
	CHECK(world::is_champion_unlocked(save, pack));
	CHECK(world::is_booster_unlocked(save, pack, pack.boosters[1]));
	CHECK(world::is_npc_unlocked(save, pack, "citadel", "ch_guard"));
	CHECK_FALSE(world::is_npc_unlocked(save, pack, "citadel", "ch_boss"));

	// Beat citadel guard -> unlocks champion.
	world::apply_duel_result(save, pack, "citadel", "ch_guard", 1);
	CHECK(world::is_npc_unlocked(save, pack, "citadel", "ch_boss"));

	// Beat champion -> sets champion_defeated_now, grants champion badge (not counted in regular
	// badge count).
	const auto ch = world::apply_duel_result(save, pack, "citadel", "ch_boss", 1);
	CHECK(ch.champion_defeated_now);
	CHECK(save.champion_defeated);
	REQUIRE(ch.new_badge_name.has_value());
	CHECK(*ch.new_badge_name == "Crown");
	CHECK(world::earned_regular_badge_count(save, pack) == 1);

	// Rematch champion -> champion_defeated_now stays false.
	const auto ch2 = world::apply_duel_result(save, pack, "citadel", "ch_boss", 1);
	CHECK_FALSE(ch2.champion_defeated_now);
	CHECK_FALSE(ch2.bonus_booster_id.has_value());
}

TEST_CASE("campaign progression awards currency and unlocks badge after all club NPCs")
{
	const world::PackData pack = make_valid_pack();
	world::CampaignSave save = world::make_default_save(pack);
	CHECK(save.selected_deck_id == "starter");

	const auto r_loss = world::apply_duel_result(save, pack, "hall", "npc_1", -1);
	CHECK(r_loss.currency_earned == 0);
	CHECK(save.losses == 1);

	const auto r1 = world::apply_duel_result(save, pack, "hall", "npc_1", 1);
	CHECK(r1.currency_earned == 25);
	CHECK(r1.first_npc_win);
	CHECK_FALSE(r1.new_badge_name.has_value());
	CHECK(world::is_npc_defeated(save, "npc_1"));
	CHECK_FALSE(world::has_club_badge(save, "hall"));

	const auto r2 = world::apply_duel_result(save, pack, "hall", "npc_2", 1);
	CHECK(r2.currency_earned == 40);
	REQUIRE(r2.new_badge_name.has_value());
	CHECK(*r2.new_badge_name == "Badge");
	CHECK(world::has_club_badge(save, "hall"));
	CHECK(save.currency == 65);
	CHECK(save.wins == 2);

	const auto r_draw = world::apply_duel_result(save, pack, "hall", "npc_1", 0);
	CHECK(r_draw.currency_earned == 0);
	CHECK(save.draws == 1);

	save.selected_deck_id = "removed_deck";
	save.defeated_npc_ids.push_back("ghost_npc");
	save.earned_badge_club_ids.push_back("ghost_club");
	save.currency = -10;
	world::sanitize_save(save, pack);
	CHECK(save.selected_deck_id == "starter");
	CHECK(save.currency == 0);
	CHECK(save.defeated_npc_ids.size() == 2);
	CHECK(save.earned_badge_club_ids.size() == 1);
}

TEST_CASE("singles shop pricing, eligibility, and purchasing")
{
	world::PackData pack = make_progression_pack();

	rules::CardDef tok;
	tok.id = "tok_bird";
	tok.name = "Bird Token";
	tok.type = rules::CardType::creature;
	tok.rarity = rules::CardRarity::rare;
	tok.is_token = true;
	tok.power = 1;
	tok.toughness = 1;
	pack.cards.push_back(tok);

	const rules::CardDef* plains = world::find_card(pack, "plains");
	const rules::CardDef* tok_def = world::find_card(pack, "tok_bird");
	const rules::CardDef* common = world::find_card(pack, "r_c");
	const rules::CardDef* uncommon = world::find_card(pack, "u_u");
	const rules::CardDef* rare = world::find_card(pack, "wr_r");
	REQUIRE(plains != nullptr);
	REQUIRE(tok_def != nullptr);
	REQUIRE(common != nullptr);
	REQUIRE(uncommon != nullptr);
	REQUIRE(rare != nullptr);

	CHECK(world::single_card_price(pack, *plains) == 0);
	CHECK(world::single_card_price(pack, *tok_def) == 0);
	CHECK(world::single_card_price(pack, *common) == 40);
	CHECK(world::single_card_price(pack, *uncommon) == 100);
	CHECK(world::single_card_price(pack, *rare) == 220);

	world::CampaignSave save = world::make_new_game_save(pack, "starter_w");
	save.currency = 1000;

	// Lands, tokens, and unknown cards are rejected with zero mutation.
	CHECK_FALSE(world::can_buy_single_card(save, pack, "plains"));
	CHECK_FALSE(world::can_buy_single_card(save, pack, "tok_bird"));
	CHECK_FALSE(world::can_buy_single_card(save, pack, "does_not_exist"));
	CHECK_FALSE(world::buy_single_card(save, pack, "plains").has_value());
	CHECK_FALSE(world::buy_single_card(save, pack, "tok_bird").has_value());
	CHECK_FALSE(world::buy_single_card(save, pack, "does_not_exist").has_value());
	CHECK(save.currency == 1000);
	CHECK(save.collection.find("plains") == save.collection.end());
	CHECK(save.collection.find("tok_bird") == save.collection.end());

	// Buy common twice up to max_copies_per_card = 2.
	CHECK(world::owned_card_count(save, pack, "r_c") == 0);
	CHECK(world::can_buy_single_card(save, pack, "r_c"));
	const auto paid1 = world::buy_single_card(save, pack, "r_c");
	REQUIRE(paid1.has_value());
	CHECK(*paid1 == 40);
	CHECK(save.currency == 960);
	CHECK(world::owned_card_count(save, pack, "r_c") == 1);

	const auto paid2 = world::buy_single_card(save, pack, "r_c");
	REQUIRE(paid2.has_value());
	CHECK(*paid2 == 40);
	CHECK(save.currency == 920);
	CHECK(world::owned_card_count(save, pack, "r_c") == 2);

	// Copy cap enforced without mutating save.
	CHECK_FALSE(world::can_buy_single_card(save, pack, "r_c"));
	CHECK_FALSE(world::buy_single_card(save, pack, "r_c").has_value());
	CHECK(save.currency == 920);
	CHECK(world::owned_card_count(save, pack, "r_c") == 2);

	// Buy uncommon and rare deduct exact prices.
	const auto paid_u = world::buy_single_card(save, pack, "u_u");
	REQUIRE(paid_u.has_value());
	CHECK(*paid_u == 100);
	CHECK(save.currency == 820);
	CHECK(world::owned_card_count(save, pack, "u_u") == 1);

	const auto paid_r = world::buy_single_card(save, pack, "wr_r");
	REQUIRE(paid_r.has_value());
	CHECK(*paid_r == 220);
	CHECK(save.currency == 600);
	CHECK(world::owned_card_count(save, pack, "wr_r") == 1);

	// Insufficient currency rejected with zero mutation.
	save.currency = 219;
	CHECK_FALSE(world::can_buy_single_card(save, pack, "wr_r"));
	CHECK_FALSE(world::buy_single_card(save, pack, "wr_r").has_value());
	CHECK(save.currency == 219);
	CHECK(world::owned_card_count(save, pack, "wr_r") == 1);
}

TEST_CASE("sanitize_save migrates v3 -> v4 and cleans puzzle and limited fields")
{
	world::PackData pack = make_wave2_pack();
	world::PuzzleDef puz;
	puz.id = "p_known";
	puz.title = "Known";
	puz.player.life = 10;
	puz.opponent.life = 10;
	pack.puzzles.push_back(puz);

	world::CampaignSave save = world::make_default_save(pack);
	save.schema_version = 3;
	save.ai_speed = world::AiSpeed::fast;
	save.solved_puzzle_ids = {"p_known", "p_known", "p_deleted"};
	save.limited_runs_completed = -2;
	save.limited_trophies = -1;
	save.best_limited_wins = -5;

	world::sanitize_save(save, pack);
	CHECK(save.schema_version == world::current_save_schema_version);
	CHECK(save.ai_speed == world::AiSpeed::fast);
	REQUIRE(save.solved_puzzle_ids.size() == 1);
	CHECK(save.solved_puzzle_ids[0] == "p_known");
	CHECK(save.limited_runs_completed == 0);
	CHECK(save.limited_trophies == 0);
	CHECK(save.best_limited_wins == 0);
	CHECK(save.active_bounties.size() == world::active_bounty_count);
}

TEST_CASE("achievements catalog covers 18 medals with deduplication and zero-total guards")
{
	const auto& catalog = world::all_achievements();
	REQUIRE(catalog.size() == 18);
	CHECK(world::find_achievement("first_win") != nullptr);
	CHECK(world::find_achievement("v3_tactician") != nullptr);
	CHECK(world::find_achievement("nonexistent_medal") == nullptr);

	// Zero-total guards prevent accidental unlocks when pack has no badges/cards.
	world::AchievementEvalContext empty_ctx;
	std::vector<std::string> unlocked;
	const auto none = world::evaluate_achievements(empty_ctx, unlocked);
	CHECK(none.newly_unlocked_ids.empty());
	CHECK(none.total_reward_currency == 0);
	CHECK(unlocked.empty());

	// Unlock all 18 achievements across context fields.
	world::AchievementEvalContext full;
	full.wins = 1;
	full.badges_earned = 4;
	full.total_badges = 4;
	full.champion_defeated = true;
	full.rematch_wins = 1;
	full.current_win_streak = 5;
	full.best_win_streak = 5;
	full.collection_owned = 10;
	full.collection_total = 10;
	full.tournaments_won = 1;
	full.modifier_cups_won = 1;
	full.limited_trophies = 1;
	full.puzzles_solved = 1;
	full.bounties_completed = 1;
	full.has_duel_report = true;
	full.won_last_duel = true;
	full.last_final_life = 20;
	full.last_mono_color = true;
	full.last_spells_cast = 5;
	full.last_cyclings = 1;

	const auto first_pass = world::evaluate_achievements(full, unlocked);
	CHECK(first_pass.newly_unlocked_ids.size() == 18);
	CHECK(unlocked.size() == 18);
	CHECK(first_pass.total_reward_currency > 0);

	// Deduplication: re-evaluating awards nothing.
	const auto second_pass = world::evaluate_achievements(full, unlocked);
	CHECK(second_pass.newly_unlocked_ids.empty());
	CHECK(second_pass.total_reward_currency == 0);
	CHECK(unlocked.size() == 18);
}

TEST_CASE("bounties fill deterministically, rotate on completion, and manage rerolls")
{
	CHECK(world::parse_bounty_kind("win_duels") == world::BountyKind::win_duels);
	CHECK(world::to_string(world::BountyKind::use_cycling_or_flashback) ==
		  "use_cycling_or_flashback");
	CHECK_THROWS_AS(world::parse_bounty_kind("unknown_kind"), std::invalid_argument);

	std::uint64_t seed_a = 0x12345678ABCDEF01ULL;
	std::uint64_t seed_b = 0x12345678ABCDEF01ULL;
	std::vector<world::ActiveBounty> active_a;
	std::vector<world::ActiveBounty> active_b;
	world::ensure_active_bounties(active_a, seed_a);
	world::ensure_active_bounties(active_b, seed_b);

	REQUIRE(active_a.size() == world::active_bounty_count);
	REQUIRE(active_b.size() == world::active_bounty_count);
	CHECK(seed_a == seed_b);
	for (std::size_t i = 0; i < world::active_bounty_count; ++i)
	{
		CHECK(active_a[i].id == active_b[i].id);
		CHECK(active_a[i].kind == active_b[i].kind);
		for (std::size_t j = i + 1; j < world::active_bounty_count; ++j)
		{
			CHECK(active_a[i].kind != active_a[j].kind);
		}
	}

	// Set up explicit slots for deterministic completion + rotation.
	active_a = {
		{"b1", world::BountyKind::win_duels, "", 1, 0, 35, false},
		{"b2", world::BountyKind::cast_spells, "", 5, 2, 40, false},
		{"b3", world::BountyKind::deal_damage, "", 20, 10, 50, false},
	};
	world::ensure_active_bounties(active_a, seed_a);
	CHECK_FALSE(active_a[0].label.empty());

	bool reroll_available = true;
	REQUIRE(world::reroll_bounty(active_a, 2, seed_a, reroll_available));
	CHECK_FALSE(reroll_available);
	CHECK(active_a[2].kind != world::BountyKind::deal_damage);
	CHECK_FALSE(world::reroll_bounty(active_a, 0, seed_a, reroll_available));

	world::BountyMatchReport report;
	report.won = true;
	report.spells_cast = 3;
	const auto update =
		world::evaluate_bounties_after_duel(active_a, seed_a, reroll_available, report);
	CHECK(update.completed_count == 2);
	CHECK(update.total_reward_currency == 75);
	CHECK(reroll_available); // reset after duel
	CHECK(active_a.size() == world::active_bounty_count);
	// Completed bounties stay visible and claimable until explicitly claimed.
	CHECK(active_a[0].completed);
	CHECK(active_a[0].kind == world::BountyKind::win_duels);
	CHECK(active_a[1].completed);
	CHECK(active_a[1].kind == world::BountyKind::cast_spells);
	CHECK(world::claimable_bounty_count(active_a) == 2);
	CHECK_FALSE(world::reroll_bounty(active_a, 0, seed_a, reroll_available));
	CHECK(reroll_available); // rejected reroll on completed slot does not consume reroll

	int bounty_streak = 0;
	const auto claim = world::claim_completed_bounties(active_a, seed_a, bounty_streak);
	CHECK(claim.claimed);
	CHECK(claim.claimed_count == 2);
	CHECK(claim.base_reward_currency == 75);
	CHECK(claim.milestone_bonus_currency == 0);
	CHECK(bounty_streak == 2);
	CHECK(world::claimable_bounty_count(active_a) == 0);
	CHECK(active_a[0].kind != world::BountyKind::win_duels);
	CHECK(active_a[1].kind != world::BountyKind::cast_spells);

	// ensure_active_bounties strips duplicate kinds and clamps progress/target.
	std::vector<world::ActiveBounty> messy = {
		{"", world::BountyKind::win_duels, "", 0, 5, -10, false},
		{"dup", world::BountyKind::win_duels, "dup", 3, 1, 50, false},
	};
	world::ensure_active_bounties(messy, seed_a);
	REQUIRE(messy.size() == world::active_bounty_count);
	CHECK(messy[0].target_value == 1);
	CHECK(messy[0].progress == 1);
	CHECK(messy[0].completed);
	CHECK(messy[0].reward_currency == 0);
	CHECK(messy[1].kind != messy[0].kind);
	CHECK(messy[2].kind != messy[0].kind);
	CHECK(messy[2].kind != messy[1].kind);
}

TEST_CASE("save v4 -> v5 migration, is_deck_mono_color, and apply_post_duel_progression")
{
	world::PackData pack = make_progression_pack();
	world::CampaignSave save = world::make_default_save(pack);
	save.schema_version = 4;
	save.unlocked_achievement_ids = {"first_win", "first_win", "bogus_achievement"};
	save.active_bounties.clear();
	save.bounties_completed = -3;
	save.skirmishes_played = -1;
	save.modifier_cups_won = -2;

	world::sanitize_save(save, pack);
	CHECK(save.schema_version == world::current_save_schema_version);
	REQUIRE(save.unlocked_achievement_ids.size() == 1);
	CHECK(save.unlocked_achievement_ids[0] == "first_win");
	CHECK(save.active_bounties.size() == world::active_bounty_count);
	CHECK(save.bounties_completed == 0);
	CHECK(save.skirmishes_played == 0);
	CHECK(save.modifier_cups_won == 0);

	CHECK(world::is_deck_mono_color({"plains", "w_c"}, pack));
	CHECK_FALSE(world::is_deck_mono_color({"plains", "c_c"}, pack));
	CHECK_FALSE(world::is_deck_mono_color({"plains", "w_c", "r_c"}, pack));

	save.wins = 1;
	save.unlocked_achievement_ids.clear();
	save.active_bounties = {
		{"win1", world::BountyKind::win_duels, "", 1, 0, 40, false},
		{"cyc", world::BountyKind::use_cycling_or_flashback, "", 2, 0, 50, false},
		{"sk", world::BountyKind::play_skirmish, "", 1, 0, 30, false},
	};
	world::BountyMatchReport report;
	report.won = true;
	report.mono_color_deck = true;
	report.final_player_life = 20;
	report.spells_cast = 5;
	report.cyclings = 2;
	const auto prog = world::apply_post_duel_progression(save, pack, report, true);
	CHECK(prog.bounties.completed_count == 2);
	CHECK(save.bounties_completed == 0); // credited only on explicit claim
	CHECK(prog.bounties.total_reward_currency == 90);
	CHECK(prog.achievements.newly_unlocked_ids.size() >= 5);
	CHECK(prog.total_bonus_currency == prog.achievements.total_reward_currency);
	CHECK(save.currency == prog.total_bonus_currency);

	const auto claimed = world::claim_completed_bounties(save);
	CHECK(claimed.claimed);
	CHECK(claimed.claimed_count == 2);
	CHECK(claimed.base_reward_currency == 90);
	CHECK(save.bounties_completed == 2);
	// Claiming bounties also evaluates achievements (unlocks bounty_hunter: +30).
	CHECK(std::find(save.unlocked_achievement_ids.begin(), save.unlocked_achievement_ids.end(),
					"bounty_hunter") != save.unlocked_achievement_ids.end());
	CHECK(save.currency == prog.total_bonus_currency + claimed.total_reward_currency + 30);
}

TEST_CASE("Save v10 defaults and v1 through v9 migration in sanitize_save")
{
	const world::PackData pack = make_progression_pack();
	CHECK(world::current_save_schema_version == 10);
	CHECK(world::max_custom_deck_slots == 12);
	CHECK(world::max_sideboard_cards == 15);

	const world::CampaignSave fresh = world::make_default_save(pack);
	CHECK(fresh.schema_version == 10);
	CHECK_FALSE(fresh.colorblind_mode);
	CHECK(fresh.rumble_enabled);
	CHECK_FALSE(fresh.reduce_motion);
	CHECK(fresh.bounty_streak == 0);
	CHECK(fresh.pity_uncommon == 0);
	CHECK(fresh.pity_rare == 0);
	CHECK(fresh.crafting_shards == 0);
	CHECK(fresh.duels_since_shop_refresh == 0);
	CHECK_FALSE(fresh.sfx_muted);
	CHECK_FALSE(fresh.music_muted);
	CHECK_FALSE(fresh.muted);
	CHECK_FALSE(fresh.high_contrast);
	CHECK_FALSE(fresh.large_text);
	CHECK_FALSE(fresh.tap_only_mode);
	CHECK_FALSE(fresh.left_handed_hud);
	CHECK_FALSE(fresh.casual_assist);
	CHECK_FALSE(fresh.auto_resume_on_launch);
	CHECK(fresh.master_league_tier == 0);
	CHECK(fresh.title_defenses == 0);
	CHECK(fresh.ng_plus_badge_club_ids.empty());
	CHECK(fresh.completed_lesson_ids.empty());
	CHECK(fresh.completed_daily_seed == 0);
	CHECK(fresh.completed_weekly_seed == 0);
	CHECK(fresh.daily_cup_best_score == 0);
	CHECK(fresh.swiss_leagues_won == 0);
	CHECK(fresh.unlocked_secret_npc_ids.empty());
	CHECK(fresh.trader_last_swap_seed == 0);
	CHECK(fresh.story_flags.empty());
	CHECK(fresh.seen_beat_ids.empty());
	CHECK(fresh.quest_branch_choices.empty());
	CHECK(fresh.spire_runs_completed == 0);
	CHECK(fresh.spire_highest_floor == 0);
	CHECK(fresh.spire_clears == 0);
	CHECK(fresh.active_locale.empty());
	CHECK(fresh.active_mood_id.empty());
	CHECK(fresh.adaptive_bgm_enabled);
	CHECK(fresh.custom_decks.size() == world::max_custom_deck_slots);

	for (int ver = 1; ver <= 9; ++ver)
	{
		world::CampaignSave legacy;
		legacy.schema_version = ver;
		legacy.pack_id = pack.id;
		legacy.selected_deck_id = "starter_w";
		legacy.currency = ver * 15;
		legacy.wins = ver;
		legacy.muted = (ver % 2 == 1);
		legacy.adaptive_bgm_enabled = false;
		if (ver >= 2)
		{
			legacy.collection["r_c"] = 1;
			legacy.custom_decks.resize(world::max_custom_deck_slots);
			legacy.custom_decks[0].name = "Legacy Deck";
			legacy.custom_decks[0].entries = {{"plains", 3}, {"r_c", 1}};
		}
		world::sanitize_save(legacy, pack);
		CHECK(legacy.schema_version == 10);
		CHECK(legacy.adaptive_bgm_enabled);
		CHECK(legacy.spire_runs_completed == 0);
		CHECK(legacy.spire_highest_floor == 0);
		CHECK(legacy.spire_clears == 0);
		CHECK(legacy.currency == ver * 15);
		CHECK(legacy.wins == ver);
		CHECK_FALSE(legacy.colorblind_mode);
		CHECK(legacy.rumble_enabled);
		CHECK(legacy.bounty_streak == 0);
		CHECK(legacy.pity_uncommon == 0);
		CHECK(legacy.pity_rare == 0);
		CHECK(legacy.master_league_tier == 0);
		CHECK(legacy.title_defenses == 0);
		CHECK(legacy.daily_cup_best_score == 0);
		CHECK(legacy.swiss_leagues_won == 0);
		const bool expect_muted = (ver < 8) && (ver % 2 == 1);
		CHECK(legacy.sfx_muted == expect_muted);
		CHECK(legacy.music_muted == expect_muted);
		CHECK(legacy.muted == expect_muted);
		CHECK(legacy.active_bounties.size() == world::active_bounty_count);
		CHECK(legacy.custom_decks.size() == world::max_custom_deck_slots);
		if (ver == 1)
		{
			CHECK(legacy.collection.at("w_c") == 1);
			CHECK(legacy.custom_decks[0].name == "White Starter");
		}
		else
		{
			CHECK(legacy.collection.at("r_c") == 1);
			CHECK(legacy.collection.find("w_c") == legacy.collection.end());
			CHECK(legacy.custom_decks[0].name == "Legacy Deck");
		}
	}

	// On v8 saves, muted is derived strictly from (sfx_muted && music_muted).
	world::CampaignSave split_mute = world::make_default_save(pack);
	split_mute.schema_version = 8;
	split_mute.sfx_muted = true;
	split_mute.music_muted = false;
	split_mute.muted = true;
	world::sanitize_save(split_mute, pack);
	CHECK(split_mute.schema_version == 10);
	CHECK(split_mute.sfx_muted);
	CHECK_FALSE(split_mute.music_muted);
	CHECK_FALSE(split_mute.muted);

	split_mute.schema_version = 8;
	split_mute.music_muted = true;
	split_mute.muted = false;
	world::sanitize_save(split_mute, pack);
	CHECK(split_mute.schema_version == 10);
	CHECK(split_mute.muted);

	// Non-empty v8 save with legacy muted=true and both split flags false clears muted without
	// promoting.
	world::CampaignSave v8_muted_only = world::make_default_save(pack);
	v8_muted_only.schema_version = 8;
	v8_muted_only.collection["r_c"] = 1;
	v8_muted_only.muted = true;
	v8_muted_only.sfx_muted = false;
	v8_muted_only.music_muted = false;
	world::sanitize_save(v8_muted_only, pack);
	CHECK(v8_muted_only.schema_version == 10);
	CHECK_FALSE(v8_muted_only.sfx_muted);
	CHECK_FALSE(v8_muted_only.music_muted);
	CHECK_FALSE(v8_muted_only.muted);
	CHECK(v8_muted_only.collection.at("r_c") == 1);
	CHECK(v8_muted_only.custom_decks[0].name == "White Starter");

	world::CampaignSave explicit_prefs = world::make_default_save(pack);
	explicit_prefs.colorblind_mode = true;
	explicit_prefs.rumble_enabled = false;
	explicit_prefs.reduce_motion = true;
	explicit_prefs.high_contrast = true;
	explicit_prefs.large_text = true;
	explicit_prefs.tap_only_mode = true;
	explicit_prefs.left_handed_hud = true;
	explicit_prefs.casual_assist = true;
	explicit_prefs.auto_resume_on_launch = true;
	world::sanitize_save(explicit_prefs, pack);
	CHECK(explicit_prefs.colorblind_mode);
	CHECK_FALSE(explicit_prefs.rumble_enabled);
	CHECK(explicit_prefs.reduce_motion);
	CHECK(explicit_prefs.high_contrast);
	CHECK(explicit_prefs.large_text);
	CHECK(explicit_prefs.tap_only_mode);
	CHECK(explicit_prefs.left_handed_hud);
	CHECK(explicit_prefs.casual_assist);
	CHECK(explicit_prefs.auto_resume_on_launch);
}

TEST_CASE("adversarial sanitize_save clamping and preference survival across pack switches")
{
	world::PackData pack_a = make_progression_pack();

	world::CampaignSave save = world::make_default_save(pack_a);
	save.best_tournament_round = 9;
	save.current_win_streak = 5;
	save.best_win_streak = 2;
	save.active_deck_slot = 99;
	save.sfx_volume = std::numeric_limits<float>::quiet_NaN();
	save.music_volume = 2.5f;
	save.bounty_streak = -4;
	save.pity_uncommon = 99;
	save.pity_rare = -3;
	save.custom_decks.resize(6);
	save.custom_decks[0].name.clear();
	save.custom_decks[0].entries = {
		{"plains", 500},
		{"ghost_card", 3},
		{"w_c", 0},
		{"w_c", -2},
	};
	save.collection = {
		{"w_c", 0}, {"r_c", -5}, {"u_u", 99}, {"plains", 4}, {"unknown_card", 2},
	};
	save.rematch_defeated_npc_ids = {"c1_m1", "c1_m1", "ghost_npc"};
	save.defeated_npc_ids = {"ch_boss", "ch_boss", "ghost_npc"};
	save.pending_bonus_boosters = {"ember_pack", "ember_pack", "ghost_booster"};
	save.active_bounties = {
		{"done1", world::BountyKind::win_duels, "Win 1 duel", 1, 1, 45, true},
	};
	// Preferences to preserve
	save.sfx_muted = true;
	save.music_muted = true;
	save.muted = true;
	save.display_filter = world::DisplayFilter::crt;
	save.reduce_motion = true;
	save.colorblind_mode = true;
	save.rumble_enabled = false;
	save.ai_speed = world::AiSpeed::fast;

	world::sanitize_save(save, pack_a);
	CHECK(save.best_tournament_round == 4);
	CHECK(save.best_win_streak == 5);
	CHECK(save.active_deck_slot == static_cast<int>(world::max_custom_deck_slots) - 1);
	CHECK(save.sfx_volume == doctest::Approx(0.8f));
	CHECK(save.music_volume == doctest::Approx(1.0f));
	CHECK(save.bounty_streak == 0);
	CHECK(save.pity_uncommon == world::pity_uncommon_threshold);
	CHECK(save.pity_rare == 0);
	REQUIRE(save.custom_decks.size() == world::max_custom_deck_slots);
	CHECK(save.custom_decks[0].name == "Deck 1");
	REQUIRE(save.custom_decks[0].entries.size() == 1);
	CHECK(save.custom_decks[0].entries[0].card_id == "plains");
	CHECK(save.custom_decks[0].entries[0].count == world::max_total_deck_cards(pack_a));
	CHECK(save.collection.count("w_c") == 0);
	CHECK(save.collection.count("r_c") == 0);
	CHECK(save.collection.count("plains") == 0);
	CHECK(save.collection.count("unknown_card") == 0);
	CHECK(save.collection.at("u_u") == pack_a.max_copies_per_card);
	CHECK(save.champion_defeated);
	CHECK(save.rematch_defeated_npc_ids == std::vector<std::string>{"c1_m1"});
	CHECK(save.defeated_npc_ids == std::vector<std::string>{"ch_boss"});
	CHECK(save.pending_bonus_boosters == std::vector<std::string>{"ember_pack", "ember_pack"});
	CHECK(save.active_bounties.size() == world::active_bounty_count);
	CHECK(save.active_bounties[0].id == "done1");
	CHECK(save.active_bounties[0].completed);

	// Switch to a different pack: foreign entities cleared, user preferences survive intact.
	world::PackData pack_b = make_valid_pack();
	pack_b.id = "other_pack";
	world::sanitize_save(save, pack_b);
	CHECK(save.pack_id == "other_pack");
	CHECK(save.selected_deck_id == "starter");
	CHECK(save.defeated_npc_ids.empty());
	CHECK(save.rematch_defeated_npc_ids.empty());
	CHECK(save.pending_bonus_boosters.empty());
	CHECK(save.muted);
	CHECK(save.display_filter == world::DisplayFilter::crt);
	CHECK(save.reduce_motion);
	CHECK(save.colorblind_mode);
	CHECK_FALSE(save.rumble_enabled);
	CHECK(save.ai_speed == world::AiSpeed::fast);
}

TEST_CASE("bounty new kinds, claimable lifecycle, and 3/6/10 streak milestones")
{
	CHECK(world::parse_bounty_kind("win_cup_round") == world::BountyKind::win_cup_round);
	CHECK(world::parse_bounty_kind("play_limited_match") == world::BountyKind::play_limited_match);
	CHECK(world::parse_bounty_kind("win_rematch") == world::BountyKind::win_rematch);
	CHECK(world::to_string(world::BountyKind::win_cup_round) == "win_cup_round");
	CHECK(world::to_string(world::BountyKind::play_limited_match) == "play_limited_match");
	CHECK(world::to_string(world::BountyKind::win_rematch) == "win_rematch");

	CHECK(world::bounty_streak_milestone_bonus(0) == 0);
	CHECK(world::bounty_streak_milestone_bonus(2) == 0);
	CHECK(world::bounty_streak_milestone_bonus(3) == 50);
	CHECK(world::bounty_streak_milestone_bonus(6) == 100);
	CHECK(world::bounty_streak_milestone_bonus(10) == 200);
	CHECK(world::bounty_streak_milestone_bonus(13) == 50);
	CHECK(world::bounty_streak_milestone_bonus(16) == 100);
	CHECK(world::bounty_streak_milestone_bonus(20) == 200);
	CHECK(world::bounty_streak_meter_value(0) == 0);
	CHECK(world::bounty_streak_meter_value(3) == 3);
	CHECK(world::bounty_streak_meter_value(10) == 10);
	CHECK(world::bounty_streak_meter_value(11) == 1);

	world::PackData pack = make_progression_pack();
	world::CampaignSave save = world::make_default_save(pack);
	save.bounty_streak = 2; // next claim hits milestone 3 (+50)
	save.active_bounties = {
		{"cup", world::BountyKind::win_cup_round, "", 1, 0, 45, false},
		{"lim", world::BountyKind::play_limited_match, "", 1, 0, 40, false},
		{"rem", world::BountyKind::win_rematch, "", 1, 0, 50, false},
	};

	// Non-winning cup/rematch do not advance, limited play advances regardless of outcome.
	world::BountyMatchReport loss_report;
	loss_report.won = false;
	loss_report.is_cup = true;
	loss_report.is_limited = true;
	loss_report.is_rematch = true;
	const auto u1 = world::evaluate_bounties_after_duel(
		save.active_bounties, save.bounty_rotation_seed, save.bounty_reroll_available, loss_report);
	CHECK(u1.completed_count == 1);
	CHECK(save.active_bounties[1].completed);
	CHECK_FALSE(save.active_bounties[0].completed);
	CHECK_FALSE(save.active_bounties[2].completed);

	// Winning cup + rematch completes the remaining two without disturbing slot 1.
	world::BountyMatchReport win_report;
	win_report.won = true;
	win_report.is_cup = true;
	win_report.is_rematch = true;
	const auto u2 = world::evaluate_bounties_after_duel(
		save.active_bounties, save.bounty_rotation_seed, save.bounty_reroll_available, win_report);
	CHECK(u2.completed_count == 2);
	CHECK(world::claimable_bounty_count(save.active_bounties) == 3);

	// Single claim hits milestone 3 (+50).
	const auto c1 = world::claim_bounty(save, 0);
	REQUIRE(c1.claimed);
	CHECK(c1.base_reward_currency == 45);
	CHECK(c1.milestone_bonus_currency == 50);
	CHECK(c1.hit_milestone == 3);
	CHECK(save.bounty_streak == 3);
	// 45 base + 50 milestone + 30 first_bounty achievement unlocked on claim.
	CHECK(save.currency == 125);
	CHECK(save.bounties_completed == 1);
	CHECK_FALSE(world::claim_bounty(save, 0).claimed);
	CHECK_FALSE(world::claim_bounty(save, 99).claimed);

	// Advance streak to 5, then claim_completed_bounties claims slots 1 & 2 hitting milestone 6
	// (+100).
	save.bounty_streak = 5;
	const auto c_all = world::claim_completed_bounties(save);
	REQUIRE(c_all.claimed);
	CHECK(c_all.claimed_count == 2);
	CHECK(c_all.base_reward_currency == 90);
	CHECK(c_all.milestone_bonus_currency == 100);
	CHECK(c_all.hit_milestone == 6);
	CHECK(save.bounty_streak == 7);
	CHECK(save.currency == 315);
	CHECK(save.bounties_completed == 3);

	// Reaching milestone 10 awards +200.
	save.bounty_streak = 9;
	save.active_bounties[0] = {"m10", world::BountyKind::win_duels, "", 1, 1, 35, true};
	const auto c10 = world::claim_bounty(save, 0);
	REQUIRE(c10.claimed);
	CHECK(c10.milestone_bonus_currency == 200);
	CHECK(c10.hit_milestone == 10);
	CHECK(save.bounty_streak == 10);
}

TEST_CASE("P1 10-kind BountyKind matrix, negative clamping, and isolated Achievement gates")
{
	SUBCASE("full 10-kind BountyKind matrix, negative clamping, pre-completed skip, and OOB reroll")
	{
		std::uint64_t seed = 4242ULL;
		bool reroll = true;
		auto run_single =
			[&](world::BountyKind kind, int target, const world::BountyMatchReport& rep)
		{
			std::vector<world::ActiveBounty> active;
			world::ActiveBounty slot;
			slot.id = "target";
			slot.kind = kind;
			slot.target_value = target;
			slot.reward_currency = 40;
			active.push_back(slot);
			world::evaluate_bounties_after_duel(active, seed, reroll, rep);
			return active[0].progress;
		};

		// 1. win_duels
		world::BountyMatchReport r;
		r.won = false;
		CHECK(run_single(world::BountyKind::win_duels, 2, r) == 0);
		r.won = true;
		CHECK(run_single(world::BountyKind::win_duels, 2, r) == 1);

		// 2. mono_color_win
		r = {};
		r.won = false;
		r.mono_color_deck = true;
		CHECK(run_single(world::BountyKind::mono_color_win, 2, r) == 0);
		r.won = true;
		CHECK(run_single(world::BountyKind::mono_color_win, 2, r) == 1);

		// 3. high_life_win (14 vs 15 boundary + loss block)
		r = {};
		r.won = true;
		r.final_player_life = 14;
		CHECK(run_single(world::BountyKind::high_life_win, 2, r) == 0);
		r.final_player_life = 15;
		CHECK(run_single(world::BountyKind::high_life_win, 2, r) == 1);
		r.won = false;
		r.final_player_life = 20;
		CHECK(run_single(world::BountyKind::high_life_win, 2, r) == 0);

		// 4. cast_spells (+ negative clamp)
		r = {};
		r.spells_cast = -5;
		CHECK(run_single(world::BountyKind::cast_spells, 10, r) == 0);
		r.spells_cast = 4;
		CHECK(run_single(world::BountyKind::cast_spells, 10, r) == 4);

		// 5. summon_creatures (+ negative clamp)
		r = {};
		r.creatures_summoned = -2;
		CHECK(run_single(world::BountyKind::summon_creatures, 10, r) == 0);
		r.creatures_summoned = 3;
		CHECK(run_single(world::BountyKind::summon_creatures, 10, r) == 3);

		// 6. deal_damage (+ negative clamp)
		r = {};
		r.damage_dealt = -99;
		CHECK(run_single(world::BountyKind::deal_damage, 50, r) == 0);
		r.damage_dealt = 17;
		CHECK(run_single(world::BountyKind::deal_damage, 50, r) == 17);

		// 7. win_with_modifier
		r = {};
		r.won = true;
		r.modifier = rules::DuelModifier::none;
		CHECK(run_single(world::BountyKind::win_with_modifier, 2, r) == 0);
		r.won = false;
		r.modifier = rules::DuelModifier::pauper;
		CHECK(run_single(world::BountyKind::win_with_modifier, 2, r) == 0);
		r.won = true;
		CHECK(run_single(world::BountyKind::win_with_modifier, 2, r) == 1);

		// 8. solve_puzzle
		r = {};
		r.won = false;
		r.is_puzzle = true;
		CHECK(run_single(world::BountyKind::solve_puzzle, 2, r) == 0);
		r.won = true;
		r.is_puzzle = false;
		CHECK(run_single(world::BountyKind::solve_puzzle, 2, r) == 0);
		r.is_puzzle = true;
		CHECK(run_single(world::BountyKind::solve_puzzle, 2, r) == 1);

		// 9. play_skirmish (loss-allowed)
		r = {};
		r.won = false;
		r.is_skirmish = true;
		CHECK(run_single(world::BountyKind::play_skirmish, 2, r) == 1);

		// 10. use_cycling_or_flashback (cycling + flashback + saga summing + negative clamp)
		r = {};
		r.cyclings = 2;
		r.flashbacks = 1;
		r.saga_chapters = 3;
		CHECK(run_single(world::BountyKind::use_cycling_or_flashback, 10, r) == 6);
		r.cyclings = -5;
		r.flashbacks = 2;
		r.saga_chapters = -3;
		CHECK(run_single(world::BountyKind::use_cycling_or_flashback, 10, r) == 2);

		// Pre-completed slot does not double-count reward; OOB reroll preserves reroll_available.
		world::ActiveBounty done;
		done.id = "already_done";
		done.kind = world::BountyKind::win_duels;
		done.target_value = 1;
		done.progress = 1;
		done.reward_currency = 90;
		done.completed = true;
		std::vector<world::ActiveBounty> board = {done};
		world::ensure_active_bounties(board, seed);
		reroll = true;
		CHECK_FALSE(world::reroll_bounty(board, 99, seed, reroll));
		CHECK(reroll);
		world::BountyMatchReport win_rep;
		win_rep.won = true;
		const auto upd = world::evaluate_bounties_after_duel(board, seed, reroll, win_rep);
		CHECK(upd.completed_count == 0);
		CHECK(upd.total_reward_currency == 0);
		CHECK(board[0].id == "already_done");
	}

	SUBCASE("isolated Achievement negative win-gating, flashback/saga tactician, odd collector_50, "
			"streak fallback")
	{
		// Negative win-gating: loss with meeting metrics must unlock NONE of the duel-win medals.
		world::AchievementEvalContext loss_ctx;
		loss_ctx.has_duel_report = true;
		loss_ctx.won_last_duel = false;
		loss_ctx.last_mono_color = true;
		loss_ctx.last_final_life = 25;
		loss_ctx.last_spells_cast = 10;
		loss_ctx.last_cyclings = 3;
		loss_ctx.last_flashbacks = 2;
		loss_ctx.last_saga_chapters = 1;
		std::vector<std::string> unlocked;
		CHECK(world::evaluate_achievements(loss_ctx, unlocked).newly_unlocked_ids.empty());

		// v3_tactician flashback-only path.
		world::AchievementEvalContext fb_ctx;
		fb_ctx.has_duel_report = true;
		fb_ctx.won_last_duel = true;
		fb_ctx.last_flashbacks = 1;
		unlocked.clear();
		(void)world::evaluate_achievements(fb_ctx, unlocked);
		CHECK(std::find(unlocked.begin(), unlocked.end(), "v3_tactician") != unlocked.end());

		// v3_tactician saga-only path.
		world::AchievementEvalContext saga_ctx;
		saga_ctx.has_duel_report = true;
		saga_ctx.won_last_duel = true;
		saga_ctx.last_saga_chapters = 1;
		unlocked.clear();
		(void)world::evaluate_achievements(saga_ctx, unlocked);
		CHECK(std::find(unlocked.begin(), unlocked.end(), "v3_tactician") != unlocked.end());

		// flawless_win 19 vs 20 & spellslinger 4 vs 5.
		world::AchievementEvalContext near_ctx;
		near_ctx.has_duel_report = true;
		near_ctx.won_last_duel = true;
		near_ctx.last_final_life = 19;
		near_ctx.last_spells_cast = 4;
		unlocked.clear();
		(void)world::evaluate_achievements(near_ctx, unlocked);
		CHECK(std::find(unlocked.begin(), unlocked.end(), "flawless_win") == unlocked.end());
		CHECK(std::find(unlocked.begin(), unlocked.end(), "spellslinger") == unlocked.end());

		// collector_50 odd rounding (total=5: 2/5 fails, 3/5 passes).
		world::AchievementEvalContext odd_low;
		odd_low.collection_owned = 2;
		odd_low.collection_total = 5;
		unlocked.clear();
		(void)world::evaluate_achievements(odd_low, unlocked);
		CHECK(std::find(unlocked.begin(), unlocked.end(), "collector_50") == unlocked.end());

		world::AchievementEvalContext odd_hi;
		odd_hi.collection_owned = 3;
		odd_hi.collection_total = 5;
		unlocked.clear();
		(void)world::evaluate_achievements(odd_hi, unlocked);
		CHECK(std::find(unlocked.begin(), unlocked.end(), "collector_50") != unlocked.end());

		// streak_3 and streak_5 via best_win_streak fallback (current_win_streak == 0).
		world::AchievementEvalContext s3;
		s3.current_win_streak = 0;
		s3.best_win_streak = 3;
		unlocked.clear();
		(void)world::evaluate_achievements(s3, unlocked);
		CHECK(std::find(unlocked.begin(), unlocked.end(), "streak_3") != unlocked.end());
		CHECK(std::find(unlocked.begin(), unlocked.end(), "streak_5") == unlocked.end());

		world::AchievementEvalContext s5;
		s5.current_win_streak = 0;
		s5.best_win_streak = 5;
		unlocked.clear();
		(void)world::evaluate_achievements(s5, unlocked);
		CHECK(std::find(unlocked.begin(), unlocked.end(), "streak_5") != unlocked.end());
	}
}

TEST_CASE(
	"Wave 2 crafting shards, salvage, rotating deals, cosmetics, foils, keeper limited, and cubes")
{
	world::PackData pack = make_wave2_pack();
	pack.crafting_shards = {5, 15, 40, 20, 60, 160};
	pack.shop_deals = {3, 25, 2, 30};
	pack.foil_pricing = {100, 250, 500};
	pack.limited_entry_fees = {200, 250};

	world::CosmeticDef mat_default;
	mat_default.id = "mat_base";
	mat_default.name = "Base Mat";
	mat_default.kind = world::CosmeticKind::playmat;
	mat_default.default_unlocked = true;
	pack.cosmetics.push_back(mat_default);

	world::CosmeticDef mat_gold;
	mat_gold.id = "mat_gold";
	mat_gold.name = "Gold Mat";
	mat_gold.kind = world::CosmeticKind::playmat;
	mat_gold.price = 120;
	mat_gold.required_badges = 0;
	pack.cosmetics.push_back(mat_gold);

	world::CosmeticDef back_locked;
	back_locked.id = "back_pro";
	back_locked.name = "Pro Back";
	back_locked.kind = world::CosmeticKind::card_back;
	back_locked.price = 80;
	back_locked.required_badges = 1;
	pack.cosmetics.push_back(back_locked);

	world::LimitedCubeDef cube;
	cube.id = "mini_cube";
	cube.name = "Mini Cube";
	cube.singleton = true;
	cube.pack_count = 2;
	cube.pack_size = 4;
	cube.sealed_pool_size = 6;
	cube.card_ids = {"w_0", "u_0", "b_0", "r_0", "g_0"};
	pack.limited_cubes.push_back(cube);

	world::CampaignSave save = world::make_default_save(pack);

	// Crafting shards & salvage.
	CHECK(world::shard_refund_for_rarity(pack, rules::CardRarity::rare) == 40);
	save.crafting_shards = 159;
	CHECK_FALSE(world::can_craft_single_card(save, pack, "u_0")); // rare costs 160
	CHECK_FALSE(world::craft_single_card(save, pack, "u_0").has_value());
	save.crafting_shards = 160;
	const auto crafted = world::craft_single_card(save, pack, "u_0");
	REQUIRE(crafted.has_value());
	CHECK(*crafted == 160);
	CHECK(save.crafting_shards == 0);
	CHECK(world::owned_card_count(save, pack, "u_0") == 1);

	CHECK_FALSE(world::salvage_card_copies(save, pack, "plains", 1).ok);
	CHECK_FALSE(world::salvage_card_copies(save, pack, "tok_w", 1).ok);
	CHECK_FALSE(world::salvage_card_copies(save, pack, "u_0", 0).ok);
	CHECK_FALSE(world::salvage_card_copies(save, pack, "u_0", 3).ok); // keep last copy
	CHECK(world::owned_card_count(save, pack, "u_0") == 1);
	save.collection["u_0"] = 2;
	const auto salv = world::salvage_card_copies(save, pack, "u_0", 3); // clamps to leave 1 owned
	CHECK(salv.ok);
	CHECK(salv.cards_salvaged == 1);
	CHECK(salv.shards_earned == 40);
	CHECK(world::owned_card_count(save, pack, "u_0") == 1);
	save.collection.erase("u_0"); // restore unowned state for later foil upgrade test

	save.collection["w_3"] = 6; // surplus = 2 over max_copies 4
	const auto surp = world::salvage_surplus_collection(save, pack);
	CHECK(surp.ok);
	CHECK(surp.cards_salvaged == 2);
	CHECK(save.collection.at("w_3") == 4);

	// Rotating shop deals.
	const auto deals_a = world::current_shop_deals(save, pack);
	const auto deals_b = world::current_shop_deals(save, pack);
	REQUIRE(deals_a.size() == 3);
	CHECK(deals_a[0].item_id == deals_b[0].item_id);
	CHECK(deals_a[2].kind == world::ShopDealKind::booster);
	CHECK(deals_a[2].sale_price < deals_a[2].base_price);

	save.currency = 1000;
	CHECK_FALSE(world::buy_shop_deal(save, pack, 99));
	world::ShopDeal bought;
	REQUIRE(world::buy_shop_deal(save, pack, 2, &bought));
	CHECK(bought.kind == world::ShopDealKind::booster);
	CHECK(save.pending_bonus_boosters.size() == 1);
	REQUIRE(world::buy_shop_deal(save, pack, 0, &bought));
	CHECK(bought.kind == world::ShopDealKind::single_card);

	const std::uint64_t seed_before = save.shop_rotation_seed;
	world::advance_shop_rotation_after_duel(save, pack);
	CHECK(save.duels_since_shop_refresh == 1);
	CHECK(save.shop_rotation_seed == seed_before);
	world::advance_shop_rotation_after_duel(save, pack);
	CHECK(save.duels_since_shop_refresh == 0);
	CHECK(save.shop_rotation_seed != seed_before);
	REQUIRE(world::reroll_shop_deals(save, pack, true));

	// Cosmetics & foil upgrades + sanitize_save enforcement.
	CHECK(world::parse_cosmetic_kind("card_back") == world::CosmeticKind::card_back);
	CHECK(world::to_string(world::CosmeticKind::foil_upgrade) == "foil_upgrade");
	CHECK(world::is_cosmetic_unlocked(save, pack, "mat_base"));
	CHECK_FALSE(world::buy_cosmetic(save, pack, "mat_base"));
	CHECK_FALSE(world::buy_cosmetic(save, pack, "back_pro")); // badge locked
	REQUIRE(world::buy_cosmetic(save, pack, "mat_gold"));
	REQUIRE(world::equip_cosmetic(save, pack, "mat_gold"));
	CHECK(save.equipped_playmat_id == "mat_gold");
	world::unequip_cosmetic(save, world::CosmeticKind::playmat);
	CHECK(save.equipped_playmat_id.empty());

	save.equipped_playmat_id = "back_pro";	 // wrong kind + locked
	save.equipped_card_back_id = "back_pro"; // locked
	save.unlocked_cosmetic_ids.push_back("ghost_cosmetic");
	save.foil_card_ids = {"plains", "tok_w", "w_0", "w_0"};
	world::sanitize_save(save, pack);
	CHECK(save.equipped_playmat_id.empty());
	CHECK(save.equipped_card_back_id.empty());
	CHECK(save.unlocked_cosmetic_ids == std::vector<std::string>{"mat_gold"});
	CHECK(save.foil_card_ids == std::vector<std::string>{"w_0"});

	CHECK_FALSE(world::buy_foil_upgrade(save, pack, "w_0")); // already foiled
	CHECK_FALSE(world::buy_foil_upgrade(save, pack, "plains"));
	CHECK_FALSE(world::buy_foil_upgrade(save, pack, "u_0")); // unowned
	save.collection["u_0"] = 1;
	REQUIRE(world::buy_foil_upgrade(save, pack, "u_0"));
	CHECK(world::is_card_foiled(save, "u_0"));

	// Keeper Limited, Cube wrap, and deck export.
	CHECK(world::limited_keeper_entry_fee(pack, world::LimitedFormat::sealed) == 250);
	save.currency = 249;
	CHECK_FALSE(world::can_start_keeper_limited(save, pack, world::LimitedFormat::sealed));
	CHECK_FALSE(world::start_limited_run_with_entry(save, pack, world::LimitedFormat::sealed, 7ULL,
													true, "mini_cube")
					.has_value());
	CHECK(save.currency == 249);

	save.currency = 500;
	auto ksealed = world::start_limited_run_with_entry(save, pack, world::LimitedFormat::sealed,
													   7ULL, true, "mini_cube");
	REQUIRE(ksealed.has_value());
	CHECK(save.currency == 250);
	CHECK(ksealed->cube_id == "mini_cube");
	CHECK(ksealed->player_pool.size() == 6); // wraps 5-card cube deterministically
	CHECK_FALSE(ksealed->pool_granted_to_collection);
	const auto pre_finish_sealed = world::grant_keeper_limited_pool(save, pack, *ksealed);
	CHECK(pre_finish_sealed.cards_added == 0);
	CHECK(pre_finish_sealed.duplicates_converted == 0);
	CHECK_FALSE(ksealed->pool_granted_to_collection);
	ksealed->finished = true;
	const auto granted_sealed = world::grant_keeper_limited_pool(save, pack, *ksealed);
	CHECK(granted_sealed.cards_added + granted_sealed.duplicates_converted == 6);
	CHECK(ksealed->pool_granted_to_collection);
	const auto idempotent = world::grant_keeper_limited_pool(save, pack, *ksealed);
	CHECK(idempotent.cards_added == 0);
	CHECK(idempotent.duplicates_converted == 0);

	auto kdraft = world::start_limited_run_with_entry(save, pack, world::LimitedFormat::draft, 8ULL,
													  true, "mini_cube");
	REQUIRE(kdraft.has_value());
	CHECK_FALSE(kdraft->pool_granted_to_collection);
	while (kdraft->stage == world::LimitedStage::drafting)
	{
		REQUIRE(world::make_draft_pick(*kdraft, pack, 0));
	}
	CHECK(kdraft->player_pool.size() == 8); // 2 packs * 4 cards
	const auto pre_finish_draft = world::grant_keeper_limited_pool(save, pack, *kdraft);
	CHECK(pre_finish_draft.cards_added == 0);
	CHECK(pre_finish_draft.duplicates_converted == 0);
	CHECK_FALSE(kdraft->pool_granted_to_collection);
	kdraft->finished = true;
	const auto granted = world::grant_keeper_limited_pool(save, pack, *kdraft);
	CHECK(granted.cards_added + granted.duplicates_converted == 8);
	CHECK(kdraft->pool_granted_to_collection);

	CHECK_FALSE(
		world::export_limited_deck_to_slot(save, pack, *kdraft, world::max_custom_deck_slots).ok);
	kdraft->player_deck = {{"plains", 10}, {"g_0", 2}};
	save.collection.erase("g_0");
	const auto exp = world::export_limited_deck_to_slot(save, pack, *kdraft, 3, "Cube Export");
	CHECK(exp.ok);
	CHECK(exp.slot_index == 3);
	CHECK(exp.total_cards == 12);
	CHECK(exp.missing_cards == 2);
}

TEST_CASE("Wave 2 rivals, dialogue precedence, quests, pack achievements/bounties, puzzle "
		  "hints/par, auto-build")
{
	world::PackData pack = make_progression_pack();

	// Add rival NPC + rival arc + quest + pack achievement + pack bounty + puzzle.
	world::NpcDef secret;
	secret.id = "secret_ace";
	secret.name = "Secret";
	secret.title = "Ace";
	secret.deck_id = "starter_w";
	secret.greeting = "Base greet";
	secret.rematch_greeting = "Rematch fallback";
	secret.reward_currency = 90;
	secret.role = world::NpcRole::rival;
	secret.dialogue_variants = {
		{world::DialogueTrigger::first_meet, "First meet"},
		{world::DialogueTrigger::after_win, "After win"},
		{world::DialogueTrigger::after_loss, "After loss"},
		{world::DialogueTrigger::after_badge, "After badge"},
		{world::DialogueTrigger::after_champion, "After champ"},
		{world::DialogueTrigger::active_quest, "Quest active"},
		{world::DialogueTrigger::rematch, "Rematch variant"},
	};
	pack.clubs[0].npcs.push_back(secret);

	CHECK(world::parse_npc_role("rival") == world::NpcRole::rival);
	CHECK(world::to_string(world::NpcRole::rival) == "rival");
	CHECK(world::parse_facing_direction("left") == world::FacingDirection::left);
	CHECK(world::to_string(world::FacingDirection::right) == "right");
	CHECK(world::parse_dialogue_trigger("active_quest") == world::DialogueTrigger::active_quest);
	CHECK(world::effective_npc_ai_tier(0, secret, false) == rules::AiDifficulty::veteran);
	CHECK(world::effective_npc_ai_tier(2, secret, false) == rules::AiDifficulty::master);

	// Dialogue variant precedence.
	world::DialogueContext dctx;
	CHECK(world::resolve_npc_greeting(secret, dctx) == "First meet");
	dctx.defeated_once = true;
	CHECK(world::resolve_npc_greeting(secret, dctx) == "After win");
	dctx.lost_last_match = true;
	CHECK(world::resolve_npc_greeting(secret, dctx) == "After loss");
	dctx.club_badge_earned = true;
	CHECK(world::resolve_npc_greeting(secret, dctx) == "After badge");
	dctx.champion_defeated = true;
	CHECK(world::resolve_npc_greeting(secret, dctx) == "After champ");
	dctx.has_active_quest = true;
	CHECK(world::resolve_npc_greeting(secret, dctx) == "Quest active");
	dctx.rematch_mode = true;
	CHECK(world::resolve_npc_greeting(secret, dctx) == "Rematch variant");

	world::RivalArcDef arc;
	arc.id = "kora";
	arc.name = "Kora";
	arc.title = "Challenger";
	arc.stages = {
		{"kora_s0",
		 0,
		 0,
		 false,
		 "club_1",
		 "starter_w",
		 std::nullopt,
		 50,
		 "ember_pack",
		 "Hi 0",
		 "",
		 "",
		 {},
		 "",
		 std::nullopt,
		 {}},
		{"kora_s1",
		 1,
		 1,
		 true,
		 "citadel",
		 "starter_w",
		 std::nullopt,
		 100,
		 "",
		 "Hi 1",
		 "",
		 "",
		 {},
		 "",
		 std::nullopt,
		 {}},
	};
	pack.rival_arcs.push_back(arc);

	world::CosmeticDef q_cos;
	q_cos.id = "q_mat";
	q_cos.name = "Quest Mat";
	q_cos.kind = world::CosmeticKind::playmat;
	pack.cosmetics.push_back(q_cos);

	world::QuestDef quest;
	quest.id = "q_club1";
	quest.title = "Club 1 Quest";
	quest.club_id = "club_1";
	quest.required_badges = 0;
	quest.objective = {
		world::PredicateMetric::win_duel, 1, std::nullopt, std::nullopt, "", "club_1", "c1_m1", ""};
	quest.reward_currency = 75;
	quest.reward_booster_id = "ember_pack";
	quest.reward_cosmetic_id = "q_mat";
	quest.unlocks_npc_id = "secret_ace";
	pack.quests.push_back(quest);

	world::AchievementDef pack_ach;
	pack_ach.id = "pack_win_1";
	pack_ach.name = "Pack Win";
	pack_ach.reward_currency = 40;
	pack_ach.predicate = world::ProgressionPredicate{
		world::PredicateMetric::defeat_npc, 1, std::nullopt, std::nullopt, "", "", "c1_m1", ""};
	pack.pack_achievements.push_back(pack_ach);

	world::BountyTemplateDef pack_tpl;
	pack_tpl.id = "tpl_white_win";
	pack_tpl.kind = world::BountyKind::win_duels;
	pack_tpl.label = "Win with White";
	pack_tpl.target_value = 1;
	pack_tpl.reward_currency = 65;
	pack_tpl.predicate = world::ProgressionPredicate{world::PredicateMetric::win_with_color,
													 1,
													 std::nullopt,
													 rules::ManaColor::white,
													 "",
													 "",
													 "",
													 ""};
	pack.pack_bounties.push_back(pack_tpl);

	world::PuzzleDef puz;
	puz.id = "puz_par";
	puz.title = "Par Test";
	puz.hint = "Legacy hint";
	puz.reward_currency = 30;
	puz.par_actions = 3;
	puz.player.life = 10;
	puz.opponent.life = 10;
	pack.puzzles.push_back(puz);

	CHECK_NOTHROW(world::validate_pack(pack));
	CHECK(world::resolved_puzzle_hints(puz) == std::vector<std::string>{"Legacy hint"});
	pack.puzzles[0].hints = {"Hint 1", "Hint 2"};
	CHECK(world::resolved_puzzle_hints(pack.puzzles[0]) ==
		  std::vector<std::string>{"Hint 1", "Hint 2"});

	world::CampaignSave save = world::make_default_save(pack);
	CHECK_FALSE(world::is_npc_unlocked(save, pack, "club_1", "secret_ace")); // quest gate
	CHECK(world::build_dialogue_context(save, pack, "club_1", "c1_m1").has_active_quest);

	// Rival progression.
	REQUIRE(world::active_rival_stages_in_club(save, pack, "club_1").size() == 1);
	(void)world::apply_rival_duel_result(save, pack, "kora", -1);
	CHECK(save.rival_stage_progress.at("kora").last_match_lost);
	CHECK(save.rival_stage_progress.at("kora").current_stage == 0);
	const auto rwin = world::apply_rival_duel_result(save, pack, "kora", 1);
	CHECK(rwin.first_npc_win);
	CHECK(rwin.bonus_booster_id == "ember_pack");
	CHECK(save.rival_stage_progress.at("kora").current_stage == 1);
	CHECK(world::active_rival_stages_in_club(save, pack, "citadel").empty()); // needs 1 badge
	save.earned_badge_club_ids.push_back("club_1");
	CHECK(world::active_rival_stages_in_club(save, pack, "citadel").size() == 1);

	// Post-duel progression completes quest, pack achievement, and predicate bounty.
	world::ActiveBounty pred_bounty;
	pred_bounty.id = "pb_0";
	pred_bounty.template_id = "tpl_white_win";
	pred_bounty.kind = world::BountyKind::win_duels;
	pred_bounty.label = "Win with White";
	pred_bounty.target_value = 1;
	pred_bounty.reward_currency = 65;
	pred_bounty.predicate = pack_tpl.predicate;
	save.active_bounties[0] = pred_bounty;

	world::BountyMatchReport rep;
	rep.won = true;
	rep.club_id = "club_1";
	rep.npc_id = "c1_m1";
	rep.deck_colors[rules::color_index(rules::ManaColor::white)] = true;
	const auto prog = world::apply_post_duel_progression(save, pack, rep, true);
	CHECK(prog.quests.newly_completed_ids == std::vector<std::string>{"q_club1"});
	CHECK(prog.quests.unlocked_cosmetic_ids == std::vector<std::string>{"q_mat"});
	CHECK(world::is_npc_unlocked(save, pack, "club_1", "secret_ace"));
	CHECK(world::merged_achievements(pack.pack_achievements).size() == 19);
	CHECK(world::find_achievement("pack_win_1", pack.pack_achievements) != nullptr);
	CHECK(std::find(save.unlocked_achievement_ids.begin(), save.unlocked_achievement_ids.end(),
					"pack_win_1") != save.unlocked_achievement_ids.end());
	CHECK(save.active_bounties[0].completed);

	// Puzzle par tracking.
	CHECK(world::mark_puzzle_solved(save, pack, "puz_par", 5) == 30);
	CHECK_FALSE(world::is_puzzle_par_achieved(save, pack, "puz_par"));
	CHECK(world::mark_puzzle_solved(save, pack, "puz_par", 3) == 0); // no double currency
	CHECK(save.puzzle_best_actions.at("puz_par") == 3);
	CHECK(world::is_puzzle_par_achieved(save, pack, "puz_par"));
	CHECK(world::mark_puzzle_solved(save, pack, "puz_par", 6) == 0);
	CHECK(save.puzzle_best_actions.at("puz_par") == 3); // never worsens

	// auto_build_constructed_deck & suggest_deck_upgrades.
	save.collection["w_c"] = 2;
	save.collection["r_c"] = 2;
	save.collection["u_u"] = 2;
	save.collection["wr_r"] = 2;
	const world::CustomDeck auto_deck =
		world::auto_build_constructed_deck(save, pack, {rules::ManaColor::white}, "Mono Auto");
	CHECK(auto_deck.name == "Mono Auto");
	CHECK(world::validate_custom_deck(auto_deck, save, pack).valid);
	bool auto_has_w_c = false;
	for (const auto& entry : auto_deck.entries)
	{
		if (entry.card_id == "w_c" && entry.count > 0)
		{
			auto_has_w_c = true;
		}
		CHECK(entry.card_id != "r_c");
		CHECK(entry.card_id != "u_u");
		CHECK(entry.card_id != "wr_r");
	}
	CHECK(auto_has_w_c);

	// Shortage fallback: only 1 blue card owned (< min_non_land_target = 2) falls back to full
	// pool.
	world::CampaignSave auto_save = save;
	auto_save.collection["u_u"] = 1;
	const world::CustomDeck fallback_blue = world::auto_build_constructed_deck(
		auto_save, pack, {rules::ManaColor::blue}, "Fallback Blue");
	CHECK(world::validate_custom_deck(fallback_blue, auto_save, pack).valid);
	bool fallback_has_non_blue = false;
	for (const auto& entry : fallback_blue.entries)
	{
		if (entry.card_id != "u_u" && entry.card_id != "plains" && entry.count > 0)
		{
			fallback_has_non_blue = true;
		}
	}
	CHECK(fallback_has_non_blue);

	// Zero-match preferred color also falls back to full pool.
	const world::CustomDeck fallback_green =
		world::auto_build_constructed_deck(save, pack, {rules::ManaColor::green}, "Fallback Green");
	CHECK(world::validate_custom_deck(fallback_green, save, pack).valid);
	CHECK_FALSE(fallback_green.entries.empty());

	// Undersized deck suggestion adds the only owned on-color card (w_c).
	world::CustomDeck starter_like;
	starter_like.entries = {{"plains", 2}, {"w_c", 1}};
	const auto suggestions = world::suggest_deck_upgrades(starter_like, save, pack, 5);
	REQUIRE(suggestions.size() == 1);
	CHECK(suggestions[0].add_card_id == "w_c");
	CHECK(suggestions[0].remove_card_id.empty());
	CHECK(suggestions[0].score_delta == 32);

	// Full-sized deck with a dual-land fixing candidate and stronger non-land swaps.
	world::PackData upg_pack = pack;
	rules::CardDef upg_dual;
	upg_dual.id = "dual_wr";
	upg_dual.name = "Sunridge";
	upg_dual.type = rules::CardType::land;
	upg_dual.rarity = rules::CardRarity::rare;
	upg_dual.produces_colors = {rules::ManaColor::white, rules::ManaColor::red};
	upg_dual.enters_tapped = true;
	upg_pack.cards.push_back(upg_dual);

	rules::CardDef upg_weak;
	upg_weak.id = "w_weak";
	upg_weak.name = "Timid Watch";
	upg_weak.cost = rules::parse_mana_cost("2W");
	upg_weak.type = rules::CardType::creature;
	upg_weak.rarity = rules::CardRarity::common;
	upg_weak.power = 1;
	upg_weak.toughness = 1;
	upg_pack.cards.push_back(upg_weak);

	rules::CardDef upg_strong;
	upg_strong.id = "w_strong";
	upg_strong.name = "Sky Champion";
	upg_strong.cost = rules::parse_mana_cost("1W");
	upg_strong.type = rules::CardType::creature;
	upg_strong.rarity = rules::CardRarity::rare;
	upg_strong.power = 3;
	upg_strong.toughness = 3;
	upg_strong.keywords.add(rules::Keyword::flying);
	upg_pack.cards.push_back(upg_strong);

	world::CampaignSave upg_save = world::make_default_save(upg_pack);
	upg_save.collection["w_weak"] = 1;
	upg_save.collection["wr_r"] = 1;
	upg_save.collection["w_strong"] = 1;
	upg_save.collection["dual_wr"] = 1;

	world::CustomDeck full_deck;
	full_deck.entries = {{"plains", 2}, {"w_weak", 1}, {"wr_r", 1}};
	const auto full_suggestions = world::suggest_deck_upgrades(full_deck, upg_save, upg_pack, 5);
	REQUIRE(full_suggestions.size() == 2);
	CHECK(full_suggestions[0].add_card_id == "w_strong");
	CHECK(full_suggestions[0].remove_card_id == "w_weak");
	CHECK(full_suggestions[0].score_delta == 61);
	CHECK(full_suggestions[1].add_card_id == "dual_wr");
	CHECK(full_suggestions[1].remove_card_id == "plains");
	CHECK(full_suggestions[1].score_delta == 30);
}

TEST_CASE("Wave 2B purchased_shop_deals, salvage_card_copies, foil_upgrade cosmetics, Limited "
		  "payouts, cube dedup, and casual_assist")
{
	SUBCASE("purchased_shop_deals enforces sold_out, anti-arbitrage, slot pinning, rotation reset, "
			"and sanitize_save")
	{
		world::PackData pack = make_progression_pack();
		// Add extra uncommon/rare cards so pinning competes with other under-max singles.
		rules::CardDef u2;
		u2.id = "u_extra_1";
		u2.name = "Extra Owl 1";
		u2.cost = rules::parse_mana_cost("1U");
		u2.type = rules::CardType::creature;
		u2.rarity = rules::CardRarity::uncommon;
		u2.power = 2;
		u2.toughness = 2;
		pack.cards.push_back(u2);

		rules::CardDef r2;
		r2.id = "r_extra_1";
		r2.name = "Extra Captain 1";
		r2.cost = rules::parse_mana_cost("2W");
		r2.type = rules::CardType::creature;
		r2.rarity = rules::CardRarity::rare;
		r2.power = 3;
		r2.toughness = 3;
		pack.cards.push_back(r2);

		world::CampaignSave save = world::make_new_game_save(pack, "starter_w");
		save.currency = 1000;
		pack.shop_deals.deal_count = 3;
		pack.shop_deals.refresh_interval_duels = 2;
		pack.shop_deals.reroll_cost = 30;
		pack.crafting_shards = {5, 15, 40, 20, 60, 160};
		// Default ember_pack price (100) is below its full-playset Coin + shard
		// liquidation EV (70 + ceil(50 * 10 / 15) = 104), so current_shop_deals()
		// excludes it as arbitrageable. Raise price above EV (and above EV after the
		// 25% discount) so the booster deal slot is populated.
		REQUIRE(pack.boosters[0].id == "ember_pack");
		REQUIRE(world::booster_max_total_coin_ev(pack, pack.boosters[0]) == 104);
		const auto ev_filtered = world::current_shop_deals(save, pack);
		REQUIRE(ev_filtered.size() == 3);
		CHECK(ev_filtered[2].kind == world::ShopDealKind::single_card);
		pack.boosters[0].price = 150;

		const auto initial = world::current_shop_deals(save, pack);
		REQUIRE(initial.size() == 3);
		REQUIRE(initial[0].kind == world::ShopDealKind::single_card);
		REQUIRE(initial[2].kind == world::ShopDealKind::booster);

		const std::string single_id = initial[0].item_id;
		const std::string booster_id = initial[2].item_id;
		CHECK(world::shop_deal_key(world::ShopDealKind::single_card, single_id) ==
			  "single_card:" + single_id);
		CHECK(world::shop_deal_key(world::ShopDealKind::booster, booster_id) ==
			  "booster:" + booster_id);
		CHECK_FALSE(world::is_shop_deal_purchased(save, initial[0]));

		// Put single at max_copies_per_card - 1 so buying it hits max copies and exercises slot
		// pinning.
		save.collection[single_id] = pack.max_copies_per_card - 1;
		world::ShopDeal bought_single;
		REQUIRE(world::buy_shop_deal(save, pack, 0, &bought_single));
		CHECK(bought_single.sold_out);
		CHECK(world::is_shop_deal_purchased(save, world::ShopDealKind::single_card, single_id));
		CHECK(world::owned_card_count(save, pack, single_id) == pack.max_copies_per_card);

		// Cannot rebuy single deal on the same seed.
		CHECK_FALSE(world::buy_shop_deal(save, pack, 0));

		// Pinned in slot 0 as sold_out even at max copies while other under-max cards exist.
		const auto after_single = world::current_shop_deals(save, pack);
		REQUIRE(after_single.size() == 3);
		CHECK(after_single[0].item_id == single_id);
		CHECK(after_single[0].sold_out);

		// Buy -> salvage anti-arbitrage: salvaging still keeps the deal sold_out on the same seed.
		const auto salv = world::salvage_card_copies(save, pack, single_id, 1);
		REQUIRE(salv.ok);
		CHECK(world::owned_card_count(save, pack, single_id) == pack.max_copies_per_card - 1);
		const auto after_salv = world::current_shop_deals(save, pack);
		CHECK(after_salv[0].item_id == single_id);
		CHECK(after_salv[0].sold_out);
		CHECK_FALSE(world::buy_shop_deal(save, pack, 0));

		// Booster deal also marks sold_out and blocks rebuy on the same seed.
		world::ShopDeal bought_booster;
		REQUIRE(world::buy_shop_deal(save, pack, 2, &bought_booster));
		CHECK(bought_booster.sold_out);
		CHECK(world::is_shop_deal_purchased(save, world::ShopDealKind::booster, booster_id));
		CHECK_FALSE(world::buy_shop_deal(save, pack, 2));

		// sanitize_save deduplicates valid keys and drops invalid/token/basic-land/unknown entries.
		save.purchased_shop_deals.push_back(
			world::shop_deal_key(world::ShopDealKind::single_card, single_id));
		save.purchased_shop_deals.push_back("single_card:plains");
		save.purchased_shop_deals.push_back("single_card:no_such_card");
		save.purchased_shop_deals.push_back("booster:no_such_booster");
		save.purchased_shop_deals.push_back("other:foo");
		world::sanitize_save(save, pack);
		CHECK(save.purchased_shop_deals.size() == 2);

		// Rotation clears only when refresh_interval_duels is reached.
		world::advance_shop_rotation_after_duel(save, pack);
		CHECK(save.purchased_shop_deals.size() == 2);
		world::advance_shop_rotation_after_duel(save, pack);
		CHECK(save.purchased_shop_deals.empty());

		// Reroll also clears purchased deals (and fails without clearing if broke).
		REQUIRE(world::buy_shop_deal(save, pack, 0));
		REQUIRE_FALSE(save.purchased_shop_deals.empty());
		const int saved_currency = save.currency;
		save.currency = 5;
		CHECK_FALSE(world::reroll_shop_deals(save, pack, true));
		CHECK_FALSE(save.purchased_shop_deals.empty());
		save.currency = saved_currency;
		REQUIRE(world::reroll_shop_deals(save, pack, true));
		CHECK(save.purchased_shop_deals.empty());
	}

	SUBCASE("salvage_card_copies clamps to owned, erases at zero, rejects invalid, and pays coins "
			"+ shards")
	{
		world::PackData pack = make_progression_pack();
		rules::CardDef tok;
		tok.id = "tok_soldier";
		tok.name = "Token";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		pack.cards.push_back(tok);

		world::CampaignSave save = world::make_new_game_save(pack, "starter_w");
		save.currency = 0;
		save.crafting_shards = 0;
		save.collection["wr_r"] = 2;

		CHECK_FALSE(world::salvage_card_copies(save, pack, "wr_r", 0).ok);
		CHECK_FALSE(world::salvage_card_copies(save, pack, "wr_r", -1).ok);
		CHECK_FALSE(world::salvage_card_copies(save, pack, "plains", 1).ok);
		CHECK_FALSE(world::salvage_card_copies(save, pack, "tok_soldier", 1).ok);
		CHECK_FALSE(world::salvage_card_copies(save, pack, "unknown_card", 1).ok);
		CHECK_FALSE(world::salvage_card_copies(save, pack, "r_c", 1).ok);

		const auto one = world::salvage_card_copies(save, pack, "wr_r", 1);
		REQUIRE(one.ok);
		CHECK(one.cards_salvaged == 1);
		CHECK(one.currency_earned == pack.duplicate_refund.rare);
		CHECK(one.shards_earned == pack.crafting_shards.refund_rare);
		CHECK(save.collection.at("wr_r") == 1);

		// Cannot salvage the last remaining owned copy.
		const auto last = world::salvage_card_copies(save, pack, "wr_r", 99);
		CHECK_FALSE(last.ok);
		CHECK(last.cards_salvaged == 0);
		CHECK(last.currency_earned == 0);
		CHECK(last.shards_earned == 0);
		CHECK(save.collection.at("wr_r") == 1);
		CHECK(save.currency == pack.duplicate_refund.rare);
		CHECK(save.crafting_shards == pack.crafting_shards.refund_rare);

		// Asking for more than owned clamps to leave 1 copy in collection.
		save.collection["wr_r"] = 3;
		const auto rest = world::salvage_card_copies(save, pack, "wr_r", 99);
		REQUIRE(rest.ok);
		CHECK(rest.cards_salvaged == 2);
		CHECK(rest.currency_earned == pack.duplicate_refund.rare * 2);
		CHECK(rest.shards_earned == pack.crafting_shards.refund_rare * 2);
		CHECK(save.collection.at("wr_r") == 1);
		CHECK(save.currency == pack.duplicate_refund.rare * 3);
		CHECK(save.crafting_shards == pack.crafting_shards.refund_rare * 3);
	}

	SUBCASE("CosmeticDef target_card_id validation, buy/equip/quest/sanitize foil syncing")
	{
		world::PackData pack = make_progression_pack();
		rules::CardDef tok;
		tok.id = "tok_w";
		tok.name = "Token W";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		pack.cards.push_back(tok);

		// Validation rejects non-foil_upgrade, unknown, token, and basic land targets.
		{
			world::PackData bad = pack;
			world::CosmeticDef c{"m1", "Mat", "",	world::CosmeticKind::playmat, 50, 0, "", "", "",
								 "",   false, "w_c"};
			bad.cosmetics.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(bad), std::runtime_error);
		}
		{
			world::PackData bad = pack;
			world::CosmeticDef c{"f1", "Foil", "",	  world::CosmeticKind::foil_upgrade,
								 50,   0,	   "",	  "",
								 "",   "",	   false, "missing"};
			bad.cosmetics.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(bad), std::runtime_error);
		}
		{
			world::PackData bad = pack;
			world::CosmeticDef c{"f2", "Foil", "",	  world::CosmeticKind::foil_upgrade,
								 50,   0,	   "",	  "",
								 "",   "",	   false, "tok_w"};
			bad.cosmetics.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(bad), std::runtime_error);
		}
		{
			world::PackData bad = pack;
			world::CosmeticDef c{"f3", "Foil", "",	  world::CosmeticKind::foil_upgrade,
								 50,   0,	   "",	  "",
								 "",   "",	   false, "plains"};
			bad.cosmetics.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(bad), std::runtime_error);
		}

		// Valid targeted, untargeted, default-unlocked, and quest-reward foil cosmetics.
		pack.cosmetics.push_back({"foil_u", "Foil Owl", "", world::CosmeticKind::foil_upgrade, 60,
								  0, "", "", "", "", false, "u_u"});
		pack.cosmetics.push_back({"foil_any", "Any Foil", "", world::CosmeticKind::foil_upgrade, 40,
								  0, "", "", "", "", false, ""});
		pack.cosmetics.push_back({"foil_def", "Default Foil", "", world::CosmeticKind::foil_upgrade,
								  0, 0, "", "", "", "", true, "r_c"});
		pack.cosmetics.push_back({"foil_quest", "Quest Foil", "", world::CosmeticKind::foil_upgrade,
								  100, 0, "", "", "", "", false, "wr_r"});

		world::QuestDef fq;
		fq.id = "q_foil";
		fq.title = "Foil Quest";
		fq.club_id = "club_1";
		fq.objective = {world::PredicateMetric::win_duel,
						1,
						std::nullopt,
						std::nullopt,
						"",
						"club_1",
						"c1_m1",
						""};
		fq.reward_cosmetic_id = "foil_quest";
		pack.quests.push_back(fq);

		CHECK_NOTHROW(world::validate_pack(pack));

		world::CampaignSave save = world::make_default_save(pack);
		save.currency = 200;

		// buy_cosmetic() rejects invalid target_card_id before deducting currency.
		world::PackData unval_pack = pack;
		unval_pack.cosmetics.push_back({"foil_bad", "Bad", "", world::CosmeticKind::foil_upgrade,
										50, 0, "", "", "", "", false, "plains"});
		CHECK_FALSE(world::buy_cosmetic(save, unval_pack, "foil_bad"));
		CHECK(save.currency == 200);

		// Buying targeted foil unlocks and foils target card.
		REQUIRE(world::buy_cosmetic(save, pack, "foil_u"));
		CHECK(save.currency == 140);
		CHECK(world::is_card_foiled(save, "u_u"));

		// Equipping targeted foil re-applies foil status if cleared.
		save.foil_card_ids.clear();
		CHECK(world::equip_cosmetic(save, pack, "foil_u"));
		CHECK(world::is_card_foiled(save, "u_u"));

		// Buying and equipping untargeted foil_upgrade returns true cleanly.
		REQUIRE(world::buy_cosmetic(save, pack, "foil_any"));
		CHECK(world::equip_cosmetic(save, pack, "foil_any"));

		// Quest reward unlocks cosmetic and syncs foil_card_ids.
		world::BountyMatchReport rep;
		rep.won = true;
		rep.club_id = "club_1";
		rep.npc_id = "c1_m1";
		(void)world::apply_post_duel_progression(save, pack, rep, true);
		CHECK(world::is_card_foiled(save, "wr_r"));

		// sanitize_save re-syncs foil_card_ids for default_unlocked and unlocked cosmetics.
		save.foil_card_ids.clear();
		world::sanitize_save(save, pack);
		CHECK(world::is_card_foiled(save, "u_u"));
		CHECK(world::is_card_foiled(save, "r_c"));
		CHECK(world::is_card_foiled(save, "wr_r"));
	}

	SUBCASE(
		"Keeper vs Phantom Limited payouts, legacy std::max boost, and singleton cube epoch dedup")
	{
		CHECK(world::phantom_round_rewards == std::array<int, 3>{50, 80, 130});
		CHECK(world::keeper_round_rewards == std::array<int, 3>{80, 120, 200});
		CHECK(world::limited_round_reward_currency(false, 0) == 50);
		CHECK(world::limited_round_reward_currency(false, 1) == 80);
		CHECK(world::limited_round_reward_currency(false, 2) == 130);
		CHECK(world::limited_round_reward_currency(true, 0) == 80);
		CHECK(world::limited_round_reward_currency(true, 1) == 120);
		CHECK(world::limited_round_reward_currency(true, 2) == 200);

		world::PackData pack = make_progression_pack();
		world::CampaignSave save = world::make_default_save(pack);
		save.currency = 1000;

		// Phantom 3-0 sweep -> {50, 80, 130} + 1 prize booster.
		world::LimitedRunState phantom = world::start_sealed_run(pack, 11ULL, false);
		REQUIRE(world::confirm_limited_deck(phantom, pack,
											world::auto_build_limited_deck(phantom, pack)));
		for (int r = 0; r < 3; ++r)
		{
			const auto res = world::apply_limited_round_result(save, pack, phantom, 1);
			CHECK(res.currency_earned == world::phantom_round_rewards[static_cast<std::size_t>(r)]);
			if (r == 2)
			{
				CHECK(res.run_finished);
				CHECK(res.run_won_now);
				CHECK(res.bonus_booster_count == 1);
			}
		}
		CHECK(save.pending_bonus_boosters.size() == 1);

		// Keeper 3-0 sweep -> {80, 120, 200} + 2 prize boosters.
		save.pending_bonus_boosters.clear();
		world::LimitedRunState keeper = world::start_sealed_run(pack, 12ULL, true);
		REQUIRE(world::confirm_limited_deck(keeper, pack,
											world::auto_build_limited_deck(keeper, pack)));
		for (int r = 0; r < 3; ++r)
		{
			const auto res = world::apply_limited_round_result(save, pack, keeper, 1);
			CHECK(res.currency_earned == world::keeper_round_rewards[static_cast<std::size_t>(r)]);
			if (r == 2)
			{
				CHECK(res.bonus_booster_count == 2);
			}
		}
		CHECK(save.pending_bonus_boosters.size() == 2);

		// Legacy Keeper run saved with Phantom payouts boosts via std::max, preserving higher
		// values.
		world::LimitedRunState legacy_keeper = world::start_sealed_run(pack, 13ULL, true);
		REQUIRE(world::confirm_limited_deck(legacy_keeper, pack,
											world::auto_build_limited_deck(legacy_keeper, pack)));
		legacy_keeper.rounds[0].reward_currency = 50;
		legacy_keeper.rounds[1].reward_currency = 80;
		legacy_keeper.rounds[2].reward_currency = 250;
		CHECK(world::apply_limited_round_result(save, pack, legacy_keeper, 1).currency_earned ==
			  80);
		CHECK(world::apply_limited_round_result(save, pack, legacy_keeper, 1).currency_earned ==
			  120);
		CHECK(world::apply_limited_round_result(save, pack, legacy_keeper, 1).currency_earned ==
			  250);

		// Singleton cube epoch deduplication across cycle boundary and wrapping when count > size.
		world::PackData cube_pack = make_progression_pack();
		world::LimitedCubeDef cube;
		cube.id = "dedup_cube";
		cube.name = "Dedup Cube";
		cube.singleton = true;
		cube.pack_count = 3;
		cube.pack_size = 4;
		cube.sealed_pool_size = 10;
		for (int i = 0; i < 10; ++i)
		{
			rules::CardDef card;
			card.id = "cube_c" + std::to_string(i);
			card.name = "Cube Card " + std::to_string(i);
			card.cost = rules::parse_mana_cost("1W");
			card.type = rules::CardType::creature;
			card.power = 2;
			card.toughness = 2;
			cube_pack.cards.push_back(card);
			cube.card_ids.push_back(card.id);
		}
		cube_pack.limited_cubes.push_back(cube);
		CHECK_NOTHROW(world::validate_pack(cube_pack));

		// Seat 2 starts at offset 8, pack_size 4 -> crosses 10-card cycle boundary; must have 0
		// dupes.
		const world::LimitedRunState draft =
			world::start_draft_run(cube_pack, 77ULL, false, "dedup_cube");
		REQUIRE(draft.current_packs[2].size() == 4);
		std::set<std::string> seat2_unique(draft.current_packs[2].begin(),
										   draft.current_packs[2].end());
		CHECK(seat2_unique.size() == 4);

		// Sealed pool with size == cube.size() (10) contains all 10 distinct cards.
		const auto pool_exact = world::generate_sealed_pool(cube_pack, 88ULL, "dedup_cube");
		REQUIRE(pool_exact.size() == 10);
		CHECK(std::set<std::string>(pool_exact.begin(), pool_exact.end()).size() == 10);

		// Sealed pool with size > cube.size() (14) preserves size 14 and all 10 unique cards in
		// first epoch.
		cube_pack.limited_cubes[0].sealed_pool_size = 14;
		const auto pool_wrap = world::generate_sealed_pool(cube_pack, 88ULL, "dedup_cube");
		REQUIRE(pool_wrap.size() == 14);
		CHECK(std::set<std::string>(pool_wrap.begin(), pool_wrap.begin() + 10).size() == 10);
	}

	SUBCASE("casual_assist AI tier step-down and Campaign-only defeat consolation Coins")
	{
		world::PackData pack = make_progression_pack();
		world::RivalArcDef arc;
		arc.id = "r_assist";
		arc.name = "Assist Rival";
		arc.title = "Rival";
		arc.stages = {
			{"r_s0",
			 0,
			 0,
			 false,
			 "club_1",
			 "starter_w",
			 std::nullopt,
			 50,
			 "",
			 "Hi",
			 "",
			 "",
			 {},
			 "",
			 std::nullopt,
			 {}},
		};
		pack.rival_arcs.push_back(arc);

		const world::NpcDef member = pack.clubs[0].npcs[0]; // rookie in club 0
		const world::NpcDef leader = pack.clubs[0].npcs[2]; // veteran
		const world::NpcDef champ = pack.clubs[1].npcs[1];	// master

		CHECK(world::effective_npc_ai_tier(0, member, false, false) == rules::AiDifficulty::rookie);
		CHECK(world::effective_npc_ai_tier(0, member, false, true) == rules::AiDifficulty::rookie);
		CHECK(world::effective_npc_ai_tier(0, leader, false, false) ==
			  rules::AiDifficulty::veteran);
		CHECK(world::effective_npc_ai_tier(0, leader, false, true) == rules::AiDifficulty::rookie);
		CHECK(world::effective_npc_ai_tier(1, champ, false, false) == rules::AiDifficulty::master);
		CHECK(world::effective_npc_ai_tier(1, champ, false, true) == rules::AiDifficulty::veteran);
		CHECK(world::effective_npc_ai_tier(0, member, true, true) == rules::AiDifficulty::veteran);

		world::CampaignSave save = world::make_default_save(pack);
		save.currency = 0;
		save.casual_assist = false;
		CHECK(world::apply_duel_result(save, pack, "club_1", "c1_m1", -1, false, {})
				  .currency_earned == 0);
		CHECK(world::apply_rival_duel_result(save, pack, "r_assist", -1, {}).currency_earned == 0);
		CHECK(save.currency == 0);

		save.casual_assist = true;
		// Zero-activity Turn-1 concede suppresses consolation Coins.
		CHECK(world::apply_duel_result(save, pack, "club_1", "c1_m1", -1, false, {})
				  .currency_earned == 0);
		CHECK(world::apply_rival_duel_result(save, pack, "r_assist", -1, {}).currency_earned == 0);
		CHECK(save.currency == 0);

		// Substantive campaign defeat awards consolation Coins for both regular NPC and rival.
		world::DuelTelemetry played;
		played.spells_cast = 1;
		const auto npc_loss =
			world::apply_duel_result(save, pack, "club_1", "c1_m1", -1, false, played);
		CHECK(npc_loss.currency_earned == world::casual_assist_consolation_currency);
		const auto rival_loss = world::apply_rival_duel_result(save, pack, "r_assist", -1, played);
		CHECK(rival_loss.currency_earned == world::casual_assist_consolation_currency);
		CHECK(save.currency == world::casual_assist_consolation_currency * 2);

		// Non-campaign telemetry flags suppress consolation Coins even with activity.
		for (int flag = 0; flag < 4; ++flag)
		{
			world::DuelTelemetry t = played;
			t.is_puzzle = (flag == 0);
			t.is_skirmish = (flag == 1);
			t.is_cup = (flag == 2);
			t.is_limited = (flag == 3);
			CHECK(world::apply_duel_result(save, pack, "club_1", "c1_m1", -1, false, t)
					  .currency_earned == 0);
			CHECK(world::apply_rival_duel_result(save, pack, "r_assist", -1, t).currency_earned ==
				  0);
		}
		CHECK(save.currency == world::casual_assist_consolation_currency * 2);
	}
}

TEST_CASE("Wave 2C Master League escalation, NG+ badges, and Title Defense challengers")
{
	const world::PackData pack = make_v4_test_pack();
	world::CampaignSave save = world::make_default_save(pack);

	CHECK_FALSE(world::can_enter_master_league(save));
	CHECK_FALSE(world::enter_master_league(save, pack));
	CHECK(save.master_league_tier == 0);

	// Defeat champion -> Master League unlocks.
	save.champion_defeated = true;
	CHECK(world::can_enter_master_league(save));
	REQUIRE(world::enter_master_league(save, pack));
	CHECK(save.master_league_tier == 1);
	CHECK(save.ng_plus_badge_club_ids.empty());

	// Escalation helpers: deck, AI tier, club modifiers.
	const world::ClubDef& club0 = pack.clubs[0];
	const world::NpcDef& member0 = club0.npcs[0];
	CHECK(world::effective_npc_deck_id(member0, false, 0) == member0.deck_id);
	CHECK(world::effective_npc_deck_id(member0, false, 1) == "master_w");
	CHECK(world::effective_npc_ai_tier(0, member0, false, false, 1) == rules::AiDifficulty::master);
	CHECK(world::effective_npc_ai_tier(0, member0, false, true, 1) == rules::AiDifficulty::veteran);

	const auto base_mods = world::effective_club_modifiers(club0, 0);
	const auto ng_mods = world::effective_club_modifiers(club0, 1);
	CHECK(base_mods.empty());
	CHECK(ng_mods.has(rules::ModifierFlag::turbo_mana));
	CHECK(ng_mods.has(rules::ModifierFlag::fast_start));

	// Master League win grants 1.5x reward and records NG+ badge for leader/champion.
	const int base_reward = member0.reward_currency;
	const auto ng_win = world::apply_duel_result(save, pack, club0.id, member0.id, 1, false, {});
	CHECK(ng_win.currency_earned == (base_reward * 3) / 2);
	const world::NpcDef& leader0 = club0.npcs[2];
	(void)world::apply_duel_result(save, pack, club0.id, leader0.id, 1, false, {});
	CHECK(world::has_ng_plus_badge(save, club0.id));

	// Cannot advance to tier 2 until all eligible clubs' NG+ badges are earned.
	CHECK_FALSE(world::enter_master_league(save, pack));
	CHECK(save.master_league_tier == 1);

	const world::ClubDef& club1 = pack.clubs[1];
	const world::NpcDef& champ1 = club1.npcs[1];
	(void)world::apply_duel_result(save, pack, club1.id, champ1.id, 1, false, {});
	CHECK(world::has_ng_plus_badge(save, club1.id));

	// Entering tier 2 clears NG+ badges for the new cycle.
	REQUIRE(world::enter_master_league(save, pack));
	CHECK(save.master_league_tier == 2);
	CHECK_FALSE(world::has_ng_plus_badge(save, club0.id));
	CHECK_FALSE(world::has_ng_plus_badge(save, club1.id));

	// Title Defense challenger scaling and result tracking.
	const world::TitleDefenseChallenger c0 = world::current_title_defense_challenger(save, pack);
	CHECK(c0.reward_currency == 250 + 2 * 50);
	CHECK_FALSE(c0.deck_id.empty());
	CHECK_FALSE(c0.reward_booster_id.empty());

	const auto td_draw = world::apply_title_defense_result(save, pack, 0);
	CHECK(td_draw.currency_earned == 0);
	CHECK(save.title_defenses == 0);

	const auto td_win = world::apply_title_defense_result(save, pack, 1);
	CHECK(td_win.currency_earned == c0.reward_currency);
	CHECK(td_win.bonus_booster_id == c0.reward_booster_id);
	CHECK(save.title_defenses == 1);

	(void)world::apply_title_defense_result(save, pack, -1);
	CHECK(save.current_win_streak == 0);
	CHECK(save.title_defenses == 1);
}

TEST_CASE(
	"Wave 2C secret NPC unlock_condition, ClubProp, ambient/post-defeat lines, and Hub Trader")
{
	CHECK(world::to_string(world::ClubPropKind::trophy_case) == "trophy_case");
	CHECK(world::parse_club_prop_kind("bookshelf") == world::ClubPropKind::bookshelf);
	CHECK_THROWS_AS(world::parse_club_prop_kind("couch"), std::invalid_argument);
	CHECK(world::to_string(world::HubVisitorKind::card_trader) == "card_trader");
	CHECK(world::parse_hub_visitor_kind("club_scout") == world::HubVisitorKind::club_scout);
	CHECK_THROWS_AS(world::parse_hub_visitor_kind("wizard"), std::invalid_argument);

	world::PackData pack = make_v4_test_pack();
	world::NpcDef secret =
		make_npc("hidden_ace", "Nyx", "Ace", "starter_w", "Found me.", 100, world::NpcRole::rival);
	world::NpcUnlockCondition cond;
	cond.min_badges = 1;
	cond.require_champion = true;
	cond.min_tournaments_won = 1;
	cond.min_win_streak = 2;
	cond.min_collection_pct = 20;
	cond.hidden_until_unlocked = true;
	secret.unlock_condition = cond;
	pack.clubs[0].npcs.push_back(secret);

	// Ambient lines and post_defeat_greeting fallback.
	const world::NpcDef& host = pack.clubs[0].npcs[0];
	CHECK(world::pick_npc_ambient_line(host, 0) == "Line A");
	CHECK(world::pick_npc_ambient_line(host, 1) == "Line B");
	CHECK(world::pick_npc_ambient_line(host, 2) == "Line A");
	world::DialogueContext dctx;
	dctx.defeated_once = true;
	dctx.rematch_mode = false;
	CHECK(world::resolve_npc_greeting(host, dctx) == "Rematch anytime.");

	// Secret NPC visibility and unlock_condition enforcement.
	world::CampaignSave save = world::make_default_save(pack);
	CHECK_FALSE(world::check_npc_unlock_condition(save, pack, cond));
	CHECK_FALSE(world::is_npc_unlocked(save, pack, pack.clubs[0].id, "hidden_ace"));
	CHECK_FALSE(world::is_npc_visible(save, pack, pack.clubs[0].id, "hidden_ace"));
	CHECK(world::refresh_unlocked_secret_npcs(save, pack).empty());

	save.earned_badge_club_ids.push_back(pack.clubs[0].id);
	save.champion_defeated = true;
	save.tournaments_won = 1;
	save.best_win_streak = 2;
	save.collection["w_c"] = 2;
	save.collection["r_c"] = 2;
	save.collection["u_u"] = 2;
	save.collection["knight_a"] = 2;
	CHECK(world::check_npc_unlock_condition(save, pack, cond));
	CHECK(world::is_npc_unlocked(save, pack, pack.clubs[0].id, "hidden_ace"));
	CHECK(world::is_npc_visible(save, pack, pack.clubs[0].id, "hidden_ace"));
	const auto newly = world::refresh_unlocked_secret_npcs(save, pack);
	REQUIRE(newly.size() == 1);
	CHECK(newly[0] == "hidden_ace");
	CHECK(world::refresh_unlocked_secret_npcs(save, pack).empty());

	// Hub Trader rotation seed and swap lifecycle.
	const std::uint64_t seed0 = world::current_trader_rotation_seed(save);
	save.wins = 1;
	CHECK(world::current_trader_rotation_seed(save) == seed0);
	save.wins = 2;
	CHECK(world::current_trader_rotation_seed(save) != seed0);

	save.currency = 100;
	const world::HubTraderOffer offer = world::current_hub_trader_offer(save, pack);
	REQUIRE(offer.available);
	CHECK_FALSE(offer.give_card_id.empty());
	CHECK_FALSE(offer.receive_card_id.empty());
	CHECK(offer.give_card_id != offer.receive_card_id);
	const int prev_give = save.collection.at(offer.give_card_id);
	const int prev_recv = world::owned_card_count(save, pack, offer.receive_card_id);
	const int prev_coins = save.currency;

	REQUIRE(world::execute_hub_trader_swap(save, pack));
	CHECK(save.currency == prev_coins - offer.coin_fee);
	CHECK(save.collection.at(offer.give_card_id) == prev_give - offer.give_count);
	CHECK(save.collection.at(offer.receive_card_id) == prev_recv + offer.receive_count);
	CHECK(save.trader_last_swap_seed == offer.seed);
	CHECK_FALSE(world::execute_hub_trader_swap(save, pack)); // locked until next rotation

	// sanitize_save preserves trader_last_swap_seed and rotation lock.
	world::CampaignSave reloaded_trader = save;
	world::sanitize_save(reloaded_trader, pack);
	CHECK(reloaded_trader.trader_last_swap_seed == offer.seed);
	CHECK_FALSE(world::current_hub_trader_offer(reloaded_trader, pack).available);
	CHECK_FALSE(world::execute_hub_trader_swap(reloaded_trader, pack));

	const auto visitors = world::build_hub_visitors(save, pack);
	REQUIRE(visitors.size() == 2);
	CHECK(visitors[0].kind == world::HubVisitorKind::club_scout);
	CHECK(visitors[1].kind == world::HubVisitorKind::card_trader);
	CHECK(visitors[1].tip_line.find("already traded") != std::string::npos);

	// Next rotation with duplicates still present but insufficient coins builds an unavailable
	// offer.
	save.wins = 4;
	save.currency = 0;
	const world::HubTraderOffer broke_offer = world::current_hub_trader_offer(save, pack);
	CHECK_FALSE(broke_offer.give_card_id.empty());
	CHECK_FALSE(broke_offer.available);
	CHECK_FALSE(world::execute_hub_trader_swap(save, pack));

	// Helper to build minimal single-rarity trader packs for edge-case branch coverage.
	auto make_trader_pack = [](rules::CardRarity rarity)
	{
		world::PackData tr_pack;
		tr_pack.id = "trader_edge";
		tr_pack.max_copies_per_card = 3;
		rules::CardDef basic;
		basic.id = "plains";
		basic.name = "Plains";
		basic.type = rules::CardType::land;
		basic.rarity = rules::CardRarity::common;
		basic.produces_colors = {rules::ManaColor::white};
		tr_pack.cards.push_back(basic);

		rules::CardDef tok;
		tok.id = "tok_edge";
		tok.name = "Token";
		tok.type = rules::CardType::creature;
		tok.rarity = rarity;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		tr_pack.cards.push_back(tok);

		rules::CardDef card_a;
		card_a.id = "card_a";
		card_a.name = "Card A";
		card_a.cost = rules::parse_mana_cost("W");
		card_a.type = rules::CardType::creature;
		card_a.rarity = rarity;
		card_a.power = 1;
		card_a.toughness = 1;
		tr_pack.cards.push_back(card_a);

		rules::CardDef card_b;
		card_b.id = "card_b";
		card_b.name = "Card B";
		card_b.cost = rules::parse_mana_cost("W");
		card_b.type = rules::CardType::creature;
		card_b.rarity = rarity;
		card_b.power = 1;
		card_b.toughness = 2;
		tr_pack.cards.push_back(card_b);
		return tr_pack;
	};

	SUBCASE("Hub Trader rarity fees 10/25/50, exact coin_fee and count==2 boundaries")
	{
		struct FeeCase
		{
			rules::CardRarity rarity;
			int fee;
		};
		const std::array<FeeCase, 3> fee_cases = {{
			{rules::CardRarity::common, 10},
			{rules::CardRarity::uncommon, 25},
			{rules::CardRarity::rare, 50},
		}};
		for (const FeeCase& fc : fee_cases)
		{
			const world::PackData tr_pack = make_trader_pack(fc.rarity);
			world::CampaignSave tr_save;
			tr_save.collection["plains"] = 5;
			tr_save.collection["tok_edge"] = 5;
			tr_save.collection["card_a"] = 2; // exact minimum duplicate count
			tr_save.currency = fc.fee - 1;

			const world::HubTraderOffer short_offer =
				world::current_hub_trader_offer(tr_save, tr_pack);
			CHECK(short_offer.give_card_id == "card_a");
			CHECK(short_offer.receive_card_id == "card_b");
			CHECK(short_offer.coin_fee == fc.fee);
			CHECK_FALSE(short_offer.available);
			CHECK_FALSE(world::execute_hub_trader_swap(tr_save, tr_pack));

			tr_save.currency = fc.fee;
			const world::HubTraderOffer exact_offer =
				world::current_hub_trader_offer(tr_save, tr_pack);
			CHECK(exact_offer.available);
			REQUIRE(world::execute_hub_trader_swap(tr_save, tr_pack));
			CHECK(tr_save.currency == 0);
			CHECK(tr_save.collection.at("card_a") == 1);
			CHECK(tr_save.collection.at("card_b") == 1);

			// Zero duplicates (count == 1) with ample coins on a new rotation yields no offer.
			tr_save.wins = 2;
			tr_save.currency = 500;
			const world::HubTraderOffer no_dup_offer =
				world::current_hub_trader_offer(tr_save, tr_pack);
			CHECK_FALSE(no_dup_offer.available);
			CHECK(no_dup_offer.give_card_id.empty());
			CHECK_FALSE(world::execute_hub_trader_swap(tr_save, tr_pack));
		}
	}

	SUBCASE("Hub Trader needed_same_rarity fallback, maxed pool, and token/land exclusion")
	{
		const world::PackData tr_pack = make_trader_pack(rules::CardRarity::common);
		world::CampaignSave tr_save;
		tr_save.currency = 100;
		tr_save.collection["card_a"] = 2;
		tr_save.collection["card_b"] =
			1; // owned but below max_copies=3 -> needed_same_rarity fallback
		const world::HubTraderOffer fallback_offer =
			world::current_hub_trader_offer(tr_save, tr_pack);
		CHECK(fallback_offer.available);
		CHECK(fallback_offer.give_card_id == "card_a");
		CHECK(fallback_offer.receive_card_id == "card_b");
		CHECK(fallback_offer.coin_fee == 10);
		REQUIRE(world::execute_hub_trader_swap(tr_save, tr_pack));
		CHECK(tr_save.collection.at("card_a") == 1);
		CHECK(tr_save.collection.at("card_b") == 2);

		// With max_copies_per_card == 3, card_b == 3 is itself a duplicate and can trade
		// for sole needed card_a (card_a never trades for itself).
		tr_save.wins = 2;
		tr_save.collection["card_a"] = 2;
		tr_save.collection["card_b"] = 3;
		const world::HubTraderOffer sole_offer = world::current_hub_trader_offer(tr_save, tr_pack);
		CHECK(sole_offer.available);
		CHECK(sole_offer.give_card_id == "card_b");
		CHECK(sole_offer.receive_card_id == "card_a");
		CHECK(sole_offer.coin_fee == 10);

		// A sole needed card with no other same-rarity duplicate cannot trade for itself.
		world::PackData split_pack = tr_pack;
		split_pack.cards.back().rarity = rules::CardRarity::uncommon;
		const world::HubTraderOffer no_peer_offer =
			world::current_hub_trader_offer(tr_save, split_pack);
		CHECK_FALSE(no_peer_offer.available);
		CHECK(no_peer_offer.give_card_id.empty());
		CHECK(no_peer_offer.receive_card_id.empty());

		// Fully maxed pool yields no offer.
		tr_save.collection["card_a"] = 3;
		const world::HubTraderOffer maxed_offer = world::current_hub_trader_offer(tr_save, tr_pack);
		CHECK_FALSE(maxed_offer.available);
		CHECK(maxed_offer.give_card_id.empty());
		CHECK_FALSE(world::execute_hub_trader_swap(tr_save, tr_pack));

		// Pack with only basic land, token, and 1 collectible card never trades lands or tokens.
		world::PackData excl_pack = tr_pack;
		excl_pack.cards.pop_back(); // remove card_b
		world::CampaignSave excl_save;
		excl_save.currency = 100;
		excl_save.collection["plains"] = 5;
		excl_save.collection["tok_edge"] = 5;
		excl_save.collection["card_a"] = 2;
		const world::HubTraderOffer excl_offer =
			world::current_hub_trader_offer(excl_save, excl_pack);
		CHECK_FALSE(excl_offer.available);
		CHECK(excl_offer.give_card_id.empty());
		CHECK(excl_offer.receive_card_id.empty());
		CHECK_FALSE(world::execute_hub_trader_swap(excl_save, excl_pack));
	}
}

TEST_CASE("Wave 2C sanitize_save clamps and filters v9 progression fields")
{
	const world::PackData pack = make_v4_test_pack();
	world::CampaignSave dirty = world::make_default_save(pack);
	dirty.schema_version = 8;
	dirty.master_league_tier = -2;
	dirty.title_defenses = -5;
	dirty.daily_cup_best_score = -10;
	dirty.swiss_leagues_won = -3;
	dirty.ng_plus_badge_club_ids = {pack.clubs[0].id, pack.clubs[0].id, "ghost_club"};
	dirty.completed_lesson_ids = {"lesson_basics_combat", "lesson_basics_combat", "fake_lesson"};
	dirty.unlocked_secret_npc_ids = {pack.clubs[0].npcs[0].id, pack.clubs[0].npcs[0].id,
									 "ghost_npc"};

	world::sanitize_save(dirty, pack);
	CHECK(dirty.schema_version == 10);
	CHECK(dirty.master_league_tier == 0);
	CHECK(dirty.title_defenses == 0);
	CHECK(dirty.daily_cup_best_score == 0);
	CHECK(dirty.swiss_leagues_won == 0);
	CHECK(dirty.ng_plus_badge_club_ids == std::vector<std::string>{pack.clubs[0].id});
	CHECK(dirty.completed_lesson_ids == std::vector<std::string>{"lesson_basics_combat"});
	CHECK(dirty.unlocked_secret_npc_ids == std::vector<std::string>{pack.clubs[0].npcs[0].id});
}

TEST_CASE("W6A ModifierFlags bounties and post-duel progression (F0153, F0181)")
{
	SUBCASE("effective_modifiers merges legacy modifier and ModifierFlags")
	{
		world::BountyMatchReport report;
		report.modifier = rules::DuelModifier::pauper;
		report.modifiers.add(rules::ModifierFlag::peasant);
		const rules::ModifierFlags eff_report = report.effective_modifiers();
		CHECK(eff_report.has(rules::ModifierFlag::pauper));
		CHECK(eff_report.has(rules::ModifierFlag::peasant));
		CHECK(eff_report.count() == 2);

		world::DuelTelemetry tel;
		tel.modifier = rules::DuelModifier::turbo_mana;
		tel.modifiers.add(rules::ModifierFlag::tribal);
		const rules::ModifierFlags eff_tel = tel.effective_modifiers();
		CHECK(eff_tel.has(rules::ModifierFlag::turbo_mana));
		CHECK(eff_tel.has(rules::ModifierFlag::tribal));
		CHECK(eff_tel.count() == 2);
	}

	SUBCASE("evaluate_bounties_after_duel credits stacked and peasant/tribal ModifierFlags")
	{
		world::ProgressionPredicate turbo_pred;
		turbo_pred.metric = world::PredicateMetric::win_with_modifier;
		turbo_pred.min_value = 1;
		turbo_pred.modifier = rules::DuelModifier::turbo_mana;

		auto make_slots = [&]() -> std::vector<world::ActiveBounty>
		{
			world::ActiveBounty b_any;
			b_any.id = "b_any";
			b_any.kind = world::BountyKind::win_with_modifier;
			b_any.label = "Win 1 modifier duel";
			b_any.target_value = 1;
			b_any.reward_currency = 55;

			world::ActiveBounty b_turbo;
			b_turbo.id = "b_turbo";
			b_turbo.kind = world::BountyKind::win_with_modifier;
			b_turbo.label = "Turbo win";
			b_turbo.target_value = 1;
			b_turbo.reward_currency = 75;
			b_turbo.template_id = "tpl_turbo";
			b_turbo.predicate = turbo_pred;

			world::ActiveBounty b_other;
			b_other.id = "b_other";
			b_other.kind = world::BountyKind::win_duels;
			b_other.label = "Win 2 duels";
			b_other.target_value = 2;
			b_other.reward_currency = 60;

			return {b_any, b_turbo, b_other};
		};

		// Loss or empty modifiers must not advance modifier bounties.
		{
			auto active = make_slots();
			std::uint64_t seed = 101ULL;
			bool reroll = false;
			world::BountyMatchReport loss_rep;
			loss_rep.won = false;
			loss_rep.modifier = rules::DuelModifier::none;
			loss_rep.modifiers.add(rules::ModifierFlag::turbo_mana);
			loss_rep.modifiers.add(rules::ModifierFlag::fast_start);
			const auto res_loss =
				world::evaluate_bounties_after_duel(active, seed, reroll, loss_rep);
			CHECK(res_loss.completed_count == 0);
			CHECK(active[0].progress == 0);
			CHECK(active[1].progress == 0);

			world::BountyMatchReport plain_win;
			plain_win.won = true;
			const auto res_plain =
				world::evaluate_bounties_after_duel(active, seed, reroll, plain_win);
			CHECK(res_plain.completed_count == 0);
			CHECK(active[0].progress == 0);
			CHECK(active[1].progress == 0);
		}

		// Stacked flags with legacy modifier == none advance both built-in and specific predicate
		// bounties.
		{
			auto active = make_slots();
			std::uint64_t seed = 202ULL;
			bool reroll = false;
			world::BountyMatchReport stacked;
			stacked.won = true;
			stacked.modifier = rules::DuelModifier::none;
			stacked.modifiers.add(rules::ModifierFlag::turbo_mana);
			stacked.modifiers.add(rules::ModifierFlag::fast_start);
			const auto res = world::evaluate_bounties_after_duel(active, seed, reroll, stacked);
			CHECK(res.completed_count == 2);
			CHECK(active[0].completed);
			CHECK(active[1].completed);
			CHECK_FALSE(active[2].completed);
		}

		// Single v4.0-only flags (peasant / tribal) with legacy modifier == none satisfy
		// win_with_modifier.
		for (const rules::ModifierFlag flag :
			 {rules::ModifierFlag::peasant, rules::ModifierFlag::tribal})
		{
			auto active = make_slots();
			std::uint64_t seed = 303ULL;
			bool reroll = false;
			world::BountyMatchReport rep;
			rep.won = true;
			rep.modifier = rules::DuelModifier::none;
			rep.modifiers.add(flag);
			const auto res = world::evaluate_bounties_after_duel(active, seed, reroll, rep);
			CHECK(res.completed_count == 1);
			CHECK(active[0].completed);
			CHECK_FALSE(active[1].completed);
		}
	}

	SUBCASE("apply_post_duel_progression preserves stacked and v4.0-only ModifierFlags")
	{
		world::PackData pack = make_v4_test_pack();

		world::QuestDef q_turbo;
		q_turbo.id = "q_turbo";
		q_turbo.title = "Turbo Win";
		q_turbo.club_id = "club_1";
		q_turbo.objective.metric = world::PredicateMetric::win_with_modifier;
		q_turbo.objective.min_value = 1;
		q_turbo.objective.modifier = rules::DuelModifier::turbo_mana;
		q_turbo.reward_currency = 30;
		pack.quests.push_back(q_turbo);

		world::QuestDef q_club_mod;
		q_club_mod.id = "q_club_mod";
		q_club_mod.title = "Club Turbo";
		q_club_mod.club_id = "club_1";
		q_club_mod.objective.metric = world::PredicateMetric::defeat_club_with_modifier;
		q_club_mod.objective.min_value = 1;
		q_club_mod.objective.club_id = "club_1";
		q_club_mod.objective.modifier = rules::DuelModifier::turbo_mana;
		q_club_mod.reward_currency = 40;
		pack.quests.push_back(q_club_mod);

		world::AchievementDef a_turbo;
		a_turbo.id = "a_turbo";
		a_turbo.name = "Turbo Tactician";
		a_turbo.reward_currency = 25;
		world::ProgressionPredicate a_turbo_pred;
		a_turbo_pred.metric = world::PredicateMetric::win_with_modifier;
		a_turbo_pred.min_value = 1;
		a_turbo_pred.modifier = rules::DuelModifier::turbo_mana;
		a_turbo.predicate = a_turbo_pred;
		pack.pack_achievements.push_back(a_turbo);

		world::AchievementDef a_any;
		a_any.id = "a_any_mod";
		a_any.name = "Rule Breaker";
		a_any.reward_currency = 20;
		world::ProgressionPredicate a_any_pred;
		a_any_pred.metric = world::PredicateMetric::win_with_modifier;
		a_any_pred.min_value = 1;
		a_any.predicate = a_any_pred;
		pack.pack_achievements.push_back(a_any);

		world::CampaignSave save = world::make_default_save(pack);
		save.earned_badge_club_ids.push_back("club_1");
		save.active_bounties.clear();
		world::ActiveBounty b_mod;
		b_mod.id = "b_mod";
		b_mod.kind = world::BountyKind::win_with_modifier;
		b_mod.target_value = 1;
		b_mod.reward_currency = 55;
		save.active_bounties.push_back(b_mod);

		world::BountyMatchReport stacked_rep;
		stacked_rep.won = true;
		stacked_rep.club_id = "club_1";
		stacked_rep.modifier = rules::DuelModifier::none;
		stacked_rep.modifiers.add(rules::ModifierFlag::turbo_mana);
		stacked_rep.modifiers.add(rules::ModifierFlag::fast_start);

		const auto prog = world::apply_post_duel_progression(save, pack, stacked_rep, true);
		CHECK(prog.bounties.completed_count >= 1);
		CHECK(save.active_bounties[0].completed);
		CHECK(std::find(prog.quests.newly_completed_ids.begin(),
						prog.quests.newly_completed_ids.end(),
						"q_turbo") != prog.quests.newly_completed_ids.end());
		CHECK(std::find(prog.quests.newly_completed_ids.begin(),
						prog.quests.newly_completed_ids.end(),
						"q_club_mod") != prog.quests.newly_completed_ids.end());
		CHECK(std::find(prog.achievements.newly_unlocked_ids.begin(),
						prog.achievements.newly_unlocked_ids.end(),
						"a_turbo") != prog.achievements.newly_unlocked_ids.end());
		CHECK(std::find(prog.achievements.newly_unlocked_ids.begin(),
						prog.achievements.newly_unlocked_ids.end(),
						"a_any_mod") != prog.achievements.newly_unlocked_ids.end());

		// Tribal-only flag (no legacy DuelModifier) satisfies any-modifier achievement/bounty.
		world::CampaignSave tribal_save = world::make_default_save(pack);
		tribal_save.active_bounties.clear();
		tribal_save.active_bounties.push_back(b_mod);

		world::BountyMatchReport tribal_rep;
		tribal_rep.won = true;
		tribal_rep.modifier = rules::DuelModifier::none;
		tribal_rep.modifiers.add(rules::ModifierFlag::tribal);

		const auto tribal_prog =
			world::apply_post_duel_progression(tribal_save, pack, tribal_rep, true);
		CHECK(tribal_save.active_bounties[0].completed);
		CHECK(std::find(tribal_prog.achievements.newly_unlocked_ids.begin(),
						tribal_prog.achievements.newly_unlocked_ids.end(),
						"a_any_mod") != tribal_prog.achievements.newly_unlocked_ids.end());
		CHECK(std::find(tribal_prog.achievements.newly_unlocked_ids.begin(),
						tribal_prog.achievements.newly_unlocked_ids.end(),
						"a_turbo") == tribal_prog.achievements.newly_unlocked_ids.end());
	}
}

TEST_CASE("W6A already-solved puzzle bounty filter and replay isolation (F0154)")
{
	// Note: DuelState's already-solved replay filter lives in game/states/duel_state.cpp
	// (outside ManaClubWorld); verify world-layer solve_puzzle matching and history isolation.
	auto make_puzzle_slots = []() -> std::vector<world::ActiveBounty>
	{
		world::ActiveBounty builtin;
		builtin.id = "b_pz_any";
		builtin.kind = world::BountyKind::solve_puzzle;
		builtin.label = "Solve 1 puzzle";
		builtin.target_value = 1;
		builtin.reward_currency = 50;

		world::ProgressionPredicate p_target;
		p_target.metric = world::PredicateMetric::solve_puzzle;
		p_target.min_value = 1;
		p_target.puzzle_id = "pz_target";

		world::ActiveBounty target;
		target.id = "b_pz_target";
		target.kind = world::BountyKind::solve_puzzle;
		target.label = "Solve target puzzle";
		target.target_value = 1;
		target.reward_currency = 60;
		target.template_id = "tpl_pz_target";
		target.predicate = p_target;

		world::ProgressionPredicate p_other;
		p_other.metric = world::PredicateMetric::solve_puzzle;
		p_other.min_value = 1;
		p_other.puzzle_id = "pz_other";

		world::ActiveBounty other;
		other.id = "b_pz_other";
		other.kind = world::BountyKind::solve_puzzle;
		other.label = "Solve other puzzle";
		other.target_value = 1;
		other.reward_currency = 60;
		other.template_id = "tpl_pz_other";
		other.predicate = p_other;

		return {builtin, target, other};
	};

	// Non-puzzle wins must not auto-complete from solved_puzzle_ids history.
	{
		auto active = make_puzzle_slots();
		std::uint64_t seed = 404ULL;
		bool reroll = false;
		world::BountyMatchReport non_puzzle;
		non_puzzle.won = true;
		non_puzzle.is_puzzle = false;
		non_puzzle.puzzle_id = "pz_target";
		non_puzzle.solved_puzzle_ids = {"pz_target", "pz_other"};
		const auto res = world::evaluate_bounties_after_duel(active, seed, reroll, non_puzzle);
		CHECK(res.completed_count == 0);
		CHECK(active[0].progress == 0);
		CHECK(active[1].progress == 0);
		CHECK(active[2].progress == 0);
	}

	// Lost puzzle replay must not progress any solve_puzzle bounty.
	{
		auto active = make_puzzle_slots();
		std::uint64_t seed = 505ULL;
		bool reroll = false;
		world::BountyMatchReport loss;
		loss.won = false;
		loss.is_puzzle = true;
		loss.puzzle_id = "pz_target";
		loss.solved_puzzle_ids = {"pz_target"};
		const auto res = world::evaluate_bounties_after_duel(active, seed, reroll, loss);
		CHECK(res.completed_count == 0);
		CHECK(active[0].progress == 0);
		CHECK(active[1].progress == 0);
		CHECK(active[2].progress == 0);
	}

	// Won replay of an already-solved puzzle completes only built-in and matching puzzle_id slots.
	{
		auto active = make_puzzle_slots();
		std::uint64_t seed = 606ULL;
		bool reroll = false;
		world::BountyMatchReport replay;
		replay.won = true;
		replay.is_puzzle = true;
		replay.puzzle_id = "pz_target";
		replay.solved_puzzle_ids = {"pz_target"};
		const auto res = world::evaluate_bounties_after_duel(active, seed, reroll, replay);
		CHECK(res.completed_count == 2);
		CHECK(active[0].completed);
		CHECK(active[1].completed);
		CHECK_FALSE(active[2].completed);
		CHECK(active[2].progress == 0);
	}

	// Empty puzzle_id predicate acts as a wildcard matching any won puzzle replay.
	{
		world::ProgressionPredicate p_wild;
		p_wild.metric = world::PredicateMetric::solve_puzzle;
		p_wild.min_value = 1;
		world::ActiveBounty wild;
		wild.id = "b_pz_wild";
		wild.kind = world::BountyKind::solve_puzzle;
		wild.target_value = 1;
		wild.reward_currency = 45;
		wild.template_id = "tpl_pz_wild";
		wild.predicate = p_wild;

		world::ActiveBounty other = make_puzzle_slots()[2];
		world::ActiveBounty filler;
		filler.id = "b_pz_filler";
		filler.kind = world::BountyKind::win_duels;
		filler.label = "Win 3 duels";
		filler.target_value = 3;
		filler.reward_currency = 85;
		std::vector<world::ActiveBounty> active = {wild, other, filler};
		std::uint64_t seed = 707ULL;
		bool reroll = false;
		world::BountyMatchReport replay;
		replay.won = true;
		replay.is_puzzle = true;
		replay.puzzle_id = "pz_unrelated";
		replay.solved_puzzle_ids = {"pz_unrelated"};
		const auto res = world::evaluate_bounties_after_duel(active, seed, reroll, replay);
		CHECK(res.completed_count == 1);
		CHECK(active[0].completed);
		CHECK_FALSE(active[1].completed);
		CHECK_FALSE(active[2].completed);
	}
}

TEST_CASE("W6A optional secret or quest-gated leaders do not block club or NG+ badges (F0142)")
{
	SUBCASE("unlock_condition-gated leader does not block regular or NG+ badge")
	{
		world::PackData pack = make_progression_pack();
		world::NpcDef secret_leader = make_npc("c1_secret_l", "Vesper", "Secret Leader",
											   "starter_w", "Hidden!", 150, world::NpcRole::leader);
		secret_leader.unlock_condition = world::NpcUnlockCondition{1, true, 0, 0, 0, true};
		pack.clubs[0].npcs.push_back(secret_leader);
		CHECK_NOTHROW(world::validate_pack(pack));

		world::CampaignSave save = world::make_default_save(pack);
		(void)world::apply_duel_result(save, pack, "club_1", "c1_m1", 1);
		(void)world::apply_duel_result(save, pack, "club_1", "c1_m2", 1);
		CHECK(world::is_npc_unlocked(save, pack, "club_1", "c1_l1"));
		CHECK_FALSE(world::is_npc_unlocked(save, pack, "club_1", "c1_secret_l"));

		// Defeating the regular leader earns the club badge even though secret_leader is
		// undefeated.
		const auto leader_win = world::apply_duel_result(save, pack, "club_1", "c1_l1", 1);
		CHECK(world::has_club_badge(save, "club_1"));
		REQUIRE(leader_win.new_badge_name.has_value());
		CHECK(*leader_win.new_badge_name == "First Crest");

		// In Master League, defeating the optional secret leader does not grant the NG+ badge;
		// defeating the regular leader does.
		save.champion_defeated = true;
		save.master_league_tier = 1;
		CHECK(world::is_npc_unlocked(save, pack, "club_1", "c1_secret_l"));
		(void)world::apply_duel_result(save, pack, "club_1", "c1_secret_l", 1);
		CHECK_FALSE(world::has_ng_plus_badge(save, "club_1"));

		(void)world::apply_duel_result(save, pack, "club_1", "c1_l1", 1);
		CHECK(world::has_ng_plus_badge(save, "club_1"));
	}

	SUBCASE("quest-gated sole leader does not block regular or NG+ badge")
	{
		world::PackData pack = make_progression_pack();
		world::ClubDef club;
		club.id = "club_q";
		club.name = "Secret Hall";
		club.badge_name = "Echo Crest";
		club.required_badges = 0;
		club.npcs.push_back(
			make_npc("cq_m1", "Dax", "Member", "starter_w", "Ready!", 40, world::NpcRole::member));
		club.npcs.push_back(make_npc("cq_secret_l", "Nyx", "Secret Leader", "starter_w",
									 "Found me!", 120, world::NpcRole::leader));
		pack.clubs.push_back(club);

		world::QuestDef unlock_q;
		unlock_q.id = "q_unlock_nyx";
		unlock_q.title = "Find Nyx";
		unlock_q.club_id = "club_q";
		unlock_q.objective.metric = world::PredicateMetric::wins;
		unlock_q.objective.min_value = 1;
		unlock_q.unlocks_npc_id = "cq_secret_l";
		pack.quests.push_back(unlock_q);
		CHECK_NOTHROW(world::validate_pack(pack));

		world::CampaignSave save = world::make_default_save(pack);
		save.completed_quest_ids.push_back("q_unlock_nyx");
		save.master_league_tier = 1;

		// Defeating only the quest-gated leader awards neither the regular nor the NG+ badge.
		(void)world::apply_duel_result(save, pack, "club_q", "cq_secret_l", 1);
		CHECK_FALSE(world::has_club_badge(save, "club_q"));
		CHECK_FALSE(world::has_ng_plus_badge(save, "club_q"));

		// Defeating the sole regular member earns both badges.
		(void)world::apply_duel_result(save, pack, "club_q", "cq_m1", 1);
		CHECK(world::has_club_badge(save, "club_q"));
		CHECK(world::has_ng_plus_badge(save, "club_q"));
	}
}

TEST_CASE(
	"W6A single-card shop deals enforce liquidation EV floor and 64-bit discount math (F0236)")
{
	world::PackData pack = make_progression_pack();
	pack.boosters.clear();
	for (auto& club : pack.clubs)
	{
		for (auto& npc : club.npcs)
		{
			npc.reward_booster_id.clear();
		}
	}
	// Best shard->coin EV rate is common: 8 / (20 - 5) = 8/15.
	// Liquidation EVs: common = 8 + ceil(5*8/15) = 11,
	// uncommon = 20 + ceil(15*8/15) = 28, rare = 40 + ceil(40*8/15) = 62.
	pack.duplicate_refund = {8, 20, 40};
	pack.crafting_shards = {5, 15, 40, 20, 60, 160};
	pack.singles_pricing = {40, 100, 220};
	pack.shop_deals.deal_count = 3;
	pack.shop_deals.discount_percent = 85;

	world::CampaignSave save = world::make_default_save(pack);

	SUBCASE("high discount is floored at liquidation EV + 1 with recomputed discount_percent")
	{
		const auto deals = world::current_shop_deals(save, pack);
		REQUIRE(deals.size() == 2); // u_u and wr_r (rare_or_unc pool)
		for (const world::ShopDeal& deal : deals)
		{
			CHECK(deal.kind == world::ShopDealKind::single_card);
			if (deal.item_id == "u_u")
			{
				CHECK(deal.base_price == 100);
				CHECK(deal.sale_price == 29); // EV 28 + 1
				CHECK(deal.discount_percent == 71);
			}
			else if (deal.item_id == "wr_r")
			{
				CHECK(deal.base_price == 220);
				CHECK(deal.sale_price == 63); // EV 62 + 1
				CHECK(deal.discount_percent == 71);
			}
			else
			{
				FAIL("Unexpected single_card deal item_id: " << deal.item_id);
			}
		}
	}

	SUBCASE("cards priced at or below liquidation EV are excluded from deals")
	{
		for (rules::CardDef& card : pack.cards)
		{
			if (card.id == "u_u")
			{
				card.single_price = 28; // == EV
			}
			else if (card.id == "wr_r")
			{
				card.single_price = 60; // < EV (62)
			}
		}

		// Falls back to commons (all priced 40 > EV 11), floored at 12 (70% off).
		const auto common_deals = world::current_shop_deals(save, pack);
		REQUIRE(common_deals.size() == 3);
		for (const world::ShopDeal& deal : common_deals)
		{
			CHECK(deal.item_id != "u_u");
			CHECK(deal.item_id != "wr_r");
			CHECK(deal.base_price == 40);
			CHECK(deal.sale_price == 12);
			CHECK(deal.discount_percent == 70);
		}

		// Once commons also sit at EV, no single-card deals remain.
		pack.singles_pricing.common = 11;
		CHECK(world::current_shop_deals(save, pack).empty());
	}

	SUBCASE("apply_discount avoids 32-bit signed overflow on large base prices")
	{
		for (rules::CardDef& card : pack.cards)
		{
			if (card.id == "u_u")
			{
				card.single_price = 28; // excluded
			}
		}
		pack.singles_pricing.rare = 50000000;
		pack.shop_deals.discount_percent = 25;
		const auto deals = world::current_shop_deals(save, pack);
		REQUIRE(deals.size() == 1);
		CHECK(deals[0].item_id == "wr_r");
		CHECK(deals[0].base_price == 50000000);
		CHECK(deals[0].sale_price == 37500000);
		CHECK(deals[0].discount_percent == 25);
	}
}

TEST_CASE("D4A BountyRollContext derivation and pool filtering (F0154, F0155)")
{
	SUBCASE("make_bounty_roll_context reflects puzzles, lesson filtering, solved status, and v3 "
			"mechanics")
	{
		world::PackData pack = make_valid_pack();
		world::CampaignSave save = world::make_default_save(pack);

		world::BountyRollContext ctx = world::make_bounty_roll_context(save, pack);
		CHECK_FALSE(ctx.has_puzzles);
		CHECK_FALSE(ctx.has_unsolved_puzzles);
		CHECK_FALSE(ctx.has_cycling_or_flashback);

		world::PuzzleDef lesson;
		lesson.id = "pz_lesson";
		lesson.is_lesson = true;
		pack.puzzles.push_back(lesson);
		ctx = world::make_bounty_roll_context(save, pack);
		CHECK_FALSE(ctx.has_puzzles);
		CHECK_FALSE(ctx.has_unsolved_puzzles);

		world::PuzzleDef real_pz;
		real_pz.id = "pz_real";
		real_pz.is_lesson = false;
		pack.puzzles.push_back(real_pz);
		ctx = world::make_bounty_roll_context(save, pack);
		CHECK(ctx.has_puzzles);
		CHECK(ctx.has_unsolved_puzzles);

		save.solved_puzzle_ids.push_back("pz_real");
		ctx = world::make_bounty_roll_context(save, pack);
		CHECK(ctx.has_puzzles);
		CHECK_FALSE(ctx.has_unsolved_puzzles);
		CHECK(ctx.solved_puzzle_ids == std::vector<std::string>{"pz_real"});

		// Cycling, flashback, or saga chapters each enable use_cycling_or_flashback.
		{
			world::PackData cyc = make_valid_pack();
			cyc.cards[1].cycling_cost = rules::parse_mana_cost("1");
			CHECK(world::make_bounty_roll_context(save, cyc).has_cycling_or_flashback);
		}
		{
			world::PackData fb = make_valid_pack();
			fb.cards[1].flashback_cost = rules::parse_mana_cost("2R");
			CHECK(world::make_bounty_roll_context(save, fb).has_cycling_or_flashback);
		}
		{
			world::PackData sg = make_valid_pack();
			sg.cards[1].saga_chapters.push_back(
				{1, "Chapter I", {{rules::EffectKind::gain_life, 1}}});
			CHECK(world::make_bounty_roll_context(save, sg).has_cycling_or_flashback);
		}
	}

	SUBCASE("rolling excludes unsupported capabilities and already-solved puzzle predicates")
	{
		world::ProgressionPredicate p_done;
		p_done.metric = world::PredicateMetric::solve_puzzle;
		p_done.min_value = 1;
		p_done.puzzle_id = "pz_done";

		world::ProgressionPredicate p_open;
		p_open.metric = world::PredicateMetric::solve_puzzle;
		p_open.min_value = 1;
		p_open.puzzle_id = "pz_open";

		world::ProgressionPredicate p_wild;
		p_wild.metric = world::PredicateMetric::solve_puzzle;
		p_wild.min_value = 1;

		world::ProgressionPredicate p_cyc;
		p_cyc.metric = world::PredicateMetric::use_cycling_or_flashback;
		p_cyc.min_value = 2;

		const std::vector<world::BountyTemplateDef> extras = {
			{"tpl_pz_done", world::BountyKind::solve_puzzle, "Solved one", 1, 60, p_done},
			{"tpl_pz_open", world::BountyKind::solve_puzzle, "Open one", 1, 60, p_open},
			{"tpl_pz_wild", world::BountyKind::solve_puzzle, "Any puzzle", 1, 55, p_wild},
			{"tpl_cyc_pred", world::BountyKind::win_duels, "Cycle pred", 2, 50, p_cyc},
		};

		// No puzzles and no cycling/flashback: none of the gated built-ins or extras may roll.
		world::BountyRollContext none_ctx;
		none_ctx.has_puzzles = false;
		none_ctx.has_unsolved_puzzles = false;
		none_ctx.has_cycling_or_flashback = false;
		for (std::uint64_t i = 1; i <= 150; ++i)
		{
			std::vector<world::ActiveBounty> active;
			std::uint64_t seed = 0x1000ULL + i * 7919ULL;
			world::ensure_active_bounties(active, seed, extras, none_ctx);
			REQUIRE(active.size() == world::active_bounty_count);
			for (const world::ActiveBounty& b : active)
			{
				CHECK(b.kind != world::BountyKind::solve_puzzle);
				CHECK(b.kind != world::BountyKind::use_cycling_or_flashback);
				CHECK(b.template_id != "tpl_pz_done");
				CHECK(b.template_id != "tpl_pz_open");
				CHECK(b.template_id != "tpl_pz_wild");
				CHECK(b.template_id != "tpl_cyc_pred");
			}
		}

		// All puzzles solved: built-in solve_puzzle, empty-id predicate, and solved id are
		// excluded.
		world::BountyRollContext all_solved_ctx;
		all_solved_ctx.has_puzzles = true;
		all_solved_ctx.has_unsolved_puzzles = false;
		all_solved_ctx.has_cycling_or_flashback = true;
		all_solved_ctx.solved_puzzle_ids = {"pz_done", "pz_open"};
		for (std::uint64_t i = 1; i <= 150; ++i)
		{
			std::vector<world::ActiveBounty> active;
			std::uint64_t seed = 0x2000ULL + i * 7919ULL;
			world::ensure_active_bounties(active, seed, extras, all_solved_ctx);
			for (const world::ActiveBounty& b : active)
			{
				CHECK(b.kind != world::BountyKind::solve_puzzle);
				CHECK(b.template_id != "tpl_pz_done");
				CHECK(b.template_id != "tpl_pz_open");
				CHECK(b.template_id != "tpl_pz_wild");
			}
		}

		// Partial solved set: solved puzzle template stays excluded while open puzzle template
		// rolls.
		world::BountyRollContext partial_ctx;
		partial_ctx.has_puzzles = true;
		partial_ctx.has_unsolved_puzzles = true;
		partial_ctx.has_cycling_or_flashback = true;
		partial_ctx.solved_puzzle_ids = {"pz_done"};
		bool saw_open = false;
		for (std::uint64_t i = 1; i <= 200; ++i)
		{
			std::vector<world::ActiveBounty> active;
			std::uint64_t seed = 0x3000ULL + i * 7919ULL;
			world::ensure_active_bounties(active, seed, extras, partial_ctx);
			bool reroll = true;
			REQUIRE(world::reroll_bounty(active, 0, seed, reroll, extras, partial_ctx));
			for (const world::ActiveBounty& b : active)
			{
				CHECK(b.template_id != "tpl_pz_done");
				if (b.template_id == "tpl_pz_open")
				{
					saw_open = true;
				}
			}
		}
		CHECK(saw_open);

		// claim_bounty with pack context respects pack capabilities when replacing the claimed
		// slot.
		world::PackData bare_pack = make_valid_pack();
		world::CampaignSave save = world::make_default_save(bare_pack);
		save.active_bounties[0].completed = true;
		save.active_bounties[0].progress = save.active_bounties[0].target_value;
		for (int i = 0; i < 40; ++i)
		{
			REQUIRE(world::claim_bounty(save, 0, &bare_pack).claimed);
			for (const world::ActiveBounty& b : save.active_bounties)
			{
				CHECK(b.kind != world::BountyKind::solve_puzzle);
				CHECK(b.kind != world::BountyKind::use_cycling_or_flashback);
			}
			save.active_bounties[0].completed = true;
			save.active_bounties[0].progress = save.active_bounties[0].target_value;
		}
	}
}

TEST_CASE("D4A can_salvage_card matches salvage_card_copies eligibility (F0182)")
{
	const world::PackData pack = make_v4_test_pack();
	world::CampaignSave save = world::make_default_save(pack);

	// Unknown cards, tokens, and unlimited basic lands are never salvageable.
	save.collection["plains"] = 4;
	save.collection["tok_guard"] = 4;
	CHECK_FALSE(world::can_salvage_card(save, pack, "missing_card"));
	CHECK_FALSE(world::can_salvage_card(save, pack, "tok_guard"));
	CHECK_FALSE(world::can_salvage_card(save, pack, "plains"));

	// Non-unlimited card requires at least 2 owned copies so 1 copy is retained.
	save.collection.erase("u_u");
	CHECK_FALSE(world::can_salvage_card(save, pack, "u_u"));

	save.collection["u_u"] = 1;
	CHECK_FALSE(world::can_salvage_card(save, pack, "u_u"));
	CHECK_FALSE(world::salvage_card_copies(save, pack, "u_u", 1).ok);

	save.collection["u_u"] = 2;
	CHECK(world::can_salvage_card(save, pack, "u_u"));
	const world::SalvageResult res = world::salvage_card_copies(save, pack, "u_u", 1);
	CHECK(res.ok);
	CHECK(res.cards_salvaged == 1);
	CHECK(world::owned_card_count(save, pack, "u_u") == 1);
	CHECK_FALSE(world::can_salvage_card(save, pack, "u_u"));
}

TEST_CASE("D4A can_advance_master_league enforces NG+ badges and max tier (F0185, F0198)")
{
	world::PackData pack = make_v4_test_pack();
	// Empty clubs must not block Master League advancement.
	world::ClubDef empty_club;
	empty_club.id = "empty_hall";
	empty_club.name = "Empty Hall";
	empty_club.badge_name = "None";
	pack.clubs.push_back(empty_club);

	world::CampaignSave save = world::make_default_save(pack);
	CHECK_FALSE(world::can_enter_master_league(save));
	CHECK_FALSE(world::can_advance_master_league(save, pack));

	// Tier 0 -> Tier 1 requires only champion_defeated.
	save.champion_defeated = true;
	CHECK(world::can_enter_master_league(save));
	CHECK(world::can_advance_master_league(save, pack));
	REQUIRE(world::enter_master_league(save, pack));
	CHECK(save.master_league_tier == 1);

	// Tier 1 -> Tier 2 requires every non-empty club's NG+ badge.
	CHECK(world::can_enter_master_league(save));
	CHECK_FALSE(world::can_advance_master_league(save, pack));
	CHECK_FALSE(world::enter_master_league(save, pack));

	save.ng_plus_badge_club_ids.push_back(pack.clubs[0].id);
	CHECK(world::can_enter_master_league(save));
	CHECK_FALSE(world::can_advance_master_league(save, pack));
	CHECK_FALSE(world::enter_master_league(save, pack));

	save.ng_plus_badge_club_ids.push_back(pack.clubs[1].id);
	CHECK(world::can_advance_master_league(save, pack));
	REQUIRE(world::enter_master_league(save, pack));
	CHECK(save.master_league_tier == 2);
	CHECK(save.ng_plus_badge_club_ids.empty());

	// At max tier (999), neither helper allows advancing further.
	save.master_league_tier = 999;
	save.ng_plus_badge_club_ids = {pack.clubs[0].id, pack.clubs[1].id};
	CHECK_FALSE(world::can_enter_master_league(save));
	CHECK_FALSE(world::can_advance_master_league(save, pack));
	CHECK_FALSE(world::enter_master_league(save, pack));
}

TEST_CASE("D4A effective_npc_reward precedence and overflow clamping (F0238)")
{
	CHECK(world::effective_npc_reward(100, false, 0) == 100);
	CHECK(world::effective_npc_reward(100, true, 0) == 125);
	CHECK(world::effective_npc_reward(100, false, 1) == 150);
	// Master League (1.5x) takes precedence over Rematch (1.25x).
	CHECK(world::effective_npc_reward(100, true, 1) == 150);
	CHECK(world::effective_npc_reward(100, true, 3) == 150);
	CHECK(world::effective_npc_reward(-40, true, 1) == 0);
	CHECK(world::effective_npc_reward(std::numeric_limits<int>::max(), false, 1) ==
		  std::numeric_limits<int>::max());
	CHECK(world::effective_npc_reward(std::numeric_limits<int>::max(), true, 0) ==
		  std::numeric_limits<int>::max());

	const world::PackData pack = make_v4_test_pack();
	world::CampaignSave save = world::make_default_save(pack);
	const world::ClubDef& club = pack.clubs[0];
	const world::NpcDef& npc = club.npcs[0];
	save.defeated_npc_ids.push_back(npc.id);
	save.champion_defeated = true;
	save.master_league_tier = 1;
	save.currency = 0;

	const auto res = world::apply_duel_result(save, pack, club.id, npc.id, 1, true, {});
	const int expected =
		world::effective_npc_reward(npc.reward_currency, true, save.master_league_tier);
	CHECK(res.currency_earned == expected);
	CHECK(res.currency_earned == (npc.reward_currency * 3) / 2);
	CHECK(save.currency == expected);
}

TEST_CASE("M12.2: quest_only cosmetics blocked in shop, duplicate quest-cosmetic refunds Coins + "
		  "25 shards, legacy_4 modifier_cups_won")
{
	world::PackData pack = make_v4_test_pack();

	world::CosmeticDef q_only;
	q_only.id = "mat_quest_only";
	q_only.name = "Quest Only Mat";
	q_only.kind = world::CosmeticKind::playmat;
	q_only.price = 0;
	q_only.required_badges = 0;
	q_only.quest_only = true;
	pack.cosmetics.push_back(q_only);

	world::CosmeticDef q_priced;
	q_priced.id = "back_quest_priced";
	q_priced.name = "Priced Back";
	q_priced.kind = world::CosmeticKind::card_back;
	q_priced.price = 175;
	q_priced.required_badges = 0;
	q_priced.quest_only = false;
	pack.cosmetics.push_back(q_priced);

	world::QuestDef quest_zero;
	quest_zero.id = "q_dup_zero";
	quest_zero.title = "Dup Zero";
	quest_zero.objective.metric = world::PredicateMetric::wins;
	quest_zero.objective.min_value = 1;
	quest_zero.reward_currency = 50;
	quest_zero.reward_cosmetic_id = "mat_quest_only";
	pack.quests.push_back(quest_zero);

	world::QuestDef quest_priced;
	quest_priced.id = "q_dup_priced";
	quest_priced.title = "Dup Priced";
	quest_priced.objective.metric = world::PredicateMetric::wins;
	quest_priced.objective.min_value = 1;
	quest_priced.reward_currency = 40;
	quest_priced.reward_cosmetic_id = "back_quest_priced";
	pack.quests.push_back(quest_priced);

	world::CampaignSave save = world::make_default_save(pack);
	save.currency = 500;
	save.crafting_shards = 10;

	// quest_only cosmetics cannot be purchased in buy_cosmetic().
	CHECK_FALSE(world::buy_cosmetic(save, pack, "mat_quest_only"));
	CHECK(save.currency == 500);
	CHECK_FALSE(world::is_cosmetic_unlocked(save, pack, "mat_quest_only"));

	// Pre-unlock both cosmetics so quest completion triggers duplicate refund.
	save.unlocked_cosmetic_ids.push_back("mat_quest_only");
	save.unlocked_cosmetic_ids.push_back("back_quest_priced");
	save.wins = 1;

	world::BountyMatchReport report;
	const world::PostDuelProgressionResult prog =
		world::apply_post_duel_progression(save, pack, report, true);

	CHECK(prog.quests.unlocked_cosmetic_ids.empty());
	// mat_quest_only (price 0 -> 100c fallback + 25s) + back_quest_priced (175c + 25s).
	CHECK(prog.quests.refunded_cosmetic_currency == 275);
	CHECK(prog.quests.refunded_cosmetic_shards == 50);
	CHECK(save.currency == 500 + 50 + 40 + 275 + prog.achievements.total_reward_currency);
	CHECK(save.crafting_shards == 10 + 50);

	// legacy_4 win with locked_modifiers increments modifier_cups_won.
	world::TournamentBracket legacy = world::generate_tournament_bracket(pack, 1234ULL);
	REQUIRE(legacy.format == world::TournamentFormat::legacy_4);
	legacy.locked_modifiers.add(rules::ModifierFlag::fast_start);
	const int prev_cups = save.modifier_cups_won;
	const int rounds = static_cast<int>(legacy.rounds.size());
	REQUIRE(rounds > 0);
	for (int r = 0; r < rounds; ++r)
	{
		const auto sum = world::apply_tournament_round_result(save, pack, legacy, 1);
		if (r + 1 < rounds)
		{
			CHECK_FALSE(sum.tournament_won_now);
			CHECK(save.modifier_cups_won == prev_cups);
		}
		else
		{
			CHECK(sum.tournament_won_now);
			CHECK(save.modifier_cups_won == prev_cups + 1);
		}
	}

	// legacy_4 win without modifiers does not increment modifier_cups_won.
	world::TournamentBracket plain = world::generate_tournament_bracket(pack, 1235ULL);
	for (int r = 0; r < static_cast<int>(plain.rounds.size()); ++r)
	{
		(void)world::apply_tournament_round_result(save, pack, plain, 1);
	}
	CHECK(save.modifier_cups_won == prev_cups + 1);
}

TEST_CASE("M13: Save v10 sanitization, story flags, branching quests, and Spire metrics")
{
	CHECK(world::to_string(world::PredicateMetric::spire_clears) == "spire_clears");
	CHECK(world::to_string(world::PredicateMetric::spire_floor_reached) == "spire_floor_reached");
	CHECK(world::parse_predicate_metric("spire_clears") == world::PredicateMetric::spire_clears);
	CHECK(world::parse_predicate_metric("spire_floor_reached") ==
		  world::PredicateMetric::spire_floor_reached);

	world::PackData pack = make_v4_test_pack();

	world::CosmeticDef mat;
	mat.id = "mat_branch";
	mat.name = "Branch Mat";
	mat.kind = world::CosmeticKind::playmat;
	mat.quest_only = true;
	pack.cosmetics.push_back(mat);

	world::AchievementDef ach_floor;
	ach_floor.id = "spire_mid";
	ach_floor.name = "Spire Climber";
	ach_floor.reward_currency = 30;
	ach_floor.predicate =
		world::ProgressionPredicate{world::PredicateMetric::spire_floor_reached, 5};
	pack.pack_achievements.push_back(ach_floor);

	world::AchievementDef ach_clear;
	ach_clear.id = "spire_champ";
	ach_clear.name = "Spire Conqueror";
	ach_clear.reward_currency = 100;
	ach_clear.predicate = world::ProgressionPredicate{world::PredicateMetric::spire_clears, 1};
	pack.pack_achievements.push_back(ach_clear);

	world::QuestDef q_root;
	q_root.id = "q_root";
	q_root.title = "Root";
	q_root.club_id = pack.clubs[0].id;
	q_root.objective = {world::PredicateMetric::wins, 1};
	q_root.reward_currency = 25;
	q_root.choices.push_back(world::QuestChoiceDef{"accept", "Accept", "", "root_done", "", 60,
												   pack.boosters[0].id, "mat_branch"});
	q_root.choices.push_back(
		world::QuestChoiceDef{"reject", "Reject", "", "root_bad", "", 99, "", ""});
	pack.quests.push_back(q_root);

	world::QuestDef q_a;
	q_a.id = "q_branch_a";
	q_a.title = "Branch A";
	q_a.club_id = pack.clubs[0].id;
	q_a.prerequisite_quest_id = "q_root";
	q_a.exclusive_group_id = "faction_pick";
	q_a.requires_story_flag = "met_envoy";
	q_a.objective = {world::PredicateMetric::wins, 1};
	q_a.reward_currency = 40;
	q_a.choices.push_back(world::QuestChoiceDef{"side_a", "Side A", "", "sided_a", "", 15, "", ""});
	pack.quests.push_back(q_a);

	world::QuestDef q_b;
	q_b.id = "q_branch_b";
	q_b.title = "Branch B";
	q_b.club_id = pack.clubs[0].id;
	q_b.prerequisite_quest_id = "q_root";
	q_b.exclusive_group_id = "faction_pick";
	q_b.objective = {world::PredicateMetric::wins, 1};
	q_b.reward_currency = 50;
	q_b.choices.push_back(world::QuestChoiceDef{"side_b", "Side B", "", "sided_b", "", 25, "", ""});
	pack.quests.push_back(q_b);

	world::CampaignSave save = world::make_default_save(pack);
	save.currency = 10;
	save.adaptive_bgm_enabled = false;
	save.story_flags = {"", "alpha", "alpha", "beta"};
	save.seen_beat_ids = {"", "beat_1", "beat_1"};
	save.quest_branch_choices["ghost_quest"] = "c1";
	save.quest_branch_choices["q_root"] = "";
	save.spire_runs_completed = -3;
	save.spire_highest_floor = -1;
	save.spire_clears = -2;
	save.active_locale = "../bad";
	save.active_mood_id = "BAD MOOD";

	world::sanitize_save(save, pack);
	CHECK(save.schema_version == 10);
	CHECK_FALSE(save.adaptive_bgm_enabled); // preserved on v10 save
	CHECK(save.story_flags == std::vector<std::string>{"alpha", "beta"});
	CHECK(save.seen_beat_ids == std::vector<std::string>{"beat_1"});
	CHECK(save.quest_branch_choices.empty());
	CHECK(save.spire_runs_completed == 0);
	CHECK(save.spire_highest_floor == 0);
	CHECK(save.spire_clears == 0);
	CHECK(save.active_locale.empty());
	CHECK(save.active_mood_id.empty());

	// Valid locale codes (mixed case, hyphen) and built-in mood slug preserved.
	save.active_locale = "en-US";
	save.active_mood_id = "handheld_sepia";
	world::sanitize_save(save, pack);
	CHECK(save.active_locale == "en-US");
	CHECK(save.active_mood_id == "handheld_sepia");

	// Story flag helpers.
	CHECK_FALSE(world::has_story_flag(save, "met_envoy"));
	world::set_story_flag(save, "met_envoy", true);
	world::set_story_flag(save, "met_envoy", true);
	CHECK(world::has_story_flag(save, "met_envoy"));
	CHECK(std::count(save.story_flags.begin(), save.story_flags.end(), "met_envoy") == 1);
	world::set_story_flag(save, "alpha", false);
	CHECK_FALSE(world::has_story_flag(save, "alpha"));

	// Branch choice blocked before prerequisite quest completes.
	CHECK_FALSE(world::apply_quest_branch_choice(save, pack, "q_branch_a", "ally", "chose_a", 60));

	// Complete root quest via branch choice; awards currency, flag, booster, cosmetic.
	const std::string booster_id = pack.boosters[0].id;
	REQUIRE(world::apply_quest_branch_choice(save, pack, "q_root", "accept", "root_done", 60,
											 booster_id, "mat_branch"));
	CHECK(save.quest_branch_choices.at("q_root") == "accept");
	CHECK(world::has_story_flag(save, "root_done"));
	CHECK(save.currency == 10 + 25 + 60); // base quest reward + chosen branch reward
	CHECK(save.pending_bonus_boosters.size() == 1);
	CHECK(world::is_cosmetic_unlocked(save, pack, "mat_branch"));
	// Idempotent: second choice on same quest fails cleanly.
	CHECK_FALSE(world::apply_quest_branch_choice(save, pack, "q_root", "reject", "root_bad", 99));
	CHECK(save.quest_branch_choices.at("q_root") == "accept");
	CHECK(save.currency == 95);

	// Exclusive group: choosing branch A blocks branch B in both branch choice and progression.
	REQUIRE(world::apply_quest_branch_choice(save, pack, "q_branch_a", "side_a", "sided_a", 15));
	CHECK_FALSE(
		world::apply_quest_branch_choice(save, pack, "q_branch_b", "side_b", "sided_b", 25));
	save.wins = 1;
	const world::PostDuelProgressionResult prog =
		world::apply_post_duel_progression(save, pack, world::BountyMatchReport{}, true);
	CHECK(std::find(prog.quests.newly_completed_ids.begin(), prog.quests.newly_completed_ids.end(),
					"q_branch_b") == prog.quests.newly_completed_ids.end());

	// Spire run progress tracks high-water floor, runs, clears, and unlocks Spire achievements.
	const int cur_before_spire = save.currency;
	const auto loss_ach = world::record_spire_run_progress(save, pack, 5, true, false);
	CHECK(save.spire_runs_completed == 1);
	CHECK(save.spire_highest_floor == 5);
	CHECK(save.spire_clears == 0);
	CHECK(loss_ach.newly_unlocked_ids == std::vector<std::string>{"spire_mid"});
	CHECK(save.currency == cur_before_spire + 30);

	const auto win_ach = world::record_spire_run_progress(save, pack, 9, true, true);
	CHECK(save.spire_runs_completed == 2);
	CHECK(save.spire_highest_floor == 9);
	CHECK(save.spire_clears == 1);
	CHECK(win_ach.newly_unlocked_ids == std::vector<std::string>{"spire_champ"});
	CHECK(save.currency == cur_before_spire + 130);

	// Lower floor on subsequent run does not decrease spire_highest_floor.
	(void)world::record_spire_run_progress(save, pack, 3, true, false);
	CHECK(save.spire_runs_completed == 3);
	CHECK(save.spire_highest_floor == 9);
	CHECK(save.spire_clears == 1);
}

namespace
{
bool contains_id(const std::vector<std::string>& ids, const std::string& id)
{
	return std::find(ids.begin(), ids.end(), id) != ids.end();
}

world::PackData make_branch_regression_pack()
{
	world::PackData pack = make_v4_test_pack();

	world::QuestDef q_a;
	q_a.id = "rq_a";
	q_a.title = "Reg A";
	q_a.club_id = pack.clubs[0].id;
	q_a.exclusive_group_id = "rq_group";
	q_a.objective = {world::PredicateMetric::wins, 1};
	q_a.reward_currency = 40;
	q_a.choices.push_back(world::QuestChoiceDef{"pick_a", "A", "", "flag_a", "", 15, "", ""});
	pack.quests.push_back(q_a);

	world::QuestDef q_b = q_a;
	q_b.id = "rq_b";
	q_b.title = "Reg B";
	q_b.reward_currency = 50;
	q_b.choices.clear();
	q_b.choices.push_back(world::QuestChoiceDef{"pick_b", "B", "", "flag_b", "", 25, "", ""});
	pack.quests.push_back(q_b);

	world::QuestDef q_gated;
	q_gated.id = "rq_gated";
	q_gated.title = "Gated";
	q_gated.club_id = pack.clubs[0].id;
	q_gated.required_badges = 3;
	q_gated.objective = {world::PredicateMetric::wins, 1};
	q_gated.reward_currency = 10;
	q_gated.choices.push_back(world::QuestChoiceDef{"pick_g", "G", "", "", "", 5, "", ""});
	pack.quests.push_back(q_gated);
	return pack;
}
} // namespace

TEST_CASE("Campaign regression: effective_npc_ai_profile preserves search knobs")
{
	world::PackData pack = make_v4_test_pack();
	world::NpcDef npc = pack.clubs[0].npcs[0];
	rules::AiProfile authored = rules::AiProfile::from_difficulty(rules::AiDifficulty::veteran);
	authored.search_beam_width = 7;
	authored.ismcts_determinizations = 6;
	npc.ai_profile = authored;
	const rules::AiProfile out = world::effective_npc_ai_profile(0, npc, false, false, false);
	CHECK(out.search_beam_width == 7);
	CHECK(out.ismcts_determinizations == 6);
}

TEST_CASE("Campaign regression: branch choice validation, base rewards, and exclusivity")
{
	const world::PackData pack = make_branch_regression_pack();
	world::CampaignSave save = world::make_default_save(pack);
	save.currency = 0;

	// Unknown choice, bad slug, and badge-gated quests are rejected without side effects.
	CHECK_FALSE(world::apply_quest_branch_choice(save, pack, "rq_a", "not_a_choice", "", 999));
	CHECK_FALSE(world::apply_quest_branch_choice(save, pack, "rq_a", "PICK_A", "", 999));
	CHECK_FALSE(world::apply_quest_branch_choice(save, pack, "rq_gated", "pick_g", "", 5));
	CHECK(save.currency == 0);
	CHECK(save.quest_branch_choices.empty());
	CHECK(save.completed_quest_ids.empty());

	// A valid choice grants the base quest reward plus the authored choice reward; caller
	// supplied reward arguments cannot inflate it.
	REQUIRE(world::apply_quest_branch_choice(save, pack, "rq_a", "pick_a", "bogus_flag", 100000));
	CHECK(save.currency == 40 + 15);
	CHECK(world::has_story_flag(save, "flag_a"));
	CHECK_FALSE(world::has_story_flag(save, "bogus_flag"));

	// Exclusive group is blocked by the recorded branch choice alone (no completed entry needed).
	save.completed_quest_ids.clear();
	CHECK_FALSE(world::apply_quest_branch_choice(save, pack, "rq_b", "pick_b", "", 25));
	save.wins = 1;
	const auto prog =
		world::apply_post_duel_progression(save, pack, world::BountyMatchReport{}, true);
	CHECK(std::find(prog.quests.newly_completed_ids.begin(), prog.quests.newly_completed_ids.end(),
					"rq_b") == prog.quests.newly_completed_ids.end());
}

TEST_CASE("Campaign regression: sanitize_save v10 choices, exclusivity, caps, and Spire invariants")
{
	const world::PackData pack = make_branch_regression_pack();
	world::CampaignSave save = world::make_default_save(pack);
	save.quest_branch_choices["rq_a"] = "pick_a";
	save.quest_branch_choices["rq_b"] = "pick_b";
	save.quest_branch_choices["rq_gated"] = "not_defined";
	save.completed_quest_ids = {"rq_b"};
	save.spire_runs_completed = 2;
	save.spire_clears = 9;
	for (int i = 0; i < 5000; ++i)
	{
		save.story_flags.push_back("flag_" + std::to_string(i));
		save.seen_beat_ids.push_back("beat_" + std::to_string(i));
	}

	world::sanitize_save(save, pack);

	// Undefined choice dropped; a valid choice implies completion; exclusivity keeps the
	// earliest completed quest of the group only.
	CHECK_FALSE(save.quest_branch_choices.contains("rq_gated"));
	CHECK(save.quest_branch_choices.contains("rq_b"));
	CHECK_FALSE(save.quest_branch_choices.contains("rq_a"));
	CHECK(save.completed_quest_ids == std::vector<std::string>{"rq_b"});
	CHECK(save.spire_clears == 2);
	CHECK(save.spire_clears <= save.spire_runs_completed);
	CHECK(save.story_flags.size() == 4096);
	CHECK(save.seen_beat_ids.size() == 4096);
}

TEST_CASE("Campaign regression: quest cosmetic rewards reject invalid foils and skip free refunds")
{
	world::PackData pack = make_v4_test_pack();

	world::CosmeticDef bad_foil;
	bad_foil.id = "foil_ghost";
	bad_foil.name = "Ghost Foil";
	bad_foil.kind = world::CosmeticKind::foil_upgrade;
	bad_foil.target_card_id = "no_such_card";
	bad_foil.quest_only = true;
	pack.cosmetics.push_back(bad_foil);

	world::CosmeticDef free_mat;
	free_mat.id = "mat_free";
	free_mat.name = "Free Mat";
	free_mat.kind = world::CosmeticKind::playmat;
	free_mat.price = 200;
	free_mat.default_unlocked = true;
	pack.cosmetics.push_back(free_mat);

	world::QuestDef q_foil;
	q_foil.id = "rq_foil";
	q_foil.title = "Foil";
	q_foil.objective = {world::PredicateMetric::wins, 1};
	q_foil.reward_currency = 10;
	q_foil.reward_cosmetic_id = "foil_ghost";
	pack.quests.push_back(q_foil);

	world::QuestDef q_free = q_foil;
	q_free.id = "rq_free";
	q_free.title = "Free";
	q_free.reward_cosmetic_id = "mat_free";
	pack.quests.push_back(q_free);

	world::CampaignSave save = world::make_default_save(pack);
	save.currency = 0;
	save.crafting_shards = 0;
	save.wins = 1;
	const auto prog =
		world::apply_post_duel_progression(save, pack, world::BountyMatchReport{}, true);

	CHECK(prog.quests.unlocked_cosmetic_ids.empty());
	CHECK(prog.quests.refunded_cosmetic_currency == 0);
	CHECK(prog.quests.refunded_cosmetic_shards == 0);
	CHECK(save.crafting_shards == 0);
	CHECK_FALSE(contains_id(save.unlocked_cosmetic_ids, "foil_ghost"));
}

TEST_CASE("Campaign regression: record_spire_run_progress completes Spire quests")
{
	world::PackData pack = make_v4_test_pack();

	world::QuestDef q_floor;
	q_floor.id = "rq_spire_floor";
	q_floor.title = "Spire Floor";
	q_floor.objective = {world::PredicateMetric::spire_floor_reached, 4};
	q_floor.reward_currency = 70;
	pack.quests.push_back(q_floor);

	world::QuestDef q_clear = q_floor;
	q_clear.id = "rq_spire_clear";
	q_clear.title = "Spire Clear";
	q_clear.objective = {world::PredicateMetric::spire_clears, 1};
	q_clear.reward_currency = 90;
	pack.quests.push_back(q_clear);

	world::CampaignSave save = world::make_default_save(pack);
	save.currency = 0;

	(void)world::record_spire_run_progress(save, pack, 2, true, false);
	CHECK(save.completed_quest_ids.empty());
	CHECK(save.currency == 0);

	(void)world::record_spire_run_progress(save, pack, 4, true, false);
	CHECK(contains_id(save.completed_quest_ids, "rq_spire_floor"));
	CHECK_FALSE(contains_id(save.completed_quest_ids, "rq_spire_clear"));
	CHECK(save.currency == 70);

	(void)world::record_spire_run_progress(save, pack, 6, true, true);
	CHECK(contains_id(save.completed_quest_ids, "rq_spire_clear"));
	CHECK(save.currency == 70 + 90);

	// Completed quests never pay twice.
	(void)world::record_spire_run_progress(save, pack, 9, true, true);
	CHECK(save.currency == 70 + 90);
}

TEST_CASE(
	"Campaign regression: puzzle validation rejects combat_attackers stacks and emblem transforms")
{
	const world::PackData pack = make_v4_test_pack();

	world::PuzzleDef p;
	p.id = "pz_reg";
	p.title = "Reg";
	p.goal = rules::PuzzleGoal::lethal;
	p.turn_limit = 1;
	p.player.life = 20;
	p.player.hand = {"burn_inst"};
	p.opponent.life = 3;
	CHECK_NOTHROW(world::validate_puzzle(p, pack.cards));

	world::PuzzleDef attackers = p;
	attackers.starting_phase = rules::Phase::combat_attackers;
	CHECK_NOTHROW(world::validate_puzzle(attackers, pack.cards));

	world::PuzzleStackItemSetup si;
	si.card_id = "burn_inst";
	si.controller = 1;
	si.target = {rules::TargetKind::player, 0};
	world::PuzzleDef stacked = p;
	stacked.starting_stack.push_back(si);
	CHECK_NOTHROW(world::validate_puzzle(stacked, pack.cards));
	attackers.starting_stack.push_back(si);
	CHECK_THROWS_AS(world::validate_puzzle(attackers, pack.cards), std::runtime_error);

	rules::EmblemDef emblem;
	emblem.id = "reg_emblem";
	rules::TriggerDef trig;
	trig.event = rules::TriggerEvent::at_upkeep;
	rules::SpellEffect eff;
	eff.kind = rules::EffectKind::gain_life;
	eff.amount = 1;
	trig.effects.push_back(eff);
	emblem.triggers.push_back(trig);
	world::PuzzleDef with_emblem = p;
	with_emblem.overrides.sides[0].emblems.push_back(emblem);
	CHECK_NOTHROW(world::validate_puzzle(with_emblem, pack.cards));

	with_emblem.overrides.sides[0].emblems[0].triggers[0].effects[0].kind =
		rules::EffectKind::transform_permanent;
	CHECK_THROWS_AS(world::validate_puzzle(with_emblem, pack.cards), std::runtime_error);
}
