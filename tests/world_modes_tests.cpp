#include "tests/world_test_helpers.h"

#include <doctest/doctest.h>

#include "world/achievements.h"
#include "world/bounties.h"
#include "world/campaign.h"
#include "world/deck_code.h"
#include "world/limited.h"
#include "world/localization.h"
#include "world/modifiers.h"
#include "world/narrative.h"
#include "world/pack.h"
#include "world/puzzle.h"
#include "world/spire.h"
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

TEST_CASE("booster validation and synthesis")
{
	SUBCASE("progression pack with boosters validates")
	{
		const world::PackData pack = make_progression_pack();
		CHECK_NOTHROW(world::validate_pack(pack));
		CHECK(world::find_club(pack, "club_1") != nullptr);
		CHECK(world::find_club(pack, "missing") == nullptr);
		CHECK(world::find_booster(pack, "ember_pack") != nullptr);
		CHECK(world::find_booster(pack, "missing") == nullptr);
	}

	SUBCASE("colorless matches empty color filter but not colored filter")
	{
		world::PackData pack = make_progression_pack();
		const rules::CardDef* colorless = world::find_card(pack, "c_c");
		const rules::CardDef* land = world::find_card(pack, "plains");
		const rules::CardDef* multi = world::find_card(pack, "wr_r");
		REQUIRE(colorless != nullptr);
		REQUIRE(land != nullptr);
		REQUIRE(multi != nullptr);

		CHECK(world::card_matches_booster_slot(*colorless, {rules::CardRarity::common, 1, {}}));
		CHECK_FALSE(world::card_matches_booster_slot(
			*colorless, {rules::CardRarity::common, 1, {rules::ManaColor::red}}));
		CHECK_FALSE(world::card_matches_booster_slot(*land, {rules::CardRarity::common, 1, {}}));
		CHECK(world::card_matches_booster_slot(
			*multi, {rules::CardRarity::rare, 1, {rules::ManaColor::red}}));
		CHECK(world::card_matches_booster_slot(
			*multi, {rules::CardRarity::rare, 1, {rules::ManaColor::white}}));
		CHECK_FALSE(world::card_matches_booster_slot(
			*multi, {rules::CardRarity::rare, 1, {rules::ManaColor::green}}));
	}

	SUBCASE("invalid boosters rejected")
	{
		world::PackData dup = make_progression_pack();
		dup.boosters.push_back(dup.boosters[0]);
		CHECK_THROWS_AS(world::validate_pack(dup), std::runtime_error);

		world::PackData empty_slots = make_progression_pack();
		empty_slots.boosters[0].slots.clear();
		CHECK_THROWS_AS(world::validate_pack(empty_slots), std::runtime_error);

		world::PackData no_match = make_progression_pack();
		no_match.boosters[0].slots.push_back(
			{rules::CardRarity::rare, 1, {rules::ManaColor::green}});
		CHECK_THROWS_AS(world::validate_pack(no_match), std::runtime_error);

		world::PackData neg_price = make_progression_pack();
		neg_price.boosters[0].price = -5;
		CHECK_THROWS_AS(world::validate_pack(neg_price), std::runtime_error);
	}

	SUBCASE("synthesize_default_boosters builds valid core_booster")
	{
		world::PackData pack = make_progression_pack();
		pack.boosters.clear();
		// Clear NPC booster refs to isolate synthesis check.
		for (auto& club : pack.clubs)
		{
			for (auto& npc : club.npcs)
			{
				npc.reward_booster_id.clear();
			}
		}
		world::synthesize_default_boosters(pack);
		REQUIRE(pack.boosters.size() == 1);
		CHECK(pack.boosters[0].id == "core_booster");
		CHECK_NOTHROW(world::validate_pack(pack));

		// Calling again does not overwrite existing boosters.
		world::synthesize_default_boosters(pack);
		CHECK(pack.boosters.size() == 1);
	}

	SUBCASE("synthesize_default_boosters skips packs with only lands")
	{
		world::PackData pack = make_valid_pack();
		pack.cards.resize(1); // land only
		world::synthesize_default_boosters(pack);
		CHECK(pack.boosters.empty());
	}
}

TEST_CASE("booster opening applies filters NEW flag copy cap and refunds")
{
	const world::PackData pack = make_progression_pack();
	world::CampaignSave save = world::make_new_game_save(pack, "starter_w");
	CHECK(world::collection_unique_owned(save, pack) == 1); // w_c only (plains excluded)
	CHECK(world::collection_total_unique(pack) == 5);
	CHECK(world::owned_card_count(save, pack, "plains") == 99);
	CHECK(world::owned_card_count(save, pack, "r_c") == 0);

	// Locked booster cannot be bought even with currency.
	save.currency = 500;
	CHECK_FALSE(world::open_booster(save, pack, "tide_pack", 7, true).has_value());
	CHECK(save.currency == 500);

	// Free bonus open bypasses lock and currency.
	const auto free_open = world::open_booster(save, pack, "tide_pack", 7, false);
	REQUIRE(free_open.has_value());
	REQUIRE(free_open->pulls.size() == 1);
	CHECK(free_open->pulls[0].card_id == "u_u");
	CHECK(free_open->pulls[0].is_new);
	CHECK_FALSE(free_open->pulls[0].converted_to_currency);
	CHECK(world::owned_card_count(save, pack, "u_u") == 1);

	// Buying ember_pack spends 100, pulls 2 red commons (r_c) and 1 white rare (wr_r).
	const auto open1 = world::open_booster(save, pack, "ember_pack", 123, true);
	REQUIRE(open1.has_value());
	CHECK(save.currency == 400);
	REQUIRE(open1->pulls.size() == 3);
	CHECK(open1->pulls[0].card_id == "r_c");
	CHECK(open1->pulls[0].is_new);
	CHECK(open1->pulls[1].card_id == "r_c");
	CHECK_FALSE(open1->pulls[1].is_new);
	CHECK(world::owned_card_count(save, pack, "r_c") == 2); // capped at max_copies_per_card=2
	CHECK(open1->pulls[2].card_id == "wr_r");
	CHECK(open1->pulls[2].is_new);
	CHECK(world::owned_card_count(save, pack, "wr_r") == 1);

	// Opening ember_pack again refunds excess r_c copies (2 * 10 = 20) and grants 2nd wr_r.
	const auto open2 = world::open_booster(save, pack, "ember_pack", 456, true);
	REQUIRE(open2.has_value());
	CHECK(open2->pulls[0].converted_to_currency);
	CHECK(open2->pulls[0].refund_currency == 10);
	CHECK(open2->pulls[1].converted_to_currency);
	CHECK(open2->pulls[1].refund_currency == 10);
	CHECK_FALSE(open2->pulls[2].converted_to_currency);
	CHECK(open2->total_refund == 20);
	CHECK(save.currency == 320); // 400 - 100 + 20

	// Opening a 3rd time also refunds wr_r (50).
	const auto open3 = world::open_booster(save, pack, "ember_pack", 789, true);
	REQUIRE(open3.has_value());
	CHECK(open3->total_refund == 70); // 10 + 10 + 50
	CHECK(save.currency == 290);	  // 320 - 100 + 70
	CHECK(world::owned_card_count(save, pack, "r_c") == 2);
	CHECK(world::owned_card_count(save, pack, "wr_r") == 2);

	// Insufficient currency fails without mutation.
	save.currency = 50;
	CHECK_FALSE(world::open_booster(save, pack, "ember_pack", 999, true).has_value());
	CHECK(save.currency == 50);
}

TEST_CASE("custom deck validation and active deck resolution")
{
	const world::PackData pack = make_progression_pack();
	world::CampaignSave save = world::make_new_game_save(pack, "starter_w");
	REQUIRE(save.custom_decks.size() == world::max_custom_deck_slots);
	CHECK(save.custom_decks[0].name == "White Starter");
	CHECK(save.custom_decks[1].name == "Deck 2");
	CHECK(save.custom_decks[3].name == "Deck 4");
	CHECK(save.active_deck_slot == 0);

	// Unlimited lands pass even above max_copies_per_card.
	world::CustomDeck valid_lands{"All Plains", {{"plains", 5}}};
	const auto r_valid = world::validate_custom_deck(valid_lands, save, pack);
	CHECK(r_valid.valid);
	CHECK(r_valid.total_cards == 5);

	// Unowned non-land fails.
	world::CustomDeck unowned{"Bad", {{"plains", 3}, {"r_c", 1}}};
	CHECK_FALSE(world::validate_custom_deck(unowned, save, pack).valid);

	// Exceeding owned copies fails.
	world::CustomDeck too_many_owned{"Bad", {{"plains", 2}, {"w_c", 2}}};
	CHECK_FALSE(world::validate_custom_deck(too_many_owned, save, pack).valid);

	// Exceeding max_copies_per_card fails even when owned would hypothetically be higher.
	world::CustomDeck too_many_copies{"Bad", {{"plains", 2}, {"w_c", 3}}};
	CHECK_FALSE(world::validate_custom_deck(too_many_copies, save, pack).valid);

	// Undersized deck fails.
	world::CustomDeck small{"Small", {{"plains", 3}}};
	CHECK_FALSE(world::validate_custom_deck(small, save, pack).valid);

	// Active valid custom deck resolves directly.
	save.custom_decks[1] = valid_lands;
	save.active_deck_slot = 1;
	std::string resolved_name;
	const auto cards = world::resolve_active_player_deck(save, pack, &resolved_name);
	CHECK(resolved_name == "All Plains");
	CHECK(cards.size() == 5);

	// Invalid active custom deck falls back to starter deck.
	save.active_deck_slot = 2; // empty
	const auto fallback = world::resolve_active_player_deck(save, pack, &resolved_name);
	CHECK(resolved_name == "White Starter");
	CHECK(fallback.size() == 4);
}

TEST_CASE("v2.0 pack validation, tournament bracket, deck stats, auto-lands, and save v3")
{
	SUBCASE("v2.0 validation: effects, activated_abilities, static_buffs, rematch_deck_id")
	{
		world::PackData ok = make_valid_pack();
		rules::CardDef opt;
		opt.id = "opt";
		opt.name = "Opt";
		opt.cost = rules::parse_mana_cost("U");
		opt.type = rules::CardType::instant;
		rules::SpellEffect sc;
		sc.kind = rules::EffectKind::scry;
		sc.amount = 2;
		rules::SpellEffect dr;
		dr.kind = rules::EffectKind::draw_cards;
		dr.amount = 1;
		opt.effects = {sc, dr};
		ok.cards.push_back(opt);

		rules::CardDef lord;
		lord.id = "lord";
		lord.name = "Bannerman";
		lord.cost = rules::parse_mana_cost("2W");
		lord.type = rules::CardType::creature;
		lord.power = 2;
		lord.toughness = 2;
		rules::StaticBuffDef sb;
		sb.scope = rules::StaticBuffScope::other_friendly_creatures;
		sb.power_delta = 1;
		sb.toughness_delta = 1;
		lord.static_buffs.push_back(sb);
		rules::ActivatedAbilityDef ab;
		ab.label = "+W";
		ab.tap = true;
		if (ab.effects.empty())
			ab.effects.emplace_back();
		ab.effects[0].kind = rules::EffectKind::add_mana;
		ab.effects[0].amount = 1;
		ab.effects[0].mana_color = rules::ManaColor::white;
		lord.activated_abilities.push_back(ab);
		ok.cards.push_back(lord);

		CHECK_NOTHROW(world::validate_pack(ok));

		// Dual effect/effects mutual exclusion is now enforced at JSON load time.

		// Reject scry out of [1,5].
		world::PackData bad_scry = ok;
		bad_scry.cards[2].effects[0].amount = 6;
		CHECK_THROWS_AS(world::validate_pack(bad_scry), std::runtime_error);

		// Reject unknown rematch_deck_id.
		world::PackData bad_rematch = make_valid_pack();
		world::ClubDef club;
		club.id = "c1";
		club.name = "Club 1";
		club.badge_name = "B1";
		world::NpcDef npc;
		npc.id = "n1";
		npc.name = "Npc";
		npc.title = "Lead";
		npc.deck_id = "starter";
		npc.greeting = "Hi";
		npc.rematch_deck_id = "missing_deck";
		club.npcs.push_back(npc);
		bad_rematch.clubs.push_back(club);
		CHECK_THROWS_AS(world::validate_pack(bad_rematch), std::runtime_error);
	}

	SUBCASE("tournament bracket progression and rewards")
	{
		world::PackData pack = make_progression_pack();
		world::CampaignSave save = world::make_default_save(pack);
		world::TournamentBracket bracket = world::generate_tournament_bracket(pack, 12345);
		REQUIRE(bracket.rounds.size() == 4);
		CHECK(bracket.rounds[3].is_final);
		CHECK(bracket.rounds[3].ai_tier == rules::AiDifficulty::master);

		for (int r = 0; r < 4; ++r)
		{
			world::DuelTelemetry tel{10, 4, 3};
			const auto res = world::apply_tournament_round_result(save, pack, bracket, 1, tel);
			CHECK(res.currency_earned > 0);
			if (r == 3)
			{
				CHECK(res.tournament_won_now);
				CHECK(bracket.finished);
				CHECK(bracket.won);
				CHECK(save.tournaments_won == 1);
				CHECK(save.best_tournament_round == 4);
				CHECK(save.total_damage_dealt == 40);
			}
		}
	}

	SUBCASE("deck stats and idempotent auto_fill_lands")
	{
		world::PackData pack = make_valid_pack();
		pack.min_deck_size = 40;
		rules::CardDef plains;
		plains.id = "plains";
		plains.name = "Plains";
		plains.type = rules::CardType::land;
		plains.produces_colors = {rules::ManaColor::white};
		rules::CardDef mountain;
		mountain.id = "mountain";
		mountain.name = "Mountain";
		mountain.type = rules::CardType::land;
		mountain.produces_colors = {rules::ManaColor::red};
		rules::CardDef bear;
		bear.id = "bear";
		bear.name = "Bear";
		bear.cost = rules::parse_mana_cost("1W");
		bear.type = rules::CardType::creature;
		bear.power = 2;
		bear.toughness = 2;
		rules::CardDef bolt;
		bolt.id = "bolt";
		bolt.name = "Bolt";
		bolt.cost = rules::parse_mana_cost("R");
		bolt.type = rules::CardType::instant;
		bolt.effects = {{rules::EffectKind::deal_damage, 3}};
		pack.cards = {plains, mountain, bear, bolt};
		pack.decks[0].entries = {{"plains", 20}, {"bear", 20}};

		world::CampaignSave save = world::make_default_save(pack);
		save.collection["bear"] = 4;
		save.collection["bolt"] = 4;

		world::CustomDeck deck;
		deck.name = "RW Test";
		deck.entries = {{"bear", 4}, {"bolt", 4}};
		const int added1 = world::auto_fill_lands(deck, save, pack);
		const world::DeckStats st1 = world::compute_deck_stats(deck, pack);
		CHECK(added1 == 32);
		CHECK(st1.total_cards == 40);
		CHECK(st1.lands == 32);
		CHECK(st1.creatures == 4);
		CHECK(st1.spells == 4);
		// Idempotent re-run produces same totals.
		const int added2 = world::auto_fill_lands(deck, save, pack);
		CHECK(added2 == added1);
		CHECK(world::compute_deck_stats(deck, pack).total_cards == 40);
	}
}

TEST_CASE("puzzle validation, to_rules_puzzle_spec, and mark_puzzle_solved")
{
	world::PackData pack = make_wave2_pack();
	world::PuzzleDef puz;
	puz.id = "p_easy_1";
	puz.title = "First Lethal";
	puz.difficulty = world::PuzzleDifficulty::easy;
	puz.reward_currency = 40;
	puz.turn_limit = 1;
	puz.player.life = 10;
	puz.player.hand = {"w_1"};
	puz.player.battlefield = {
		{"plains", false, false, 0, 0, -1, false},
		{"w_0", false, false, 1, 0, -1, false},
	};
	puz.opponent.life = 3;
	puz.opponent.battlefield = {
		{"r_0", false, false, 0, 0, -1, false},
		{"pacify", false, false, 0, 0, 0, false},
	};
	pack.puzzles.push_back(puz);

	CHECK_NOTHROW(world::validate_pack(pack));
	REQUIRE(world::find_puzzle(pack, "p_easy_1") != nullptr);
	CHECK(world::find_puzzle(pack, "missing") == nullptr);

	const rules::PuzzleSpec spec = world::to_rules_puzzle_spec(puz);
	CHECK(spec.player.life == 10);
	REQUIRE(spec.player.battlefield.size() == 2);
	CHECK(spec.player.battlefield[1].plus_one_counters == 1);
	REQUIRE(spec.opponent.battlefield.size() == 1);
	REQUIRE(spec.opponent.battlefield[0].attached_card_ids.size() == 1);
	CHECK(spec.opponent.battlefield[0].attached_card_ids[0] == "pacify");

	world::CampaignSave save = world::make_default_save(pack);
	CHECK_FALSE(world::is_puzzle_solved(save, "p_easy_1"));
	CHECK(world::mark_puzzle_solved(save, pack, "p_easy_1") == 40);
	CHECK(world::is_puzzle_solved(save, "p_easy_1"));
	CHECK(save.currency == 40);
	CHECK(world::mark_puzzle_solved(save, pack, "p_easy_1") == 0);
	CHECK(save.currency == 40);
	CHECK(world::mark_puzzle_solved(save, pack, "nonexistent") == 0);

	// Duplicate puzzle IDs rejected.
	pack.puzzles.push_back(puz);
	CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
}

TEST_CASE("limited sealed and 4-seat draft determinism, validation, and rewards")
{
	const world::PackData pack = make_wave2_pack();

	// Sealed determinism & auto-build.
	world::LimitedRunState s1 = world::start_sealed_run(pack, 4242);
	world::LimitedRunState s2 = world::start_sealed_run(pack, 4242);
	CHECK(s1.format == world::LimitedFormat::sealed);
	CHECK(s1.stage == world::LimitedStage::deck_building);
	CHECK(s1.player_pool.size() == static_cast<std::size_t>(world::sealed_pool_size));
	CHECK(s1.player_pool == s2.player_pool);

	const auto sealed_deck = world::auto_build_limited_deck(s1, pack);
	std::string err;
	REQUIRE(world::confirm_limited_deck(s1, pack, sealed_deck, &err));
	CHECK(s1.stage == world::LimitedStage::gauntlet);
	REQUIRE(s1.rounds.size() == static_cast<std::size_t>(world::limited_round_count));

	// Draft determinism & 4-seat AI picks.
	world::LimitedRunState d1 = world::start_draft_run(pack, 777);
	world::LimitedRunState d2 = world::start_draft_run(pack, 777);
	CHECK(d1.stage == world::LimitedStage::drafting);
	CHECK(d1.current_packs[0] == d2.current_packs[0]);

	int picks = 0;
	while (d1.stage == world::LimitedStage::drafting && picks < 50)
	{
		REQUIRE(world::make_draft_pick(d1, pack, 0));
		REQUIRE(world::make_draft_pick(d2, pack, 0));
		++picks;
	}
	CHECK(d1.stage == world::LimitedStage::deck_building);
	CHECK(d1.player_pool == d2.player_pool);
	CHECK(d1.player_pool.size() ==
		  static_cast<std::size_t>(world::draft_pack_count * world::draft_pack_size));
	for (std::size_t s = 0; s < world::limited_seat_count; ++s)
	{
		CHECK(d1.seat_pools[s].size() == d1.player_pool.size());
	}

	// Reject deck with card not in pool.
	std::vector<world::DeckEntry> bad_deck = {{"plains", 11}, {"tok_w", 1}};
	CHECK_FALSE(world::confirm_limited_deck(d1, pack, bad_deck, &err));
	CHECK(d1.stage == world::LimitedStage::deck_building);

	const auto draft_deck = world::auto_build_limited_deck(d1, pack);
	REQUIRE(world::confirm_limited_deck(d1, pack, draft_deck, &err));

	// 3-round progression + draw replay + scaling rewards + 3-0 trophy & booster.
	world::CampaignSave save = world::make_default_save(pack);
	const auto draw_res = world::apply_limited_round_result(save, pack, d1, 0, {2, 1, 1});
	CHECK(draw_res.currency_earned == 0);
	CHECK_FALSE(draw_res.run_finished);
	CHECK(d1.current_round == 0);
	CHECK(save.draws == 1);

	int prev_reward = 0;
	for (int r = 0; r < 3; ++r)
	{
		const auto res = world::apply_limited_round_result(save, pack, d1, 1, {8, 3, 2});
		CHECK(res.currency_earned > prev_reward);
		prev_reward = res.currency_earned;
		if (r < 2)
		{
			CHECK_FALSE(res.run_finished);
			CHECK_FALSE(res.run_won_now);
		}
		else
		{
			CHECK(res.run_finished);
			CHECK(res.run_won_now);
			REQUIRE(res.bonus_booster_id.has_value());
			CHECK(save.limited_runs_completed == 1);
			CHECK(save.limited_trophies == 1);
			CHECK(save.best_limited_wins == 3);
			CHECK(save.pending_bonus_boosters.size() == 1);
		}
	}
	CHECK(save.total_damage_dealt == 26);
	CHECK(save.total_spells_cast == 10);
	CHECK(save.total_creatures_summoned == 7);
}

TEST_CASE("deck code encode/decode round-trip, checksum, pack mismatch, and clamp")
{
	const world::PackData pack = make_wave2_pack();
	world::PackData other_pack = pack;
	other_pack.id = "different_pack";

	const std::vector<world::DeckEntry> entries = {
		{"w_0", 4},
		{"w_1", 3},
		{"plains", 8},
		{"w_2", 1},
	};
	const std::string code = world::encode_deck_code(pack, entries);
	CHECK(code.rfind("MC1:wave2_test:", 0) == 0);

	const auto decoded = world::decode_deck_code(code, pack);
	REQUIRE(decoded.ok);
	CHECK(decoded.pack_id == "wave2_test");
	CHECK(decoded.entries.size() == 4);

	// Tampered checksum fails.
	std::string bad_crc = code;
	bad_crc.back() = (bad_crc.back() == '0') ? '1' : '0';
	CHECK_FALSE(world::decode_deck_code(bad_crc, pack).ok);

	// Wrong pack_id fails.
	CHECK_FALSE(world::decode_deck_code(code, other_pack).ok);

	// Clamp-to-owned import summary.
	world::CampaignSave save = world::make_new_game_save(pack, "starter_w");
	// Starter owns w_0 x2, w_1 x2, w_2 x2; plains is unlimited.
	save.collection.erase("w_2");
	const auto imported = world::import_deck_code_clamped(code, save, pack);
	REQUIRE(imported.ok);
	CHECK(imported.missing_cards == 1);	  // w_2 missing
	CHECK(imported.clamped_copies == 4);  // (4-2) + (3-2) + (1-0) = 4
	CHECK(imported.total_imported == 12); // 2 + 2 + 8 = 12
}

TEST_CASE("modifiers metadata and pauper/singleton deck legality validation")
{
	const auto& mods = world::all_modifiers();
	REQUIRE(mods.size() == 7);
	for (const auto& info : mods)
	{
		CHECK_FALSE(info.id.empty());
		CHECK_FALSE(info.label.empty());
		CHECK_FALSE(info.short_tag.empty());
		CHECK_FALSE(info.description.empty());
		CHECK(world::modifier_info(info.modifier).id == info.id);
	}

	world::PackData pack = make_progression_pack();
	rules::CardDef dual;
	dual.id = "dual_wr";
	dual.name = "Plateau Ridge";
	dual.type = rules::CardType::land;
	dual.rarity = rules::CardRarity::rare;
	dual.produces_colors = {rules::ManaColor::white, rules::ManaColor::red};
	pack.cards.push_back(dual);

	const std::vector<world::DeckEntry> pauper_ok = {
		{"plains", 10},
		{"w_c", 4},
	};
	CHECK(world::validate_deck_for_modifier(pauper_ok, pack, rules::DuelModifier::pauper).legal);
	CHECK(
		world::validate_deck_for_modifier(pauper_ok, pack, rules::DuelModifier::turbo_mana).legal);

	const std::vector<world::DeckEntry> pauper_rare_land = {
		{"plains", 10},
		{"dual_wr", 2}, // non-basic rare land is forbidden in pauper
		{"w_c", 4},
	};
	CHECK_FALSE(
		world::validate_deck_for_modifier(pauper_rare_land, pack, rules::DuelModifier::pauper)
			.legal);
	CHECK(world::validate_deck_for_modifier(pauper_rare_land, pack, rules::DuelModifier::turbo_mana)
			  .legal);

	const std::vector<world::DeckEntry> pauper_bad = {
		{"plains", 10},
		{"u_u", 1},
		{"wr_r", 1},
	};
	const auto pauper_res =
		world::validate_deck_for_modifier(pauper_bad, pack, rules::DuelModifier::pauper);
	CHECK_FALSE(pauper_res.legal);
	CHECK(pauper_res.offending_count == 2);

	const std::vector<world::DeckEntry> singleton_ok = {
		{"plains", 10},
		{"dual_wr", 1},
		{"w_c", 1},
		{"u_u", 1},
	};
	CHECK(world::validate_deck_for_modifier(singleton_ok, pack, rules::DuelModifier::singleton)
			  .legal);

	const std::vector<world::DeckEntry> singleton_bad = {
		{"plains", 10},
		{"dual_wr", 2}, // non-basic land limited to 1 in singleton
		{"w_c", 2},
	};
	const auto sing_res =
		world::validate_deck_for_modifier(singleton_bad, pack, rules::DuelModifier::singleton);
	CHECK_FALSE(sing_res.legal);
	CHECK(sing_res.offending_count == 2);
}

TEST_CASE("table-driven adversarial MC1 deck code fuzz tests and clamped land caps")
{
	const world::PackData pack = make_wave2_pack();
	const int deck_cap = world::max_total_deck_cards(pack);
	REQUIRE(deck_cap == 250);

	// Locate token index and basic/non-basic indices dynamically (pack-agnostic).
	std::size_t plains_idx = pack.cards.size();
	std::size_t token_idx = pack.cards.size();
	std::size_t unit_idx = pack.cards.size();
	for (std::size_t i = 0; i < pack.cards.size(); ++i)
	{
		if (pack.cards[i].id == "plains")
			plains_idx = i;
		if (pack.cards[i].is_token)
			token_idx = i;
		if (pack.cards[i].id == "w_0")
			unit_idx = i;
	}
	REQUIRE(plains_idx < pack.cards.size());
	REQUIRE(token_idx < pack.cards.size());
	REQUIRE(unit_idx < pack.cards.size());

	struct BadCodeCase
	{
		const char* label;
		std::string code;
		const char* expected_error;
	};

	std::vector<BadCodeCase> bad_cases;
	bad_cases.push_back(
		{"exceeds_max_length",
		 "MC1:wave2_test:" + std::string(world::max_deck_code_length + 1, 'A') + ":00000000",
		 "exceeds maximum length"});
	bad_cases.push_back({"bad_prefix", sign_mc1("MC3", pack.id, ""), "Invalid deck code prefix"});
	bad_cases.push_back({"too_few_colons", "MC1:wave2_test:00000000", "Invalid deck code format"});
	bad_cases.push_back(
		{"too_many_colons", "MC1:wave2_test::extra:00000000", "too many ':' separators"});
	bad_cases.push_back({"empty_pack_id", sign_mc1("MC1", "", ""), "invalid pack_id slug"});
	bad_cases.push_back(
		{"invalid_slug_pack_id", sign_mc1("MC1", "../bad", ""), "invalid pack_id slug"});
	bad_cases.push_back(
		{"crc_too_short", "MC1:wave2_test::1234567", "Invalid deck code CRC32 format"});
	bad_cases.push_back(
		{"crc_uppercase", "MC1:wave2_test::DEADBEEF", "Invalid deck code CRC32 format"});
	bad_cases.push_back(
		{"crc_non_hex", "MC1:wave2_test::zzzzzzzz", "Invalid deck code CRC32 format"});
	bad_cases.push_back({"mismatched_crc", "MC1:wave2_test::00000000", "checksum mismatch"});
	bad_cases.push_back(
		{"wrong_pack_id", sign_mc1("MC1", "other_pack", ""), "does not match active pack"});
	bad_cases.push_back(
		{"invalid_b64_char_plus", sign_mc1("MC1", pack.id, "AB+C"), "Invalid base64url payload"});
	bad_cases.push_back(
		{"invalid_b64_char_eq", sign_mc1("MC1", pack.id, "AA=="), "Invalid base64url payload"});
	bad_cases.push_back(
		{"invalid_b64_mod4_eq_1", sign_mc1("MC1", pack.id, "AAAAA"), "Invalid base64url payload"});
	bad_cases.push_back({"nonzero_pad_bits_mod2", sign_mc1("MC1", pack.id, "AB"), // low 4 bits 0x1
						 "Invalid base64url payload"});
	bad_cases.push_back({"nonzero_pad_bits_mod3", sign_mc1("MC1", pack.id, "AAB"), // low 2 bits 0x1
						 "Invalid base64url payload"});
	bad_cases.push_back(
		{"payload_exceeds_4096",
		 sign_mc1("MC1", pack.id,
				  std::string(((world::max_deck_code_payload_bytes + 3) / 3) * 4, 'A')),
		 "payload exceeds maximum size"});
	bad_cases.push_back({"truncated_varint_single", sign_mc1_bytes(pack.id, {0x80}),
						 "Truncated or invalid varint"});
	bad_cases.push_back({"truncated_varint_count",
						 sign_mc1_bytes(pack.id, {static_cast<std::uint8_t>(unit_idx), 0x80}),
						 "Truncated or invalid varint"});
	{
		std::vector<std::uint8_t> over64(11u, 0x80u);
		over64.back() = 0x02u;
		bad_cases.push_back({"varint_over_64_bits", sign_mc1_bytes(pack.id, over64),
							 "Truncated or invalid varint"});
	}
	{
		std::vector<std::uint8_t> oob;
		test_append_varint(oob, pack.cards.size());
		test_append_varint(oob, 1);
		bad_cases.push_back(
			{"oob_card_index", sign_mc1_bytes(pack.id, oob), "out-of-range card index"});
	}
	{
		std::vector<std::uint8_t> tok;
		test_append_varint(tok, token_idx);
		test_append_varint(tok, 1);
		bad_cases.push_back(
			{"token_card_index", sign_mc1_bytes(pack.id, tok), "invalid token card"});
	}
	{
		std::vector<std::uint8_t> zero_cnt;
		test_append_varint(zero_cnt, unit_idx);
		test_append_varint(zero_cnt, 0);
		bad_cases.push_back({"count_zero", sign_mc1_bytes(pack.id, zero_cnt), "invalid count"});
	}
	{
		std::vector<std::uint8_t> over_cap;
		test_append_varint(over_cap, plains_idx);
		test_append_varint(over_cap, static_cast<std::uint64_t>(deck_cap) + 1u);
		bad_cases.push_back({"count_over_cap", sign_mc1_bytes(pack.id, over_cap), "invalid count"});
	}
	{
		std::vector<std::uint8_t> sum_over;
		test_append_varint(sum_over, plains_idx);
		test_append_varint(sum_over, 200);
		test_append_varint(sum_over, unit_idx);
		test_append_varint(sum_over, 100);
		bad_cases.push_back({"cumulative_sum_over_cap", sign_mc1_bytes(pack.id, sum_over),
							 "exceeds maximum total card count (250)"});
	}
	{
		std::vector<std::uint8_t> same_card_sum_over;
		test_append_varint(same_card_sum_over, plains_idx);
		test_append_varint(same_card_sum_over, 200);
		test_append_varint(same_card_sum_over, plains_idx);
		test_append_varint(same_card_sum_over, 100);
		bad_cases.push_back({"cumulative_sum_same_card_over_cap",
							 sign_mc1_bytes(pack.id, same_card_sum_over),
							 "exceeds maximum total card count (250)"});
	}
	{
		// Single-entry cap (<= max_total_deck_cards_cap = 10000) prevents signed int sum overflow
		// before cumulative addition; INT_MAX is therefore rejected by the per-entry count guard.
		std::vector<std::uint8_t> int_max_over;
		test_append_varint(int_max_over, plains_idx);
		test_append_varint(int_max_over,
						   static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
		test_append_varint(int_max_over, unit_idx);
		test_append_varint(int_max_over, 1);
		bad_cases.push_back(
			{"int_max_count_rejected", sign_mc1_bytes(pack.id, int_max_over), "invalid count"});
	}

	for (const BadCodeCase& tc : bad_cases)
	{
		CAPTURE(tc.label);
		const auto decoded = world::decode_deck_code(tc.code, pack);
		CAPTURE(decoded.error);
		CHECK_FALSE(decoded.ok);
		CHECK(decoded.error.find(tc.expected_error) != std::string::npos);
	}

	// Whitespace trimming & empty payload decode cleanly.
	const std::string empty_code = sign_mc1("MC1", pack.id, "");
	const auto empty_decoded = world::decode_deck_code(" \t\r\n" + empty_code + "\r\n ", pack);
	CHECK(empty_decoded.ok);
	CHECK(empty_decoded.entries.empty());

	// encode_deck_code deduplicates repeats and strips invalid/token/non-positive entries.
	const std::string dedup_code = world::encode_deck_code(pack, {
																	 {"w_0", 2},
																	 {"w_0", 1},
																	 {"w_0", -3},
																	 {"tok_w", 2},
																	 {"nonexistent", 4},
																	 {"plains", 5},
																	 {"plains", 5},
																 });
	const auto dedup = world::decode_deck_code(dedup_code, pack);
	REQUIRE(dedup.ok);
	REQUIRE(dedup.entries.size() == 2);
	int w0_count = 0;
	int plains_count = 0;
	for (const auto& e : dedup.entries)
	{
		if (e.card_id == "w_0")
			w0_count = e.count;
		if (e.card_id == "plains")
			plains_count = e.count;
	}
	CHECK(w0_count == 3);
	CHECK(plains_count == 10);

	// INT_MAX saturation in encode_deck_code does not overflow (decode rejects > cap).
	const std::string sat_code =
		world::encode_deck_code(pack, {
										  {"plains", std::numeric_limits<int>::max()},
										  {"plains", 5},
									  });
	CHECK_FALSE(world::decode_deck_code(sat_code, pack).ok);

	// import_deck_code_clamped: dual lands are capped by owned/max_copies, basics are unlimited up
	// to deck_cap.
	world::PackData dual_pack = pack;
	rules::CardDef dual;
	dual.id = "dual_wr";
	dual.name = "Sun Forge";
	dual.type = rules::CardType::land;
	dual.rarity = rules::CardRarity::rare;
	dual.produces_colors = {rules::ManaColor::white, rules::ManaColor::red};
	dual_pack.cards.push_back(dual);
	std::size_t dual_idx = dual_pack.cards.size() - 1;
	world::CampaignSave save = world::make_new_game_save(dual_pack, "starter_w");
	save.collection["dual_wr"] = 2; // own only 2 duals
	std::vector<std::uint8_t> land_bytes;
	test_append_varint(land_bytes, dual_idx);
	test_append_varint(land_bytes, 4);
	test_append_varint(land_bytes, plains_idx);
	test_append_varint(land_bytes, 246);
	const auto imported =
		world::import_deck_code_clamped(sign_mc1_bytes(dual_pack.id, land_bytes), save, dual_pack);
	REQUIRE(imported.ok);
	CHECK(imported.clamped_copies == 2);   // dual clamped 4 -> 2
	CHECK(imported.total_imported == 248); // 2 dual + 246 basic plains
	CHECK(imported.missing_cards == 0);
}

TEST_CASE("booster slot filters, pity timers, singles_pricing, and open_boosters_bulk")
{
	world::PackData pack = make_progression_pack();
	rules::CardDef dual;
	dual.id = "dual_wr";
	dual.name = "Ridge";
	dual.type = rules::CardType::land;
	dual.rarity = rules::CardRarity::common;
	dual.produces_colors = {rules::ManaColor::white, rules::ManaColor::red};
	pack.cards.push_back(dual);
	rules::CardDef dual_bg;
	dual_bg.id = "dual_bg";
	dual_bg.name = "Bog";
	dual_bg.type = rules::CardType::land;
	dual_bg.rarity = rules::CardRarity::common;
	dual_bg.produces_colors = {rules::ManaColor::black, rules::ManaColor::green};
	pack.cards.push_back(dual_bg);
	rules::CardDef rare_2;
	rare_2.id = "r_rare";
	rare_2.name = "Phoenix";
	rare_2.cost = rules::parse_mana_cost("2R");
	rare_2.type = rules::CardType::creature;
	rare_2.rarity = rules::CardRarity::rare;
	rare_2.power = 3;
	rare_2.toughness = 3;
	pack.cards.push_back(rare_2);
	rules::CardDef unc_2;
	unc_2.id = "w_unc";
	unc_2.name = "Monk";
	unc_2.cost = rules::parse_mana_cost("1W");
	unc_2.type = rules::CardType::creature;
	unc_2.rarity = rules::CardRarity::uncommon;
	unc_2.power = 2;
	unc_2.toughness = 3;
	pack.cards.push_back(unc_2);

	const auto* plains = world::find_card(pack, "plains");
	const auto* c_c = world::find_card(pack, "c_c");
	REQUIRE(plains != nullptr);
	REQUIRE(c_c != nullptr);

	world::BoosterSlot slot_rw_strict{
		rules::CardRarity::common, 1, {rules::ManaColor::red}, false, false};
	world::BoosterSlot slot_rw_open{
		rules::CardRarity::common, 1, {rules::ManaColor::red}, true, true};
	CHECK_FALSE(world::card_matches_booster_slot(*plains, slot_rw_open)); // basics always excluded
	CHECK_FALSE(world::card_matches_booster_slot(dual, slot_rw_strict));
	CHECK(world::card_matches_booster_slot(dual, slot_rw_open));
	CHECK_FALSE(world::card_matches_booster_slot(dual_bg, slot_rw_open));
	CHECK_FALSE(world::card_matches_booster_slot(*c_c, slot_rw_strict));
	CHECK(world::card_matches_booster_slot(*c_c, slot_rw_open));

	// Singles pricing override, disable via 0, and disable via purchasable_single=false.
	pack.singles_pricing = {30, 90, 200};
	pack.cards[1].single_price = -1; // w_c common default
	CHECK(world::single_card_price(pack, pack.cards[1]) == 30);
	pack.cards[2].single_price = 55; // r_c explicit override
	CHECK(world::single_card_price(pack, pack.cards[2]) == 55);
	pack.cards[3].single_price = 0;			  // u_u disabled
	pack.cards[4].purchasable_single = false; // wr_r disabled
	world::CampaignSave save = world::make_default_save(pack);
	save.currency = 500;
	CHECK(world::can_buy_single_card(save, pack, "r_c"));
	CHECK_FALSE(world::can_buy_single_card(save, pack, "u_u"));
	CHECK_FALSE(world::buy_single_card(save, pack, "u_u").has_value());
	CHECK_FALSE(world::can_buy_single_card(save, pack, "wr_r"));
	CHECK_FALSE(world::buy_single_card(save, pack, "wr_r").has_value());

	// Pity timer guarantees unowned rare/uncommon and resets to 0.
	world::BoosterDef pity_box;
	pity_box.id = "pity_box";
	pity_box.name = "Pity Box";
	pity_box.price = 100;
	pity_box.required_badges = 0;
	pity_box.slots = {
		{rules::CardRarity::uncommon, 1, {}},
		{rules::CardRarity::rare, 1, {}},
	};
	pack.boosters.push_back(pity_box);
	save.collection["u_u"] = pack.max_copies_per_card;
	save.collection["wr_r"] = pack.max_copies_per_card;
	save.collection.erase("w_unc");
	save.collection.erase("r_rare");
	save.pity_uncommon = world::pity_uncommon_threshold;
	save.pity_rare = world::pity_rare_threshold;
	const auto pity_res = world::open_booster(save, pack, "pity_box", 42ULL, true);
	REQUIRE(pity_res.has_value());
	REQUIRE(pity_res->pulls.size() == 2);
	CHECK(pity_res->pulls[0].card_id == "w_unc");
	CHECK(pity_res->pulls[0].is_new);
	CHECK(pity_res->pulls[1].card_id == "r_rare");
	CHECK(pity_res->pulls[1].is_new);
	CHECK(save.pity_uncommon == 0);
	CHECK(save.pity_rare == 0);

	// Bulk pricing & open_boosters_bulk edge cases.
	CHECK(world::booster_bulk_price(pity_box, 4) == 400);
	CHECK(world::booster_bulk_price(pity_box, 5) == 450); // 10% discount
	CHECK_FALSE(world::open_boosters_bulk(save, pack, "pity_box", 0, 1ULL, true).has_value());
	CHECK_FALSE(world::open_boosters_bulk(save, pack, "pity_box", 101, 1ULL, true).has_value());
	save.currency = 449;
	CHECK_FALSE(world::open_boosters_bulk(save, pack, "pity_box", 5, 1ULL, true).has_value());
	CHECK(save.currency == 449);

	save.currency = 500;
	const auto bulk = world::open_boosters_bulk(save, pack, "pity_box", 5, 99ULL, true);
	REQUIRE(bulk.has_value());
	CHECK(bulk->pulls.size() == 10);
	CHECK(save.currency == 50 + bulk->total_refund); // 500 - 450 + refunds
	// Every uncommon/rare in pity_box is already owned (count >= 1), so none can set is_new;
	// 5 opens deterministically advance pity from 0 to the clamped thresholds (4 and 5).
	for (const auto& pull : bulk->pulls)
	{
		CHECK_FALSE(pull.is_new);
	}
	CHECK(save.pity_uncommon == world::pity_uncommon_threshold);
	CHECK(save.pity_rare == world::pity_rare_threshold);

	// Verify non-clamped per-pack pity increments on a 2-pack bulk open from 0.
	save.pity_uncommon = 0;
	save.pity_rare = 0;
	const auto bulk_two = world::open_boosters_bulk(save, pack, "pity_box", 2, 101ULL, false);
	REQUIRE(bulk_two.has_value());
	CHECK(save.pity_uncommon == 2);
	CHECK(save.pity_rare == 2);
}

TEST_CASE("P1 Limited boundaries: L/R/L rotation, tie-break, rejections, loss paths, tiny-pool")
{
	const world::PackData pack = make_wave2_pack();

	SUBCASE("L/R/L pack rotation across pack_index 0, 1, and 2")
	{
		world::LimitedRunState run = world::start_draft_run(pack, 9001ULL);
		REQUIRE(run.stage == world::LimitedStage::drafting);
		const int total_packs = world::draft_pack_count;
		const int pack_size = world::draft_pack_size;

		for (int p = 0; p < total_packs; ++p)
		{
			REQUIRE(run.pack_index == p);
			REQUIRE(run.pick_index == 0);
			// Snapshot each seat's starting pack multiset before pick 0.
			std::array<std::vector<std::string>, world::limited_seat_count> before =
				run.current_packs;
			// Determine expected packs left after seat 0 picks index 0; verify seat routing
			// direction.
			REQUIRE(world::make_draft_pick(run, pack, 0));
			REQUIRE(run.pack_index == p);
			REQUIRE(run.pick_index == 1);

			const bool pass_left = (p % 2) == 0;
			const std::size_t source_for_seat0 = pass_left ? 3u : 1u;
			// Every card remaining in seat 0's new pack must come from source_for_seat0's pack
			// before pick 0.
			std::vector<std::string> remaining_src = before[source_for_seat0];
			REQUIRE(run.current_packs[0].size() == static_cast<std::size_t>(pack_size - 1));
			for (const std::string& cid : run.current_packs[0])
			{
				const auto it = std::find(remaining_src.begin(), remaining_src.end(), cid);
				CAPTURE(p);
				CAPTURE(cid);
				REQUIRE(it != remaining_src.end());
				remaining_src.erase(it);
			}
			// Exactly 1 card was drafted by source_for_seat0.
			CHECK(remaining_src.size() == 1);

			// Finish remaining picks of this pack to advance pack_index.
			while (run.pack_index == p && run.stage == world::LimitedStage::drafting)
			{
				REQUIRE(world::make_draft_pick(run, pack, 0));
			}
		}
		CHECK(run.stage == world::LimitedStage::deck_building);
		CHECK(run.player_pool.size() == static_cast<std::size_t>(total_packs * pack_size));
	}

	SUBCASE("deterministic seed-perturbed AI draft tie-breaking")
	{
		world::PackData tie_pack = make_valid_pack();
		for (int i = 0; i < 4; ++i)
		{
			rules::CardDef clone;
			clone.id = "tie_" + std::to_string(i);
			clone.name = "Identical Unit";
			clone.cost = rules::parse_mana_cost("1R");
			clone.type = rules::CardType::creature;
			clone.rarity = rules::CardRarity::common;
			clone.power = 2;
			clone.toughness = 2;
			tie_pack.cards.push_back(clone);
		}
		const std::vector<std::string> choices = {"tie_0", "tie_1", "tie_2", "tie_3"};
		const std::size_t rep1 = world::choose_ai_draft_pick(tie_pack, choices, {}, 12345ULL);
		const std::size_t rep2 = world::choose_ai_draft_pick(tie_pack, choices, {}, 12345ULL);
		CHECK(rep1 == rep2);
		CHECK(rep1 < choices.size());

		std::set<std::size_t> seen;
		for (std::uint64_t s = 1; s <= 64; ++s)
		{
			seen.insert(world::choose_ai_draft_pick(tie_pack, choices, {}, s * 2654435761ULL));
		}
		CHECK(seen.size() >= 2);
	}

	SUBCASE("rejection of bad draft picks, pool overages (creature & dual land), and premature "
			"confirms")
	{
		world::PackData dual_pack = pack;
		rules::CardDef dual;
		dual.id = "dual_wu";
		dual.name = "Azor Verge";
		dual.type = rules::CardType::land;
		dual.rarity = rules::CardRarity::common;
		dual.produces_colors = {rules::ManaColor::white, rules::ManaColor::blue};
		dual_pack.cards.push_back(dual);

		world::LimitedRunState draft = world::start_draft_run(dual_pack, 55ULL);
		CHECK_FALSE(world::make_draft_pick(draft, dual_pack, 999)); // out of range
		std::string err;
		CHECK_FALSE(world::confirm_limited_deck(draft, dual_pack, {{"plains", 12}}, &err));
		CHECK_FALSE(err.empty());
		CHECK(draft.stage == world::LimitedStage::drafting);

		world::LimitedRunState sealed = world::start_sealed_run(dual_pack, 55ULL);
		CHECK_FALSE(world::make_draft_pick(sealed, dual_pack, 0)); // wrong format/stage

		// Explicit pool with 1 creature and 1 dual land.
		sealed.player_pool = {"w_0", "dual_wu"};
		// Creature overage rejected.
		err.clear();
		CHECK_FALSE(
			world::confirm_limited_deck(sealed, dual_pack, {{"w_0", 2}, {"plains", 10}}, &err));
		CHECK(err.find("copies") != std::string::npos);
		// Dual land overage rejected.
		err.clear();
		CHECK_FALSE(
			world::confirm_limited_deck(sealed, dual_pack, {{"dual_wu", 2}, {"plains", 10}}, &err));
		CHECK(err.find("copies") != std::string::npos);
		// Under min_deck_size rejected.
		err.clear();
		CHECK_FALSE(
			world::confirm_limited_deck(sealed, dual_pack, {{"w_0", 1}, {"plains", 5}}, &err));
		CHECK(err.find("minimum") != std::string::npos);
		// Zero count, unknown card, token card rejected.
		CHECK_FALSE(
			world::confirm_limited_deck(sealed, dual_pack, {{"w_0", 0}, {"plains", 12}}, &err));
		CHECK_FALSE(
			world::confirm_limited_deck(sealed, dual_pack, {{"ghost", 1}, {"plains", 12}}, &err));
		CHECK_FALSE(
			world::confirm_limited_deck(sealed, dual_pack, {{"tok_w", 1}, {"plains", 12}}, &err));
		// Unlimited basic lands allowed alongside exact pool copies.
		sealed.player_deck = {{"w_0", 1}, {"dual_wu", 1}, {"plains", 10}};
		CHECK(world::validate_limited_deck(sealed, dual_pack).valid);
		REQUIRE(world::confirm_limited_deck(sealed, dual_pack, sealed.player_deck, &err));
		// Confirming again during gauntlet rejected.
		CHECK_FALSE(world::confirm_limited_deck(sealed, dual_pack, sealed.player_deck, &err));
		CHECK(sealed.stage == world::LimitedStage::gauntlet);
	}

	SUBCASE("1-2 and 2-1 loss-path progression tracks best_limited_wins without trophy/booster")
	{
		world::CampaignSave save = world::make_default_save(pack);

		// Run 1: 1-2 (W, L, L)
		world::LimitedRunState r1 = world::start_sealed_run(pack, 101ULL);
		REQUIRE(world::confirm_limited_deck(r1, pack, world::auto_build_limited_deck(r1, pack)));
		const auto a1 = world::apply_limited_round_result(save, pack, r1, 1);
		CHECK(a1.currency_earned > 0);
		CHECK_FALSE(a1.run_finished);
		const auto a2 = world::apply_limited_round_result(save, pack, r1, -1);
		CHECK(a2.currency_earned == 0);
		CHECK_FALSE(a2.run_finished);
		const auto a3 = world::apply_limited_round_result(save, pack, r1, -1);
		CHECK(a3.run_finished);
		CHECK_FALSE(a3.run_won_now);
		CHECK_FALSE(a3.bonus_booster_id.has_value());
		CHECK(save.limited_runs_completed == 1);
		CHECK(save.limited_trophies == 0);
		CHECK(save.best_limited_wins == 1);
		CHECK(save.pending_bonus_boosters.empty());

		// Post-finish call is a no-op.
		const int prev_wins = save.wins;
		const auto post = world::apply_limited_round_result(save, pack, r1, 1);
		CHECK_FALSE(post.run_finished);
		CHECK(post.currency_earned == 0);
		CHECK(save.wins == prev_wins);

		// Run 2: 2-1 (W, W, L)
		world::LimitedRunState r2 = world::start_sealed_run(pack, 202ULL);
		REQUIRE(world::confirm_limited_deck(r2, pack, world::auto_build_limited_deck(r2, pack)));
		(void)world::apply_limited_round_result(save, pack, r2, 1);
		(void)world::apply_limited_round_result(save, pack, r2, 1);
		const auto b3 = world::apply_limited_round_result(save, pack, r2, -1);
		CHECK(b3.run_finished);
		CHECK_FALSE(b3.run_won_now);
		CHECK_FALSE(b3.bonus_booster_id.has_value());
		CHECK(save.limited_runs_completed == 2);
		CHECK(save.limited_trophies == 0);
		CHECK(save.best_limited_wins == 2);
		CHECK(save.pending_bonus_boosters.empty());

		// Run 3: 0-3 does not lower best_limited_wins.
		world::LimitedRunState r3 = world::start_sealed_run(pack, 303ULL);
		REQUIRE(world::confirm_limited_deck(r3, pack, world::auto_build_limited_deck(r3, pack)));
		(void)world::apply_limited_round_result(save, pack, r3, -1);
		(void)world::apply_limited_round_result(save, pack, r3, -1);
		const auto c3 = world::apply_limited_round_result(save, pack, r3, -1);
		CHECK(c3.run_finished);
		CHECK(save.limited_runs_completed == 3);
		CHECK(save.best_limited_wins == 2);
	}

	SUBCASE("tiny-pool duplicate fallback never emits tokens or basic lands")
	{
		world::PackData tiny = make_valid_pack();
		rules::CardDef tok;
		tok.id = "tiny_tok";
		tok.name = "Token";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		tiny.cards.push_back(tok);

		rules::CardDef second;
		second.id = "imp_2";
		second.name = "Imp 2";
		second.cost = rules::parse_mana_cost("R");
		second.type = rules::CardType::creature;
		second.rarity = rules::CardRarity::uncommon;
		second.power = 1;
		second.toughness = 1;
		tiny.cards.push_back(second);

		const std::vector<std::string> packed = world::generate_limited_pack(tiny, 77ULL, 10);
		REQUIRE(packed.size() == 10);
		std::set<std::string> unique_ids(packed.begin(), packed.end());
		CHECK(unique_ids.size() <= 2); // duplicates forced across tiny pool
		for (const std::string& cid : packed)
		{
			CHECK(cid != "land_r");
			CHECK(cid != "tiny_tok");
		}
		CHECK(world::generate_limited_pack(tiny, 77ULL, 0).empty());
	}
}

TEST_CASE("P1 Booster zero-mutation failures, mid-pack rollover, cost.colored filtering, "
		  "synthesize branches")
{
	SUBCASE(
		"nullopt zero-mutation failure on unknown ID, slot.count < 1, empty pool, locked, broke")
	{
		world::PackData pack = make_progression_pack();
		world::BoosterDef zero_slot;
		zero_slot.id = "zero_slot";
		zero_slot.name = "Zero";
		zero_slot.price = 10;
		zero_slot.slots = {{rules::CardRarity::common, 0, {}}};
		pack.boosters.push_back(zero_slot);

		world::BoosterDef empty_pool;
		empty_pool.id = "empty_pool";
		empty_pool.name = "Empty";
		empty_pool.price = 10;
		empty_pool.slots = {{rules::CardRarity::rare, 1, {rules::ManaColor::green}}};
		pack.boosters.push_back(empty_pool);

		world::CampaignSave save = world::make_default_save(pack);
		save.currency = 50;
		save.crafting_shards = 12;
		save.pity_rare = 2;
		save.pity_uncommon = 1;
		const auto snapshot_coll = save.collection;

		CHECK_FALSE(world::open_booster(save, pack, "no_such_booster", 1ULL, false).has_value());
		CHECK_FALSE(world::open_booster(save, pack, "zero_slot", 1ULL, true).has_value());
		CHECK_FALSE(world::open_booster(save, pack, "empty_pool", 1ULL, true).has_value());
		CHECK_FALSE(
			world::open_booster(save, pack, "tide_pack", 1ULL, true).has_value()); // badge locked
		CHECK_FALSE(world::open_booster(save, pack, "ember_pack", 1ULL, true)
						.has_value()); // insufficient funds
		CHECK_FALSE(world::open_boosters_bulk(save, pack, "zero_slot", 2, 1ULL, true).has_value());
		CHECK_FALSE(world::open_boosters_bulk(save, pack, "empty_pool", 2, 1ULL, true).has_value());

		CHECK(save.currency == 50);
		CHECK(save.crafting_shards == 12);
		CHECK(save.pity_rare == 2);
		CHECK(save.pity_uncommon == 1);
		CHECK(save.collection == snapshot_coll);
	}

	SUBCASE("mid-pack max_copies_per_card rollover converts excess pulls to currency and shards")
	{
		world::PackData pack = make_progression_pack();
		pack.max_copies_per_card = 2;
		pack.duplicate_refund = {10, 25, 50};
		pack.crafting_shards.refund_common = 7;

		world::BoosterDef single_red;
		single_red.id = "red_only";
		single_red.name = "Red Only";
		single_red.price = 60;
		single_red.slots = {{rules::CardRarity::common, 3, {rules::ManaColor::red}}};
		pack.boosters.push_back(single_red);

		world::CampaignSave save = world::make_default_save(pack);
		save.currency = 100;
		save.crafting_shards = 0;
		save.collection["r_c"] = 1; // 1 copy owned; pull 1 hits cap (2), pulls 2 & 3 refund!

		const auto res = world::open_booster(save, pack, "red_only", 42ULL, true);
		REQUIRE(res.has_value());
		REQUIRE(res->pulls.size() == 3);
		CHECK_FALSE(res->pulls[0].converted_to_currency);
		CHECK(res->pulls[0].refund_currency == 0);
		CHECK(res->pulls[0].refund_shards == 0);
		CHECK(res->pulls[1].converted_to_currency);
		CHECK(res->pulls[1].refund_currency == 10);
		CHECK(res->pulls[1].refund_shards == 7);
		CHECK(res->pulls[2].converted_to_currency);
		CHECK(res->pulls[2].refund_currency == 10);
		CHECK(res->pulls[2].refund_shards == 7);
		CHECK(res->total_refund == 20);
		CHECK(res->total_refund_shards == 14);
		CHECK(save.collection.at("r_c") == 2);
		CHECK(save.currency == 60); // 100 - 60 + 20
		CHECK(save.crafting_shards == 14);
	}

	SUBCASE("card_matches_booster_slot checks cost.colored rather than card.color")
	{
		rules::CardDef colorless_tinted;
		colorless_tinted.id = "tinted_artifact";
		colorless_tinted.name = "Tinted Construct";
		colorless_tinted.cost = rules::parse_mana_cost("2");
		colorless_tinted.color = rules::ManaColor::red; // indicator/theme color only
		colorless_tinted.type = rules::CardType::artifact;
		colorless_tinted.rarity = rules::CardRarity::common;

		rules::CardDef red_cost_blue_tag;
		red_cost_blue_tag.id = "rc_bt";
		red_cost_blue_tag.name = "Steam Sprite";
		red_cost_blue_tag.cost = rules::parse_mana_cost("1R");
		red_cost_blue_tag.color = rules::ManaColor::blue;
		red_cost_blue_tag.type = rules::CardType::creature;
		red_cost_blue_tag.rarity = rules::CardRarity::common;

		const world::BoosterSlot red_strict{
			rules::CardRarity::common, 1, {rules::ManaColor::red}, false, false};
		const world::BoosterSlot red_colorless{
			rules::CardRarity::common, 1, {rules::ManaColor::red}, true, false};
		CHECK_FALSE(world::card_matches_booster_slot(colorless_tinted, red_strict));
		CHECK(world::card_matches_booster_slot(colorless_tinted, red_colorless));
		CHECK(world::card_matches_booster_slot(red_cost_blue_tag, red_strict));
	}

	SUBCASE("synthesize_default_boosters land-only and partial-rarity branches")
	{
		// Land-only (plus token) creates no booster.
		world::PackData land_only = make_valid_pack();
		land_only.boosters.clear();
		land_only.cards.resize(1); // only land_r
		rules::CardDef tok;
		tok.id = "t";
		tok.name = "Tok";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		land_only.cards.push_back(tok);
		world::synthesize_default_boosters(land_only);
		CHECK(land_only.boosters.empty());

		// Common-only creates 1 slot of 5 commons.
		world::PackData common_only = make_valid_pack();
		common_only.boosters.clear();
		world::synthesize_default_boosters(common_only);
		REQUIRE(common_only.boosters.size() == 1);
		REQUIRE(common_only.boosters[0].slots.size() == 1);
		CHECK(common_only.boosters[0].slots[0].rarity == rules::CardRarity::common);
		CHECK(common_only.boosters[0].slots[0].count == 5);

		// Common + uncommon (no rare) creates 2 slots (3 commons + 1 uncommon).
		world::PackData partial = common_only;
		partial.boosters.clear();
		rules::CardDef unc;
		unc.id = "u1";
		unc.name = "Unc";
		unc.cost = rules::parse_mana_cost("R");
		unc.type = rules::CardType::creature;
		unc.rarity = rules::CardRarity::uncommon;
		unc.power = 2;
		unc.toughness = 2;
		partial.cards.push_back(unc);
		world::synthesize_default_boosters(partial);
		REQUIRE(partial.boosters.size() == 1);
		REQUIRE(partial.boosters[0].slots.size() == 2);
		CHECK(partial.boosters[0].slots[0].rarity == rules::CardRarity::common);
		CHECK(partial.boosters[0].slots[0].count == 3);
		CHECK(partial.boosters[0].slots[1].rarity == rules::CardRarity::uncommon);
		CHECK(partial.boosters[0].slots[1].count == 1);
	}
}

TEST_CASE("Wave 2 MC2 deck codes, 15-card sideboards, joint clamping, and 12 deck slots")
{
	const world::PackData pack = make_wave2_pack();
	world::CampaignSave save = world::make_new_game_save(pack, "starter_w");
	save.collection["w_0"] = 4;
	REQUIRE(save.custom_decks.size() == world::max_custom_deck_slots);
	CHECK(save.custom_decks.size() == 12);

	world::CustomDeck custom;
	custom.name = "Boros Side";
	custom.entries = {
		{"plains", 8},
		{"w_0", 2},
		{"w_1", 2},
	};
	custom.sideboard = {
		{"w_0", 2},
		{"w_2", 2},
	};
	const auto valid_res = world::validate_custom_deck(custom, save, pack);
	CHECK(valid_res.valid);
	CHECK(valid_res.total_cards == 12);
	CHECK(valid_res.sideboard_cards == 4);
	CHECK(world::compute_deck_stats(custom, pack).sideboard_cards == 4);

	// Joint copy cap (main 3 + sb 2 = 5 > max_copies 4) rejected.
	world::CustomDeck over_joint = custom;
	over_joint.entries = {{"plains", 7}, {"w_0", 3}, {"w_1", 2}};
	over_joint.sideboard = {{"w_0", 2}};
	CHECK_FALSE(world::validate_custom_deck(over_joint, save, pack).valid);

	// Sideboard > 15 rejected; sanitize_save trims sideboard to 15.
	world::CustomDeck over_sb = custom;
	over_sb.sideboard = {{"plains", 16}};
	CHECK_FALSE(world::validate_custom_deck(over_sb, save, pack).valid);
	save.custom_decks[11] = over_sb;
	world::sanitize_save(save, pack);
	CHECK(save.custom_decks[11].sideboard.size() == 1);
	CHECK(save.custom_decks[11].sideboard[0].count == static_cast<int>(world::max_sideboard_cards));

	// MC2 round-trip via encode_deck_code(pack, custom) and metadata sanitization.
	custom.name = "Deck\n\tWith\x7F"
				  "CtrlName_ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
	const std::string mc2 = world::encode_deck_code(pack, custom);
	CHECK(mc2.rfind("MC2:wave2_test:", 0) == 0);
	const auto dec = world::decode_deck_code(mc2, pack);
	REQUIRE(dec.ok);
	CHECK(dec.version == 2);
	CHECK(dec.entries.size() == 3);
	CHECK(dec.sideboard.size() == 2);
	CHECK(dec.metadata.name.size() == world::max_deck_code_name_bytes);
	CHECK(dec.metadata.name.find('\n') == std::string::npos);

	// Joint maindeck+sideboard ownership clamping in import_deck_code_clamped.
	save.collection["w_0"] = 3; // own 3 total; main wants 2, sb wants 2 -> sb clamped to 1
	save.collection.erase("w_2");
	const auto imp = world::import_deck_code_clamped(mc2, save, pack);
	REQUIRE(imp.ok);
	CHECK(imp.total_imported == 12);
	CHECK(imp.sideboard_imported == 1);
	CHECK(imp.clamped_copies == 3); // w_0 sb (2->1) + w_2 sb (2->0)
	CHECK(imp.missing_cards == 1);	// w_2

	// MC1 backward compatibility still reports version == 1 and empty sideboard.
	const std::string mc1 = world::encode_deck_code(pack, custom.entries);
	const auto dec1 = world::decode_deck_code(mc1, pack);
	REQUIRE(dec1.ok);
	CHECK(dec1.version == 1);
	CHECK(dec1.sideboard.empty());

	// Adversarial MC2 payload checks.
	auto sign_mc2 = [&](const std::vector<std::uint8_t>& bytes)
	{ return sign_mc1("MC2", pack.id, test_base64url_encode(bytes)); };
	CHECK_FALSE(world::decode_deck_code(sign_mc2({}), pack).ok);		// truncated main count
	CHECK_FALSE(world::decode_deck_code(sign_mc2({0, 16}), pack).ok);	// sb count > 15
	CHECK_FALSE(world::decode_deck_code(sign_mc2({0, 0}), pack).ok);	// truncated flags
	CHECK_FALSE(world::decode_deck_code(sign_mc2({0, 0, 2}), pack).ok); // unknown flag bit
	CHECK_FALSE(world::decode_deck_code(sign_mc2({0, 0, 1, 2, 'A'}), pack).ok); // truncated name
	CHECK_FALSE(
		world::decode_deck_code(sign_mc2({0, 0, 1, 1, 0x0A}), pack).ok);	// ctrl char in name
	CHECK_FALSE(world::decode_deck_code(sign_mc2({0, 0, 0, 99}), pack).ok); // trailing byte
}

TEST_CASE(
	"Wave 2C ModifierFlags bitmask, conflicts, peasant/tribal legality, and error aggregation")
{
	const auto& flags = world::all_modifier_flags();
	REQUIRE(flags.size() == 8);
	for (const auto& info : flags)
	{
		REQUIRE(info.flag.has_value());
		CHECK(world::modifier_flag_info(*info.flag).id == info.id);
		CHECK_FALSE(info.short_tag.empty());
	}

	// Conflict mask symmetry: pauper <-> peasant only.
	CHECK(world::modifier_conflicts_mask(rules::ModifierFlag::pauper) ==
		  rules::ModifierFlags::mask(rules::ModifierFlag::peasant));
	CHECK(world::modifier_conflicts_mask(rules::ModifierFlag::peasant) ==
		  rules::ModifierFlags::mask(rules::ModifierFlag::pauper));
	CHECK(world::modifier_conflicts_mask(rules::ModifierFlag::tribal) == 0u);

	rules::ModifierFlags both;
	both.add(rules::ModifierFlag::pauper);
	both.add(rules::ModifierFlag::peasant);
	std::string reason;
	CHECK(world::modifiers_conflict(both, &reason));
	CHECK_FALSE(reason.empty());

	// toggle_modifier_flag clears conflicting flag and keeps unrelated flags.
	rules::ModifierFlags active;
	active = world::toggle_modifier_flag(active, rules::ModifierFlag::singleton);
	active = world::toggle_modifier_flag(active, rules::ModifierFlag::pauper);
	CHECK(active.has(rules::ModifierFlag::singleton));
	CHECK(active.has(rules::ModifierFlag::pauper));
	active = world::toggle_modifier_flag(active, rules::ModifierFlag::peasant);
	CHECK(active.has(rules::ModifierFlag::singleton));
	CHECK(active.has(rules::ModifierFlag::peasant));
	CHECK_FALSE(active.has(rules::ModifierFlag::pauper));
	active = world::toggle_modifier_flag(active, rules::ModifierFlag::peasant);
	CHECK_FALSE(active.has(rules::ModifierFlag::peasant));

	CHECK(world::format_modifiers_label(rules::ModifierFlags{}) == "Standard");
	CHECK(world::format_modifiers_short(rules::ModifierFlags{}) == "STD");
	CHECK(world::format_modifiers_label(active).find("Singleton") != std::string::npos);
	CHECK(world::format_modifiers_short(active).find("1X") != std::string::npos);

	const world::PackData pack = make_v4_test_pack();

	// Conflicting flags rejected directly by validate_deck_for_modifiers.
	const auto conflict_res =
		world::validate_deck_for_modifiers({{"plains", 10}, {"w_c", 4}}, pack, both);
	CHECK_FALSE(conflict_res.legal);
	CHECK_FALSE(conflict_res.errors.empty());

	// Peasant: <= 5 non-land uncommons and 0 rares (of any type, including rare dual lands).
	rules::ModifierFlags peasant;
	peasant.add(rules::ModifierFlag::peasant);
	CHECK(world::validate_deck_for_modifiers({{"plains", 10}, {"u_u", 3}, {"u_u2", 2}, {"w_c", 4}},
											 pack, peasant)
			  .legal);
	const auto peasant_6u = world::validate_deck_for_modifiers(
		{{"plains", 10}, {"u_u", 3}, {"u_u2", 3}, {"w_c", 4}}, pack, peasant);
	CHECK_FALSE(peasant_6u.legal);
	CHECK(peasant_6u.offending_count == 1); // 6 - peasant_max_uncommons (5) excess copies
	const auto peasant_rare = world::validate_deck_for_modifiers(
		{{"plains", 10}, {"dual_wr", 1}, {"w_c", 4}}, pack, peasant);
	CHECK_FALSE(peasant_rare.legal);
	CHECK(peasant_rare.offending_count == 1);

	// Tribal: >= 12 non-lands sharing 1 subtype (case-insensitive) OR >= 50% creatures sharing 1
	// subtype.
	rules::ModifierFlags tribal;
	tribal.add(rules::ModifierFlag::tribal);
	CHECK(world::validate_deck_for_modifiers(
			  {
				  {"plains", 10},
				  {"knight_a", 4},
				  {"knight_b", 4},
				  {"knight_c", 4},
				  {"heal_inst", 4},
				  {"burn_inst", 4},
			  },
			  pack, tribal)
			  .legal);
	CHECK(world::validate_deck_for_modifiers(
			  {{"plains", 10}, {"knight_a", 2}, {"w_c", 1}, {"r_c", 1}}, pack, tribal)
			  .legal); // 2/4 creatures = 50%
	const auto tribal_bad = world::validate_deck_for_modifiers(
		{{"plains", 10}, {"knight_a", 1}, {"w_c", 2}, {"r_c", 2}}, pack, tribal);
	CHECK_FALSE(tribal_bad.legal);
	CHECK(tribal_bad.errors.size() == 1);

	// Aggregated errors across multiple flags (singleton + pauper).
	rules::ModifierFlags multi;
	multi.add(rules::ModifierFlag::singleton);
	multi.add(rules::ModifierFlag::pauper);
	const auto agg = world::validate_deck_for_modifiers({{"plains", 10}, {"wr_r", 2}}, pack, multi);
	CHECK_FALSE(agg.legal);
	CHECK(agg.errors.size() == 2);
	CHECK(agg.offending_count == 2); // 1 pauper + 1 singleton distinct offending card
	CHECK(agg.error.find(agg.errors[0]) != std::string::npos);
	CHECK(agg.error.find(agg.errors[1]) != std::string::npos);
}

TEST_CASE("Wave 2C 8-entrant Knockout, Scouting, 4-Round Swiss OMW%, and UTC Challenge Cups")
{
	CHECK(world::to_string(world::TournamentFormat::knockout_8) == "knockout_8");
	CHECK(world::to_string(world::TournamentFormat::swiss_4) == "swiss_4");
	CHECK(world::to_string(world::TournamentFormat::daily_cup) == "daily_cup");
	CHECK(world::to_string(world::TournamentFormat::weekly_cup) == "weekly_cup");
	CHECK(world::parse_tournament_format("swiss_4") == world::TournamentFormat::swiss_4);
	CHECK_THROWS_AS(world::parse_tournament_format("round_robin"), std::invalid_argument);

	// UTC seed helpers are deterministic within a day/week and advance across boundaries.
	const std::int64_t day_0_start =
		19670LL * 86400LL; // day index divisible by 7 (start of UTC week)
	CHECK(world::compute_utc_day_seed(day_0_start) ==
		  world::compute_utc_day_seed(day_0_start + 86399LL));
	CHECK(world::compute_utc_day_seed(day_0_start) !=
		  world::compute_utc_day_seed(day_0_start + 86400LL));
	CHECK(world::compute_utc_week_seed(day_0_start) ==
		  world::compute_utc_week_seed(day_0_start + 86400LL));
	CHECK(world::compute_utc_week_seed(day_0_start) !=
		  world::compute_utc_week_seed(day_0_start + 7LL * 86400LL));
	CHECK(world::compute_utc_day_seed(-100LL) == world::compute_utc_day_seed(0LL));

	const world::PackData pack = make_v4_test_pack();

	// 8-entrant Knockout QF -> SF -> F + deterministic AI simulation + Scouting report.
	rules::ModifierFlags ko_mods;
	ko_mods.add(rules::ModifierFlag::fast_start);
	world::TournamentBracket ko_a = world::generate_knockout_cup(pack, 202701ULL, ko_mods);
	world::TournamentBracket ko_b = world::generate_knockout_cup(pack, 202701ULL, ko_mods);
	REQUIRE(ko_a.entrants.size() == world::tournament_entrant_count);
	REQUIRE(ko_a.bracket_matches.size() == 7);
	CHECK(ko_a.format == world::TournamentFormat::knockout_8);
	CHECK(ko_a.total_rounds == 3);
	CHECK(ko_a.entrants[0].is_player);
	REQUIRE(ko_a.entrants.size() == ko_b.entrants.size());
	for (std::size_t i = 0; i < ko_a.entrants.size(); ++i)
	{
		CHECK(ko_a.entrants[i].npc_id == ko_b.entrants[i].npc_id);
	}

	const world::TournamentEntrant* opp_ent = world::find_tournament_entrant(ko_a, 1);
	REQUIRE(opp_ent != nullptr);
	CHECK(world::find_tournament_entrant(ko_a, 99) == nullptr);
	const world::EntrantScoutReport scout = world::scout_tournament_entrant(pack, *opp_ent);
	CHECK(scout.ai_tier == opp_ent->ai_tier);
	CHECK(scout.stats.total_cards > 0);
	CHECK(scout.signature_card_ids.size() <= 3);

	world::CampaignSave save = world::make_default_save(pack);
	save.pending_bonus_boosters.clear();
	for (int r = 0; r < 3; ++r)
	{
		const auto sum = world::apply_tournament_round_result(save, pack, ko_a, 1);
		CHECK(sum.currency_earned > 0);
		if (r == 2)
		{
			CHECK(sum.tournament_won_now);
			CHECK(sum.bonus_booster_id.has_value());
		}
	}
	CHECK(ko_a.finished);
	CHECK(ko_a.won);
	CHECK(save.tournaments_won == 1);
	CHECK(save.modifier_cups_won == 1);
	for (const auto& node : ko_a.bracket_matches)
	{
		CHECK(node.completed);
		CHECK(node.winner_seat >= 0);
	}

	// Early knockout loss finishes remaining AI matches to crown a champion.
	world::TournamentBracket ko_loss = world::generate_knockout_cup(pack, 202702ULL);
	world::CampaignSave loss_save = world::make_default_save(pack);
	(void)world::apply_tournament_round_result(loss_save, pack, ko_loss, -1);
	CHECK(ko_loss.finished);
	CHECK_FALSE(ko_loss.won);
	for (const auto& node : ko_loss.bracket_matches)
	{
		CHECK(node.completed);
		CHECK(node.winner_seat >= 0);
	}

	// Knockout draw replays the current match cleanly without eliminating.
	world::TournamentBracket ko_draw = world::generate_knockout_cup(pack, 202703ULL);
	world::CampaignSave draw_save = world::make_default_save(pack);
	const auto draw_sum = world::apply_tournament_round_result(draw_save, pack, ko_draw, 0);
	CHECK(draw_sum.currency_earned == 0);
	CHECK_FALSE(draw_sum.tournament_won_now);
	CHECK(draw_save.draws == 1);
	CHECK(draw_save.losses == 0);
	CHECK_FALSE(ko_draw.finished);
	CHECK(ko_draw.current_round == 0);
	CHECK_FALSE(ko_draw.bracket_matches[0].completed);

	// 4-round Swiss League: W=3/D=1/L=0, exact OMW%, rematch-free pairings for all 8 seats.
	rules::ModifierFlags sw_mods;
	sw_mods.add(rules::ModifierFlag::turbo_mana);
	world::TournamentBracket sw = world::generate_swiss_league(pack, 9911ULL, sw_mods);
	REQUIRE(sw.entrants.size() == 8);
	CHECK(sw.format == world::TournamentFormat::swiss_4);
	CHECK(sw.total_rounds == 4);
	world::CampaignSave sw_save = world::make_default_save(pack);
	for (int r = 0; r < 4; ++r)
	{
		const int out = (r == 1) ? 0 : 1; // 3 wins, 1 draw => 10 pts
		(void)world::apply_tournament_round_result(sw_save, pack, sw, out);
	}
	CHECK(sw.finished);
	CHECK(sw.entrants[0].match_wins == 3);
	CHECK(sw.entrants[0].match_draws == 1);
	CHECK(sw.entrants[0].match_losses == 0);
	CHECK(sw.entrants[0].match_points == 10);
	for (const auto& ent : sw.entrants)
	{
		CHECK(ent.match_wins + ent.match_draws + ent.match_losses == 4);
		CHECK(ent.opponent_seats.size() == 4);
		std::set<int> unique_opps(ent.opponent_seats.begin(), ent.opponent_seats.end());
		CHECK(unique_opps.size() == 4);
		CHECK(unique_opps.count(ent.seat) == 0);
		double omw_sum = 0.0;
		for (const int opp_seat : ent.opponent_seats)
		{
			const auto& opp = sw.entrants[static_cast<std::size_t>(opp_seat)];
			const int played = opp.match_wins + opp.match_draws + opp.match_losses;
			const double pct = (played > 0) ? static_cast<double>(opp.match_points) /
												  static_cast<double>(3 * played)
											: 0.0;
			omw_sum += std::max(0.33, pct);
		}
		const double expected_omw = omw_sum / static_cast<double>(ent.opponent_seats.size());
		CHECK(ent.omw_pct == doctest::Approx(expected_omw));
		CHECK(ent.omw_pct >= 0.33);
		CHECK(ent.omw_pct <= 1.0);
	}

	const auto standings = world::compute_tournament_standings(sw);
	REQUIRE(standings.size() == 8);
	for (std::size_t i = 0; i < standings.size(); ++i)
	{
		CHECK(standings[i].rank == static_cast<int>(i) + 1);
		if (i > 0)
		{
			const auto& prev = standings[i - 1];
			const auto& cur = standings[i];
			const bool ordered =
				(prev.match_points > cur.match_points) ||
				(prev.match_points == cur.match_points && prev.omw_pct >= cur.omw_pct);
			CHECK(ordered);
		}
	}
	const bool sw_player_first = standings.front().is_player;
	CHECK(sw.won == sw_player_first);
	CHECK(sw_save.swiss_leagues_won == (sw_player_first ? 1 : 0));
	CHECK(sw_save.modifier_cups_won == (sw_player_first ? 1 : 0));

	// Unconditional 4-0 Swiss victory (12 pts strictly beats any 3-1 field max of 9 pts).
	world::TournamentBracket sw_win = world::generate_swiss_league(pack, 9912ULL, sw_mods);
	world::CampaignSave sw_win_save = world::make_default_save(pack);
	sw_win_save.currency = 0;
	constexpr std::array<int, 4> expected_swiss_rewards = {50, 70, 90, 120};
	for (int r = 0; r < 4; ++r)
	{
		const auto sum = world::apply_tournament_round_result(sw_win_save, pack, sw_win, 1);
		if (r < 3)
		{
			CHECK(sum.currency_earned == expected_swiss_rewards[static_cast<std::size_t>(r)]);
		}
		else
		{
			CHECK(sum.tournament_won_now);
			CHECK(sum.currency_earned == expected_swiss_rewards[3] + 150);
			CHECK(sum.bonus_booster_id.has_value());
		}
	}
	const auto sw_win_standings = world::compute_tournament_standings(sw_win);
	REQUIRE(sw_win_standings.size() == 8);
	CHECK(sw_win.finished);
	CHECK(sw_win.entrants[0].match_wins == 4);
	CHECK(sw_win.entrants[0].match_points == 12);
	CHECK(sw_win_standings.front().is_player);
	CHECK(sw_win.won);
	CHECK(sw_win_save.swiss_leagues_won == 1);
	CHECK(sw_win_save.tournaments_won == 1);
	CHECK(sw_win_save.modifier_cups_won == 1);
	CHECK(sw_win_save.currency == 50 + 70 + 90 + 120 + 150);

	// Unconditional non-first-place Swiss finish (0-4 => 0 pts).
	world::TournamentBracket sw_lose = world::generate_swiss_league(pack, 9913ULL, sw_mods);
	world::CampaignSave sw_lose_save = world::make_default_save(pack);
	for (int r = 0; r < 4; ++r)
	{
		(void)world::apply_tournament_round_result(sw_lose_save, pack, sw_lose, -1);
	}
	const auto sw_lose_standings = world::compute_tournament_standings(sw_lose);
	REQUIRE(sw_lose_standings.size() == 8);
	CHECK(sw_lose.finished);
	CHECK(sw_lose.entrants[0].match_losses == 4);
	CHECK(sw_lose.entrants[0].match_points == 0);
	CHECK_FALSE(sw_lose_standings.front().is_player);
	CHECK_FALSE(sw_lose.won);
	CHECK(sw_lose_save.swiss_leagues_won == 0);
	CHECK(sw_lose_save.tournaments_won == 0);
	CHECK(sw_lose_save.modifier_cups_won == 0);

	// Verify OMW% tiebreaker ordering directly.
	world::TournamentBracket tb;
	tb.entrants.resize(3);
	tb.entrants[0].seat = 0;
	tb.entrants[0].name = "LowOMW";
	tb.entrants[0].match_points = 6;
	tb.entrants[0].omw_pct = 0.40;
	tb.entrants[1].seat = 1;
	tb.entrants[1].name = "HighOMW";
	tb.entrants[1].match_points = 6;
	tb.entrants[1].omw_pct = 0.75;
	tb.entrants[2].seat = 2;
	tb.entrants[2].name = "Third";
	tb.entrants[2].match_points = 3;
	tb.entrants[2].omw_pct = 0.90;
	const auto tb_standings = world::compute_tournament_standings(tb);
	REQUIRE(tb_standings.size() == 3);
	CHECK(tb_standings[0].seat == 1);
	CHECK(tb_standings[1].seat == 0);
	CHECK(tb_standings[2].seat == 2);

	// Daily & Weekly UTC Challenge Cups.
	const std::uint64_t day_seed = world::compute_utc_day_seed(day_0_start);
	const std::uint64_t week_seed = world::compute_utc_week_seed(day_0_start);
	world::TournamentBracket daily = world::generate_daily_cup(pack, day_seed);
	world::TournamentBracket weekly = world::generate_weekly_cup(pack, week_seed);
	CHECK(daily.format == world::TournamentFormat::daily_cup);
	CHECK(daily.challenge_seed == day_seed);
	CHECK(daily.locked_modifiers.count() == 1);
	CHECK(world::find_deck(pack, daily.loaner_deck_id) != nullptr);
	CHECK(weekly.format == world::TournamentFormat::weekly_cup);
	CHECK(weekly.challenge_seed == week_seed);
	CHECK(weekly.locked_modifiers.count() >= 1);
	CHECK_FALSE(world::modifiers_conflict(weekly.locked_modifiers));
	CHECK(world::find_deck(pack, weekly.loaner_deck_id) != nullptr);

	world::CampaignSave cup_save = world::make_default_save(pack);
	cup_save.currency = 0;
	world::DuelTelemetry dt;
	dt.final_player_life = 14;
	constexpr std::array<int, 3> expected_daily_rewards = {75, 110, 180};
	constexpr std::array<int, 3> expected_weekly_rewards = {100, 150, 250};
	for (int r = 0; r < 3; ++r)
	{
		const auto daily_sum = world::apply_tournament_round_result(cup_save, pack, daily, 1, dt);
		const auto weekly_sum = world::apply_tournament_round_result(cup_save, pack, weekly, 1, dt);
		CHECK(daily_sum.currency_earned == expected_daily_rewards[static_cast<std::size_t>(r)]);
		CHECK(weekly_sum.currency_earned == expected_weekly_rewards[static_cast<std::size_t>(r)]);
		if (r == 2)
		{
			CHECK(daily_sum.tournament_won_now);
			CHECK(daily_sum.bonus_booster_id.has_value());
			CHECK(weekly_sum.tournament_won_now);
			CHECK(weekly_sum.bonus_booster_id.has_value());
		}
	}
	CHECK(cup_save.currency == 75 + 110 + 180 + 100 + 150 + 250);
	CHECK(cup_save.completed_daily_seed == day_seed);
	CHECK(cup_save.completed_weekly_seed == week_seed);
	// 3*250 (wins) + 500 (champ) + 1*100 (modifier) + 14*5 (life) = 1420.
	CHECK(daily.challenge_score == 1420);
	CHECK(weekly.challenge_score == 1320 + weekly.locked_modifiers.count() * 100);
	CHECK(cup_save.daily_cup_best_score == 1420);

	// Replaying a cleared Daily Cup with lower life awards 0 coins and preserves best score.
	world::TournamentBracket daily_replay = world::generate_daily_cup(pack, day_seed);
	world::DuelTelemetry low_life_dt;
	low_life_dt.final_player_life = 2;
	const int prev_cup_coins = cup_save.currency;
	for (int r = 0; r < 3; ++r)
	{
		const auto rep_sum =
			world::apply_tournament_round_result(cup_save, pack, daily_replay, 1, low_life_dt);
		CHECK(rep_sum.currency_earned == 0);
		CHECK_FALSE(rep_sum.tournament_won_now);
	}
	// 3*250 + 500 + 1*100 + 2*5 = 1360 < 1420.
	CHECK(daily_replay.challenge_score == 1360);
	CHECK(cup_save.currency == prev_cup_coins);
	CHECK(cup_save.daily_cup_best_score == 1420);

	// Daily Cup loss after 1 win scores 250 + 100 = 350 and does not mark seed complete.
	world::CampaignSave loss_cup_save = world::make_default_save(pack);
	world::TournamentBracket daily_loss = world::generate_daily_cup(pack, day_seed);
	CHECK(
		world::apply_tournament_round_result(loss_cup_save, pack, daily_loss, 1).currency_earned ==
		75);
	CHECK(
		world::apply_tournament_round_result(loss_cup_save, pack, daily_loss, -1).currency_earned ==
		0);
	CHECK(daily_loss.finished);
	CHECK_FALSE(daily_loss.won);
	CHECK(loss_cup_save.losses == 1);
	CHECK(loss_cup_save.completed_daily_seed == 0);
	CHECK(daily_loss.challenge_score == 350);
	CHECK(loss_cup_save.daily_cup_best_score == 350);

	// Immediate round-0 Daily Cup loss scores 100 and does not overwrite best score of 350.
	world::TournamentBracket daily_r0_loss = world::generate_daily_cup(pack, day_seed);
	CHECK(world::apply_tournament_round_result(loss_cup_save, pack, daily_r0_loss, -1)
			  .currency_earned == 0);
	CHECK(daily_r0_loss.finished);
	CHECK_FALSE(daily_r0_loss.won);
	CHECK(daily_r0_loss.challenge_score == 100);
	CHECK(loss_cup_save.daily_cup_best_score == 350);
}

TEST_CASE("Wave 2C PuzzleDef v4.0 validation/conversion and 6-lesson Academy catalog")
{
	const world::PackData pack = make_v4_test_pack();

	// Valid v4.0 survive puzzle with exile, starting_stack, all new counters, modifiers, overrides.
	world::PuzzleDef p;
	p.id = "pz_v4_survive";
	p.title = "Survive Drill";
	p.difficulty = world::PuzzleDifficulty::hard;
	p.goal = rules::PuzzleGoal::survive;
	p.starting_active_player = 1;
	p.is_lesson = true;
	p.modifiers.add(rules::ModifierFlag::fast_start);
	p.overrides.sides[0].starting_life = 5;
	p.overrides.sides[0].starting_hand_size = 3;
	p.player.life = 5;
	p.player.exile = {"heal_inst"};
	p.player.hand = {"heal_inst"};
	world::PuzzlePermanentSetup perm;
	perm.card_id = "knight_a";
	perm.minus_one_counters = 1;
	perm.shield_counters = 2;
	perm.stun_counters = 1;
	perm.charge_counters = 3;
	perm.keyword_counters.add(rules::Keyword::flying);
	p.player.battlefield.push_back(perm);
	world::PuzzlePermanentSetup saga_perm;
	saga_perm.card_id = "tale_saga";
	saga_perm.saga_lore_counters = 1;
	p.player.battlefield.push_back(saga_perm);
	p.opponent.life = 10;
	world::PuzzleStackItemSetup si;
	si.card_id = "burn_inst";
	si.controller = 1;
	si.target = {rules::TargetKind::player, 0};
	si.from_flashback = true;
	p.starting_stack.push_back(si);

	CHECK_NOTHROW(world::validate_puzzle(p, pack.cards));
	const rules::PuzzleSpec spec = world::to_rules_puzzle_spec(p);
	CHECK(spec.goal == rules::PuzzleGoal::survive);
	CHECK(spec.active_player == 1);
	CHECK(spec.player.exile == std::vector<std::string>{"heal_inst"});
	REQUIRE(spec.player.battlefield.size() == 2);
	CHECK(spec.player.battlefield[0].minus_one_counters == 1);
	CHECK(spec.player.battlefield[0].shield_counters == 2);
	CHECK(spec.player.battlefield[0].stun_counters == 1);
	CHECK(spec.player.battlefield[0].charge_counters == 3);
	CHECK(spec.player.battlefield[0].keyword_counters.has(rules::Keyword::flying));
	CHECK(spec.player.battlefield[1].saga_lore_counters == 1);
	REQUIRE(spec.starting_stack.size() == 1);
	CHECK(spec.starting_stack[0].from_flashback);
	CHECK(spec.modifiers.has(rules::ModifierFlag::fast_start));
	CHECK(spec.overrides.sides[0].starting_life == 5);

	// Negative puzzle checks.
	auto bad_puzzle = [&](auto mutator)
	{
		world::PuzzleDef copy = p;
		mutator(copy);
		CHECK_THROWS_AS(world::validate_puzzle(copy, pack.cards), std::runtime_error);
	};
	bad_puzzle([](world::PuzzleDef& d) { d.player.exile = {"tok_guard"}; });
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[0].minus_one_counters = -1; });
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[0].shield_counters = -1; });
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[0].stun_counters = -1; });
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[0].charge_counters = -1; });
	bad_puzzle([](world::PuzzleDef& d)
			   { d.player.battlefield[0].saga_lore_counters = 1; }); // non-saga
	bad_puzzle([](world::PuzzleDef& d)
			   { d.player.battlefield[1].saga_lore_counters = 5; }); // > chapters
	bad_puzzle([](world::PuzzleDef& d) { d.starting_active_player = 2; });
	bad_puzzle(
		[](world::PuzzleDef& d)
		{
			d.modifiers.add(rules::ModifierFlag::pauper);
			d.modifiers.add(rules::ModifierFlag::peasant);
		});
	bad_puzzle([](world::PuzzleDef& d) { d.starting_stack[0].card_id = "plains"; });
	bad_puzzle([](world::PuzzleDef& d) { d.starting_stack[0].card_id = "tok_guard"; });
	bad_puzzle([](world::PuzzleDef& d) { d.starting_stack[0].controller = 2; });
	bad_puzzle([](world::PuzzleDef& d) { d.starting_stack[0].chosen_mode = 0; });
	bad_puzzle(
		[](world::PuzzleDef& d)
		{
			d.starting_stack[0].card_id = "heal_inst";
			d.starting_stack[0].from_flashback = true;
		});
	bad_puzzle([](world::PuzzleDef& d) { d.overrides.sides[0].starting_life = 0; });
	bad_puzzle([](world::PuzzleDef& d) { d.overrides.sides[0].starting_hand_size = 21; });

	// 6-lesson pack-agnostic Academy catalog and completion rewards.
	const auto& lessons = world::all_lessons();
	REQUIRE(lessons.size() == 6);
	CHECK(world::find_lesson("nonexistent_lesson") == nullptr);
	CHECK_FALSE(world::build_lesson_puzzle_spec("nonexistent_lesson", pack.cards).has_value());
	CHECK_FALSE(world::build_lesson_puzzle_spec(lessons[0].id, {}).has_value());

	world::CampaignSave save = world::make_default_save(pack);
	save.currency = 0;
	int expected_lesson_currency = 0;
	for (const world::LessonDef& lesson : lessons)
	{
		REQUIRE(world::find_lesson(lesson.id) != nullptr);
		CHECK_FALSE(lesson.coaching_steps.empty());
		const auto lspec = world::build_lesson_puzzle_spec(lesson.id, pack.cards);
		REQUIRE(lspec.has_value());
		CHECK(lspec->goal == lesson.goal);
		if (lesson.id == "lesson_basics_combat")
		{
			REQUIRE(lspec->player.battlefield.size() ==
					2); // attacker (r_c) + 1 land from add_lands_for_cost
			CHECK(lspec->player.battlefield[0].card_id == "r_c");
			CHECK(lspec->player.battlefield[1].card_id == "mountain");
			CHECK(lspec->player.hand.size() == 2);
		}
		else if (lesson.id == "lesson_stack_instants")
		{
			REQUIRE(lspec->starting_stack.size() == 1);
			CHECK(lspec->starting_stack[0].card_id == "burn_inst");
			CHECK(lspec->starting_stack[0].controller == 1);
			CHECK(lspec->starting_stack[0].target.kind == rules::TargetKind::player);
			CHECK(lspec->starting_stack[0].target.id == 0);
			CHECK(lspec->player.hand == std::vector<std::string>{"heal_inst"});
			CHECK(lspec->player.life == 3);
		}
		else if (lesson.id == "lesson_equipment_auras")
		{
			CHECK(std::any_of(lspec->player.battlefield.begin(), lspec->player.battlefield.end(),
							  [](const rules::PuzzlePermanentSpec& ps)
							  { return ps.card_id == "shield_eq"; }));
			CHECK(lspec->player.hand == std::vector<std::string>{"valor_aura"});
		}
		else if (lesson.id == "lesson_modal_cycling")
		{
			CHECK(lspec->player.hand == std::vector<std::string>{"choice_sp", "choice_sp"});
		}
		else if (lesson.id == "lesson_graveyard_flashback")
		{
			CHECK(lspec->player.graveyard == std::vector<std::string>{"burn_inst"});
		}
		else if (lesson.id == "lesson_sagas_triggers")
		{
			const auto saga_it = std::find_if(
				lspec->player.battlefield.begin(), lspec->player.battlefield.end(),
				[](const rules::PuzzlePermanentSpec& ps) { return ps.card_id == "tale_saga"; });
			REQUIRE(saga_it != lspec->player.battlefield.end());
			CHECK(saga_it->saga_lore_counters == 1);
			CHECK(lspec->player.hand == std::vector<std::string>{"tale_saga"});
		}
		const int reward = world::mark_lesson_completed(save, lesson.id);
		CHECK(reward == lesson.reward_currency);
		expected_lesson_currency += lesson.reward_currency;
		CHECK(world::is_lesson_completed(save, lesson.id));
		CHECK(world::mark_lesson_completed(save, lesson.id) == 0); // no double grant
	}
	CHECK(save.completed_lesson_ids.size() == 6);
	CHECK(expected_lesson_currency == 125);
	CHECK(save.currency == 125);
}

TEST_CASE("W6A out-of-order boosters select highest (required_badges, price) for rewards (F0768)")
{
	world::PackData pack = make_v4_test_pack();
	for (int i = 2; i <= 5; ++i)
	{
		world::ClubDef extra;
		extra.id = "extra_club_" + std::to_string(i);
		extra.name = "Extra Club " + std::to_string(i);
		extra.badge_name = "Crest " + std::to_string(i);
		extra.required_badges = 0;
		extra.npcs.push_back(
			make_npc("ex_m_" + std::to_string(i), "Member", "Duelist", "starter_w", "Hi!", 20));
		pack.clubs.push_back(extra);
	}

	auto make_booster = [](std::string id, int badges, int price) -> world::BoosterDef
	{
		world::BoosterDef b;
		b.id = std::move(id);
		b.name = b.id;
		b.required_badges = badges;
		b.price = price;
		b.slots = {{rules::CardRarity::common, 1, {}}};
		return b;
	};

	// Deliberately out of order with a lower-tier booster last.
	pack.boosters = {
		make_booster("citadel_b", 5, 200),	make_booster("bastion_b", 4, 180),
		make_booster("mid_cheap", 2, 120),	make_booster("mid_pricy", 2, 150),
		make_booster("ember_pack", 0, 100), make_booster("tide_pack", 2, 130),
	};
	CHECK_NOTHROW(world::validate_pack(pack));

	const auto make_save_with_badges = [&](int badges) -> world::CampaignSave
	{
		world::CampaignSave s = world::make_default_save(pack);
		s.champion_defeated = true;
		s.master_league_tier = 1;
		s.earned_badge_club_ids.clear();
		s.pending_bonus_boosters.clear();
		const std::vector<std::string> regular_ids = {"club_1", "extra_club_2", "extra_club_3",
													  "extra_club_4", "extra_club_5"};
		for (int i = 0; i < badges; ++i)
		{
			s.earned_badge_club_ids.push_back(regular_ids[static_cast<std::size_t>(i)]);
		}
		return s;
	};

	struct BadgeExpectation
	{
		int badges;
		const char* expected_booster_id;
	};
	constexpr std::array<BadgeExpectation, 3> cases = {{
		{2, "mid_pricy"},
		{4, "bastion_b"},
		{5, "citadel_b"},
	}};

	for (const BadgeExpectation& tc : cases)
	{
		// Title Defense challenger reward picker.
		{
			const world::CampaignSave s = make_save_with_badges(tc.badges);
			const world::TitleDefenseChallenger chal =
				world::current_title_defense_challenger(s, pack);
			CHECK(chal.reward_booster_id == tc.expected_booster_id);
		}

		// Limited 3-0 prize booster picker.
		{
			world::CampaignSave s = make_save_with_badges(tc.badges);
			world::LimitedRunState run = world::start_sealed_run(
				pack, 900ULL + static_cast<std::uint64_t>(tc.badges), false);
			REQUIRE(
				world::confirm_limited_deck(run, pack, world::auto_build_limited_deck(run, pack)));
			world::LimitedRoundSummary last;
			for (int r = 0; r < 3; ++r)
			{
				last = world::apply_limited_round_result(s, pack, run, 1);
			}
			CHECK(last.run_won_now);
			REQUIRE(last.bonus_booster_id.has_value());
			CHECK(*last.bonus_booster_id == tc.expected_booster_id);
		}

		// Tournament champion prize booster picker.
		{
			world::CampaignSave s = make_save_with_badges(tc.badges);
			world::TournamentBracket ko =
				world::generate_knockout_cup(pack, 1000ULL + static_cast<std::uint64_t>(tc.badges));
			world::TournamentRoundSummary last;
			for (int r = 0; r < 3; ++r)
			{
				last = world::apply_tournament_round_result(s, pack, ko, 1);
			}
			CHECK(last.tournament_won_now);
			REQUIRE(last.bonus_booster_id.has_value());
			CHECK(*last.bonus_booster_id == tc.expected_booster_id);
		}
	}
}

TEST_CASE("D4A Daily and Weekly Cup per-seed paid-rounds lock prevents partial-run farming (F0235)")
{
	const world::PackData pack = make_v4_test_pack();
	const std::uint64_t day_seed = world::compute_utc_day_seed(1735689600LL);
	const std::uint64_t week_seed = world::compute_utc_week_seed(1735689600LL);

	SUBCASE("Daily Cup pays each round index at most once per seed and resets on new seed")
	{
		world::CampaignSave save = world::make_default_save(pack);
		save.currency = 0;

		world::TournamentBracket run1 = world::generate_daily_cup(pack, day_seed);
		CHECK(world::apply_tournament_round_result(save, pack, run1, 1).currency_earned == 75);
		CHECK(save.daily_paid_seed == day_seed);
		CHECK(save.daily_paid_rounds_mask == 0x1u);
		CHECK(world::apply_tournament_round_result(save, pack, run1, -1).currency_earned == 0);
		CHECK(save.completed_daily_seed == 0);
		CHECK(save.daily_paid_rounds_mask == 0x1u);

		// Retry same seed: round 0 pays 0, round 1 pays 110, loss leaves seed incomplete.
		world::TournamentBracket run2 = world::generate_daily_cup(pack, day_seed);
		CHECK(world::apply_tournament_round_result(save, pack, run2, 1).currency_earned == 0);
		CHECK(world::apply_tournament_round_result(save, pack, run2, 1).currency_earned == 110);
		CHECK(save.daily_paid_rounds_mask == 0x3u);
		CHECK(world::apply_tournament_round_result(save, pack, run2, -1).currency_earned == 0);
		CHECK(save.completed_daily_seed == 0);

		// Final retry on same seed: rounds 0 and 1 pay 0, final pays 180 and completes seed.
		world::TournamentBracket run3 = world::generate_daily_cup(pack, day_seed);
		CHECK(world::apply_tournament_round_result(save, pack, run3, 1).currency_earned == 0);
		CHECK(world::apply_tournament_round_result(save, pack, run3, 1).currency_earned == 0);
		const auto fin = world::apply_tournament_round_result(save, pack, run3, 1);
		CHECK(fin.currency_earned == 180);
		CHECK(fin.tournament_won_now);
		CHECK(fin.bonus_booster_id.has_value());
		CHECK(save.daily_paid_rounds_mask == 0x7u);
		CHECK(save.completed_daily_seed == day_seed);
		CHECK(save.currency == 75 + 110 + 180);

		// Next day seed resets paid round mask and pays round 0 again.
		world::TournamentBracket next_day = world::generate_daily_cup(pack, day_seed + 1);
		CHECK(world::apply_tournament_round_result(save, pack, next_day, 1).currency_earned == 75);
		CHECK(save.daily_paid_seed == day_seed + 1);
		CHECK(save.daily_paid_rounds_mask == 0x1u);
		CHECK(save.currency == 75 + 110 + 180 + 75);
	}

	SUBCASE("Weekly Cup locks partial rounds per seed and sanitize_save normalizes masks")
	{
		world::CampaignSave save = world::make_default_save(pack);
		save.currency = 0;

		world::TournamentBracket wk1 = world::generate_weekly_cup(pack, week_seed);
		CHECK(world::apply_tournament_round_result(save, pack, wk1, 1).currency_earned == 100);
		CHECK(save.weekly_paid_seed == week_seed);
		CHECK(save.weekly_paid_rounds_mask == 0x1u);
		CHECK(world::apply_tournament_round_result(save, pack, wk1, -1).currency_earned == 0);
		CHECK(save.completed_weekly_seed == 0);

		world::TournamentBracket wk2 = world::generate_weekly_cup(pack, week_seed);
		CHECK(world::apply_tournament_round_result(save, pack, wk2, 1).currency_earned == 0);
		CHECK(world::apply_tournament_round_result(save, pack, wk2, 1).currency_earned == 150);
		CHECK(save.weekly_paid_rounds_mask == 0x3u);
		const auto fin = world::apply_tournament_round_result(save, pack, wk2, 1);
		CHECK(fin.currency_earned == 250);
		CHECK(fin.tournament_won_now);
		CHECK(save.weekly_paid_rounds_mask == 0x7u);
		CHECK(save.completed_weekly_seed == week_seed);
		CHECK(save.currency == 100 + 150 + 250);

		save.daily_paid_seed = 0;
		save.daily_paid_rounds_mask = 0xFFu;
		save.weekly_paid_seed = week_seed;
		save.weekly_paid_rounds_mask = 0xFFu;
		world::sanitize_save(save, pack);
		CHECK(save.daily_paid_rounds_mask == 0u);
		CHECK(save.weekly_paid_rounds_mask == 0x7u);
	}
}

TEST_CASE("D4A validate_deck_for_modifiers enforces sideboard rules and keeps Tribal maindeck-only "
		  "(F0242)")
{
	const world::PackData pack = make_v4_test_pack();

	SUBCASE("Pauper rejects rare cards and rare lands in sideboard")
	{
		rules::ModifierFlags pauper;
		pauper.add(rules::ModifierFlag::pauper);
		CHECK(world::validate_deck_for_modifiers({{"plains", 10}, {"w_c", 4}},
												 {{"r_c", 2}, {"plains", 2}}, pack, pauper)
				  .legal);
		const auto bad_rare = world::validate_deck_for_modifiers({{"plains", 10}, {"w_c", 4}},
																 {{"wr_r", 1}}, pack, pauper);
		CHECK_FALSE(bad_rare.legal);
		CHECK(bad_rare.offending_count == 1);
		const auto bad_land = world::validate_deck_for_modifiers({{"plains", 10}, {"w_c", 4}},
																 {{"dual_wr", 1}}, pack, pauper);
		CHECK_FALSE(bad_land.legal);
		CHECK(bad_land.offending_count == 1);
	}

	SUBCASE("Peasant counts uncommons and rejects rares across maindeck plus sideboard")
	{
		rules::ModifierFlags peasant;
		peasant.add(rules::ModifierFlag::peasant);
		CHECK(world::validate_deck_for_modifiers({{"plains", 10}, {"u_u", 3}, {"w_c", 4}},
												 {{"u_u2", 2}}, pack, peasant)
				  .legal);
		const auto bad_6u = world::validate_deck_for_modifiers(
			{{"plains", 10}, {"u_u", 3}, {"w_c", 4}}, {{"u_u2", 3}}, pack, peasant);
		CHECK_FALSE(bad_6u.legal);
		CHECK(bad_6u.offending_count == 1);
		const auto bad_rare = world::validate_deck_for_modifiers({{"plains", 10}, {"w_c", 4}},
																 {{"r_rare2", 1}}, pack, peasant);
		CHECK_FALSE(bad_rare.legal);
		CHECK(bad_rare.offending_count == 1);
	}

	SUBCASE("Singleton counts non-basic copies across maindeck plus sideboard")
	{
		rules::ModifierFlags singleton;
		singleton.add(rules::ModifierFlag::singleton);
		CHECK(world::validate_deck_for_modifiers({{"plains", 6}, {"w_c", 1}},
												 {{"plains", 2}, {"r_c", 1}}, pack, singleton)
				  .legal);
		const auto dup_split = world::validate_deck_for_modifiers({{"plains", 6}, {"w_c", 1}},
																  {{"w_c", 1}}, pack, singleton);
		CHECK_FALSE(dup_split.legal);
		CHECK(dup_split.offending_count == 1);
		const auto dup_sb = world::validate_deck_for_modifiers({{"plains", 6}, {"w_c", 1}},
															   {{"r_c", 2}}, pack, singleton);
		CHECK_FALSE(dup_sb.legal);
		CHECK(dup_sb.offending_count == 1);
	}

	SUBCASE("Tribal evaluates strictly on maindeck entries")
	{
		rules::ModifierFlags tribal;
		tribal.add(rules::ModifierFlag::tribal);
		// 10 Knights + 12 non-Knights in maindeck is illegal even with 2 Knights in sideboard.
		const auto sb_cannot_help_12 = world::validate_deck_for_modifiers(
			{
				{"plains", 10},
				{"knight_a", 4},
				{"knight_b", 3},
				{"knight_c", 3},
				{"w_c", 4},
				{"w_c2", 4},
				{"r_c", 4},
			},
			{{"knight_b", 1}, {"knight_c", 1}}, pack, tribal);
		CHECK_FALSE(sb_cannot_help_12.legal);
		// 2/5 Knights in maindeck is illegal even with 2 Knights in sideboard.
		const auto sb_cannot_help_pct = world::validate_deck_for_modifiers(
			{{"plains", 10}, {"knight_a", 2}, {"w_c", 2}, {"r_c", 1}}, {{"knight_c", 2}}, pack,
			tribal);
		CHECK_FALSE(sb_cannot_help_pct.legal);
		// 2/4 (50%) Knights in maindeck remains legal even with non-Knight creatures in sideboard.
		CHECK(world::validate_deck_for_modifiers(
				  {{"plains", 10}, {"knight_a", 2}, {"w_c", 1}, {"r_c", 1}},
				  {{"r_c", 3}, {"w_c2", 3}}, pack, tribal)
				  .legal);
	}
}

TEST_CASE("M12.3a tournament build_8_entrants preserves NPC ai_tier via effective_npc_ai_tier")
{
	world::PackData pack = make_valid_pack();
	world::DeckDef rematch_deck = pack.decks[0];
	rematch_deck.id = "starter_rematch";
	rematch_deck.name = "Starter Rematch";
	pack.decks.push_back(rematch_deck);

	pack.clubs.clear();
	// Club 0: explicit ai_tier overrides and default member/rival roles.
	world::ClubDef c0;
	c0.id = "c0";
	c0.name = "Club Zero";
	c0.badge_name = "B0";
	auto n_m_override = make_npc("m_master", "Override Member", "Member", "starter", "Hi", 20,
								 world::NpcRole::member);
	n_m_override.ai_tier = rules::AiDifficulty::master;
	auto n_m_default = make_npc("m_default", "Default Member", "Member", "starter", "Hi", 20,
								world::NpcRole::member);
	auto n_l_override = make_npc("l_rookie", "Rookie Leader", "Leader", "starter", "Hi", 40,
								 world::NpcRole::leader);
	n_l_override.ai_tier = rules::AiDifficulty::rookie;
	auto n_r_default =
		make_npc("r_default", "Club0 Rival", "Rival", "starter", "Hi", 50, world::NpcRole::rival);
	c0.npcs = {n_m_override, n_m_default, n_l_override, n_r_default};
	pack.clubs.push_back(c0);

	// Club 1: filler club so Club 2 has club_index == 2.
	world::ClubDef c1;
	c1.id = "c1";
	c1.name = "Club One";
	c1.badge_name = "B1";
	c1.npcs.push_back(
		make_npc("c1_l", "Club1 Leader", "Leader", "starter", "Hi", 40, world::NpcRole::leader));
	pack.clubs.push_back(c1);

	// Club 2: verify club_index >= 2 defaults and champion rematch_deck_id escalation.
	world::ClubDef c2;
	c2.id = "c2";
	c2.name = "Club Two";
	c2.badge_name = "B2";
	auto n_c2_m =
		make_npc("c2_m", "Club2 Member", "Member", "starter", "Hi", 30, world::NpcRole::member);
	auto n_c2_r =
		make_npc("c2_r", "Club2 Rival", "Rival", "starter", "Hi", 60, world::NpcRole::rival);
	auto n_boss = make_npc("boss_rematch", "Boss", "Champion", "starter", "Hi", 100,
						   world::NpcRole::champion);
	n_boss.ai_tier = rules::AiDifficulty::veteran;
	n_boss.rematch_deck_id = "starter_rematch";
	c2.npcs = {n_c2_m, n_c2_r, n_boss};
	pack.clubs.push_back(c2);

	const auto verify_bracket = [&pack](const world::TournamentBracket& bracket)
	{
		REQUIRE(bracket.entrants.size() ==
				static_cast<std::size_t>(world::tournament_entrant_count));
		bool saw_seat_7_boss = false;
		for (const world::TournamentEntrant& e : bracket.entrants)
		{
			if (e.is_player)
			{
				continue;
			}
			bool found = false;
			for (std::size_t ci = 0; ci < pack.clubs.size(); ++ci)
			{
				if (pack.clubs[ci].id != e.club_id)
				{
					continue;
				}
				for (const world::NpcDef& npc : pack.clubs[ci].npcs)
				{
					if (npc.id != e.npc_id)
					{
						continue;
					}
					const bool rematch_mode = (e.seat == 7 && !npc.rematch_deck_id.empty());
					CHECK(e.ai_tier == world::effective_npc_ai_tier(ci, npc, rematch_mode));
					CHECK(e.deck_id == (rematch_mode ? npc.rematch_deck_id : npc.deck_id));
					if (rematch_mode)
					{
						saw_seat_7_boss = true;
						CHECK(e.ai_tier == rules::AiDifficulty::master);
					}
					found = true;
					break;
				}
			}
			CHECK(found);
		}
		CHECK(saw_seat_7_boss);
	};

	verify_bracket(world::generate_knockout_cup(pack, 101ULL));
	verify_bracket(world::generate_swiss_league(pack, 202ULL));
	verify_bracket(world::generate_daily_cup(pack, 303ULL));
	verify_bracket(world::generate_weekly_cup(pack, 404ULL));

	// Spot-check that explicit ai_tier overrides role default when not in rematch mode.
	bool saw_override_member = false;
	bool saw_rookie_leader = false;
	for (std::uint64_t seed = 1; seed <= 20; ++seed)
	{
		const world::TournamentBracket b = world::generate_knockout_cup(pack, seed);
		for (const world::TournamentEntrant& e : b.entrants)
		{
			if (e.npc_id == "m_master" && e.seat != 7)
			{
				CHECK(e.ai_tier == rules::AiDifficulty::master);
				saw_override_member = true;
			}
			if (e.npc_id == "l_rookie" && e.seat != 7)
			{
				CHECK(e.ai_tier == rules::AiDifficulty::rookie);
				saw_rookie_leader = true;
			}
		}
	}
	CHECK(saw_override_member);
	CHECK(saw_rookie_leader);
}

TEST_CASE("M13 world/spire DAG, encounters, relics, camp, merchant, and match overrides")
{
	SUBCASE("SpireNodeKind string round-trips")
	{
		constexpr std::array<world::SpireNodeKind, 7> all_kinds = {
			world::SpireNodeKind::battle,	  world::SpireNodeKind::elite,
			world::SpireNodeKind::rest_camp,  world::SpireNodeKind::relic_shrine,
			world::SpireNodeKind::card_draft, world::SpireNodeKind::merchant,
			world::SpireNodeKind::boss,
		};
		for (const world::SpireNodeKind kind : all_kinds)
		{
			CHECK(world::parse_spire_node_kind(world::to_string(kind)) == kind);
		}
		CHECK_THROWS_AS(world::parse_spire_node_kind("unknown_kind"), std::invalid_argument);
	}

	const world::PackData pack = make_wave2_pack();
	const std::vector<std::string> starter = {"plains", "w_0", "w_1", "w_2"};

	SUBCASE("deterministic connected 9-floor DAG")
	{
		const world::SpireRunState r1 = world::start_spire_run(pack, starter, 1337ULL);
		const world::SpireRunState r2 = world::start_spire_run(pack, starter, 1337ULL);
		REQUIRE(r1.nodes.size() == r2.nodes.size());
		CHECK(r1.total_floors == 9);
		CHECK(r1.player_hp == 20);
		CHECK(r1.max_hp == 20);
		CHECK(r1.spire_gold == 60);
		for (std::size_t i = 0; i < r1.nodes.size(); ++i)
		{
			CHECK(r1.nodes[i].floor == r2.nodes[i].floor);
			CHECK(r1.nodes[i].lane == r2.nodes[i].lane);
			CHECK(r1.nodes[i].kind == r2.nodes[i].kind);
			CHECK(r1.nodes[i].encounter_id == r2.nodes[i].encounter_id);
			CHECK(r1.nodes[i].next_lanes == r2.nodes[i].next_lanes);
		}

		// Every non-boss node connects to a real node on floor + 1.
		int boss_count = 0;
		for (const world::SpireNodeDef& node : r1.nodes)
		{
			if (node.floor == r1.total_floors - 1)
			{
				CHECK(node.kind == world::SpireNodeKind::boss);
				CHECK(node.next_lanes.empty());
				++boss_count;
				continue;
			}
			REQUIRE(!node.next_lanes.empty());
			for (const int next_lane : node.next_lanes)
			{
				bool found = false;
				for (const world::SpireNodeDef& other : r1.nodes)
				{
					if (other.floor == node.floor + 1 && other.lane == next_lane)
					{
						found = true;
						break;
					}
				}
				CHECK(found);
			}
		}
		CHECK(boss_count == 1);
	}

	SUBCASE("full battle, reward, relic override, camp, merchant, and boss victory")
	{
		world::SpireRelicDef custom_relic;
		custom_relic.id = "test_banner";
		custom_relic.name = "Test Banner";
		custom_relic.life_bonus = 4;
		custom_relic.starting_hand_bonus = 1;
		custom_relic.shop_price = 50;
		custom_relic.emblem.id = "em_test_banner";
		custom_relic.emblem.label = "Test Banner";
		rules::StaticBuffDef buff;
		buff.scope = rules::StaticBuffScope::friendly_creatures;
		buff.power_delta = 1;
		custom_relic.emblem.static_buffs.push_back(buff);
		const std::vector<world::SpireRelicDef> relics = {custom_relic};

		world::SpireEncounterDef boss_enc;
		boss_enc.id = "custom_boss";
		boss_enc.floor_min = 0;
		boss_enc.floor_max = 8;
		boss_enc.tier = "boss";
		boss_enc.name = "Apex";
		boss_enc.deck_id = pack.decks[0].id;
		boss_enc.reward_currency = 120;
		rules::EmblemDef enemy_em;
		enemy_em.id = "em_enemy";
		enemy_em.label = "Apex Aura";
		enemy_em.static_buffs.push_back(buff);
		boss_enc.enemy_emblems.push_back(enemy_em);
		const std::vector<world::SpireEncounterDef> encounters = {boss_enc};

		// Minimal 5-node linear/branching run for deterministic exercise of every node type.
		world::SpireRunState run = world::start_spire_run(pack, starter, 42ULL, encounters, 2);
		run.nodes = {
			{0, 0, world::SpireNodeKind::battle, "custom_boss", "Battle", {0}, false},
			{1, 0, world::SpireNodeKind::relic_shrine, {}, "Shrine", {0}, false},
			{2, 0, world::SpireNodeKind::card_draft, {}, "Draft", {0}, false},
			{3, 0, world::SpireNodeKind::rest_camp, {}, "Camp", {0}, false},
			{4, 0, world::SpireNodeKind::merchant, {}, "Shop", {0}, false},
			{5, 0, world::SpireNodeKind::boss, "custom_boss", "Boss", {}, false},
		};
		run.total_floors = 6;

		// Floor 0: battle.
		const auto avail0 = world::available_next_nodes(run);
		REQUIRE(avail0 == std::vector<int>{0});
		CHECK_FALSE(world::enter_spire_node(run, pack, 1, relics));
		REQUIRE(world::enter_spire_node(run, pack, 0, relics));
		CHECK(world::available_next_nodes(run).empty());
		REQUIRE(world::complete_spire_battle(run, pack, true, 12, relics, encounters));
		CHECK(run.player_hp == 12);
		CHECK(run.awaiting_reward);
		REQUIRE(!run.reward_card_choices.empty());
		REQUIRE(world::pick_spire_card_reward(run, 0));
		CHECK(run.deck_cards.size() == 5);
		CHECK_FALSE(run.awaiting_reward);

		// Floor 1: relic shrine.
		REQUIRE(world::available_next_nodes(run) == std::vector<int>{1});
		REQUIRE(world::enter_spire_node(run, pack, 1, relics));
		REQUIRE(run.reward_relic_choices == std::vector<std::string>{"test_banner"});
		REQUIRE(world::pick_spire_relic_reward(run, 0, relics));
		CHECK(run.max_hp == 24);
		CHECK(run.player_hp == 16);
		CHECK(run.relic_ids == std::vector<std::string>{"test_banner"});

		// Match overrides compose relic emblem, starting hand bonus, player HP, and enemy emblem.
		const rules::MatchRuleOverrides ov =
			world::build_spire_match_overrides(run, &boss_enc, relics);
		CHECK(ov.sides[0].starting_life == 16);
		CHECK(ov.sides[0].starting_hand_size == 8);
		REQUIRE(ov.sides[0].emblems.size() == 1);
		CHECK(ov.sides[0].emblems[0].id == "em_test_banner");
		REQUIRE(ov.sides[1].emblems.size() == 1);
		CHECK(ov.sides[1].emblems[0].id == "em_enemy");

		// Floor 2: card draft (skip path).
		REQUIRE(world::enter_spire_node(run, pack, 2, relics));
		REQUIRE(!run.reward_card_choices.empty());
		REQUIRE(world::skip_spire_reward(run));
		CHECK(run.deck_cards.size() == 5);

		// Floor 3: rest camp heal.
		REQUIRE(world::enter_spire_node(run, pack, 3, relics));
		REQUIRE(world::apply_spire_camp_heal(run));
		CHECK(run.player_hp == 24);

		// Floor 4: merchant card purchase and leave.
		REQUIRE(world::enter_spire_node(run, pack, 4, relics));
		REQUIRE(!run.merchant_card_ids.empty());
		const int gold_before = run.spire_gold;
		const int card_price = world::spire_card_shop_price(pack, run.merchant_card_ids[0]);
		REQUIRE(world::buy_spire_merchant_item(run, pack, false, 0, relics));
		CHECK(run.spire_gold == gold_before - card_price);
		CHECK(run.deck_cards.size() == 6);
		REQUIRE(world::leave_spire_merchant(run));

		// Floor 5: boss victory finishes run.
		REQUIRE(world::enter_spire_node(run, pack, 5, relics));
		REQUIRE(world::complete_spire_battle(run, pack, true, 19, relics, encounters));
		CHECK(run.finished);
		CHECK(run.won);
		CHECK(world::available_next_nodes(run).empty());
	}

	SUBCASE("camp trim and battle defeat")
	{
		world::SpireRunState run = world::start_spire_run(pack, starter, 99ULL, {}, 2);
		run.nodes = {
			{0, 0, world::SpireNodeKind::rest_camp, {}, "Camp", {0}, false},
			{1, 0, world::SpireNodeKind::battle, {}, "Battle", {}, false},
		};
		REQUIRE(world::enter_spire_node(run, pack, 0));
		REQUIRE(world::apply_spire_camp_trim(run, 0));
		CHECK(run.deck_cards.size() == 3);
		REQUIRE(world::enter_spire_node(run, pack, 1));
		REQUIRE(world::complete_spire_battle(run, pack, false, 0));
		CHECK(run.finished);
		CHECK_FALSE(run.won);
	}
}

TEST_CASE("M13 world/narrative beat conditions, selection, and choice lookup")
{
	world::BeatSheetDef intro;
	intro.id = "beat_intro";
	intro.club_id = "club_a";
	intro.priority = 5;
	intro.repeatable = false;
	intro.condition.min_badges = 0;
	intro.condition.max_badges = 2;
	intro.steps.push_back({"Kai",
						   "p_kai",
						   "npc_kai",
						   "Welcome!",
						   {{"c_yes", "Accept", "Great!", "met_kai", 25, "q_first"}},
						   "warm"});

	world::BeatSheetDef spire_post;
	spire_post.id = "beat_spire";
	spire_post.club_id = "club_a";
	spire_post.priority = 10;
	spire_post.repeatable = true;
	spire_post.condition.require_champion = true;
	spire_post.condition.min_spire_clears = 1;
	spire_post.condition.requires_story_flag = "met_kai";
	spire_post.condition.forbids_story_flag = "retired";
	spire_post.condition.requires_completed_quest_id = "q_first";
	spire_post.steps.push_back({"Kai", "p_kai", "npc_kai", "Spire master!", {}, "heroic"});

	world::BeatSheetDef other_club;
	other_club.id = "beat_other";
	other_club.club_id = "club_b";
	other_club.priority = 99;

	const std::vector<world::BeatSheetDef> beats = {intro, spire_post, other_club};

	world::BeatContext ctx;
	ctx.badges_earned = 1;
	const world::BeatSheetDef* picked1 = world::select_next_beat(beats, "club_a", {}, ctx);
	REQUIRE(picked1 != nullptr);
	CHECK(picked1->id == "beat_intro");
	REQUIRE(world::find_beat_choice(*picked1, 0, "c_yes") != nullptr);
	CHECK(world::find_beat_choice(*picked1, 0, "missing") == nullptr);

	// Non-repeatable seen beat is skipped.
	const std::vector<std::string> seen = {"beat_intro"};
	CHECK(world::select_next_beat(beats, "club_a", seen, ctx) == nullptr);

	// Meeting all spire_post requirements unlocks repeatable beat even when seen.
	ctx.champion_defeated = true;
	ctx.spire_clears = 1;
	ctx.story_flags = {"met_kai"};
	ctx.completed_quest_ids = {"q_first"};
	const std::vector<std::string> seen_both = {"beat_intro", "beat_spire"};
	const world::BeatSheetDef* picked2 = world::select_next_beat(beats, "club_a", seen_both, ctx);
	REQUIRE(picked2 != nullptr);
	CHECK(picked2->id == "beat_spire");

	// Forbids story flag blocks beat.
	ctx.story_flags.push_back("retired");
	CHECK(world::select_next_beat(beats, "club_a", seen_both, ctx) == nullptr);
}

TEST_CASE("M13 world/localization lookup precedence and string collection")
{
	CHECK(world::default_ui_string("ui.hub.spire") == "SPIRE");
	CHECK(world::default_ui_string("ui.nonexistent.key").empty());

	// Null table falls back cleanly.
	CHECK(world::localize_ui(nullptr, "ui.hub.spire") == "SPIRE");
	CHECK(world::localize_ui(nullptr, "ui.hub.spire", "CUSTOM") == "CUSTOM");
	CHECK(world::localize_ui(nullptr, "ui.custom.unknown") == "ui.custom.unknown");
	CHECK(world::localize_card_name(nullptr, "c1", "Fallback Card") == "Fallback Card");

	world::LocaleTable table;
	table.code = "es";
	table.display_name = "Espanol";
	table.ui_strings["ui.hub.spire"] = "AGUJA";
	table.card_names["c1"] = "Carta Uno";
	table.card_rules["c1"] = "Roba una carta.";
	table.card_flavors["c1"] = "Brilla.";
	table.club_names["club_1"] = "Club Solar";
	table.npc_names["npc_1"] = "Elena";
	table.npc_greetings["npc_1"] = "Hola!";
	table.quest_titles["q1"] = "Mision Uno";
	table.quest_descriptions["q1"] = "Gana un duelo.";
	table.beat_lines["b1.0"] = "Nos vemos.";

	CHECK(world::localize_ui(&table, "ui.hub.spire", "CUSTOM") == "AGUJA");
	CHECK(world::localize_card_name(&table, "c1", "Fallback") == "Carta Uno");
	CHECK(world::localize_card_rules(&table, "c1", "Fallback") == "Roba una carta.");
	CHECK(world::localize_card_flavor(&table, "c1", "Fallback") == "Brilla.");
	CHECK(world::localize_club_name(&table, "club_1", "Fallback") == "Club Solar");
	CHECK(world::localize_npc_name(&table, "npc_1", "Fallback") == "Elena");
	CHECK(world::localize_npc_greeting(&table, "npc_1", "Fallback") == "Hola!");
	CHECK(world::localize_quest_title(&table, "q1", "Fallback") == "Mision Uno");
	CHECK(world::localize_quest_description(&table, "q1", "Fallback") == "Gana un duelo.");
	CHECK(world::localize_beat_line(&table, "b1.0", "Fallback") == "Nos vemos.");
	CHECK(world::localize_card_name(&table, "missing", "Fallback") == "Fallback");

	std::vector<std::string_view> collected;
	world::collect_locale_strings(table, collected);
	CHECK(collected.size() == 10);
}

TEST_CASE("M13 world/limited signal-reading and lane-cutting draft bots")
{
	world::PackData pack = make_valid_pack();
	rules::CardDef red_bear;
	red_bear.id = "r_bear";
	red_bear.name = "Red Bear";
	red_bear.cost = rules::parse_mana_cost("1R");
	red_bear.type = rules::CardType::creature;
	red_bear.rarity = rules::CardRarity::common;
	red_bear.power = 2;
	red_bear.toughness = 2;

	rules::CardDef white_bear;
	white_bear.id = "w_bear";
	white_bear.name = "White Bear";
	white_bear.cost = rules::parse_mana_cost("1W");
	white_bear.type = rules::CardType::creature;
	white_bear.rarity = rules::CardRarity::common;
	white_bear.power = 2;
	white_bear.toughness = 2;

	rules::CardDef blue_removal;
	blue_removal.id = "u_rem";
	blue_removal.name = "Blue Removal";
	blue_removal.cost = rules::parse_mana_cost("2U");
	blue_removal.type = rules::CardType::instant;
	blue_removal.rarity = rules::CardRarity::common;
	blue_removal.effects = {{rules::EffectKind::destroy_creature, 0}};

	rules::CardDef red_strong;
	red_strong.id = "r_bomb";
	red_strong.name = "Red Bomb";
	red_strong.cost = rules::parse_mana_cost("2R");
	red_strong.type = rules::CardType::creature;
	red_strong.rarity = rules::CardRarity::uncommon;
	red_strong.power = 3;
	red_strong.toughness = 3;

	pack.cards.push_back(red_bear);
	pack.cards.push_back(white_bear);
	pack.cards.push_back(blue_removal);
	pack.cards.push_back(red_strong);

	// Picks 1-3 stay open: favors strong removal over matching weak color.
	{
		world::DraftSeatMemory mem;
		mem.picks_made = 1;
		mem.picked_weights[rules::color_index(rules::ManaColor::white)] = 1.5f;
		const std::vector<std::string> p = {"w_bear", "u_rem"};
		const std::vector<std::string> pool = {"w_bear"};
		CHECK(world::choose_ai_draft_pick(pack, p, pool, 1ULL, &mem) == 1);
	}

	// Picks 4-7 pivot into strong upstream open signal.
	{
		world::DraftSeatMemory mem;
		mem.picks_made = 4;
		mem.picked_weights[rules::color_index(rules::ManaColor::white)] = 2.0f;
		mem.signal_weights[rules::color_index(rules::ManaColor::red)] = 3.5f; // normalized scale
		const std::vector<std::string> p = {"w_bear", "r_bear"};
		const std::vector<std::string> pool = {"w_bear", "w_bear"};
		CHECK(world::choose_ai_draft_pick(pack, p, pool, 2ULL, &mem) == 1);
	}

	// Packs 2-3 (picks_made >= 7) cut committed lane over slightly stronger off-color card.
	{
		world::DraftSeatMemory mem;
		mem.picks_made = 10;
		mem.primary_color = static_cast<int>(rules::color_index(rules::ManaColor::white));
		mem.secondary_color = static_cast<int>(rules::color_index(rules::ManaColor::blue));
		mem.picked_weights[rules::color_index(rules::ManaColor::white)] = 6.0f;
		const std::vector<std::string> p = {"r_bomb", "w_bear"};
		const std::vector<std::string> pool = {"w_bear", "w_bear", "w_bear", "w_bear"};
		CHECK(world::choose_ai_draft_pick(pack, p, pool, 3ULL, &mem) == 1);
	}

	// Full draft updates seat_memories on every seat.
	const world::PackData w2 = make_wave2_pack();
	world::LimitedRunState run = world::start_draft_run(w2, 555ULL);
	while (run.stage == world::LimitedStage::drafting)
	{
		REQUIRE(world::make_draft_pick(run, w2, 0));
	}
	for (std::size_t s = 0; s < world::limited_seat_count; ++s)
	{
		CHECK(run.seat_memories[s].picks_made == world::draft_pack_count * world::draft_pack_size);
		float total_sig = 0.0f;
		for (const float w : run.seat_memories[s].signal_weights)
		{
			total_sig += w;
		}
		CHECK(total_sig > 0.0f);
		CHECK(run.seat_memories[s].primary_color >= 0);
	}
}

TEST_CASE("M13 limited booster color fairness, bounded signals, and smooth signal fade")
{
	// 5 colors x 6 mono cards; pair boosters list blue 5x and green 3x (mirrors a skewed demo
	// pack).
	world::PackData pack = make_wave2_pack();
	pack.boosters.clear();
	using rules::ManaColor;
	const std::vector<std::vector<ManaColor>> pairs = {
		{ManaColor::white, ManaColor::red},
		{ManaColor::white, ManaColor::blue},
		{ManaColor::black, ManaColor::green},
		{ManaColor::blue, ManaColor::red},
		{ManaColor::green, ManaColor::blue},
		{ManaColor::black, ManaColor::red},
		{ManaColor::black, ManaColor::blue},
		{ManaColor::red, ManaColor::white, ManaColor::green},
		{ManaColor::white, ManaColor::blue, ManaColor::black},
	};
	for (std::size_t i = 0; i < pairs.size(); ++i)
	{
		world::BoosterDef booster;
		booster.id = "pair_" + std::to_string(i);
		booster.name = booster.id;
		booster.slots = {
			{rules::CardRarity::common, 3, pairs[i], true, true},
			{rules::CardRarity::uncommon, 1, pairs[i], true, true},
			{rules::CardRarity::rare, 1, pairs[i], true, true},
		};
		pack.boosters.push_back(std::move(booster));
	}

	SUBCASE("mono-color share stays near 20% per color")
	{
		std::array<int, rules::mana_color_count> counts{};
		int total = 0;
		for (std::uint64_t s = 1; s <= 3000; ++s)
		{
			for (const std::string& id : world::generate_limited_pack(pack, s * 7919ULL, 10))
			{
				const rules::CardDef* card = world::find_card(pack, id);
				REQUIRE(card != nullptr);
				std::size_t colors = 0;
				std::size_t which = 0;
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					if (card->cost.colored[c] > 0)
					{
						++colors;
						which = c;
					}
				}
				if (colors == 1)
				{
					++counts[which];
					++total;
				}
			}
		}
		REQUIRE(total > 0);
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const double share = static_cast<double>(counts[c]) / static_cast<double>(total);
			CHECK(share > 0.17);
			CHECK(share < 0.23);
		}
	}

	SUBCASE("draft seat signals stay bounded by per-observation pick factor")
	{
		world::LimitedRunState run = world::start_draft_run(pack, 2024ULL);
		int observations = 0;
		while (run.stage == world::LimitedStage::drafting && run.pack_index == 0)
		{
			REQUIRE(world::make_draft_pick(run, pack, 0));
			++observations;
		}
		REQUIRE(observations > 3);
		for (const world::DraftSeatMemory& mem : run.seat_memories)
		{
			for (const float w : mem.signal_weights)
			{
				CHECK(w >= 0.0f);
				CHECK(w <= 1.05f * static_cast<float>(observations));
			}
		}
	}
}

TEST_CASE("M13 tournament locked modifiers constrain AI entrant decks")
{
	world::PackData pack = make_progression_pack();
	world::DeckDef rare_deck;
	rare_deck.id = "rare_only";
	rare_deck.name = "Rare Only";
	rare_deck.entries = {{"plains", 2}, {"wr_r", 2}};
	pack.decks.push_back(rare_deck);
	// Three of five NPCs field a deck that is illegal under Pauper.
	pack.clubs[0].npcs[0].deck_id = "rare_only";
	pack.clubs[0].npcs[1].deck_id = "rare_only";
	pack.clubs[1].npcs[0].deck_id = "rare_only";

	rules::ModifierFlags pauper;
	pauper.add(rules::ModifierFlag::pauper);

	bool saw_illegal_without_modifier = false;
	for (std::uint64_t seed = 1; seed <= 24; ++seed)
	{
		const world::TournamentBracket open = world::generate_knockout_cup(pack, seed);
		for (const world::TournamentEntrant& e : open.entrants)
		{
			if (!e.is_player && e.deck_id == "rare_only")
			{
				saw_illegal_without_modifier = true;
			}
		}

		const world::TournamentBracket locked = world::generate_knockout_cup(pack, seed, pauper);
		CHECK(locked.locked_modifiers.has(rules::ModifierFlag::pauper));
		REQUIRE(locked.entrants.size() == 8);
		for (const world::TournamentEntrant& e : locked.entrants)
		{
			if (!e.is_player)
			{
				CHECK(e.deck_id != "rare_only");
			}
		}
	}
	CHECK(saw_illegal_without_modifier);
}

TEST_CASE("M13 spire merchant validates before charging and winning keeps the player alive")
{
	const world::PackData pack = make_wave2_pack();
	const std::vector<std::string> starter = {"plains", "w_0", "w_1", "w_2"};

	world::SpireRelicDef relic;
	relic.id = "shop_relic";
	relic.name = "Shop Relic";
	relic.shop_price = 40;
	relic.emblem.id = "em_shop_relic";
	relic.emblem.label = "Shop Relic";
	const std::vector<world::SpireRelicDef> relics = {relic};

	SUBCASE("merchant rejects unknown or owned items without charging gold")
	{
		world::SpireRunState run = world::start_spire_run(pack, starter, 5ULL, {}, 2);
		run.nodes = {{0, 0, world::SpireNodeKind::merchant, {}, "Shop", {}, false}};
		run.total_floors = 1;
		REQUIRE(world::enter_spire_node(run, pack, 0, relics));
		run.spire_gold = 500;
		run.merchant_relic_ids = {"ghost_relic", "shop_relic"};
		run.merchant_card_ids = {"no_such_card", "w_1"};

		// Unknown relic and unknown card: rejected, gold untouched, list untouched.
		CHECK_FALSE(world::buy_spire_merchant_item(run, pack, true, 0, relics));
		CHECK_FALSE(world::buy_spire_merchant_item(run, pack, false, 0, relics));
		CHECK(run.spire_gold == 500);
		CHECK(run.merchant_relic_ids.size() == 2);
		CHECK(run.merchant_card_ids.size() == 2);

		// Already-owned relic: rejected without charging.
		run.relic_ids.push_back("shop_relic");
		CHECK_FALSE(world::buy_spire_merchant_item(run, pack, true, 1, relics));
		CHECK(run.spire_gold == 500);
		run.relic_ids.clear();

		// Valid relic purchase charges exactly once.
		REQUIRE(world::buy_spire_merchant_item(run, pack, true, 1, relics));
		CHECK(run.spire_gold == 460);
		CHECK(run.relic_ids == std::vector<std::string>{"shop_relic"});
		CHECK(run.merchant_relic_ids == std::vector<std::string>{"ghost_relic"});

		// Valid card purchase.
		const int price = world::spire_card_shop_price(pack, "w_1");
		REQUIRE(world::buy_spire_merchant_item(run, pack, false, 1, relics));
		CHECK(run.spire_gold == 460 - price);
	}

	SUBCASE("winning battle never leaves hp below 1")
	{
		for (const int ending_hp : {0, -7})
		{
			world::SpireRunState run = world::start_spire_run(pack, starter, 6ULL, {}, 2);
			run.nodes = {
				{0, 0, world::SpireNodeKind::battle, {}, "Battle", {1}, false},
				{1, 0, world::SpireNodeKind::battle, {}, "Battle", {}, false},
			};
			run.total_floors = 2;
			REQUIRE(world::enter_spire_node(run, pack, 0, relics));
			REQUIRE(world::complete_spire_battle(run, pack, true, ending_hp, relics, {}));
			CHECK(run.player_hp == 1);
			CHECK_FALSE(run.finished);
		}

		// A loss still ends the run at 0 HP.
		world::SpireRunState lost = world::start_spire_run(pack, starter, 7ULL, {}, 2);
		lost.nodes = {{0, 0, world::SpireNodeKind::battle, {}, "Battle", {}, false}};
		lost.total_floors = 1;
		REQUIRE(world::enter_spire_node(lost, pack, 0, relics));
		REQUIRE(world::complete_spire_battle(lost, pack, false, 0, relics, {}));
		CHECK(lost.player_hp == 0);
		CHECK(lost.finished);
		CHECK_FALSE(lost.won);
	}
}