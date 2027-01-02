#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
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

namespace
{
	world::NpcDef make_npc(
		std::string id,
		std::string name,
		std::string title,
		std::string deck_id,
		std::string greeting,
		int reward_currency,
		world::NpcRole role = world::NpcRole::member,
		std::string portrait = {},
		std::string reward_booster_id = {},
		std::string victory_line = {},
		std::string defeat_line = {})
	{
		world::NpcDef npc;
		npc.id = std::move(id);
		npc.name = std::move(name);
		npc.title = std::move(title);
		npc.deck_id = std::move(deck_id);
		npc.greeting = std::move(greeting);
		npc.reward_currency = reward_currency;
		npc.role = role;
		npc.portrait = std::move(portrait);
		npc.reward_booster_id = std::move(reward_booster_id);
		npc.victory_line = std::move(victory_line);
		npc.defeat_line = std::move(defeat_line);
		return npc;
	}

	world::PackData make_valid_pack()
	{
		world::PackData pack;
		pack.schema_version = 1;
		pack.id = "unit_pack";
		pack.display_name = "Unit Pack";
		pack.currency_name = "Tokens";
		pack.min_deck_size = 4;
		pack.max_copies_per_card = 2;
		pack.palette = {
			"Unit 256", 256, "111111", "222222", "333333", "444444", "ffffff"
		};

		rules::CardDef land;
		land.id = "land_r";
		land.name = "Peak";
		land.type = rules::CardType::land;
		land.produces_colors = { rules::ManaColor::red };
		pack.cards.push_back(land);

		rules::CardDef creature;
		creature.id = "imp";
		creature.name = "Spark Imp";
		creature.cost = rules::parse_mana_cost("R");
		creature.type = rules::CardType::creature;
		creature.power = 1;
		creature.toughness = 1;
		pack.cards.push_back(creature);

		world::DeckDef deck;
		deck.id = "starter";
		deck.name = "Starter";
		deck.entries = {
			{ "land_r", 2 },
			{ "imp", 2 },
		};
		pack.decks.push_back(deck);
		pack.starter_deck_ids = { "starter" };

		world::ClubDef club;
		club.id = "hall";
		club.name = "Test Hall";
		club.badge_name = "Badge";
		club.npcs.push_back(make_npc("npc_1", "Alex", "Host", "starter", "Hello!", 25));
		club.npcs.push_back(make_npc("npc_2", "Jamie", "Champ", "starter", "Ready!", 40));
		pack.clubs.push_back(club);
		return pack;
	}

	world::PackData make_progression_pack()
	{
		world::PackData pack;
		pack.schema_version = 1;
		pack.id = "prog_pack";
		pack.display_name = "Progression Pack";
		pack.currency_name = "Coins";
		pack.min_deck_size = 4;
		pack.max_copies_per_card = 2;
		pack.palette = {
			"Prog 256", 256, "111111", "222222", "333333", "444444", "ffffff"
		};
		pack.duplicate_refund = { 10, 25, 50 };

		rules::CardDef land;
		land.id = "plains";
		land.name = "Plains";
		land.type = rules::CardType::land;
		land.rarity = rules::CardRarity::common;
		land.produces_colors = { rules::ManaColor::white };
		pack.cards.push_back(land);

		rules::CardDef w_common;
		w_common.id = "w_c";
		w_common.name = "Squire";
		w_common.cost = rules::parse_mana_cost("W");
		w_common.type = rules::CardType::creature;
		w_common.rarity = rules::CardRarity::common;
		w_common.power = 1;
		w_common.toughness = 2;
		pack.cards.push_back(w_common);

		rules::CardDef r_common;
		r_common.id = "r_c";
		r_common.name = "Runner";
		r_common.cost = rules::parse_mana_cost("R");
		r_common.type = rules::CardType::creature;
		r_common.rarity = rules::CardRarity::common;
		r_common.power = 2;
		r_common.toughness = 1;
		pack.cards.push_back(r_common);

		rules::CardDef u_uncommon;
		u_uncommon.id = "u_u";
		u_uncommon.name = "Owl";
		u_uncommon.cost = rules::parse_mana_cost("1U");
		u_uncommon.type = rules::CardType::creature;
		u_uncommon.rarity = rules::CardRarity::uncommon;
		u_uncommon.power = 2;
		u_uncommon.toughness = 2;
		pack.cards.push_back(u_uncommon);

		rules::CardDef multi_rare;
		multi_rare.id = "wr_r";
		multi_rare.name = "Dawn Captain";
		multi_rare.cost = rules::parse_mana_cost("1WR");
		multi_rare.type = rules::CardType::creature;
		multi_rare.rarity = rules::CardRarity::rare;
		multi_rare.power = 3;
		multi_rare.toughness = 3;
		pack.cards.push_back(multi_rare);

		rules::CardDef colorless_common;
		colorless_common.id = "c_c";
		colorless_common.name = "Clockwork Scout";
		colorless_common.cost = rules::parse_mana_cost("2");
		colorless_common.type = rules::CardType::creature;
		colorless_common.rarity = rules::CardRarity::common;
		colorless_common.power = 2;
		colorless_common.toughness = 2;
		pack.cards.push_back(colorless_common);

		world::DeckDef deck;
		deck.id = "starter_w";
		deck.name = "White Starter";
		deck.entries = {
			{ "plains", 3 },
			{ "w_c", 1 },
		};
		pack.decks.push_back(deck);
		pack.starter_deck_ids = { "starter_w" };

		world::BoosterDef ember;
		ember.id = "ember_pack";
		ember.name = "Ember Pack";
		ember.price = 100;
		ember.required_badges = 0;
		ember.slots = {
			{ rules::CardRarity::common, 2, { rules::ManaColor::red } },
			{ rules::CardRarity::rare, 1, { rules::ManaColor::white } },
		};
		pack.boosters.push_back(ember);

		world::BoosterDef tide;
		tide.id = "tide_pack";
		tide.name = "Tide Pack";
		tide.price = 120;
		tide.required_badges = 1;
		tide.slots = {
			{ rules::CardRarity::uncommon, 1, { rules::ManaColor::blue } },
		};
		pack.boosters.push_back(tide);

		world::ClubDef club1;
		club1.id = "club_1";
		club1.name = "First Club";
		club1.badge_name = "First Crest";
		club1.required_badges = 0;
		club1.npcs.push_back(make_npc("c1_m1", "Rowan", "Member", "starter_w", "Hi!", 50, world::NpcRole::member, "", "ember_pack", "GG!", "Try again!"));
		club1.npcs.push_back(make_npc("c1_m2", "Bren", "Member", "starter_w", "Go!", 60, world::NpcRole::member));
		club1.npcs.push_back(make_npc("c1_l1", "Mira", "Leader", "starter_w", "Leader!", 100, world::NpcRole::leader, "", "tide_pack"));
		pack.clubs.push_back(club1);

		world::ClubDef champ;
		champ.id = "citadel";
		champ.name = "Grand Citadel";
		champ.badge_name = "Crown";
		champ.required_badges = 1;
		champ.is_champion = true;
		champ.npcs.push_back(make_npc("ch_guard", "Guard", "Sentry", "starter_w", "Halt!", 120, world::NpcRole::member));
		champ.npcs.push_back(make_npc("ch_boss", "Aurelius", "Champion", "starter_w", "Face me!", 300, world::NpcRole::champion, "", "tide_pack"));
		pack.clubs.push_back(champ);

		return pack;
	}
}

TEST_CASE("valid pack passes validation")
{
	const world::PackData pack = make_valid_pack();
	CHECK_NOTHROW(world::validate_pack(pack));
	REQUIRE(world::find_deck(pack, "starter") != nullptr);
	CHECK(world::expand_deck(*world::find_deck(pack, "starter")).size() == 4);
}

TEST_CASE("NpcRole converts to and from string")
{
	CHECK(world::to_string(world::NpcRole::member) == "member");
	CHECK(world::to_string(world::NpcRole::leader) == "leader");
	CHECK(world::to_string(world::NpcRole::champion) == "champion");
	CHECK(world::parse_npc_role("member") == world::NpcRole::member);
	CHECK(world::parse_npc_role("leader") == world::NpcRole::leader);
	CHECK(world::parse_npc_role("champion") == world::NpcRole::champion);
	CHECK_THROWS_AS(world::parse_npc_role("boss"), std::invalid_argument);
}

TEST_CASE("pack validation rejects broken references and illegal counts")
{
	SUBCASE("unknown card in deck")
	{
		world::PackData pack = make_valid_pack();
		pack.decks[0].entries.push_back({ "missing_card", 1 });
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("undersized deck")
	{
		world::PackData pack = make_valid_pack();
		pack.decks[0].entries[1].count = 1;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("too many copies of non-land card")
	{
		world::PackData pack = make_valid_pack();
		pack.decks[0].entries[1].count = 3;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("unknown NPC deck")
	{
		world::PackData pack = make_valid_pack();
		pack.clubs[0].npcs[0].deck_id = "missing_deck";
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("invalid palette color count")
	{
		world::PackData pack = make_valid_pack();
		pack.palette.max_colors = 300;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("negative duplicate refund")
	{
		world::PackData pack = make_valid_pack();
		pack.duplicate_refund.uncommon = -1;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("negative club required_badges")
	{
		world::PackData pack = make_valid_pack();
		pack.clubs[0].required_badges = -1;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("unknown NPC reward_booster_id")
	{
		world::PackData pack = make_valid_pack();
		pack.clubs[0].npcs[0].reward_booster_id = "no_such_booster";
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}
}

TEST_CASE("pack validation enforces effect and trigger rules")
{
	SUBCASE("add_plus_counters requires amount >= 1")
	{
		world::PackData pack = make_valid_pack();
		pack.cards[1].triggers.push_back({
			rules::TriggerEvent::when_enters,
			{ { rules::EffectKind::add_plus_counters, 0, 0, 0, rules::EffectTarget::self } }
		});
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("add_plus_counters rejects target any")
	{
		world::PackData pack = make_valid_pack();
		pack.cards[1].triggers.push_back({
			rules::TriggerEvent::when_enters,
			{ { rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::any } }
		});
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("add_plus_counters allows self on when_enters")
	{
		world::PackData pack = make_valid_pack();
		pack.cards[1].triggers.push_back({
			rules::TriggerEvent::when_enters,
			{ { rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self } }
		});
		CHECK_NOTHROW(world::validate_pack(pack));
	}

	SUBCASE("non-trigger spell cannot target self")
	{
		world::PackData pack = make_valid_pack();
		rules::CardDef spell;
		spell.id = "bolt";
		spell.name = "Bolt";
		spell.cost = rules::parse_mana_cost("R");
		spell.type = rules::CardType::instant;
		spell.effects = { {  rules::EffectKind::gain_life, 2, 0, 0, rules::EffectTarget::self  } };
		pack.cards.push_back(spell);
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("when_dies trigger cannot target self")
	{
		world::PackData pack = make_valid_pack();
		pack.cards[1].triggers.push_back({
			rules::TriggerEvent::when_dies,
			{ { rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self } }
		});
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("deal_damage draw_cards gain_life require amount >= 1")
	{
		for (const auto kind : {
			rules::EffectKind::deal_damage,
			rules::EffectKind::draw_cards,
			rules::EffectKind::gain_life })
		{
			world::PackData pack = make_valid_pack();
			rules::CardDef spell;
			spell.id = "spell_bad";
			spell.name = "Bad Spell";
			spell.type = rules::CardType::sorcery;
			spell.effects = { {  kind, 0, 0, 0, rules::EffectTarget::default_target  } };
			pack.cards.push_back(spell);
			CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
		}
	}
}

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

		CHECK(world::card_matches_booster_slot(*colorless, { rules::CardRarity::common, 1, {} }));
		CHECK_FALSE(world::card_matches_booster_slot(*colorless, { rules::CardRarity::common, 1, { rules::ManaColor::red } }));
		CHECK_FALSE(world::card_matches_booster_slot(*land, { rules::CardRarity::common, 1, {} }));
		CHECK(world::card_matches_booster_slot(*multi, { rules::CardRarity::rare, 1, { rules::ManaColor::red } }));
		CHECK(world::card_matches_booster_slot(*multi, { rules::CardRarity::rare, 1, { rules::ManaColor::white } }));
		CHECK_FALSE(world::card_matches_booster_slot(*multi, { rules::CardRarity::rare, 1, { rules::ManaColor::green } }));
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
		no_match.boosters[0].slots.push_back({ rules::CardRarity::rare, 1, { rules::ManaColor::green } });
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
	CHECK(save.currency == 290); // 320 - 100 + 70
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
	world::CustomDeck valid_lands{ "All Plains", { { "plains", 5 } } };
	const auto r_valid = world::validate_custom_deck(valid_lands, save, pack);
	CHECK(r_valid.valid);
	CHECK(r_valid.total_cards == 5);

	// Unowned non-land fails.
	world::CustomDeck unowned{ "Bad", { { "plains", 3 }, { "r_c", 1 } } };
	CHECK_FALSE(world::validate_custom_deck(unowned, save, pack).valid);

	// Exceeding owned copies fails.
	world::CustomDeck too_many_owned{ "Bad", { { "plains", 2 }, { "w_c", 2 } } };
	CHECK_FALSE(world::validate_custom_deck(too_many_owned, save, pack).valid);

	// Exceeding max_copies_per_card fails even when owned would hypothetically be higher.
	world::CustomDeck too_many_copies{ "Bad", { { "plains", 2 }, { "w_c", 3 } } };
	CHECK_FALSE(world::validate_custom_deck(too_many_copies, save, pack).valid);

	// Undersized deck fails.
	world::CustomDeck small{ "Small", { { "plains", 3 } } };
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
	v1.defeated_npc_ids = { "c1_m1", "c1_m1", "ghost_npc", "ch_boss" };
	v1.earned_badge_club_ids = { "club_1", "club_1", "ghost_club" };
	v1.pending_bonus_boosters = { "ember_pack", "ember_pack", "ghost_pack" };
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

	// Beat champion -> sets champion_defeated_now, grants champion badge (not counted in regular badge count).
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

TEST_CASE("max_creature_slots, token validation, and campaign token exclusion")
{
	SUBCASE("max_creature_slots must be >= 1")
	{
		world::PackData pack = make_valid_pack();
		pack.max_creature_slots = 0;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("forward token reference validates and excludes token from boosters and collection")
	{
		world::PackData pack = make_valid_pack();
		rules::CardDef spawner;
		spawner.id = "spawn_spell";
		spawner.name = "Call Militia";
		spawner.cost = rules::parse_mana_cost("1W");
		spawner.type = rules::CardType::sorcery;
		spawner.effects = { { 
			rules::EffectKind::create_tokens, 2, 0, 0,
			rules::EffectTarget::default_target, "tok_militia"
		 } };
		pack.cards.push_back(spawner);

		rules::CardDef tok;
		tok.id = "tok_militia";
		tok.name = "Militia";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.color = rules::ManaColor::white;
		tok.power = 1;
		tok.toughness = 1;
		pack.cards.push_back(tok);

		CHECK_NOTHROW(world::validate_pack(pack));
		CHECK_FALSE(world::card_matches_booster_slot(tok, { rules::CardRarity::common, 1, {} }));

		world::CampaignSave save = world::make_new_game_save(pack, "starter");
		CHECK(world::collection_total_unique(pack) == 2); // imp + spawn_spell (land + token excluded)
		CHECK(world::owned_card_count(save, pack, "tok_militia") == 0);

		world::CustomDeck bad_deck{ "Bad Token", { { "land_r", 2 }, { "imp", 1 }, { "tok_militia", 1 } } };
		CHECK_FALSE(world::validate_custom_deck(bad_deck, save, pack).valid);

		save.collection["tok_militia"] = 3;
		save.custom_decks[1] = bad_deck;
		world::sanitize_save(save, pack);
		CHECK(save.collection.find("tok_militia") == save.collection.end());
		CHECK(save.custom_decks[1].entries.size() == 2);
	}

	SUBCASE("invalid token definitions and create_tokens effects are rejected")
	{
		world::PackData non_creature_tok = make_valid_pack();
		rules::CardDef bad_tok;
		bad_tok.id = "bad_tok";
		bad_tok.name = "Bad Token";
		bad_tok.type = rules::CardType::sorcery;
		bad_tok.is_token = true;
		non_creature_tok.cards.push_back(bad_tok);
		CHECK_THROWS_AS(world::validate_pack(non_creature_tok), std::runtime_error);

		world::PackData missing_tok = make_valid_pack();
		rules::CardDef s1;
		s1.id = "s1";
		s1.name = "Spawn";
		s1.type = rules::CardType::sorcery;
		s1.effects = { {  rules::EffectKind::create_tokens, 1, 0, 0, rules::EffectTarget::default_target, "missing"  } };
		missing_tok.cards.push_back(s1);
		CHECK_THROWS_AS(world::validate_pack(missing_tok), std::runtime_error);

		world::PackData non_tok_ref = make_valid_pack();
		rules::CardDef s2;
		s2.id = "s2";
		s2.name = "Spawn";
		s2.type = rules::CardType::sorcery;
		s2.effects = { {  rules::EffectKind::create_tokens, 1, 0, 0, rules::EffectTarget::default_target, "imp"  } };
		non_tok_ref.cards.push_back(s2);
		CHECK_THROWS_AS(world::validate_pack(non_tok_ref), std::runtime_error);

		world::PackData bad_target = make_valid_pack();
		rules::CardDef tok;
		tok.id = "tok_a";
		tok.name = "Tok";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		bad_target.cards.push_back(tok);
		rules::CardDef s3;
		s3.id = "s3";
		s3.name = "Spawn";
		s3.type = rules::CardType::sorcery;
		s3.effects = { {  rules::EffectKind::create_tokens, 1, 0, 0, rules::EffectTarget::creature, "tok_a"  } };
		bad_target.cards.push_back(s3);
		CHECK_THROWS_AS(world::validate_pack(bad_target), std::runtime_error);

		world::PackData tok_in_deck = make_valid_pack();
		tok_in_deck.cards.push_back(tok);
		tok_in_deck.decks[0].entries.push_back({ "tok_a", 1 });
		CHECK_THROWS_AS(world::validate_pack(tok_in_deck), std::runtime_error);

		world::PackData bad_amount = make_valid_pack();
		bad_amount.cards.push_back(tok);
		rules::CardDef s4;
		s4.id = "s4";
		s4.name = "Spawn0";
		s4.type = rules::CardType::sorcery;
		s4.effects = { {  rules::EffectKind::create_tokens, 0, 0, 0, rules::EffectTarget::default_target, "tok_a"  } };
		bad_amount.cards.push_back(s4);
		CHECK_THROWS_AS(world::validate_pack(bad_amount), std::runtime_error);

		world::PackData extra_tok_id = make_valid_pack();
		extra_tok_id.cards.push_back(tok);
		rules::CardDef s5;
		s5.id = "s5";
		s5.name = "HealWithTok";
		s5.type = rules::CardType::instant;
		s5.effects = { {  rules::EffectKind::gain_life, 2, 0, 0, rules::EffectTarget::default_target, "tok_a"  } };
		extra_tok_id.cards.push_back(s5);
		CHECK_THROWS_AS(world::validate_pack(extra_tok_id), std::runtime_error);
	}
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

TEST_CASE("v1.2-v1.4 validation and collectible dual lands")
{
	SUBCASE("max_support_slots must be >= 1")
	{
		world::PackData pack = make_valid_pack();
		pack.max_support_slots = 0;
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("equipment, aura, equip_cost, and grants rules")
	{
		world::PackData ok = make_valid_pack();
		rules::CardDef blade;
		blade.id = "blade";
		blade.name = "Blade";
		blade.cost = rules::parse_mana_cost("2");
		blade.type = rules::CardType::artifact;
		blade.is_equipment = true;
		blade.equip_cost = rules::parse_mana_cost("1");
		blade.grants_power = 2;
		blade.grants_toughness = 1;
		blade.grants_keywords.add(rules::Keyword::trample);
		ok.cards.push_back(blade);

		rules::CardDef aura;
		aura.id = "aura";
		aura.name = "Blessing";
		aura.cost = rules::parse_mana_cost("1W");
		aura.type = rules::CardType::enchantment;
		aura.is_aura = true;
		aura.grants_power = 1;
		aura.grants_toughness = 1;
		aura.grants_keywords.add(rules::Keyword::lifelink);
		ok.cards.push_back(aura);
		CHECK_NOTHROW(world::validate_pack(ok));

		world::PackData bad_eq_type = make_valid_pack();
		rules::CardDef bad_eq = blade;
		bad_eq.type = rules::CardType::enchantment;
		bad_eq_type.cards.push_back(bad_eq);
		CHECK_THROWS_AS(world::validate_pack(bad_eq_type), std::runtime_error);

		world::PackData bad_aura_type = make_valid_pack();
		rules::CardDef bad_aura = aura;
		bad_aura.type = rules::CardType::artifact;
		bad_aura_type.cards.push_back(bad_aura);
		CHECK_THROWS_AS(world::validate_pack(bad_aura_type), std::runtime_error);

		world::PackData bad_equip_cost_owner = make_valid_pack();
		rules::CardDef non_eq_cost;
		non_eq_cost.id = "non_eq";
		non_eq_cost.name = "NonEq";
		non_eq_cost.type = rules::CardType::artifact;
		non_eq_cost.equip_cost = rules::parse_mana_cost("1");
		bad_equip_cost_owner.cards.push_back(non_eq_cost);
		CHECK_THROWS_AS(world::validate_pack(bad_equip_cost_owner), std::runtime_error);

		world::PackData neg_equip_cost = make_valid_pack();
		rules::CardDef neg_eq = blade;
		neg_eq.equip_cost.generic = -1;
		neg_equip_cost.cards.push_back(neg_eq);
		CHECK_THROWS_AS(world::validate_pack(neg_equip_cost), std::runtime_error);

		world::PackData neg_equip_colored = make_valid_pack();
		rules::CardDef neg_col = blade;
		neg_col.equip_cost.colored[0] = -1;
		neg_equip_colored.cards.push_back(neg_col);
		CHECK_THROWS_AS(world::validate_pack(neg_equip_colored), std::runtime_error);

		world::PackData bad_grants = make_valid_pack();
		bad_grants.cards[1].grants_power = 1;
		CHECK_THROWS_AS(world::validate_pack(bad_grants), std::runtime_error);

		world::PackData bad_grants_kw = make_valid_pack();
		bad_grants_kw.cards[1].grants_keywords.add(rules::Keyword::reach);
		CHECK_THROWS_AS(world::validate_pack(bad_grants_kw), std::runtime_error);
	}

	SUBCASE("land produces_colors and non-land restrictions")
	{
		world::PackData empty_land = make_valid_pack();
		empty_land.cards[0].produces_colors.clear();
		CHECK_THROWS_AS(world::validate_pack(empty_land), std::runtime_error);

		world::PackData non_land_produces = make_valid_pack();
		non_land_produces.cards[1].produces_colors = { rules::ManaColor::red };
		CHECK_THROWS_AS(world::validate_pack(non_land_produces), std::runtime_error);

		world::PackData non_land_colors = make_valid_pack();
		non_land_colors.cards[1].produces_colors = { rules::ManaColor::red };
		CHECK_THROWS_AS(world::validate_pack(non_land_colors), std::runtime_error);

		world::PackData dual_pack = make_valid_pack();
		rules::CardDef dual;
		dual.id = "dual_wg";
		dual.name = "Sunlit Hollow";
		dual.type = rules::CardType::land;
		dual.rarity = rules::CardRarity::uncommon;
		dual.produces_colors = { rules::ManaColor::white, rules::ManaColor::green };
		dual.enters_tapped = true;
		dual_pack.cards.push_back(dual);
		CHECK_NOTHROW(world::validate_pack(dual_pack));

		CHECK(world::is_unlimited_land(dual_pack.cards[0]));
		CHECK_FALSE(world::is_unlimited_land(dual));
		CHECK_FALSE(world::card_matches_booster_slot(dual, { rules::CardRarity::uncommon, 1, {} }));

		world::CampaignSave save = world::make_new_game_save(dual_pack, "starter");
		CHECK(world::collection_total_unique(dual_pack) == 2); // imp + dual_wg
		CHECK(world::owned_card_count(save, dual_pack, "dual_wg") == 0);
		CHECK(world::single_card_price(dual_pack, dual) == 100);
		save.currency = 200;
		REQUIRE(world::buy_single_card(save, dual_pack, "dual_wg").has_value());
		CHECK(world::owned_card_count(save, dual_pack, "dual_wg") == 1);

		// Dual land enforces copy cap in validate_pack decks.
		dual_pack.decks[0].entries.push_back({ "dual_wg", 3 });
		CHECK_THROWS_AS(world::validate_pack(dual_pack), std::runtime_error);
	}

	SUBCASE("exile_creature, counter_spell, and when_attacks self trigger")
	{
		world::PackData ok = make_valid_pack();
		rules::CardDef exile_spell;
		exile_spell.id = "exile_c";
		exile_spell.name = "Banish";
		exile_spell.cost = rules::parse_mana_cost("2W");
		exile_spell.type = rules::CardType::instant;
		exile_spell.effects = { {  rules::EffectKind::exile_creature, 0, 0, 0, rules::EffectTarget::creature  } };
		ok.cards.push_back(exile_spell);

		rules::CardDef counter;
		counter.id = "halt";
		counter.name = "Halt";
		counter.cost = rules::parse_mana_cost("1U");
		counter.type = rules::CardType::instant;
		counter.effects = { {  rules::EffectKind::counter_spell, 0, 0, 0, rules::EffectTarget::default_target  } };
		ok.cards.push_back(counter);

		ok.cards[1].triggers.push_back({
			rules::TriggerEvent::when_attacks,
			{ { rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self } }
		});
		CHECK_NOTHROW(world::validate_pack(ok));

		world::PackData bad_exile_any = make_valid_pack();
		rules::CardDef ex_any = exile_spell;
		ex_any.effects[0].target = rules::EffectTarget::any;
		bad_exile_any.cards.push_back(ex_any);
		CHECK_THROWS_AS(world::validate_pack(bad_exile_any), std::runtime_error);

		world::PackData bad_exile_self = make_valid_pack();
		rules::CardDef ex_self = exile_spell;
		ex_self.effects[0].target = rules::EffectTarget::self;
		bad_exile_self.cards.push_back(ex_self);
		CHECK_THROWS_AS(world::validate_pack(bad_exile_self), std::runtime_error);

		world::PackData bad_counter_target = make_valid_pack();
		rules::CardDef c_bad = counter;
		c_bad.effects[0].target = rules::EffectTarget::creature;
		bad_counter_target.cards.push_back(c_bad);
		CHECK_THROWS_AS(world::validate_pack(bad_counter_target), std::runtime_error);
	}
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
		rules::SpellEffect sc; sc.kind = rules::EffectKind::scry; sc.amount = 2;
		rules::SpellEffect dr; dr.kind = rules::EffectKind::draw_cards; dr.amount = 1;
		opt.effects = { sc, dr };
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
		if (ab.effects.empty()) ab.effects.emplace_back();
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
			world::DuelTelemetry tel{ 10, 4, 3 };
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
		plains.id = "plains"; plains.name = "Plains"; plains.type = rules::CardType::land; plains.produces_colors = { rules::ManaColor::white };
		rules::CardDef mountain;
		mountain.id = "mountain"; mountain.name = "Mountain"; mountain.type = rules::CardType::land; mountain.produces_colors = { rules::ManaColor::red };
		rules::CardDef bear;
		bear.id = "bear"; bear.name = "Bear"; bear.cost = rules::parse_mana_cost("1W"); bear.type = rules::CardType::creature; bear.power = 2; bear.toughness = 2;
		rules::CardDef bolt;
		bolt.id = "bolt"; bolt.name = "Bolt"; bolt.cost = rules::parse_mana_cost("R"); bolt.type = rules::CardType::instant; bolt.effects = { { rules::EffectKind::deal_damage, 3 } };
		pack.cards = { plains, mountain, bear, bolt };
		pack.decks[0].entries = { { "plains", 20 }, { "bear", 20 } };

		world::CampaignSave save = world::make_default_save(pack);
		save.collection["bear"] = 4;
		save.collection["bolt"] = 4;

		world::CustomDeck deck;
		deck.name = "RW Test";
		deck.entries = { { "bear", 4 }, { "bolt", 4 } };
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

namespace
{
	world::PackData make_wave2_pack()
	{
		world::PackData pack;
		pack.id = "wave2_test";
		pack.display_name = "Wave 2 Test Pack";
		pack.currency_name = "Coins";
		pack.schema_version = 1;
		pack.min_deck_size = 12;
		pack.max_copies_per_card = 4;
		pack.palette = { "Test", 16, "000000", "111111", "222222", "333333", "FFFFFF" };

		auto add_land = [&](const char* id, const char* name, rules::ManaColor c)
		{
			rules::CardDef card;
			card.id = id;
			card.name = name;
			card.type = rules::CardType::land;
			card.produces_colors = { c };
			pack.cards.push_back(std::move(card));
		};
		add_land("plains", "Plains", rules::ManaColor::white);
		add_land("island", "Island", rules::ManaColor::blue);
		add_land("swamp", "Swamp", rules::ManaColor::black);
		add_land("mountain", "Mountain", rules::ManaColor::red);
		add_land("forest", "Forest", rules::ManaColor::green);

		auto add_creature = [&](
			const char* id,
			const char* name,
			const char* cost,
			rules::CardRarity rarity,
			int p,
			int t,
			int ward = 0)
		{
			rules::CardDef card;
			card.id = id;
			card.name = name;
			card.cost = rules::parse_mana_cost(cost);
			card.type = rules::CardType::creature;
			card.rarity = rarity;
			card.power = p;
			card.toughness = t;
			card.ward_cost = ward;
			pack.cards.push_back(std::move(card));
		};

		// Enough varied cards across colors & rarities for Sealed and 4-seat Draft.
		for (int i = 0; i < 6; ++i)
		{
			const rules::CardRarity rar = (i == 0)
				? rules::CardRarity::rare
				: (i <= 2 ? rules::CardRarity::uncommon : rules::CardRarity::common);
			add_creature(("w_" + std::to_string(i)).c_str(), "WUnit", "1W", rar, 2, 2, i == 0 ? 2 : 0);
			add_creature(("u_" + std::to_string(i)).c_str(), "UUnit", "1U", rar, 2, 2);
			add_creature(("b_" + std::to_string(i)).c_str(), "BUnit", "1B", rar, 2, 2);
			add_creature(("r_" + std::to_string(i)).c_str(), "RUnit", "1R", rar, 2, 1);
			add_creature(("g_" + std::to_string(i)).c_str(), "GUnit", "1G", rar, 2, 3);
		}

		rules::CardDef aura;
		aura.id = "pacify";
		aura.name = "Pacify Aura";
		aura.cost = rules::parse_mana_cost("1W");
		aura.type = rules::CardType::enchantment;
		aura.rarity = rules::CardRarity::common;
		aura.is_aura = true;
		aura.grants_keywords.add(rules::Keyword::cant_attack);
		aura.grants_keywords.add(rules::Keyword::cant_block);
		pack.cards.push_back(std::move(aura));

		rules::CardDef tok;
		tok.id = "tok_w";
		tok.name = "Wisp";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		pack.cards.push_back(std::move(tok));

		world::DeckDef starter;
		starter.id = "starter_w";
		starter.name = "Starter White";
		starter.entries = {
			{ "plains", 6 },
			{ "w_0", 2 },
			{ "w_1", 2 },
			{ "w_2", 2 },
		};
		pack.decks.push_back(starter);
		pack.starter_deck_ids = { "starter_w" };
		world::synthesize_default_boosters(pack);
		return pack;
	}
}

TEST_CASE("v2.5 card validation in validate_pack")
{
	SUBCASE("valid v2.5 card fields pass")
	{
		world::PackData pack = make_wave2_pack();
		rules::CardDef duel;
		duel.id = "duel_spell";
		duel.name = "Clash";
		duel.cost = rules::parse_mana_cost("1G");
		duel.type = rules::CardType::sorcery;
		duel.effects = { {  rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::creature  } };
		pack.cards.push_back(duel);

		rules::CardDef edict;
		edict.id = "edict";
		edict.name = "Edict";
		edict.cost = rules::parse_mana_cost("1B");
		edict.type = rules::CardType::instant;
		edict.effects = { {  rules::EffectKind::opponent_sacrifices, 1, 0, 0, rules::EffectTarget::default_target  } };
		pack.cards.push_back(edict);

		rules::CardDef drain;
		drain.id = "drain";
		drain.name = "Drain";
		drain.cost = rules::parse_mana_cost("2B");
		drain.type = rules::CardType::sorcery;
		drain.effects = { {  rules::EffectKind::drain_life, 2, 0, 0, rules::EffectTarget::default_target  } };
		pack.cards.push_back(drain);

		rules::CardDef fetch;
		fetch.id = "fetch";
		fetch.name = "Wild Search";
		fetch.cost = rules::parse_mana_cost("1G");
		fetch.type = rules::CardType::sorcery;
		fetch.effects = { {  rules::EffectKind::fetch_basic_land, 1, 0, 0, rules::EffectTarget::default_target  } };
		pack.cards.push_back(fetch);

		CHECK_NOTHROW(world::validate_pack(pack));
	}

	SUBCASE("invalid ward_cost and v2.5 effects throw")
	{
		world::PackData bad_ward = make_wave2_pack();
		bad_ward.cards[5].ward_cost = -1;
		CHECK_THROWS_AS(world::validate_pack(bad_ward), std::runtime_error);

		world::PackData bad_fight = make_wave2_pack();
		rules::CardDef f;
		f.id = "bad_f";
		f.name = "Bad Fight";
		f.type = rules::CardType::sorcery;
		f.effects = { {  rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::any  } };
		bad_fight.cards.push_back(f);
		CHECK_THROWS_AS(world::validate_pack(bad_fight), std::runtime_error);

		world::PackData bad_fight_self = make_wave2_pack();
		f.effects[0].target = rules::EffectTarget::self;
		bad_fight_self.cards.push_back(f);
		CHECK_THROWS_AS(world::validate_pack(bad_fight_self), std::runtime_error);

		world::PackData bad_drain = make_wave2_pack();
		rules::CardDef d;
		d.id = "bad_d";
		d.name = "Bad Drain";
		d.type = rules::CardType::sorcery;
		d.effects = { {  rules::EffectKind::drain_life, 0, 0, 0, rules::EffectTarget::default_target  } };
		bad_drain.cards.push_back(d);
		CHECK_THROWS_AS(world::validate_pack(bad_drain), std::runtime_error);

		world::PackData bad_edict_target = make_wave2_pack();
		rules::CardDef e;
		e.id = "bad_e";
		e.name = "Bad Edict";
		e.type = rules::CardType::sorcery;
		e.effects = { {  rules::EffectKind::opponent_sacrifices, 1, 0, 0, rules::EffectTarget::creature  } };
		bad_edict_target.cards.push_back(e);
		CHECK_THROWS_AS(world::validate_pack(bad_edict_target), std::runtime_error);

		world::PackData bad_edict_amt = make_wave2_pack();
		e.effects = { {  rules::EffectKind::opponent_sacrifices, -1, 0, 0, rules::EffectTarget::default_target  } };
		bad_edict_amt.cards.push_back(e);
		CHECK_THROWS_AS(world::validate_pack(bad_edict_amt), std::runtime_error);

		world::PackData bad_fetch = make_wave2_pack();
		rules::CardDef fe;
		fe.id = "bad_fe";
		fe.name = "Bad Fetch";
		fe.type = rules::CardType::sorcery;
		fe.effects = { {  rules::EffectKind::fetch_basic_land, 0, 0, 0, rules::EffectTarget::creature  } };
		bad_fetch.cards.push_back(fe);
		CHECK_THROWS_AS(world::validate_pack(bad_fetch), std::runtime_error);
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
	puz.player.hand = { "w_1" };
	puz.player.battlefield = {
		{ "plains", false, false, 0, 0, -1, false },
		{ "w_0", false, false, 1, 0, -1, false },
	};
	puz.opponent.life = 3;
	puz.opponent.battlefield = {
		{ "r_0", false, false, 0, 0, -1, false },
		{ "pacify", false, false, 0, 0, 0, false },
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
	CHECK(d1.player_pool.size() == static_cast<std::size_t>(world::draft_pack_count * world::draft_pack_size));
	for (std::size_t s = 0; s < world::limited_seat_count; ++s)
	{
		CHECK(d1.seat_pools[s].size() == d1.player_pool.size());
	}

	// Reject deck with card not in pool.
	std::vector<world::DeckEntry> bad_deck = { { "plains", 11 }, { "tok_w", 1 } };
	CHECK_FALSE(world::confirm_limited_deck(d1, pack, bad_deck, &err));
	CHECK(d1.stage == world::LimitedStage::deck_building);

	const auto draft_deck = world::auto_build_limited_deck(d1, pack);
	REQUIRE(world::confirm_limited_deck(d1, pack, draft_deck, &err));

	// 3-round progression + draw replay + scaling rewards + 3-0 trophy & booster.
	world::CampaignSave save = world::make_default_save(pack);
	const auto draw_res = world::apply_limited_round_result(save, pack, d1, 0, { 2, 1, 1 });
	CHECK(draw_res.currency_earned == 0);
	CHECK_FALSE(draw_res.run_finished);
	CHECK(d1.current_round == 0);
	CHECK(save.draws == 1);

	int prev_reward = 0;
	for (int r = 0; r < 3; ++r)
	{
		const auto res = world::apply_limited_round_result(save, pack, d1, 1, { 8, 3, 2 });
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
		{ "w_0", 4 },
		{ "w_1", 3 },
		{ "plains", 8 },
		{ "w_2", 1 },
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
	CHECK(imported.missing_cards == 1); // w_2 missing
	CHECK(imported.clamped_copies == 4); // (4-2) + (3-2) + (1-0) = 4
	CHECK(imported.total_imported == 12); // 2 + 2 + 8 = 12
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
	save.solved_puzzle_ids = { "p_known", "p_known", "p_deleted" };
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
	CHECK(world::to_string(world::BountyKind::use_cycling_or_flashback) == "use_cycling_or_flashback");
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
		{ "b1", world::BountyKind::win_duels, "", 1, 0, 35, false },
		{ "b2", world::BountyKind::cast_spells, "", 5, 2, 40, false },
		{ "b3", world::BountyKind::deal_damage, "", 20, 10, 50, false },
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
	const auto update = world::evaluate_bounties_after_duel(active_a, seed_a, reroll_available, report);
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
		{ "", world::BountyKind::win_duels, "", 0, 5, -10, false },
		{ "dup", world::BountyKind::win_duels, "dup", 3, 1, 50, false },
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
	dual.produces_colors = { rules::ManaColor::white, rules::ManaColor::red };
	pack.cards.push_back(dual);

	const std::vector<world::DeckEntry> pauper_ok = {
		{ "plains", 10 },
		{ "w_c", 4 },
	};
	CHECK(world::validate_deck_for_modifier(pauper_ok, pack, rules::DuelModifier::pauper).legal);
	CHECK(world::validate_deck_for_modifier(pauper_ok, pack, rules::DuelModifier::turbo_mana).legal);

	const std::vector<world::DeckEntry> pauper_rare_land = {
		{ "plains", 10 },
		{ "dual_wr", 2 }, // non-basic rare land is forbidden in pauper
		{ "w_c", 4 },
	};
	CHECK_FALSE(world::validate_deck_for_modifier(pauper_rare_land, pack, rules::DuelModifier::pauper).legal);
	CHECK(world::validate_deck_for_modifier(pauper_rare_land, pack, rules::DuelModifier::turbo_mana).legal);

	const std::vector<world::DeckEntry> pauper_bad = {
		{ "plains", 10 },
		{ "u_u", 1 },
		{ "wr_r", 1 },
	};
	const auto pauper_res = world::validate_deck_for_modifier(pauper_bad, pack, rules::DuelModifier::pauper);
	CHECK_FALSE(pauper_res.legal);
	CHECK(pauper_res.offending_count == 2);

	const std::vector<world::DeckEntry> singleton_ok = {
		{ "plains", 10 },
		{ "dual_wr", 1 },
		{ "w_c", 1 },
		{ "u_u", 1 },
	};
	CHECK(world::validate_deck_for_modifier(singleton_ok, pack, rules::DuelModifier::singleton).legal);

	const std::vector<world::DeckEntry> singleton_bad = {
		{ "plains", 10 },
		{ "dual_wr", 2 }, // non-basic land limited to 1 in singleton
		{ "w_c", 2 },
	};
	const auto sing_res = world::validate_deck_for_modifier(singleton_bad, pack, rules::DuelModifier::singleton);
	CHECK_FALSE(sing_res.legal);
	CHECK(sing_res.offending_count == 2);
}

TEST_CASE("save v4 -> v5 migration, is_deck_mono_color, and apply_post_duel_progression")
{
	world::PackData pack = make_progression_pack();
	world::CampaignSave save = world::make_default_save(pack);
	save.schema_version = 4;
	save.unlocked_achievement_ids = { "first_win", "first_win", "bogus_achievement" };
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

	CHECK(world::is_deck_mono_color({ "plains", "w_c" }, pack));
	CHECK_FALSE(world::is_deck_mono_color({ "plains", "c_c" }, pack));
	CHECK_FALSE(world::is_deck_mono_color({ "plains", "w_c", "r_c" }, pack));

	save.wins = 1;
	save.unlocked_achievement_ids.clear();
	save.active_bounties = {
		{ "win1", world::BountyKind::win_duels, "", 1, 0, 40, false },
		{ "cyc", world::BountyKind::use_cycling_or_flashback, "", 2, 0, 50, false },
		{ "sk", world::BountyKind::play_skirmish, "", 1, 0, 30, false },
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
	CHECK(std::find(save.unlocked_achievement_ids.begin(), save.unlocked_achievement_ids.end(), "bounty_hunter") !=
		save.unlocked_achievement_ids.end());
	CHECK(save.currency == prog.total_bonus_currency + claimed.total_reward_currency + 30);
}

TEST_CASE("pack validation enforces v3.0 card fields")
{
	const auto make_v3_base = []()
	{
		return make_valid_pack();
	};

	SUBCASE("valid v3.0 cards pass validation")
	{
		world::PackData pack = make_v3_base();

		rules::CardDef modal;
		modal.id = "v3_modal";
		modal.name = "Dual Choice";
		modal.cost = rules::parse_mana_cost("1R");
		modal.type = rules::CardType::instant;
		modal.modal_options = {
			{ "Burn", { { rules::EffectKind::deal_damage, 2, 0, 0, rules::EffectTarget::any } } },
			{ "Draw", { { rules::EffectKind::draw_cards, 1 } } },
		};
		modal.cycling_cost = rules::parse_mana_cost("2");
		modal.flashback_cost = rules::parse_mana_cost("3R");
		pack.cards.push_back(modal);

		rules::CardDef x_spell;
		x_spell.id = "v3_x";
		x_spell.name = "Variable Blaze";
		x_spell.cost = rules::parse_mana_cost("R");
		x_spell.type = rules::CardType::sorcery;
		x_spell.has_x_cost = true;
		if (x_spell.effects.empty()) x_spell.effects.emplace_back();
		x_spell.effects[0].kind = rules::EffectKind::deal_damage;
		x_spell.effects[0].target = rules::EffectTarget::any;
		x_spell.effects[0].use_x = true;
		pack.cards.push_back(x_spell);

		rules::CardDef add_cost;
		add_cost.id = "v3_sac";
		add_cost.name = "Costly Draw";
		add_cost.cost = rules::parse_mana_cost("1");
		add_cost.type = rules::CardType::sorcery;
		add_cost.additional_cost = { rules::AdditionalCostKind::sacrifice_creature, 1 };
		add_cost.effects = { {  rules::EffectKind::draw_cards, 2  } };
		pack.cards.push_back(add_cost);

		rules::CardDef saga;
		saga.id = "v3_saga";
		saga.name = "Ancient Tale";
		saga.cost = rules::parse_mana_cost("2R");
		saga.type = rules::CardType::enchantment;
		saga.saga_chapters = {
			{ 1, "Spark", { { rules::EffectKind::deal_damage, 1, 0, 0, rules::EffectTarget::any } } },
			{ 2, "Study", { { rules::EffectKind::draw_cards, 1 } } },
		};
		pack.cards.push_back(saga);

		CHECK_NOTHROW(world::validate_pack(pack));
	}

	SUBCASE("invalid modal_options rejected")
	{
		world::PackData one_opt = make_v3_base();
		rules::CardDef c;
		c.id = "bad_modal";
		c.name = "Bad Modal";
		c.type = rules::CardType::instant;
		c.modal_options = { { "Only", { { rules::EffectKind::draw_cards, 1 } } } };
		one_opt.cards.push_back(c);
		CHECK_THROWS_AS(world::validate_pack(one_opt), std::runtime_error);

		world::PackData both = make_v3_base();
		c.modal_options.push_back({ "Two", { { rules::EffectKind::gain_life, 2 } } });
		c.effects = { {  rules::EffectKind::draw_cards, 1  } };
		both.cards.push_back(c);
		CHECK_THROWS_AS(world::validate_pack(both), std::runtime_error);
	}

	SUBCASE("flashback_cost rejected on non-instant/sorcery")
	{
		world::PackData pack = make_v3_base();
		pack.cards[1].flashback_cost = rules::parse_mana_cost("2R");
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);

		world::PackData land_fb = make_v3_base();
		land_fb.cards[0].flashback_cost = rules::parse_mana_cost("1");
		CHECK_THROWS_AS(world::validate_pack(land_fb), std::runtime_error);
	}

	SUBCASE("additional_cost requires count >= 1")
	{
		world::PackData pack = make_v3_base();
		rules::CardDef c;
		c.id = "bad_add";
		c.name = "Bad Add";
		c.type = rules::CardType::sorcery;
		c.additional_cost = { rules::AdditionalCostKind::discard_card, 0 };
		c.effects = { {  rules::EffectKind::draw_cards, 2  } };
		pack.cards.push_back(c);
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}

	SUBCASE("invalid saga_chapters rejected")
	{
		world::PackData on_creature = make_v3_base();
		on_creature.cards[1].saga_chapters = { { 1, "I", { { rules::EffectKind::draw_cards, 1 } } } };
		CHECK_THROWS_AS(world::validate_pack(on_creature), std::runtime_error);

		world::PackData gap = make_v3_base();
		rules::CardDef s;
		s.id = "gap_saga";
		s.name = "Gap Saga";
		s.type = rules::CardType::enchantment;
		s.saga_chapters = {
			{ 1, "I", { { rules::EffectKind::draw_cards, 1 } } },
			{ 3, "III", { { rules::EffectKind::gain_life, 2 } } },
		};
		gap.cards.push_back(s);
		CHECK_THROWS_AS(world::validate_pack(gap), std::runtime_error);

		world::PackData on_aura = make_v3_base();
		rules::CardDef a;
		a.id = "aura_saga";
		a.name = "Aura Saga";
		a.type = rules::CardType::enchantment;
		a.is_aura = true;
		a.saga_chapters = { { 1, "I", { { rules::EffectKind::draw_cards, 1 } } } };
		on_aura.cards.push_back(a);
		CHECK_THROWS_AS(world::validate_pack(on_aura), std::runtime_error);
	}

	SUBCASE("effect.use_x rejected without has_x_cost")
	{
		world::PackData pack = make_v3_base();
		rules::CardDef c;
		c.id = "bad_x";
		c.name = "Bad X";
		c.type = rules::CardType::sorcery;
		c.has_x_cost = false;
		if (c.effects.empty()) c.effects.emplace_back();
		c.effects[0].kind = rules::EffectKind::deal_damage;
		c.effects[0].target = rules::EffectTarget::any;
		c.effects[0].use_x = true;
		pack.cards.push_back(c);
		CHECK_THROWS_AS(world::validate_pack(pack), std::runtime_error);
	}
}

TEST_CASE("Save v9 defaults and v1 through v8 migration in sanitize_save")
{
	const world::PackData pack = make_progression_pack();
	CHECK(world::current_save_schema_version == 9);
	CHECK(world::max_custom_deck_slots == 12);
	CHECK(world::max_sideboard_cards == 15);

	const world::CampaignSave fresh = world::make_default_save(pack);
	CHECK(fresh.schema_version == 9);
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
	CHECK(fresh.custom_decks.size() == world::max_custom_deck_slots);

	for (int ver = 1; ver <= 8; ++ver)
	{
		world::CampaignSave legacy;
		legacy.schema_version = ver;
		legacy.pack_id = pack.id;
		legacy.selected_deck_id = "starter_w";
		legacy.currency = ver * 15;
		legacy.wins = ver;
		legacy.muted = (ver % 2 == 1);
		if (ver >= 2)
		{
			legacy.collection["r_c"] = 1;
			legacy.custom_decks.resize(world::max_custom_deck_slots);
			legacy.custom_decks[0].name = "Legacy Deck";
			legacy.custom_decks[0].entries = { { "plains", 3 }, { "r_c", 1 } };
		}
		world::sanitize_save(legacy, pack);
		CHECK(legacy.schema_version == 9);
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
		CHECK(legacy.sfx_muted == (ver % 2 == 1));
		CHECK(legacy.music_muted == (ver % 2 == 1));
		CHECK(legacy.muted == (ver % 2 == 1));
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
	CHECK(split_mute.schema_version == 9);
	CHECK(split_mute.sfx_muted);
	CHECK_FALSE(split_mute.music_muted);
	CHECK_FALSE(split_mute.muted);

	split_mute.schema_version = 8;
	split_mute.music_muted = true;
	split_mute.muted = false;
	world::sanitize_save(split_mute, pack);
	CHECK(split_mute.schema_version == 9);
	CHECK(split_mute.muted);

	// Non-empty v8 save with legacy muted=true and both split flags false clears muted without promoting.
	world::CampaignSave v8_muted_only = world::make_default_save(pack);
	v8_muted_only.schema_version = 8;
	v8_muted_only.collection["r_c"] = 1;
	v8_muted_only.muted = true;
	v8_muted_only.sfx_muted = false;
	v8_muted_only.music_muted = false;
	world::sanitize_save(v8_muted_only, pack);
	CHECK(v8_muted_only.schema_version == 9);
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

namespace
{
	std::uint32_t test_crc32(std::string_view data) noexcept
	{
		std::uint32_t crc = 0xFFFFFFFFu;
		for (const char ch : data)
		{
			crc ^= static_cast<std::uint8_t>(static_cast<unsigned char>(ch));
			for (int bit = 0; bit < 8; ++bit)
			{
				if ((crc & 1u) != 0u)
				{
					crc = (crc >> 1u) ^ 0xEDB88320u;
				}
				else
				{
					crc >>= 1u;
				}
			}
		}
		return crc ^ 0xFFFFFFFFu;
	}

	std::string test_crc32_hex(std::string_view data)
	{
		static constexpr std::string_view hex = "0123456789abcdef";
		const std::uint32_t crc = test_crc32(data);
		std::string out(8, '0');
		for (std::size_t i = 0; i < 8; ++i)
		{
			out[i] = hex[(crc >> static_cast<unsigned>((7 - i) * 4)) & 0x0Fu];
		}
		return out;
	}

	std::string test_base64url_encode(const std::vector<std::uint8_t>& bytes)
	{
		static constexpr std::string_view alpha =
			"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
		std::string out;
		for (std::size_t i = 0; i < bytes.size(); i += 3u)
		{
			const std::size_t rem = bytes.size() - i;
			const std::uint32_t b0 = bytes[i];
			const std::uint32_t b1 = (rem > 1u) ? bytes[i + 1u] : 0u;
			const std::uint32_t b2 = (rem > 2u) ? bytes[i + 2u] : 0u;
			const std::uint32_t triple = (b0 << 16u) | (b1 << 8u) | b2;
			out.push_back(alpha[(triple >> 18u) & 0x3Fu]);
			out.push_back(alpha[(triple >> 12u) & 0x3Fu]);
			if (rem > 1u) out.push_back(alpha[(triple >> 6u) & 0x3Fu]);
			if (rem > 2u) out.push_back(alpha[triple & 0x3Fu]);
		}
		return out;
	}

	void test_append_varint(std::vector<std::uint8_t>& out, std::uint64_t value)
	{
		do
		{
			std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7Fu);
			value >>= 7u;
			if (value != 0u) byte |= 0x80u;
			out.push_back(byte);
		} while (value != 0u);
	}

	std::string sign_mc1(std::string_view prefix, std::string_view pack_id, std::string_view payload)
	{
		std::string body(prefix);
		body.push_back(':');
		body.append(pack_id);
		body.push_back(':');
		body.append(payload);
		return body + ":" + test_crc32_hex(body);
	}

	std::string sign_mc1_bytes(std::string_view pack_id, const std::vector<std::uint8_t>& bytes)
	{
		return sign_mc1("MC1", pack_id, test_base64url_encode(bytes));
	}
}

TEST_CASE("negative validate_pack checks for slugs, slots, fight targeting, sagas, use_x, and token caps")
{
	SUBCASE("is_valid_slug boundaries and traversal rejection")
	{
		CHECK(world::is_valid_slug("a"));
		CHECK(world::is_valid_slug("demo_pack-09"));
		CHECK(world::is_valid_slug(std::string(world::max_slug_length, 'z')));
		CHECK_FALSE(world::is_valid_slug(""));
		CHECK_FALSE(world::is_valid_slug(std::string(world::max_slug_length + 1, 'z')));
		for (const std::string_view bad : {
				std::string_view("."),
				std::string_view(".."),
				std::string_view("../bad"),
				std::string_view("a/b"),
				std::string_view("a\\b"),
				std::string_view("foo:bar"),
				std::string_view("UPPER"),
				std::string_view("has space"),
				std::string_view("a.b"),
				std::string_view("id\0x", 4) })
		{
			CHECK_FALSE(world::is_valid_slug(bad));
		}
	}

	SUBCASE("pack.id and asset stems reject traversal slugs")
	{
		for (const char* bad_id : { "", "../bad", "foo:bar", "a\\b", "BadCap" })
		{
			world::PackData p = make_valid_pack();
			p.id = bad_id;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		world::PackData bad_audio = make_valid_pack();
		bad_audio.audio.club_bgm = "../escape";
		CHECK_THROWS_AS(world::validate_pack(bad_audio), std::runtime_error);

		world::PackData bad_sheet = make_valid_pack();
		bad_sheet.art_sheets.card_art = "foo:bar";
		CHECK_THROWS_AS(world::validate_pack(bad_sheet), std::runtime_error);

		world::PackData bad_art = make_valid_pack();
		bad_art.cards[1].art = "sub/frame";
		CHECK_THROWS_AS(world::validate_pack(bad_art), std::runtime_error);

		world::PackData bad_portrait = make_valid_pack();
		bad_portrait.clubs[0].npcs[0].portrait = "../npc";
		CHECK_THROWS_AS(world::validate_pack(bad_portrait), std::runtime_error);

		world::PackData bad_badge = make_valid_pack();
		bad_badge.clubs[0].badge_art = "badge.png";
		CHECK_THROWS_AS(world::validate_pack(bad_badge), std::runtime_error);
	}

	SUBCASE("max_creature_slots, max_support_slots, singles_pricing, and single_price bounds")
	{
		world::PackData p = make_valid_pack();
		p.max_creature_slots = 0;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.max_support_slots = 0;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.singles_pricing.common = 0;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.singles_pricing.rare = -5;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.cards[1].single_price = -2;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_valid_pack();
		p.cards[1].single_price = -1;
		CHECK_NOTHROW(world::validate_pack(p));
		p.cards[1].single_price = 0;
		CHECK_NOTHROW(world::validate_pack(p));
	}

	SUBCASE("EffectKind::fight rejected with invalid target or as second targeted effect in activated ability")
	{
		world::PackData p = make_wave2_pack();
		rules::CardDef fight_ab;
		fight_ab.id = "multi_fight_ab";
		fight_ab.name = "Arena";
		fight_ab.type = rules::CardType::creature;
		fight_ab.power = 2;
		fight_ab.toughness = 2;
		rules::ActivatedAbilityDef ab;
		ab.label = "Clash & Zap";
		ab.effects = {
			{ rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::creature },
			{ rules::EffectKind::deal_damage, 1, 0, 0, rules::EffectTarget::any },
		};
		fight_ab.activated_abilities.push_back(ab);
		p.cards.push_back(fight_ab);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		world::PackData p_single = make_wave2_pack();
		fight_ab.activated_abilities[0].effects = {
			{ rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::creature },
			{ rules::EffectKind::draw_cards, 1 },
		};
		p_single.cards.push_back(fight_ab);
		CHECK_NOTHROW(world::validate_pack(p_single));

		world::PackData p_bad_target = make_wave2_pack();
		fight_ab.activated_abilities[0].effects = {
			{ rules::EffectKind::fight, 0, 0, 0, rules::EffectTarget::self },
		};
		p_bad_target.cards.push_back(fight_ab);
		CHECK_THROWS_AS(world::validate_pack(p_bad_target), std::runtime_error);
	}

	SUBCASE("non-contiguous saga_chapters, empty static_buff, and use_x in sub-effects rejected")
	{
		world::PackData p_start2 = make_valid_pack();
		rules::CardDef saga;
		saga.id = "saga_start2";
		saga.name = "Late Saga";
		saga.type = rules::CardType::enchantment;
		saga.saga_chapters = { { 2, "II", { { rules::EffectKind::draw_cards, 1 } } } };
		p_start2.cards.push_back(saga);
		CHECK_THROWS_AS(world::validate_pack(p_start2), std::runtime_error);

		world::PackData p_dup = make_valid_pack();
		saga.saga_chapters = {
			{ 1, "I", { { rules::EffectKind::draw_cards, 1 } } },
			{ 1, "I again", { { rules::EffectKind::gain_life, 1 } } },
		};
		p_dup.cards.push_back(saga);
		CHECK_THROWS_AS(world::validate_pack(p_dup), std::runtime_error);

		world::PackData p_saga_x = make_valid_pack();
		saga.has_x_cost = true; // still forbidden inside saga chapters
		rules::SpellEffect x_eff;
		x_eff.kind = rules::EffectKind::gain_life;
		x_eff.use_x = true;
		saga.saga_chapters = { { 1, "I", { x_eff } } };
		p_saga_x.cards.push_back(saga);
		CHECK_THROWS_AS(world::validate_pack(p_saga_x), std::runtime_error);

		world::PackData p_ab_x = make_valid_pack();
		rules::CardDef ab_card;
		ab_card.id = "ab_x";
		ab_card.name = "Bad Ab X";
		ab_card.type = rules::CardType::artifact;
		ab_card.has_x_cost = true;
		ab_card.activated_abilities = { { "Pump", {}, false, false, false, false, { x_eff } } };
		p_ab_x.cards.push_back(ab_card);
		CHECK_THROWS_AS(world::validate_pack(p_ab_x), std::runtime_error);

		world::PackData p_empty_buff = make_valid_pack();
		p_empty_buff.cards[1].static_buffs.push_back(rules::StaticBuffDef{});
		CHECK_THROWS_AS(world::validate_pack(p_empty_buff), std::runtime_error);
	}

	SUBCASE("create_tokens enforces max_tokens_per_effect and deck caps")
	{
		world::PackData p = make_wave2_pack();
		rules::CardDef swarm;
		swarm.id = "swarm_ok";
		swarm.name = "Swarm";
		swarm.type = rules::CardType::sorcery;
		if (swarm.effects.empty()) swarm.effects.emplace_back();
		swarm.effects[0].kind = rules::EffectKind::create_tokens;
		swarm.effects[0].amount = world::max_tokens_per_effect;
		swarm.effects[0].token_card_id = "tok_w";
		p.cards.push_back(swarm);
		CHECK_NOTHROW(world::validate_pack(p));

		p.cards.back().effects[0].amount = world::max_tokens_per_effect + 1;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		world::PackData cap_pack = make_valid_pack();
		cap_pack.min_deck_size = 40;
		CHECK(world::max_total_deck_cards(cap_pack) == 250);
		cap_pack.min_deck_size = 100;
		CHECK(world::max_total_deck_cards(cap_pack) == 400);
		cap_pack.min_deck_size = 5000;
		CHECK(world::max_total_deck_cards(cap_pack) == 10000);

		world::DeckDef huge;
		huge.id = "huge";
		huge.name = "Huge";
		huge.entries = { { "land_r", 9999 } };
		CHECK(world::expand_deck(huge).size() == 9999);
		huge.entries = { { "land_r", world::max_total_deck_cards_cap + 1 } };
		CHECK(world::expand_deck(huge).size() ==
			static_cast<std::size_t>(world::max_total_deck_cards_cap));
	}
}

TEST_CASE("lint_pack reports soft authoring warnings and asset inventory diagnostics")
{
	CHECK(world::to_string(world::PackDiagnosticSeverity::warning) == "warning");
	CHECK(world::to_string(world::PackDiagnosticSeverity::error) == "error");

	world::PackData pack = make_wave2_pack();
	pack.audio.club_bgm = "club_theme";
	pack.art_sheets.card_art = "cards_sheet";
	pack.cards[5].art = "hero_art"; // w_0
	pack.cards[5].rules_text = "Ward 2.";
	// Dead tribal lord referencing non-existent subtype "Dragon"
	rules::StaticBuffDef dead_lord;
	dead_lord.scope = rules::StaticBuffScope::friendly_creatures;
	dead_lord.subtype = "Dragon";
	dead_lord.power_delta = 1;
	pack.cards[5].static_buffs.push_back(dead_lord);

	// Live tribal lord referencing token subtype "Wisp" should NOT warn.
	pack.cards.back().subtypes.push_back("Wisp"); // tok_w
	rules::StaticBuffDef live_lord;
	live_lord.scope = rules::StaticBuffScope::friendly_creatures;
	live_lord.subtype = "Wisp";
	live_lord.toughness_delta = 1;
	pack.cards[6].static_buffs.push_back(live_lord); // u_0
	pack.cards[6].rules_text = "Wisps get +0/+1.";

	// Non-vanilla card with empty rules_text
	pack.cards[7].keywords.add(rules::Keyword::flying); // b_0
	pack.cards[7].rules_text.clear();

	// Unreachable club + empty club
	world::ClubDef unreachable;
	unreachable.id = "sky_hall";
	unreachable.name = "Sky Hall";
	unreachable.badge_name = "Sky Crest";
	unreachable.required_badges = 5;
	pack.clubs.push_back(unreachable);

	// Orphan deck
	world::DeckDef orphan;
	orphan.id = "orphan_deck";
	orphan.name = "Orphan";
	orphan.entries = { { "plains", 12 } };
	pack.decks.push_back(orphan);

	// Unpopulated inventory must NOT emit missing sheet/audio warnings.
	const auto base_diags = world::lint_pack(pack);
	auto has_diag = [](const std::vector<world::PackDiagnostic>& diags,
		world::PackDiagnosticSeverity sev,
		std::string_view entity_substr,
		std::string_view msg_substr)
	{
		for (const auto& d : diags)
		{
			if (d.severity == sev &&
				d.entity_id.find(entity_substr) != std::string::npos &&
				d.message.find(msg_substr) != std::string::npos)
			{
				return true;
			}
		}
		return false;
	};

	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "w_0", "Dragon"));
	CHECK_FALSE(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "u_0", "Wisp"));
	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "sky_hall", "no NPCs"));
	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "sky_hall", "5 badges"));
	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "tok_w", "never referenced"));
	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "orphan_deck", "orphaned"));
	CHECK(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "b_0", "empty rules_text"));
	CHECK_FALSE(has_diag(base_diags, world::PackDiagnosticSeverity::warning, "cards_sheet", "not found"));
	CHECK_FALSE(has_diag(base_diags, world::PackDiagnosticSeverity::warning, pack.id, "club_theme"));
	CHECK_FALSE(has_diag(base_diags, world::PackDiagnosticSeverity::error, pack.id, "club_theme"));

	// Populated empty inventory emits missing sheet warning & fatal audio error.
	world::PackAssetInventory missing_inv;
	missing_inv.populated = true;
	const auto missing_diags = world::lint_pack(pack, missing_inv);
	CHECK(has_diag(missing_diags, world::PackDiagnosticSeverity::warning, "cards_sheet", "not found"));
	CHECK(has_diag(missing_diags, world::PackDiagnosticSeverity::error, pack.id, "club_theme"));

	// Populated inventory with missing frame, unused frame, PNG >256 (error), PNG >palette (warning).
	world::PackAssetInventory inv;
	inv.populated = true;
	inv.sprite_frames["cards_sheet"] = { "unused_frame" };
	inv.png_files = {
		{ "over256", 300, true },
		{ "overpal", 32, false },
		{ "good_png", 12, false },
	};
	const auto inv_diags = world::lint_pack(pack, inv);
	CHECK(has_diag(inv_diags, world::PackDiagnosticSeverity::warning, "w_0", "hero_art"));
	CHECK(has_diag(inv_diags, world::PackDiagnosticSeverity::warning, "unused_frame", "Unused sprite frame"));
	CHECK(has_diag(inv_diags, world::PackDiagnosticSeverity::error, "over256", "256-color"));
	CHECK(has_diag(inv_diags, world::PackDiagnosticSeverity::warning, "overpal", "palette max_colors"));
	CHECK_FALSE(has_diag(inv_diags, world::PackDiagnosticSeverity::error, "good_png", ""));
	CHECK_FALSE(has_diag(inv_diags, world::PackDiagnosticSeverity::warning, "good_png", ""));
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
		{ "plains", 500 },
		{ "ghost_card", 3 },
		{ "w_c", 0 },
		{ "w_c", -2 },
	};
	save.collection = {
		{ "w_c", 0 },
		{ "r_c", -5 },
		{ "u_u", 99 },
		{ "plains", 4 },
		{ "unknown_card", 2 },
	};
	save.rematch_defeated_npc_ids = { "c1_m1", "c1_m1", "ghost_npc" };
	save.defeated_npc_ids = { "ch_boss", "ch_boss", "ghost_npc" };
	save.pending_bonus_boosters = { "ember_pack", "ember_pack", "ghost_booster" };
	save.active_bounties = {
		{ "done1", world::BountyKind::win_duels, "Win 1 duel", 1, 1, 45, true },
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
	CHECK(save.rematch_defeated_npc_ids == std::vector<std::string>{ "c1_m1" });
	CHECK(save.defeated_npc_ids == std::vector<std::string>{ "ch_boss" });
	CHECK(save.pending_bonus_boosters == std::vector<std::string>{ "ember_pack", "ember_pack" });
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
		if (pack.cards[i].id == "plains") plains_idx = i;
		if (pack.cards[i].is_token) token_idx = i;
		if (pack.cards[i].id == "w_0") unit_idx = i;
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
	bad_cases.push_back({ "exceeds_max_length",
		"MC1:wave2_test:" + std::string(world::max_deck_code_length + 1, 'A') + ":00000000",
		"exceeds maximum length" });
	bad_cases.push_back({ "bad_prefix", sign_mc1("MC3", pack.id, ""),
		"Invalid deck code prefix" });
	bad_cases.push_back({ "too_few_colons", "MC1:wave2_test:00000000",
		"Invalid deck code format" });
	bad_cases.push_back({ "too_many_colons", "MC1:wave2_test::extra:00000000",
		"too many ':' separators" });
	bad_cases.push_back({ "empty_pack_id", sign_mc1("MC1", "", ""),
		"invalid pack_id slug" });
	bad_cases.push_back({ "invalid_slug_pack_id", sign_mc1("MC1", "../bad", ""),
		"invalid pack_id slug" });
	bad_cases.push_back({ "crc_too_short", "MC1:wave2_test::1234567",
		"Invalid deck code CRC32 format" });
	bad_cases.push_back({ "crc_uppercase", "MC1:wave2_test::DEADBEEF",
		"Invalid deck code CRC32 format" });
	bad_cases.push_back({ "crc_non_hex", "MC1:wave2_test::zzzzzzzz",
		"Invalid deck code CRC32 format" });
	bad_cases.push_back({ "mismatched_crc", "MC1:wave2_test::00000000",
		"checksum mismatch" });
	bad_cases.push_back({ "wrong_pack_id", sign_mc1("MC1", "other_pack", ""),
		"does not match active pack" });
	bad_cases.push_back({ "invalid_b64_char_plus", sign_mc1("MC1", pack.id, "AB+C"),
		"Invalid base64url payload" });
	bad_cases.push_back({ "invalid_b64_char_eq", sign_mc1("MC1", pack.id, "AA=="),
		"Invalid base64url payload" });
	bad_cases.push_back({ "invalid_b64_mod4_eq_1", sign_mc1("MC1", pack.id, "AAAAA"),
		"Invalid base64url payload" });
	bad_cases.push_back({ "nonzero_pad_bits_mod2", sign_mc1("MC1", pack.id, "AB"), // low 4 bits 0x1
		"Invalid base64url payload" });
	bad_cases.push_back({ "nonzero_pad_bits_mod3", sign_mc1("MC1", pack.id, "AAB"), // low 2 bits 0x1
		"Invalid base64url payload" });
	bad_cases.push_back({ "payload_exceeds_4096",
		sign_mc1("MC1", pack.id, std::string(((world::max_deck_code_payload_bytes + 3) / 3) * 4, 'A')),
		"payload exceeds maximum size" });
	bad_cases.push_back({ "truncated_varint_single", sign_mc1_bytes(pack.id, { 0x80 }),
		"Truncated or invalid varint" });
	bad_cases.push_back({ "truncated_varint_count",
		sign_mc1_bytes(pack.id, { static_cast<std::uint8_t>(unit_idx), 0x80 }),
		"Truncated or invalid varint" });
	{
		std::vector<std::uint8_t> over64(11u, 0x80u);
		over64.back() = 0x02u;
		bad_cases.push_back({ "varint_over_64_bits", sign_mc1_bytes(pack.id, over64),
			"Truncated or invalid varint" });
	}
	{
		std::vector<std::uint8_t> oob;
		test_append_varint(oob, pack.cards.size());
		test_append_varint(oob, 1);
		bad_cases.push_back({ "oob_card_index", sign_mc1_bytes(pack.id, oob),
			"out-of-range card index" });
	}
	{
		std::vector<std::uint8_t> tok;
		test_append_varint(tok, token_idx);
		test_append_varint(tok, 1);
		bad_cases.push_back({ "token_card_index", sign_mc1_bytes(pack.id, tok),
			"invalid token card" });
	}
	{
		std::vector<std::uint8_t> zero_cnt;
		test_append_varint(zero_cnt, unit_idx);
		test_append_varint(zero_cnt, 0);
		bad_cases.push_back({ "count_zero", sign_mc1_bytes(pack.id, zero_cnt),
			"invalid count" });
	}
	{
		std::vector<std::uint8_t> over_cap;
		test_append_varint(over_cap, plains_idx);
		test_append_varint(over_cap, static_cast<std::uint64_t>(deck_cap) + 1u);
		bad_cases.push_back({ "count_over_cap", sign_mc1_bytes(pack.id, over_cap),
			"invalid count" });
	}
	{
		std::vector<std::uint8_t> sum_over;
		test_append_varint(sum_over, plains_idx);
		test_append_varint(sum_over, 200);
		test_append_varint(sum_over, unit_idx);
		test_append_varint(sum_over, 100);
		bad_cases.push_back({ "cumulative_sum_over_cap", sign_mc1_bytes(pack.id, sum_over),
			"exceeds maximum total card count (250)" });
	}
	{
		std::vector<std::uint8_t> same_card_sum_over;
		test_append_varint(same_card_sum_over, plains_idx);
		test_append_varint(same_card_sum_over, 200);
		test_append_varint(same_card_sum_over, plains_idx);
		test_append_varint(same_card_sum_over, 100);
		bad_cases.push_back({ "cumulative_sum_same_card_over_cap",
			sign_mc1_bytes(pack.id, same_card_sum_over),
			"exceeds maximum total card count (250)" });
	}
	{
		// Single-entry cap (<= max_total_deck_cards_cap = 10000) prevents signed int sum overflow
		// before cumulative addition; INT_MAX is therefore rejected by the per-entry count guard.
		std::vector<std::uint8_t> int_max_over;
		test_append_varint(int_max_over, plains_idx);
		test_append_varint(int_max_over, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
		test_append_varint(int_max_over, unit_idx);
		test_append_varint(int_max_over, 1);
		bad_cases.push_back({ "int_max_count_rejected", sign_mc1_bytes(pack.id, int_max_over),
			"invalid count" });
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
		{ "w_0", 2 },
		{ "w_0", 1 },
		{ "w_0", -3 },
		{ "tok_w", 2 },
		{ "nonexistent", 4 },
		{ "plains", 5 },
		{ "plains", 5 },
	});
	const auto dedup = world::decode_deck_code(dedup_code, pack);
	REQUIRE(dedup.ok);
	REQUIRE(dedup.entries.size() == 2);
	int w0_count = 0;
	int plains_count = 0;
	for (const auto& e : dedup.entries)
	{
		if (e.card_id == "w_0") w0_count = e.count;
		if (e.card_id == "plains") plains_count = e.count;
	}
	CHECK(w0_count == 3);
	CHECK(plains_count == 10);

	// INT_MAX saturation in encode_deck_code does not overflow (decode rejects > cap).
	const std::string sat_code = world::encode_deck_code(pack, {
		{ "plains", std::numeric_limits<int>::max() },
		{ "plains", 5 },
	});
	CHECK_FALSE(world::decode_deck_code(sat_code, pack).ok);

	// import_deck_code_clamped: dual lands are capped by owned/max_copies, basics are unlimited up to deck_cap.
	world::PackData dual_pack = pack;
	rules::CardDef dual;
	dual.id = "dual_wr";
	dual.name = "Sun Forge";
	dual.type = rules::CardType::land;
	dual.rarity = rules::CardRarity::rare;
	dual.produces_colors = { rules::ManaColor::white, rules::ManaColor::red };
	dual_pack.cards.push_back(dual);
	std::size_t dual_idx = dual_pack.cards.size() - 1;
	world::CampaignSave save = world::make_new_game_save(dual_pack, "starter_w");
	save.collection["dual_wr"] = 2; // own only 2 duals
	std::vector<std::uint8_t> land_bytes;
	test_append_varint(land_bytes, dual_idx);
	test_append_varint(land_bytes, 4);
	test_append_varint(land_bytes, plains_idx);
	test_append_varint(land_bytes, 246);
	const auto imported = world::import_deck_code_clamped(
		sign_mc1_bytes(dual_pack.id, land_bytes), save, dual_pack);
	REQUIRE(imported.ok);
	CHECK(imported.clamped_copies == 2); // dual clamped 4 -> 2
	CHECK(imported.total_imported == 248); // 2 dual + 246 basic plains
	CHECK(imported.missing_cards == 0);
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
		{ "cup", world::BountyKind::win_cup_round, "", 1, 0, 45, false },
		{ "lim", world::BountyKind::play_limited_match, "", 1, 0, 40, false },
		{ "rem", world::BountyKind::win_rematch, "", 1, 0, 50, false },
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

	// Advance streak to 5, then claim_completed_bounties claims slots 1 & 2 hitting milestone 6 (+100).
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
	save.active_bounties[0] = { "m10", world::BountyKind::win_duels, "", 1, 1, 35, true };
	const auto c10 = world::claim_bounty(save, 0);
	REQUIRE(c10.claimed);
	CHECK(c10.milestone_bonus_currency == 200);
	CHECK(c10.hit_milestone == 10);
	CHECK(save.bounty_streak == 10);
}

TEST_CASE("booster slot filters, pity timers, singles_pricing, and open_boosters_bulk")
{
	world::PackData pack = make_progression_pack();
	rules::CardDef dual;
	dual.id = "dual_wr";
	dual.name = "Ridge";
	dual.type = rules::CardType::land;
	dual.rarity = rules::CardRarity::common;
	dual.produces_colors = { rules::ManaColor::white, rules::ManaColor::red };
	pack.cards.push_back(dual);
	rules::CardDef dual_bg;
	dual_bg.id = "dual_bg";
	dual_bg.name = "Bog";
	dual_bg.type = rules::CardType::land;
	dual_bg.rarity = rules::CardRarity::common;
	dual_bg.produces_colors = { rules::ManaColor::black, rules::ManaColor::green };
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

	world::BoosterSlot slot_rw_strict{ rules::CardRarity::common, 1, { rules::ManaColor::red }, false, false };
	world::BoosterSlot slot_rw_open{ rules::CardRarity::common, 1, { rules::ManaColor::red }, true, true };
	CHECK_FALSE(world::card_matches_booster_slot(*plains, slot_rw_open)); // basics always excluded
	CHECK_FALSE(world::card_matches_booster_slot(dual, slot_rw_strict));
	CHECK(world::card_matches_booster_slot(dual, slot_rw_open));
	CHECK_FALSE(world::card_matches_booster_slot(dual_bg, slot_rw_open));
	CHECK_FALSE(world::card_matches_booster_slot(*c_c, slot_rw_strict));
	CHECK(world::card_matches_booster_slot(*c_c, slot_rw_open));

	// Singles pricing override, disable via 0, and disable via purchasable_single=false.
	pack.singles_pricing = { 30, 90, 200 };
	pack.cards[1].single_price = -1; // w_c common default
	CHECK(world::single_card_price(pack, pack.cards[1]) == 30);
	pack.cards[2].single_price = 55; // r_c explicit override
	CHECK(world::single_card_price(pack, pack.cards[2]) == 55);
	pack.cards[3].single_price = 0; // u_u disabled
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
		{ rules::CardRarity::uncommon, 1, {} },
		{ rules::CardRarity::rare, 1, {} },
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
			std::array<std::vector<std::string>, world::limited_seat_count> before = run.current_packs;
			// Determine expected packs left after seat 0 picks index 0; verify seat routing direction.
			REQUIRE(world::make_draft_pick(run, pack, 0));
			REQUIRE(run.pack_index == p);
			REQUIRE(run.pick_index == 1);

			const bool pass_left = (p % 2) == 0;
			const std::size_t source_for_seat0 = pass_left ? 3u : 1u;
			// Every card remaining in seat 0's new pack must come from source_for_seat0's pack before pick 0.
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
		const std::vector<std::string> choices = { "tie_0", "tie_1", "tie_2", "tie_3" };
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

	SUBCASE("rejection of bad draft picks, pool overages (creature & dual land), and premature confirms")
	{
		world::PackData dual_pack = pack;
		rules::CardDef dual;
		dual.id = "dual_wu";
		dual.name = "Azor Verge";
		dual.type = rules::CardType::land;
		dual.rarity = rules::CardRarity::common;
		dual.produces_colors = { rules::ManaColor::white, rules::ManaColor::blue };
		dual_pack.cards.push_back(dual);

		world::LimitedRunState draft = world::start_draft_run(dual_pack, 55ULL);
		CHECK_FALSE(world::make_draft_pick(draft, dual_pack, 999)); // out of range
		std::string err;
		CHECK_FALSE(world::confirm_limited_deck(draft, dual_pack, { { "plains", 12 } }, &err));
		CHECK_FALSE(err.empty());
		CHECK(draft.stage == world::LimitedStage::drafting);

		world::LimitedRunState sealed = world::start_sealed_run(dual_pack, 55ULL);
		CHECK_FALSE(world::make_draft_pick(sealed, dual_pack, 0)); // wrong format/stage

		// Explicit pool with 1 creature and 1 dual land.
		sealed.player_pool = { "w_0", "dual_wu" };
		// Creature overage rejected.
		err.clear();
		CHECK_FALSE(world::confirm_limited_deck(sealed, dual_pack, { { "w_0", 2 }, { "plains", 10 } }, &err));
		CHECK(err.find("copies") != std::string::npos);
		// Dual land overage rejected.
		err.clear();
		CHECK_FALSE(world::confirm_limited_deck(sealed, dual_pack, { { "dual_wu", 2 }, { "plains", 10 } }, &err));
		CHECK(err.find("copies") != std::string::npos);
		// Under min_deck_size rejected.
		err.clear();
		CHECK_FALSE(world::confirm_limited_deck(sealed, dual_pack, { { "w_0", 1 }, { "plains", 5 } }, &err));
		CHECK(err.find("minimum") != std::string::npos);
		// Zero count, unknown card, token card rejected.
		CHECK_FALSE(world::confirm_limited_deck(sealed, dual_pack, { { "w_0", 0 }, { "plains", 12 } }, &err));
		CHECK_FALSE(world::confirm_limited_deck(sealed, dual_pack, { { "ghost", 1 }, { "plains", 12 } }, &err));
		CHECK_FALSE(world::confirm_limited_deck(sealed, dual_pack, { { "tok_w", 1 }, { "plains", 12 } }, &err));
		// Unlimited basic lands allowed alongside exact pool copies.
		sealed.player_deck = { { "w_0", 1 }, { "dual_wu", 1 }, { "plains", 10 } };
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

TEST_CASE("P1 Booster zero-mutation failures, mid-pack rollover, cost.colored filtering, synthesize branches")
{
	SUBCASE("nullopt zero-mutation failure on unknown ID, slot.count < 1, empty pool, locked, broke")
	{
		world::PackData pack = make_progression_pack();
		world::BoosterDef zero_slot;
		zero_slot.id = "zero_slot";
		zero_slot.name = "Zero";
		zero_slot.price = 10;
		zero_slot.slots = { { rules::CardRarity::common, 0, {} } };
		pack.boosters.push_back(zero_slot);

		world::BoosterDef empty_pool;
		empty_pool.id = "empty_pool";
		empty_pool.name = "Empty";
		empty_pool.price = 10;
		empty_pool.slots = { { rules::CardRarity::rare, 1, { rules::ManaColor::green } } };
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
		CHECK_FALSE(world::open_booster(save, pack, "tide_pack", 1ULL, true).has_value()); // badge locked
		CHECK_FALSE(world::open_booster(save, pack, "ember_pack", 1ULL, true).has_value()); // insufficient funds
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
		pack.duplicate_refund = { 10, 25, 50 };
		pack.crafting_shards.refund_common = 7;

		world::BoosterDef single_red;
		single_red.id = "red_only";
		single_red.name = "Red Only";
		single_red.price = 60;
		single_red.slots = { { rules::CardRarity::common, 3, { rules::ManaColor::red } } };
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

		const world::BoosterSlot red_strict{ rules::CardRarity::common, 1, { rules::ManaColor::red }, false, false };
		const world::BoosterSlot red_colorless{ rules::CardRarity::common, 1, { rules::ManaColor::red }, true, false };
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

TEST_CASE("P1 10-kind BountyKind matrix, negative clamping, and isolated Achievement gates")
{
	SUBCASE("full 10-kind BountyKind matrix, negative clamping, pre-completed skip, and OOB reroll")
	{
		std::uint64_t seed = 4242ULL;
		bool reroll = true;
		auto run_single = [&](world::BountyKind kind, int target, const world::BountyMatchReport& rep)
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
		std::vector<world::ActiveBounty> board = { done };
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

	SUBCASE("isolated Achievement negative win-gating, flashback/saga tactician, odd collector_50, streak fallback")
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

TEST_CASE("P1 negative validate_pack and exhaustive validate_puzzle invariants")
{
	SUBCASE("negative validate_pack rules, abilities, modal/saga, bad hex, duplicates, and Wave 2A catalogs")
	{
		// Multi-target >1 cap in effects, modal_options, saga_chapters, triggers.
		{
			world::PackData p = make_wave2_pack();
			rules::CardDef c;
			c.id = "multi_t";
			c.name = "Multi";
			c.type = rules::CardType::sorcery;
			c.effects = {
				{ rules::EffectKind::deal_damage, 1, 0, 0, rules::EffectTarget::any },
				{ rules::EffectKind::bounce_creature, 0, 0, 0, rules::EffectTarget::creature },
			};
			p.cards.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// modal_options > 4, empty label, both/neither effect+effects.
		{
			world::PackData p = make_wave2_pack();
			rules::CardDef m;
			m.id = "bad_modal";
			m.name = "Modal";
			m.type = rules::CardType::instant;
			for (int i = 0; i < 5; ++i)
			{
				m.modal_options.push_back({ "Opt", { { rules::EffectKind::gain_life, 1 } } });
			}
			p.cards.push_back(m);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			m.modal_options.resize(2);
			m.modal_options[0].label.clear();
			p.cards.back() = m;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			m.modal_options[0].label = "A";
			m.modal_options[0].effects.clear();
			p.cards.back() = m;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// saga empty label & effect+effects & neither.
		{
			world::PackData p = make_wave2_pack();
			rules::CardDef s;
			s.id = "bad_saga";
			s.name = "Saga";
			s.type = rules::CardType::enchantment;
			s.saga_chapters = { { 1, "", { { rules::EffectKind::gain_life, 1 } } } };
			p.cards.push_back(s);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			s.saga_chapters[0].label = "I";
			s.saga_chapters[0].effects.clear();
			p.cards.back() = s;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// activated_abilities on land, negative generic/colored cost, empty label.
		{
			world::PackData p = make_wave2_pack();
			rules::ActivatedAbilityDef ab;
			ab.label = "Tap";
			ab.effects = { {  rules::EffectKind::gain_life, 1  } };
			p.cards[0].activated_abilities.push_back(ab);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			ab.label.clear();
			p.cards[5].activated_abilities.push_back(ab);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			ab.label = "NegGen";
			ab.mana_cost.generic = -1;
			p.cards[5].activated_abilities.push_back(ab);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			ab.mana_cost.generic = 0;
			ab.mana_cost.colored[0] = -1;
			p.cards[5].activated_abilities.push_back(ab);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// static_buffs, cost_modifiers, static_rules restrictions.
		{
			world::PackData p = make_wave2_pack();
			rules::StaticBuffDef buff;
			buff.power_delta = 1;
			p.cards[0].static_buffs.push_back(buff); // land
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			rules::CardDef aura = *world::find_card(p, "pacify");
			aura.static_buffs.push_back(buff);
			p.cards.push_back(aura);
			p.cards.back().id = "aura_buff";
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			rules::CostModifierDef cm;
			cm.generic_delta = 0;
			p.cards[5].cost_modifiers.push_back(cm);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			cm.generic_delta = -1;
			cm.scale_per_matching_permanent = false;
			cm.scale_subtype = "Knight";
			p.cards[5].cost_modifiers.push_back(cm);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			p.cards[5].static_rules.push_back(rules::StaticRuleDef{}); // empty rule
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
		// missing mana_color, toughness < 1, duplicate IDs, bad hex.
		{
			world::PackData p = make_wave2_pack();
			rules::CardDef mana_sp;
			mana_sp.id = "no_col";
			mana_sp.name = "NoCol";
			mana_sp.type = rules::CardType::instant;
			mana_sp.effects = { {  rules::EffectKind::add_mana, 1  } };
			p.cards.push_back(mana_sp);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			p.cards[5].toughness = 0;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_wave2_pack();
			p.cards.push_back(p.cards[5]); // duplicate card ID
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			for (const char* bad_hex : { "#112233", "12345", "zzzzzz" })
			{
				p = make_wave2_pack();
				p.palette.bg_hex = bad_hex;
				CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
			}
		}
		// Wave 2A room reachability, economy bounds, and catalog rejections.
		{
			world::PackData p = make_progression_pack();
			world::RoomLayoutDef room;
			room.theme_hex = "badhex";
			p.clubs[0].room = room;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			room = {};
			room.grid = {
				"#########",
				"#...#..N#",
				"#...#...#",
				"#...#...#",
				"#...#...#",
				"#...#...#",
				"#...#...#",
				"####D####",
			};
			p.clubs[0].room = room; // N is walled off from D
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			p.crafting_shards.cost_common = -1;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			p.shop_deals.deal_count = 9;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			p.shop_deals.discount_percent = 91;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			p.shop_deals.refresh_interval_duels = 0;
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			world::AchievementDef built_in_collision;
			built_in_collision.id = "first_win";
			built_in_collision.name = "Dup";
			built_in_collision.predicate = world::ProgressionPredicate{ world::PredicateMetric::wins, 1 };
			p.pack_achievements.push_back(built_in_collision);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			world::AchievementDef no_pred;
			no_pred.id = "custom_no_pred";
			no_pred.name = "No Pred";
			p.pack_achievements.push_back(no_pred);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

			p = make_progression_pack();
			world::LimitedCubeDef bad_cube;
			bad_cube.id = "dup_cube";
			bad_cube.name = "Dup Cube";
			bad_cube.singleton = true;
			bad_cube.card_ids = { "w_c", "w_c" };
			p.limited_cubes.push_back(bad_cube);
			CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		}
	}

	SUBCASE("exhaustive negative world::validate_puzzle battlefield/token/attachment invariants")
	{
		std::vector<rules::CardDef> cards;
		rules::CardDef land;
		land.id = "p_land";
		land.name = "Land";
		land.type = rules::CardType::land;
		land.produces_colors = { rules::ManaColor::white };
		cards.push_back(land);

		rules::CardDef creature;
		creature.id = "p_crit";
		creature.name = "Crit";
		creature.type = rules::CardType::creature;
		creature.power = 2;
		creature.toughness = 2;
		cards.push_back(creature);

		rules::CardDef instant;
		instant.id = "p_inst";
		instant.name = "Inst";
		instant.type = rules::CardType::instant;
		cards.push_back(instant);

		rules::CardDef tok;
		tok.id = "p_tok";
		tok.name = "Tok";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.power = 1;
		tok.toughness = 1;
		cards.push_back(tok);

		rules::CardDef aura;
		aura.id = "p_aura";
		aura.name = "Aura";
		aura.type = rules::CardType::enchantment;
		aura.is_aura = true;
		cards.push_back(aura);

		rules::CardDef equip;
		equip.id = "p_equip";
		equip.name = "Equip";
		equip.type = rules::CardType::artifact;
		equip.is_equipment = true;
		cards.push_back(equip);

		auto base = []()
		{
			world::PuzzleDef p;
			p.id = "puz_ok";
			p.title = "Valid";
			p.reward_currency = 25;
			p.turn_limit = 1;
			p.starting_phase = rules::Phase::main_1;
			p.player.life = 10;
			p.opponent.life = 10;
			return p;
		};
		CHECK_NOTHROW(world::validate_puzzle(base(), cards));

		auto expect_bad = [&](std::string_view label, auto mutator)
		{
			CAPTURE(label);
			world::PuzzleDef p = base();
			mutator(p);
			CHECK_THROWS_AS(world::validate_puzzle(p, cards), std::runtime_error);
		};

		expect_bad("empty_id", [](world::PuzzleDef& p) { p.id.clear(); });
		expect_bad("empty_title", [](world::PuzzleDef& p) { p.title.clear(); });
		expect_bad("neg_reward", [](world::PuzzleDef& p) { p.reward_currency = -1; });
		expect_bad("zero_turn_limit", [](world::PuzzleDef& p) { p.turn_limit = 0; });
		expect_bad("neg_par_actions", [](world::PuzzleDef& p) { p.par_actions = -1; });
		expect_bad("empty_hint_entry", [](world::PuzzleDef& p) { p.hints = { "ok", "" }; });
		expect_bad("mulligan_phase", [](world::PuzzleDef& p) { p.starting_phase = rules::Phase::mulligan; });
		expect_bad("player_life_zero", [](world::PuzzleDef& p) { p.player.life = 0; });
		expect_bad("opp_life_neg", [](world::PuzzleDef& p) { p.opponent.life = -3; });
		expect_bad("token_in_hand", [](world::PuzzleDef& p) { p.player.hand = { "p_tok" }; });
		expect_bad("token_in_graveyard", [](world::PuzzleDef& p) { p.opponent.graveyard = { "p_tok" }; });
		expect_bad("token_in_library", [](world::PuzzleDef& p) { p.player.library = { "p_tok" }; });
		expect_bad("unknown_in_hand", [](world::PuzzleDef& p) { p.player.hand = { "missing" }; });
		expect_bad("empty_in_hand", [](world::PuzzleDef& p) { p.player.hand = { "" }; });
		expect_bad("empty_bf_id", [](world::PuzzleDef& p) { p.player.battlefield.push_back({ "" }); });
		expect_bad("unknown_bf_id", [](world::PuzzleDef& p) { p.player.battlefield.push_back({ "missing" }); });
		expect_bad("instant_on_bf", [](world::PuzzleDef& p) { p.player.battlefield.push_back({ "p_inst" }); });
		expect_bad("neg_counters", [](world::PuzzleDef& p) {
			world::PuzzlePermanentSetup s; s.card_id = "p_crit"; s.plus_one_counters = -1;
			p.player.battlefield = { s };
		});
		expect_bad("neg_damage", [](world::PuzzleDef& p) {
			world::PuzzlePermanentSetup s; s.card_id = "p_crit"; s.damage = -1;
			p.player.battlefield = { s };
		});
		expect_bad("attach_lt_neg1", [](world::PuzzleDef& p) {
			world::PuzzlePermanentSetup s; s.card_id = "p_aura"; s.attached_to_index = -2;
			p.player.battlefield = { s };
		});
		expect_bad("attach_oob", [](world::PuzzleDef& p) {
			world::PuzzlePermanentSetup s; s.card_id = "p_aura"; s.attached_to_index = 1;
			p.player.battlefield = { s };
		});
		expect_bad("attach_self", [](world::PuzzleDef& p) {
			world::PuzzlePermanentSetup s; s.card_id = "p_aura"; s.attached_to_index = 0;
			p.player.battlefield = { s };
		});
		expect_bad("attach_non_aura_equip", [](world::PuzzleDef& p) {
			p.player.battlefield = { { "p_crit" }, { "p_crit", false, false, 0, 0, 0, false } };
		});
		expect_bad("attach_to_attached", [](world::PuzzleDef& p) {
			p.player.battlefield = {
				{ "p_crit" },
				{ "p_aura", false, false, 0, 0, 0, false },
				{ "p_equip", false, false, 0, 0, 1, false },
			};
		});
		expect_bad("attach_to_land", [](world::PuzzleDef& p) {
			p.player.battlefield = {
				{ "p_land" },
				{ "p_equip", false, false, 0, 0, 0, false },
			};
		});

		// Valid aura + equip attached to creature passes and folds cleanly in to_rules_puzzle_spec.
		world::PuzzleDef good = base();
		good.player.battlefield = {
			{ "p_crit" },
			{ "p_aura", false, false, 0, 0, 0, false },
			{ "p_equip", false, false, 0, 0, 0, false },
			{ "p_tok", false, false, 0, 0, -1, true },
		};
		CHECK_NOTHROW(world::validate_puzzle(good, cards));
		const rules::PuzzleSpec spec = world::to_rules_puzzle_spec(good);
		REQUIRE(spec.player.battlefield.size() == 2);
		CHECK(spec.player.battlefield[0].attached_card_ids == std::vector<std::string>{ "p_aura", "p_equip" });
		CHECK(spec.player.battlefield[1].is_token);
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
		{ "plains", 8 },
		{ "w_0", 2 },
		{ "w_1", 2 },
	};
	custom.sideboard = {
		{ "w_0", 2 },
		{ "w_2", 2 },
	};
	const auto valid_res = world::validate_custom_deck(custom, save, pack);
	CHECK(valid_res.valid);
	CHECK(valid_res.total_cards == 12);
	CHECK(valid_res.sideboard_cards == 4);
	CHECK(world::compute_deck_stats(custom, pack).sideboard_cards == 4);

	// Joint copy cap (main 3 + sb 2 = 5 > max_copies 4) rejected.
	world::CustomDeck over_joint = custom;
	over_joint.entries = { { "plains", 7 }, { "w_0", 3 }, { "w_1", 2 } };
	over_joint.sideboard = { { "w_0", 2 } };
	CHECK_FALSE(world::validate_custom_deck(over_joint, save, pack).valid);

	// Sideboard > 15 rejected; sanitize_save trims sideboard to 15.
	world::CustomDeck over_sb = custom;
	over_sb.sideboard = { { "plains", 16 } };
	CHECK_FALSE(world::validate_custom_deck(over_sb, save, pack).valid);
	save.custom_decks[11] = over_sb;
	world::sanitize_save(save, pack);
	CHECK(save.custom_decks[11].sideboard.size() == 1);
	CHECK(save.custom_decks[11].sideboard[0].count == static_cast<int>(world::max_sideboard_cards));

	// MC2 round-trip via encode_deck_code(pack, custom) and metadata sanitization.
	custom.name = "Deck\n\tWith\x7F" "CtrlName_ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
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
	CHECK(imp.missing_cards == 1);  // w_2

	// MC1 backward compatibility still reports version == 1 and empty sideboard.
	const std::string mc1 = world::encode_deck_code(pack, custom.entries);
	const auto dec1 = world::decode_deck_code(mc1, pack);
	REQUIRE(dec1.ok);
	CHECK(dec1.version == 1);
	CHECK(dec1.sideboard.empty());

	// Adversarial MC2 payload checks.
	auto sign_mc2 = [&](const std::vector<std::uint8_t>& bytes)
	{
		return sign_mc1("MC2", pack.id, test_base64url_encode(bytes));
	};
	CHECK_FALSE(world::decode_deck_code(sign_mc2({}), pack).ok); // truncated main count
	CHECK_FALSE(world::decode_deck_code(sign_mc2({ 0, 16 }), pack).ok); // sb count > 15
	CHECK_FALSE(world::decode_deck_code(sign_mc2({ 0, 0 }), pack).ok); // truncated flags
	CHECK_FALSE(world::decode_deck_code(sign_mc2({ 0, 0, 2 }), pack).ok); // unknown flag bit
	CHECK_FALSE(world::decode_deck_code(sign_mc2({ 0, 0, 1, 2, 'A' }), pack).ok); // truncated name
	CHECK_FALSE(world::decode_deck_code(sign_mc2({ 0, 0, 1, 1, 0x0A }), pack).ok); // ctrl char in name
	CHECK_FALSE(world::decode_deck_code(sign_mc2({ 0, 0, 0, 99 }), pack).ok); // trailing byte
}

TEST_CASE("Wave 2 crafting shards, salvage, rotating deals, cosmetics, foils, keeper limited, and cubes")
{
	world::PackData pack = make_wave2_pack();
	pack.crafting_shards = { 5, 15, 40, 20, 60, 160 };
	pack.shop_deals = { 3, 25, 2, 30 };
	pack.foil_pricing = { 100, 250, 500 };
	pack.limited_entry_fees = { 200, 250 };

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
	cube.card_ids = { "w_0", "u_0", "b_0", "r_0", "g_0" };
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

	save.equipped_playmat_id = "back_pro"; // wrong kind + locked
	save.equipped_card_back_id = "back_pro"; // locked
	save.unlocked_cosmetic_ids.push_back("ghost_cosmetic");
	save.foil_card_ids = { "plains", "tok_w", "w_0", "w_0" };
	world::sanitize_save(save, pack);
	CHECK(save.equipped_playmat_id.empty());
	CHECK(save.equipped_card_back_id.empty());
	CHECK(save.unlocked_cosmetic_ids == std::vector<std::string>{ "mat_gold" });
	CHECK(save.foil_card_ids == std::vector<std::string>{ "w_0" });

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
	CHECK_FALSE(world::start_limited_run_with_entry(save, pack, world::LimitedFormat::sealed, 7ULL, true, "mini_cube").has_value());
	CHECK(save.currency == 249);

	save.currency = 500;
	auto ksealed = world::start_limited_run_with_entry(save, pack, world::LimitedFormat::sealed, 7ULL, true, "mini_cube");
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

	auto kdraft = world::start_limited_run_with_entry(save, pack, world::LimitedFormat::draft, 8ULL, true, "mini_cube");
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

	CHECK_FALSE(world::export_limited_deck_to_slot(save, pack, *kdraft, world::max_custom_deck_slots).ok);
	kdraft->player_deck = { { "plains", 10 }, { "g_0", 2 } };
	save.collection.erase("g_0");
	const auto exp = world::export_limited_deck_to_slot(save, pack, *kdraft, 3, "Cube Export");
	CHECK(exp.ok);
	CHECK(exp.slot_index == 3);
	CHECK(exp.total_cards == 12);
	CHECK(exp.missing_cards == 2);
}

TEST_CASE("Wave 2 rivals, dialogue precedence, quests, pack achievements/bounties, puzzle hints/par, auto-build")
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
		{ world::DialogueTrigger::first_meet, "First meet" },
		{ world::DialogueTrigger::after_win, "After win" },
		{ world::DialogueTrigger::after_loss, "After loss" },
		{ world::DialogueTrigger::after_badge, "After badge" },
		{ world::DialogueTrigger::after_champion, "After champ" },
		{ world::DialogueTrigger::active_quest, "Quest active" },
		{ world::DialogueTrigger::rematch, "Rematch variant" },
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
		{ "kora_s0", 0, 0, false, "club_1", "starter_w", std::nullopt, 50, "ember_pack", "Hi 0", "", "", {}, "" },
		{ "kora_s1", 1, 1, true, "citadel", "starter_w", std::nullopt, 100, "", "Hi 1", "", "", {}, "" },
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
	quest.objective = { world::PredicateMetric::win_duel, 1, std::nullopt, std::nullopt, "", "club_1", "c1_m1", "" };
	quest.reward_currency = 75;
	quest.reward_booster_id = "ember_pack";
	quest.reward_cosmetic_id = "q_mat";
	quest.unlocks_npc_id = "secret_ace";
	pack.quests.push_back(quest);

	world::AchievementDef pack_ach;
	pack_ach.id = "pack_win_1";
	pack_ach.name = "Pack Win";
	pack_ach.reward_currency = 40;
	pack_ach.predicate = world::ProgressionPredicate{ world::PredicateMetric::defeat_npc, 1, std::nullopt, std::nullopt, "", "", "c1_m1", "" };
	pack.pack_achievements.push_back(pack_ach);

	world::BountyTemplateDef pack_tpl;
	pack_tpl.id = "tpl_white_win";
	pack_tpl.kind = world::BountyKind::win_duels;
	pack_tpl.label = "Win with White";
	pack_tpl.target_value = 1;
	pack_tpl.reward_currency = 65;
	pack_tpl.predicate = world::ProgressionPredicate{ world::PredicateMetric::win_with_color, 1, std::nullopt, rules::ManaColor::white, "", "", "", "" };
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
	CHECK(world::resolved_puzzle_hints(puz) == std::vector<std::string>{ "Legacy hint" });
	pack.puzzles[0].hints = { "Hint 1", "Hint 2" };
	CHECK(world::resolved_puzzle_hints(pack.puzzles[0]) == std::vector<std::string>{ "Hint 1", "Hint 2" });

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
	CHECK(prog.quests.newly_completed_ids == std::vector<std::string>{ "q_club1" });
	CHECK(prog.quests.unlocked_cosmetic_ids == std::vector<std::string>{ "q_mat" });
	CHECK(world::is_npc_unlocked(save, pack, "club_1", "secret_ace"));
	CHECK(world::merged_achievements(pack.pack_achievements).size() == 19);
	CHECK(world::find_achievement("pack_win_1", pack.pack_achievements) != nullptr);
	CHECK(std::find(save.unlocked_achievement_ids.begin(), save.unlocked_achievement_ids.end(), "pack_win_1") != save.unlocked_achievement_ids.end());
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
	const world::CustomDeck auto_deck = world::auto_build_constructed_deck(
		save, pack, { rules::ManaColor::white }, "Mono Auto");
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

	// Shortage fallback: only 1 blue card owned (< min_non_land_target = 2) falls back to full pool.
	world::CampaignSave auto_save = save;
	auto_save.collection["u_u"] = 1;
	const world::CustomDeck fallback_blue = world::auto_build_constructed_deck(
		auto_save, pack, { rules::ManaColor::blue }, "Fallback Blue");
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
	const world::CustomDeck fallback_green = world::auto_build_constructed_deck(
		save, pack, { rules::ManaColor::green }, "Fallback Green");
	CHECK(world::validate_custom_deck(fallback_green, save, pack).valid);
	CHECK_FALSE(fallback_green.entries.empty());

	// Undersized deck suggestion adds the only owned on-color card (w_c).
	world::CustomDeck starter_like;
	starter_like.entries = { { "plains", 2 }, { "w_c", 1 } };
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
	upg_dual.produces_colors = { rules::ManaColor::white, rules::ManaColor::red };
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
	full_deck.entries = { { "plains", 2 }, { "w_weak", 1 }, { "wr_r", 1 } };
	const auto full_suggestions = world::suggest_deck_upgrades(full_deck, upg_save, upg_pack, 5);
	REQUIRE(full_suggestions.size() == 2);
	CHECK(full_suggestions[0].add_card_id == "w_strong");
	CHECK(full_suggestions[0].remove_card_id == "w_weak");
	CHECK(full_suggestions[0].score_delta == 61);
	CHECK(full_suggestions[1].add_card_id == "dual_wr");
	CHECK(full_suggestions[1].remove_card_id == "plains");
	CHECK(full_suggestions[1].score_delta == 30);
}

TEST_CASE("Wave 2B purchased_shop_deals, salvage_card_copies, foil_upgrade cosmetics, Limited payouts, cube dedup, and casual_assist")
{
	SUBCASE("purchased_shop_deals enforces sold_out, anti-arbitrage, slot pinning, rotation reset, and sanitize_save")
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
		pack.crafting_shards = { 5, 15, 40, 20, 60, 160 };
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
		CHECK(world::shop_deal_key(world::ShopDealKind::single_card, single_id) == "single_card:" + single_id);
		CHECK(world::shop_deal_key(world::ShopDealKind::booster, booster_id) == "booster:" + booster_id);
		CHECK_FALSE(world::is_shop_deal_purchased(save, initial[0]));

		// Put single at max_copies_per_card - 1 so buying it hits max copies and exercises slot pinning.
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
		save.purchased_shop_deals.push_back(world::shop_deal_key(world::ShopDealKind::single_card, single_id));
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

	SUBCASE("salvage_card_copies clamps to owned, erases at zero, rejects invalid, and pays coins + shards")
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
			world::CosmeticDef c{ "m1", "Mat", "", world::CosmeticKind::playmat, 50, 0, "", "", "", "", false, "w_c" };
			bad.cosmetics.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(bad), std::runtime_error);
		}
		{
			world::PackData bad = pack;
			world::CosmeticDef c{ "f1", "Foil", "", world::CosmeticKind::foil_upgrade, 50, 0, "", "", "", "", false, "missing" };
			bad.cosmetics.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(bad), std::runtime_error);
		}
		{
			world::PackData bad = pack;
			world::CosmeticDef c{ "f2", "Foil", "", world::CosmeticKind::foil_upgrade, 50, 0, "", "", "", "", false, "tok_w" };
			bad.cosmetics.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(bad), std::runtime_error);
		}
		{
			world::PackData bad = pack;
			world::CosmeticDef c{ "f3", "Foil", "", world::CosmeticKind::foil_upgrade, 50, 0, "", "", "", "", false, "plains" };
			bad.cosmetics.push_back(c);
			CHECK_THROWS_AS(world::validate_pack(bad), std::runtime_error);
		}

		// Valid targeted, untargeted, default-unlocked, and quest-reward foil cosmetics.
		pack.cosmetics.push_back({ "foil_u", "Foil Owl", "", world::CosmeticKind::foil_upgrade, 60, 0, "", "", "", "", false, "u_u" });
		pack.cosmetics.push_back({ "foil_any", "Any Foil", "", world::CosmeticKind::foil_upgrade, 40, 0, "", "", "", "", false, "" });
		pack.cosmetics.push_back({ "foil_def", "Default Foil", "", world::CosmeticKind::foil_upgrade, 0, 0, "", "", "", "", true, "r_c" });
		pack.cosmetics.push_back({ "foil_quest", "Quest Foil", "", world::CosmeticKind::foil_upgrade, 100, 0, "", "", "", "", false, "wr_r" });

		world::QuestDef fq;
		fq.id = "q_foil";
		fq.title = "Foil Quest";
		fq.club_id = "club_1";
		fq.objective = { world::PredicateMetric::win_duel, 1, std::nullopt, std::nullopt, "", "club_1", "c1_m1", "" };
		fq.reward_cosmetic_id = "foil_quest";
		pack.quests.push_back(fq);

		CHECK_NOTHROW(world::validate_pack(pack));

		world::CampaignSave save = world::make_default_save(pack);
		save.currency = 200;

		// buy_cosmetic() rejects invalid target_card_id before deducting currency.
		world::PackData unval_pack = pack;
		unval_pack.cosmetics.push_back({ "foil_bad", "Bad", "", world::CosmeticKind::foil_upgrade, 50, 0, "", "", "", "", false, "plains" });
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

	SUBCASE("Keeper vs Phantom Limited payouts, legacy std::max boost, and singleton cube epoch dedup")
	{
		CHECK(world::phantom_round_rewards == std::array<int, 3>{ 50, 80, 130 });
		CHECK(world::keeper_round_rewards == std::array<int, 3>{ 80, 120, 200 });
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
		REQUIRE(world::confirm_limited_deck(phantom, pack, world::auto_build_limited_deck(phantom, pack)));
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
		REQUIRE(world::confirm_limited_deck(keeper, pack, world::auto_build_limited_deck(keeper, pack)));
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

		// Legacy Keeper run saved with Phantom payouts boosts via std::max, preserving higher values.
		world::LimitedRunState legacy_keeper = world::start_sealed_run(pack, 13ULL, true);
		REQUIRE(world::confirm_limited_deck(legacy_keeper, pack, world::auto_build_limited_deck(legacy_keeper, pack)));
		legacy_keeper.rounds[0].reward_currency = 50;
		legacy_keeper.rounds[1].reward_currency = 80;
		legacy_keeper.rounds[2].reward_currency = 250;
		CHECK(world::apply_limited_round_result(save, pack, legacy_keeper, 1).currency_earned == 80);
		CHECK(world::apply_limited_round_result(save, pack, legacy_keeper, 1).currency_earned == 120);
		CHECK(world::apply_limited_round_result(save, pack, legacy_keeper, 1).currency_earned == 250);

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

		// Seat 2 starts at offset 8, pack_size 4 -> crosses 10-card cycle boundary; must have 0 dupes.
		const world::LimitedRunState draft = world::start_draft_run(cube_pack, 77ULL, false, "dedup_cube");
		REQUIRE(draft.current_packs[2].size() == 4);
		std::set<std::string> seat2_unique(draft.current_packs[2].begin(), draft.current_packs[2].end());
		CHECK(seat2_unique.size() == 4);

		// Sealed pool with size == cube.size() (10) contains all 10 distinct cards.
		const auto pool_exact = world::generate_sealed_pool(cube_pack, 88ULL, "dedup_cube");
		REQUIRE(pool_exact.size() == 10);
		CHECK(std::set<std::string>(pool_exact.begin(), pool_exact.end()).size() == 10);

		// Sealed pool with size > cube.size() (14) preserves size 14 and all 10 unique cards in first epoch.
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
			{ "r_s0", 0, 0, false, "club_1", "starter_w", std::nullopt, 50, "", "Hi", "", "", {}, "" },
		};
		pack.rival_arcs.push_back(arc);

		const world::NpcDef member = pack.clubs[0].npcs[0]; // rookie in club 0
		const world::NpcDef leader = pack.clubs[0].npcs[2]; // veteran
		const world::NpcDef champ = pack.clubs[1].npcs[1];  // master

		CHECK(world::effective_npc_ai_tier(0, member, false, false) == rules::AiDifficulty::rookie);
		CHECK(world::effective_npc_ai_tier(0, member, false, true) == rules::AiDifficulty::rookie);
		CHECK(world::effective_npc_ai_tier(0, leader, false, false) == rules::AiDifficulty::veteran);
		CHECK(world::effective_npc_ai_tier(0, leader, false, true) == rules::AiDifficulty::rookie);
		CHECK(world::effective_npc_ai_tier(1, champ, false, false) == rules::AiDifficulty::master);
		CHECK(world::effective_npc_ai_tier(1, champ, false, true) == rules::AiDifficulty::veteran);
		CHECK(world::effective_npc_ai_tier(0, member, true, true) == rules::AiDifficulty::veteran);

		world::CampaignSave save = world::make_default_save(pack);
		save.currency = 0;
		save.casual_assist = false;
		CHECK(world::apply_duel_result(save, pack, "club_1", "c1_m1", -1, false, {}).currency_earned == 0);
		CHECK(world::apply_rival_duel_result(save, pack, "r_assist", -1, {}).currency_earned == 0);
		CHECK(save.currency == 0);

		save.casual_assist = true;
		// Zero-activity Turn-1 concede suppresses consolation Coins.
		CHECK(world::apply_duel_result(save, pack, "club_1", "c1_m1", -1, false, {}).currency_earned == 0);
		CHECK(world::apply_rival_duel_result(save, pack, "r_assist", -1, {}).currency_earned == 0);
		CHECK(save.currency == 0);

		// Substantive campaign defeat awards consolation Coins for both regular NPC and rival.
		world::DuelTelemetry played;
		played.spells_cast = 1;
		const auto npc_loss = world::apply_duel_result(save, pack, "club_1", "c1_m1", -1, false, played);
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
			CHECK(world::apply_duel_result(save, pack, "club_1", "c1_m1", -1, false, t).currency_earned == 0);
			CHECK(world::apply_rival_duel_result(save, pack, "r_assist", -1, t).currency_earned == 0);
		}
		CHECK(save.currency == world::casual_assist_consolation_currency * 2);
	}
}

namespace
{
	world::PackData make_v4_test_pack()
	{
		world::PackData pack = make_progression_pack();
		pack.max_copies_per_card = 4;

		rules::CardDef island;
		island.id = "island";
		island.name = "Island";
		island.type = rules::CardType::land;
		island.rarity = rules::CardRarity::common;
		island.produces_colors = { rules::ManaColor::blue };
		pack.cards.push_back(island);

		rules::CardDef mountain;
		mountain.id = "mountain";
		mountain.name = "Mountain";
		mountain.type = rules::CardType::land;
		mountain.rarity = rules::CardRarity::common;
		mountain.produces_colors = { rules::ManaColor::red };
		pack.cards.push_back(mountain);

		rules::CardDef dual;
		dual.id = "dual_wr";
		dual.name = "Sunridge";
		dual.type = rules::CardType::land;
		dual.rarity = rules::CardRarity::rare;
		dual.produces_colors = { rules::ManaColor::white, rules::ManaColor::red };
		dual.enters_tapped = true;
		pack.cards.push_back(dual);

		rules::CardDef knight_a;
		knight_a.id = "knight_a";
		knight_a.name = "Knight Alpha";
		knight_a.cost = rules::parse_mana_cost("1W");
		knight_a.type = rules::CardType::creature;
		knight_a.rarity = rules::CardRarity::common;
		knight_a.subtypes = { "Knight" };
		knight_a.power = 2;
		knight_a.toughness = 2;
		pack.cards.push_back(knight_a);

		rules::CardDef knight_b;
		knight_b.id = "knight_b";
		knight_b.name = "Knight Beta";
		knight_b.cost = rules::parse_mana_cost("2W");
		knight_b.type = rules::CardType::creature;
		knight_b.rarity = rules::CardRarity::uncommon;
		knight_b.subtypes = { "knight" };
		knight_b.power = 3;
		knight_b.toughness = 2;
		pack.cards.push_back(knight_b);

		rules::CardDef knight_c;
		knight_c.id = "knight_c";
		knight_c.name = "Knight Gamma";
		knight_c.cost = rules::parse_mana_cost("1W");
		knight_c.type = rules::CardType::creature;
		knight_c.rarity = rules::CardRarity::common;
		knight_c.subtypes = { "KNIGHT" };
		knight_c.power = 2;
		knight_c.toughness = 3;
		pack.cards.push_back(knight_c);

		rules::CardDef extra_common;
		extra_common.id = "w_c2";
		extra_common.name = "Watchman";
		extra_common.cost = rules::parse_mana_cost("W");
		extra_common.type = rules::CardType::creature;
		extra_common.rarity = rules::CardRarity::common;
		extra_common.power = 1;
		extra_common.toughness = 2;
		pack.cards.push_back(extra_common);

		rules::CardDef extra_uncommon;
		extra_uncommon.id = "u_u2";
		extra_uncommon.name = "Sage";
		extra_uncommon.cost = rules::parse_mana_cost("1U");
		extra_uncommon.type = rules::CardType::creature;
		extra_uncommon.rarity = rules::CardRarity::uncommon;
		extra_uncommon.power = 1;
		extra_uncommon.toughness = 3;
		pack.cards.push_back(extra_uncommon);

		rules::CardDef extra_rare;
		extra_rare.id = "r_rare2";
		extra_rare.name = "Sovereign";
		extra_rare.cost = rules::parse_mana_cost("2R");
		extra_rare.type = rules::CardType::creature;
		extra_rare.rarity = rules::CardRarity::rare;
		extra_rare.power = 4;
		extra_rare.toughness = 3;
		pack.cards.push_back(extra_rare);

		rules::CardDef tok;
		tok.id = "tok_guard";
		tok.name = "Guard Token";
		tok.type = rules::CardType::creature;
		tok.is_token = true;
		tok.color = rules::ManaColor::white;
		tok.power = 1;
		tok.toughness = 1;
		pack.cards.push_back(tok);

		rules::CardDef heal_inst;
		heal_inst.id = "heal_inst";
		heal_inst.name = "Mend";
		heal_inst.cost = rules::parse_mana_cost("W");
		heal_inst.type = rules::CardType::instant;
		heal_inst.effects = { {  rules::EffectKind::gain_life, 4  } };
		pack.cards.push_back(heal_inst);

		rules::CardDef burn_inst;
		burn_inst.id = "burn_inst";
		burn_inst.name = "Bolt";
		burn_inst.cost = rules::parse_mana_cost("R");
		burn_inst.type = rules::CardType::instant;
		if (burn_inst.effects.empty()) burn_inst.effects.emplace_back();
		burn_inst.effects[0].kind = rules::EffectKind::deal_damage;
		burn_inst.effects[0].amount = 3;
		burn_inst.effects[0].target = rules::EffectTarget::any;
		burn_inst.flashback_cost = rules::parse_mana_cost("2R");
		pack.cards.push_back(burn_inst);

		rules::CardDef equip;
		equip.id = "shield_eq";
		equip.name = "Aegis";
		equip.cost = rules::parse_mana_cost("1");
		equip.type = rules::CardType::artifact;
		equip.is_equipment = true;
		equip.equip_cost = rules::parse_mana_cost("1");
		equip.grants_power = 1;
		equip.grants_toughness = 1;
		equip.grants_protection_colors.add(rules::ManaColor::red);
		pack.cards.push_back(equip);

		rules::CardDef aura;
		aura.id = "valor_aura";
		aura.name = "Valor";
		aura.cost = rules::parse_mana_cost("W");
		aura.type = rules::CardType::enchantment;
		aura.is_aura = true;
		aura.grants_power = 2;
		aura.grants_toughness = 1;
		pack.cards.push_back(aura);

		rules::CardDef modal;
		modal.id = "choice_sp";
		modal.name = "Choice";
		modal.cost = rules::parse_mana_cost("1W");
		modal.type = rules::CardType::instant;
		modal.cycling_cost = rules::parse_mana_cost("1");
		modal.modal_options = {
			{ "Heal", { { rules::EffectKind::gain_life, 2 } } },
			{ "Draw", { { rules::EffectKind::draw_cards, 1 } } },
		};
		pack.cards.push_back(modal);

		rules::CardDef saga;
		saga.id = "tale_saga";
		saga.name = "Tale";
		saga.cost = rules::parse_mana_cost("1W");
		saga.type = rules::CardType::enchantment;
		saga.saga_chapters = {
			{ 1, "I", { { rules::EffectKind::gain_life, 2 } } },
			{ 2, "II", { { rules::EffectKind::draw_cards, 1 } } },
		};
		pack.cards.push_back(saga);

		world::DeckDef deck_master;
		deck_master.id = "master_w";
		deck_master.name = "Master Deck";
		deck_master.entries = { { "plains", 4 }, { "knight_a", 2 }, { "wr_r", 2 } };
		pack.decks.push_back(deck_master);

		world::ClubProp sign_prop;
		sign_prop.id = "club_sign";
		sign_prop.kind = world::ClubPropKind::sign;
		sign_prop.x = 1;
		sign_prop.y = 1;
		sign_prop.label = "Rules";
		sign_prop.tip_line = "Play fair!";
		sign_prop.sprite_key = "prop_sign";
		sign_prop.solid = true;
		pack.clubs[0].props.push_back(sign_prop);

		world::RoomLayoutDef room;
		room.grid = {
			"#########",
			"#..N....#",
			"#..C....#",
			"#..C....#",
			"#..C....#",
			"#..C....#",
			"#..C....#",
			"####D####",
		};
		room.npc_slots = { { 3, 1, world::FacingDirection::down } };
		pack.clubs[0].room = room;

		pack.clubs[0].npcs[0].post_defeat_greeting = "Rematch anytime.";
		pack.clubs[0].npcs[0].ambient_lines = { "Line A", "Line B" };
		pack.clubs[0].npcs[0].master_deck_id = "master_w";
		pack.clubs[0].npcs[0].master_ai_tier = rules::AiDifficulty::master;
		pack.clubs[0].master_modifier = rules::DuelModifier::turbo_mana;
		pack.clubs[0].master_modifiers.add(rules::ModifierFlag::fast_start);

		return pack;
	}
}

TEST_CASE("Wave 2C ModifierFlags bitmask, conflicts, peasant/tribal legality, and error aggregation")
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
	const auto conflict_res = world::validate_deck_for_modifiers(
		{ { "plains", 10 }, { "w_c", 4 } }, pack, both);
	CHECK_FALSE(conflict_res.legal);
	CHECK_FALSE(conflict_res.errors.empty());

	// Peasant: <= 5 non-land uncommons and 0 rares (of any type, including rare dual lands).
	rules::ModifierFlags peasant;
	peasant.add(rules::ModifierFlag::peasant);
	CHECK(world::validate_deck_for_modifiers(
		{ { "plains", 10 }, { "u_u", 3 }, { "u_u2", 2 }, { "w_c", 4 } }, pack, peasant).legal);
	const auto peasant_6u = world::validate_deck_for_modifiers(
		{ { "plains", 10 }, { "u_u", 3 }, { "u_u2", 3 }, { "w_c", 4 } }, pack, peasant);
	CHECK_FALSE(peasant_6u.legal);
	CHECK(peasant_6u.offending_count == 1); // 6 - peasant_max_uncommons (5) excess copies
	const auto peasant_rare = world::validate_deck_for_modifiers(
		{ { "plains", 10 }, { "dual_wr", 1 }, { "w_c", 4 } }, pack, peasant);
	CHECK_FALSE(peasant_rare.legal);
	CHECK(peasant_rare.offending_count == 1);

	// Tribal: >= 12 non-lands sharing 1 subtype (case-insensitive) OR >= 50% creatures sharing 1 subtype.
	rules::ModifierFlags tribal;
	tribal.add(rules::ModifierFlag::tribal);
	CHECK(world::validate_deck_for_modifiers(
		{
			{ "plains", 10 },
			{ "knight_a", 4 },
			{ "knight_b", 4 },
			{ "knight_c", 4 },
			{ "heal_inst", 4 },
			{ "burn_inst", 4 },
		},
		pack, tribal).legal);
	CHECK(world::validate_deck_for_modifiers(
		{ { "plains", 10 }, { "knight_a", 2 }, { "w_c", 1 }, { "r_c", 1 } },
		pack, tribal).legal); // 2/4 creatures = 50%
	const auto tribal_bad = world::validate_deck_for_modifiers(
		{ { "plains", 10 }, { "knight_a", 1 }, { "w_c", 2 }, { "r_c", 2 } },
		pack, tribal);
	CHECK_FALSE(tribal_bad.legal);
	CHECK(tribal_bad.errors.size() == 1);

	// Aggregated errors across multiple flags (singleton + pauper).
	rules::ModifierFlags multi;
	multi.add(rules::ModifierFlag::singleton);
	multi.add(rules::ModifierFlag::pauper);
	const auto agg = world::validate_deck_for_modifiers(
		{ { "plains", 10 }, { "wr_r", 2 } }, pack, multi);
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
	const std::int64_t day_0_start = 19670LL * 86400LL; // day index divisible by 7 (start of UTC week)
	CHECK(world::compute_utc_day_seed(day_0_start) == world::compute_utc_day_seed(day_0_start + 86399LL));
	CHECK(world::compute_utc_day_seed(day_0_start) != world::compute_utc_day_seed(day_0_start + 86400LL));
	CHECK(world::compute_utc_week_seed(day_0_start) == world::compute_utc_week_seed(day_0_start + 86400LL));
	CHECK(world::compute_utc_week_seed(day_0_start) != world::compute_utc_week_seed(day_0_start + 7LL * 86400LL));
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
			const double pct = (played > 0)
				? static_cast<double>(opp.match_points) / static_cast<double>(3 * played)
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
	constexpr std::array<int, 4> expected_swiss_rewards = { 50, 70, 90, 120 };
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
	tb.entrants[0].seat = 0; tb.entrants[0].name = "LowOMW"; tb.entrants[0].match_points = 6; tb.entrants[0].omw_pct = 0.40;
	tb.entrants[1].seat = 1; tb.entrants[1].name = "HighOMW"; tb.entrants[1].match_points = 6; tb.entrants[1].omw_pct = 0.75;
	tb.entrants[2].seat = 2; tb.entrants[2].name = "Third"; tb.entrants[2].match_points = 3; tb.entrants[2].omw_pct = 0.90;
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
	constexpr std::array<int, 3> expected_daily_rewards = { 75, 110, 180 };
	constexpr std::array<int, 3> expected_weekly_rewards = { 100, 150, 250 };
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
		const auto rep_sum = world::apply_tournament_round_result(
			cup_save, pack, daily_replay, 1, low_life_dt);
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
	CHECK(world::apply_tournament_round_result(loss_cup_save, pack, daily_loss, 1).currency_earned == 75);
	CHECK(world::apply_tournament_round_result(loss_cup_save, pack, daily_loss, -1).currency_earned == 0);
	CHECK(daily_loss.finished);
	CHECK_FALSE(daily_loss.won);
	CHECK(loss_cup_save.losses == 1);
	CHECK(loss_cup_save.completed_daily_seed == 0);
	CHECK(daily_loss.challenge_score == 350);
	CHECK(loss_cup_save.daily_cup_best_score == 350);

	// Immediate round-0 Daily Cup loss scores 100 and does not overwrite best score of 350.
	world::TournamentBracket daily_r0_loss = world::generate_daily_cup(pack, day_seed);
	CHECK(world::apply_tournament_round_result(loss_cup_save, pack, daily_r0_loss, -1).currency_earned == 0);
	CHECK(daily_r0_loss.finished);
	CHECK_FALSE(daily_r0_loss.won);
	CHECK(daily_r0_loss.challenge_score == 100);
	CHECK(loss_cup_save.daily_cup_best_score == 350);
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
	p.player.exile = { "heal_inst" };
	p.player.hand = { "heal_inst" };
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
	si.target = { rules::TargetKind::player, 0 };
	si.from_flashback = true;
	p.starting_stack.push_back(si);

	CHECK_NOTHROW(world::validate_puzzle(p, pack.cards));
	const rules::PuzzleSpec spec = world::to_rules_puzzle_spec(p);
	CHECK(spec.goal == rules::PuzzleGoal::survive);
	CHECK(spec.active_player == 1);
	CHECK(spec.player.exile == std::vector<std::string>{ "heal_inst" });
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
	bad_puzzle([](world::PuzzleDef& d) { d.player.exile = { "tok_guard" }; });
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[0].minus_one_counters = -1; });
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[0].shield_counters = -1; });
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[0].stun_counters = -1; });
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[0].charge_counters = -1; });
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[0].saga_lore_counters = 1; }); // non-saga
	bad_puzzle([](world::PuzzleDef& d) { d.player.battlefield[1].saga_lore_counters = 5; }); // > chapters
	bad_puzzle([](world::PuzzleDef& d) { d.starting_active_player = 2; });
	bad_puzzle([](world::PuzzleDef& d) {
		d.modifiers.add(rules::ModifierFlag::pauper);
		d.modifiers.add(rules::ModifierFlag::peasant);
	});
	bad_puzzle([](world::PuzzleDef& d) { d.starting_stack[0].card_id = "plains"; });
	bad_puzzle([](world::PuzzleDef& d) { d.starting_stack[0].card_id = "tok_guard"; });
	bad_puzzle([](world::PuzzleDef& d) { d.starting_stack[0].controller = 2; });
	bad_puzzle([](world::PuzzleDef& d) { d.starting_stack[0].chosen_mode = 0; });
	bad_puzzle([](world::PuzzleDef& d) { d.starting_stack[0].card_id = "heal_inst"; d.starting_stack[0].from_flashback = true; });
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
			REQUIRE(lspec->player.battlefield.size() == 2); // attacker (r_c) + 1 land from add_lands_for_cost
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
			CHECK(lspec->player.hand == std::vector<std::string>{ "heal_inst" });
			CHECK(lspec->player.life == 3);
		}
		else if (lesson.id == "lesson_equipment_auras")
		{
			CHECK(std::any_of(
				lspec->player.battlefield.begin(),
				lspec->player.battlefield.end(),
				[](const rules::PuzzlePermanentSpec& ps) { return ps.card_id == "shield_eq"; }));
			CHECK(lspec->player.hand == std::vector<std::string>{ "valor_aura" });
		}
		else if (lesson.id == "lesson_modal_cycling")
		{
			CHECK(lspec->player.hand == std::vector<std::string>{ "choice_sp", "choice_sp" });
		}
		else if (lesson.id == "lesson_graveyard_flashback")
		{
			CHECK(lspec->player.graveyard == std::vector<std::string>{ "burn_inst" });
		}
		else if (lesson.id == "lesson_sagas_triggers")
		{
			const auto saga_it = std::find_if(
				lspec->player.battlefield.begin(),
				lspec->player.battlefield.end(),
				[](const rules::PuzzlePermanentSpec& ps) { return ps.card_id == "tale_saga"; });
			REQUIRE(saga_it != lspec->player.battlefield.end());
			CHECK(saga_it->saga_lore_counters == 1);
			CHECK(lspec->player.hand == std::vector<std::string>{ "tale_saga" });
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

TEST_CASE("Wave 2C secret NPC unlock_condition, ClubProp, ambient/post-defeat lines, and Hub Trader")
{
	CHECK(world::to_string(world::ClubPropKind::trophy_case) == "trophy_case");
	CHECK(world::parse_club_prop_kind("bookshelf") == world::ClubPropKind::bookshelf);
	CHECK_THROWS_AS(world::parse_club_prop_kind("couch"), std::invalid_argument);
	CHECK(world::to_string(world::HubVisitorKind::card_trader) == "card_trader");
	CHECK(world::parse_hub_visitor_kind("club_scout") == world::HubVisitorKind::club_scout);
	CHECK_THROWS_AS(world::parse_hub_visitor_kind("wizard"), std::invalid_argument);

	world::PackData pack = make_v4_test_pack();
	world::NpcDef secret = make_npc("hidden_ace", "Nyx", "Ace", "starter_w", "Found me.", 100, world::NpcRole::rival);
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

	// Next rotation with duplicates still present but insufficient coins builds an unavailable offer.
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
		basic.produces_colors = { rules::ManaColor::white };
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
		const std::array<FeeCase, 3> fee_cases = { {
			{ rules::CardRarity::common, 10 },
			{ rules::CardRarity::uncommon, 25 },
			{ rules::CardRarity::rare, 50 },
		} };
		for (const FeeCase& fc : fee_cases)
		{
			const world::PackData tr_pack = make_trader_pack(fc.rarity);
			world::CampaignSave tr_save;
			tr_save.collection["plains"] = 5;
			tr_save.collection["tok_edge"] = 5;
			tr_save.collection["card_a"] = 2; // exact minimum duplicate count
			tr_save.currency = fc.fee - 1;

			const world::HubTraderOffer short_offer = world::current_hub_trader_offer(tr_save, tr_pack);
			CHECK(short_offer.give_card_id == "card_a");
			CHECK(short_offer.receive_card_id == "card_b");
			CHECK(short_offer.coin_fee == fc.fee);
			CHECK_FALSE(short_offer.available);
			CHECK_FALSE(world::execute_hub_trader_swap(tr_save, tr_pack));

			tr_save.currency = fc.fee;
			const world::HubTraderOffer exact_offer = world::current_hub_trader_offer(tr_save, tr_pack);
			CHECK(exact_offer.available);
			REQUIRE(world::execute_hub_trader_swap(tr_save, tr_pack));
			CHECK(tr_save.currency == 0);
			CHECK(tr_save.collection.at("card_a") == 1);
			CHECK(tr_save.collection.at("card_b") == 1);

			// Zero duplicates (count == 1) with ample coins on a new rotation yields no offer.
			tr_save.wins = 2;
			tr_save.currency = 500;
			const world::HubTraderOffer no_dup_offer = world::current_hub_trader_offer(tr_save, tr_pack);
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
		tr_save.collection["card_b"] = 1; // owned but below max_copies=3 -> needed_same_rarity fallback
		const world::HubTraderOffer fallback_offer = world::current_hub_trader_offer(tr_save, tr_pack);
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
		const world::HubTraderOffer no_peer_offer = world::current_hub_trader_offer(tr_save, split_pack);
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
		const world::HubTraderOffer excl_offer = world::current_hub_trader_offer(excl_save, excl_pack);
		CHECK_FALSE(excl_offer.available);
		CHECK(excl_offer.give_card_id.empty());
		CHECK(excl_offer.receive_card_id.empty());
		CHECK_FALSE(world::execute_hub_trader_swap(excl_save, excl_pack));
	}
}

TEST_CASE("Wave 2C negative validate_pack checks for v4.0 cards, clubs, props, NPCs, and rule_overrides")
{
	SUBCASE("v4.0 effects, protection, replacements, charge_cost, and static_buffs")
	{
		world::PackData ok = make_v4_test_pack();
		rules::CardDef shield_sp;
		shield_sp.id = "shield_sp";
		shield_sp.name = "Aegis Burst";
		shield_sp.type = rules::CardType::instant;
		if (shield_sp.effects.empty()) shield_sp.effects.emplace_back();
		shield_sp.effects[0].kind = rules::EffectKind::add_shield_counters;
		shield_sp.effects[0].amount = 1;
		shield_sp.effects[0].target = rules::EffectTarget::friendly_creature;
		ok.cards.push_back(shield_sp);

		rules::CardDef kw_sp;
		kw_sp.id = "kw_sp";
		kw_sp.name = "Grant Flight";
		kw_sp.type = rules::CardType::sorcery;
		if (kw_sp.effects.empty()) kw_sp.effects.emplace_back();
		kw_sp.effects[0].kind = rules::EffectKind::add_keyword_counter;
		kw_sp.effects[0].target = rules::EffectTarget::friendly_creature;
		kw_sp.effects[0].grants_keywords.add(rules::Keyword::flying);
		ok.cards.push_back(kw_sp);

		rules::CardDef fog;
		fog.id = "fog_sp";
		fog.name = "Fog";
		fog.type = rules::CardType::instant;
		if (fog.effects.empty()) fog.effects.emplace_back();
		fog.effects[0].kind = rules::EffectKind::prevent_combat_damage;
		ok.cards.push_back(fog);

		rules::CardDef prot_lord;
		prot_lord.id = "prot_lord";
		prot_lord.name = "Ward Lord";
		prot_lord.type = rules::CardType::creature;
		prot_lord.power = 2;
		prot_lord.toughness = 2;
		prot_lord.protection_colors.add(rules::ManaColor::black);
		rules::StaticBuffDef pbuff;
		pbuff.protection_colors.add(rules::ManaColor::red);
		prot_lord.static_buffs.push_back(pbuff);
		prot_lord.replacements.push_back({ rules::ReplacementKind::enters_with_plus_counters, 1, true, true });
		rules::ActivatedAbilityDef ab;
		ab.label = "Charge Ping";
		ab.charge_cost = 1;
		ab.effects = { {  rules::EffectKind::gain_life, 1  } };
		prot_lord.activated_abilities.push_back(ab);
		ok.cards.push_back(prot_lord);
		CHECK_NOTHROW(world::validate_pack(ok));

		// protection_colors rejected on instant/sorcery.
		world::PackData p = make_v4_test_pack();
		p.cards[0].protection_colors.clear();
		rules::CardDef bad_inst;
		bad_inst.id = "bad_prot_sp";
		bad_inst.name = "Bad";
		bad_inst.type = rules::CardType::instant;
		bad_inst.protection_colors.add(rules::ManaColor::white);
		p.cards.push_back(bad_inst);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// grants_protection_colors rejected on non-aura/non-equipment.
		p = make_v4_test_pack();
		p.cards[1].grants_protection_colors.add(rules::ManaColor::red);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// replacements rejected on instant, ReplacementKind::none rejected, amount checks.
		p = make_v4_test_pack();
		rules::CardDef bad_rep_sp;
		bad_rep_sp.id = "bad_rep_sp";
		bad_rep_sp.name = "Bad";
		bad_rep_sp.type = rules::CardType::sorcery;
		bad_rep_sp.replacements.push_back({ rules::ReplacementKind::double_tokens, 0, true, false });
		p.cards.push_back(bad_rep_sp);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[1].replacements.push_back({ rules::ReplacementKind::none, 0, true, true });
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[1].replacements.push_back({ rules::ReplacementKind::enters_with_plus_counters, 0, true, true });
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[1].replacements.push_back({ rules::ReplacementKind::prevent_next_damage, 0, true, true });
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// charge_cost < 0 rejected.
		p = make_v4_test_pack();
		rules::ActivatedAbilityDef bad_ab;
		bad_ab.label = "Neg Charge";
		bad_ab.charge_cost = -1;
		bad_ab.effects = { {  rules::EffectKind::gain_life, 1  } };
		p.cards[1].activated_abilities.push_back(bad_ab);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// EffectTarget::self rejected on when_leaves_battlefield and when_dies; when_cast_self rejected on land.
		p = make_v4_test_pack();
		p.cards[1].triggers.push_back({
			rules::TriggerEvent::when_leaves_battlefield,
			{ { rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self } } });
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[1].triggers.push_back({
			rules::TriggerEvent::when_dies,
			{ { rules::EffectKind::add_shield_counters, 1, 0, 0, rules::EffectTarget::self } } });
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.cards[0].triggers.push_back({
			rules::TriggerEvent::when_cast_self,
			{ { rules::EffectKind::gain_life, 1 } } });
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
	}

	SUBCASE("ClubDef modifiers/props and NpcDef master/ambient/unlock/secret_slot/rule_overrides")
	{
		// Conflicting club modifiers and master_modifiers.
		world::PackData p = make_v4_test_pack();
		p.clubs[0].modifier = rules::DuelModifier::pauper;
		p.clubs[0].modifiers.add(rules::ModifierFlag::peasant);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].master_modifier = rules::DuelModifier::pauper;
		p.clubs[0].master_modifiers.add(rules::ModifierFlag::peasant);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// Prop checks: bad slug, dup id, dup coord, oob, blocks 'D', solid overlaps npc_slot, bad sprite_key.
		p = make_v4_test_pack();
		p.clubs[0].props[0].id = "Bad/Prop";
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props.push_back({ "club_sign", world::ClubPropKind::desk, 2, 2, "", "", "", true });
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props.push_back({ "other_sign", world::ClubPropKind::desk, 1, 1, "", "", "", true });
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props[0].x = 9;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props[0].x = 4;
		p.clubs[0].props[0].y = 7; // 'D' door tile
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props[0].x = 3;
		p.clubs[0].props[0].y = 1; // overlaps npc_slots[0]
		p.clubs[0].props[0].solid = true;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
		p.clubs[0].props[0].solid = false;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].props[0].sprite_key = "../escape";
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		// NPC checks: unknown master_deck_id, empty ambient line, unlock_condition bounds, secret_slot, rule_overrides.
		p = make_v4_test_pack();
		p.clubs[0].npcs[0].master_deck_id = "missing_master_deck";
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].ambient_lines.push_back("");
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].unlock_condition = world::NpcUnlockCondition{ 0, false, 0, 0, 101, false };
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].secret_slot = world::RoomNpcSlotDef{ 0, 0, world::FacingDirection::down }; // '#' wall
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].rule_overrides.sides[0].starting_life = 0;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		p.clubs[0].npcs[0].rule_overrides.sides[0].starting_hand_size = 21;
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		rules::EmblemDef bad_emb;
		bad_emb.id = "Bad Emblem";
		p.clubs[0].npcs[0].rule_overrides.sides[0].emblems.push_back(bad_emb);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);

		p = make_v4_test_pack();
		rules::EmblemDef self_emb;
		self_emb.id = "self_emb";
		self_emb.triggers.push_back({
			rules::TriggerEvent::at_upkeep,
			{ { rules::EffectKind::add_plus_counters, 1, 0, 0, rules::EffectTarget::self } } });
		p.clubs[0].npcs[0].rule_overrides.sides[0].emblems.push_back(self_emb);
		CHECK_THROWS_AS(world::validate_pack(p), std::runtime_error);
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
	dirty.ng_plus_badge_club_ids = { pack.clubs[0].id, pack.clubs[0].id, "ghost_club" };
	dirty.completed_lesson_ids = { "lesson_basics_combat", "lesson_basics_combat", "fake_lesson" };
	dirty.unlocked_secret_npc_ids = { pack.clubs[0].npcs[0].id, pack.clubs[0].npcs[0].id, "ghost_npc" };

	world::sanitize_save(dirty, pack);
	CHECK(dirty.schema_version == 9);
	CHECK(dirty.master_league_tier == 0);
	CHECK(dirty.title_defenses == 0);
	CHECK(dirty.daily_cup_best_score == 0);
	CHECK(dirty.swiss_leagues_won == 0);
	CHECK(dirty.ng_plus_badge_club_ids == std::vector<std::string>{ pack.clubs[0].id });
	CHECK(dirty.completed_lesson_ids == std::vector<std::string>{ "lesson_basics_combat" });
	CHECK(dirty.unlocked_secret_npc_ids == std::vector<std::string>{ pack.clubs[0].npcs[0].id });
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

			return { b_any, b_turbo, b_other };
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
			const auto res_loss = world::evaluate_bounties_after_duel(active, seed, reroll, loss_rep);
			CHECK(res_loss.completed_count == 0);
			CHECK(active[0].progress == 0);
			CHECK(active[1].progress == 0);

			world::BountyMatchReport plain_win;
			plain_win.won = true;
			const auto res_plain = world::evaluate_bounties_after_duel(active, seed, reroll, plain_win);
			CHECK(res_plain.completed_count == 0);
			CHECK(active[0].progress == 0);
			CHECK(active[1].progress == 0);
		}

		// Stacked flags with legacy modifier == none advance both built-in and specific predicate bounties.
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

		// Single v4.0-only flags (peasant / tribal) with legacy modifier == none satisfy win_with_modifier.
		for (const rules::ModifierFlag flag : { rules::ModifierFlag::peasant, rules::ModifierFlag::tribal })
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
		CHECK(std::find(prog.quests.newly_completed_ids.begin(), prog.quests.newly_completed_ids.end(), "q_turbo") !=
			prog.quests.newly_completed_ids.end());
		CHECK(std::find(prog.quests.newly_completed_ids.begin(), prog.quests.newly_completed_ids.end(), "q_club_mod") !=
			prog.quests.newly_completed_ids.end());
		CHECK(std::find(prog.achievements.newly_unlocked_ids.begin(), prog.achievements.newly_unlocked_ids.end(), "a_turbo") !=
			prog.achievements.newly_unlocked_ids.end());
		CHECK(std::find(prog.achievements.newly_unlocked_ids.begin(), prog.achievements.newly_unlocked_ids.end(), "a_any_mod") !=
			prog.achievements.newly_unlocked_ids.end());

		// Tribal-only flag (no legacy DuelModifier) satisfies any-modifier achievement/bounty.
		world::CampaignSave tribal_save = world::make_default_save(pack);
		tribal_save.active_bounties.clear();
		tribal_save.active_bounties.push_back(b_mod);

		world::BountyMatchReport tribal_rep;
		tribal_rep.won = true;
		tribal_rep.modifier = rules::DuelModifier::none;
		tribal_rep.modifiers.add(rules::ModifierFlag::tribal);

		const auto tribal_prog = world::apply_post_duel_progression(tribal_save, pack, tribal_rep, true);
		CHECK(tribal_save.active_bounties[0].completed);
		CHECK(std::find(tribal_prog.achievements.newly_unlocked_ids.begin(), tribal_prog.achievements.newly_unlocked_ids.end(), "a_any_mod") !=
			tribal_prog.achievements.newly_unlocked_ids.end());
		CHECK(std::find(tribal_prog.achievements.newly_unlocked_ids.begin(), tribal_prog.achievements.newly_unlocked_ids.end(), "a_turbo") ==
			tribal_prog.achievements.newly_unlocked_ids.end());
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

		return { builtin, target, other };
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
		non_puzzle.solved_puzzle_ids = { "pz_target", "pz_other" };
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
		loss.solved_puzzle_ids = { "pz_target" };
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
		replay.solved_puzzle_ids = { "pz_target" };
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
		std::vector<world::ActiveBounty> active = { wild, other, filler };
		std::uint64_t seed = 707ULL;
		bool reroll = false;
		world::BountyMatchReport replay;
		replay.won = true;
		replay.is_puzzle = true;
		replay.puzzle_id = "pz_unrelated";
		replay.solved_puzzle_ids = { "pz_unrelated" };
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
		world::NpcDef secret_leader = make_npc(
			"c1_secret_l", "Vesper", "Secret Leader", "starter_w", "Hidden!", 150, world::NpcRole::leader);
		secret_leader.unlock_condition = world::NpcUnlockCondition{ 1, true, 0, 0, 0, true };
		pack.clubs[0].npcs.push_back(secret_leader);
		CHECK_NOTHROW(world::validate_pack(pack));

		world::CampaignSave save = world::make_default_save(pack);
		(void)world::apply_duel_result(save, pack, "club_1", "c1_m1", 1);
		(void)world::apply_duel_result(save, pack, "club_1", "c1_m2", 1);
		CHECK(world::is_npc_unlocked(save, pack, "club_1", "c1_l1"));
		CHECK_FALSE(world::is_npc_unlocked(save, pack, "club_1", "c1_secret_l"));

		// Defeating the regular leader earns the club badge even though secret_leader is undefeated.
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
		club.npcs.push_back(make_npc("cq_m1", "Dax", "Member", "starter_w", "Ready!", 40, world::NpcRole::member));
		club.npcs.push_back(make_npc("cq_secret_l", "Nyx", "Secret Leader", "starter_w", "Found me!", 120, world::NpcRole::leader));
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

TEST_CASE("W6A single-card shop deals enforce liquidation EV floor and 64-bit discount math (F0236)")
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
	pack.duplicate_refund = { 8, 20, 40 };
	pack.crafting_shards = { 5, 15, 40, 20, 60, 160 };
	pack.singles_pricing = { 40, 100, 220 };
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
		extra.npcs.push_back(make_npc(
			"ex_m_" + std::to_string(i), "Member", "Duelist", "starter_w", "Hi!", 20));
		pack.clubs.push_back(extra);
	}

	auto make_booster = [](std::string id, int badges, int price) -> world::BoosterDef
	{
		world::BoosterDef b;
		b.id = std::move(id);
		b.name = b.id;
		b.required_badges = badges;
		b.price = price;
		b.slots = { { rules::CardRarity::common, 1, {} } };
		return b;
	};

	// Deliberately out of order with a lower-tier booster last.
	pack.boosters = {
		make_booster("citadel_b", 5, 200),
		make_booster("bastion_b", 4, 180),
		make_booster("mid_cheap", 2, 120),
		make_booster("mid_pricy", 2, 150),
		make_booster("ember_pack", 0, 100),
		make_booster("tide_pack", 2, 130),
	};
	CHECK_NOTHROW(world::validate_pack(pack));

	const auto make_save_with_badges = [&](int badges) -> world::CampaignSave
	{
		world::CampaignSave s = world::make_default_save(pack);
		s.champion_defeated = true;
		s.master_league_tier = 1;
		s.earned_badge_club_ids.clear();
		s.pending_bonus_boosters.clear();
		const std::vector<std::string> regular_ids = {
			"club_1", "extra_club_2", "extra_club_3", "extra_club_4", "extra_club_5"
		};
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
	constexpr std::array<BadgeExpectation, 3> cases = { {
		{ 2, "mid_pricy" },
		{ 4, "bastion_b" },
		{ 5, "citadel_b" },
	} };

	for (const BadgeExpectation& tc : cases)
	{
		// Title Defense challenger reward picker.
		{
			const world::CampaignSave s = make_save_with_badges(tc.badges);
			const world::TitleDefenseChallenger chal = world::current_title_defense_challenger(s, pack);
			CHECK(chal.reward_booster_id == tc.expected_booster_id);
		}

		// Limited 3-0 prize booster picker.
		{
			world::CampaignSave s = make_save_with_badges(tc.badges);
			world::LimitedRunState run = world::start_sealed_run(pack, 900ULL + static_cast<std::uint64_t>(tc.badges), false);
			REQUIRE(world::confirm_limited_deck(run, pack, world::auto_build_limited_deck(run, pack)));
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
			world::TournamentBracket ko = world::generate_knockout_cup(pack, 1000ULL + static_cast<std::uint64_t>(tc.badges));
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

TEST_CASE("W6A default PackData economy has no Keeper Limited arbitrage and passes lint_pack strictly (F0206)")
{
	const world::PackData defaults;
	CHECK(defaults.duplicate_refund.common == 2);
	CHECK(defaults.duplicate_refund.uncommon == 4);
	CHECK(defaults.duplicate_refund.rare == 8);
	CHECK(defaults.crafting_shards.refund_common == 1);
	CHECK(defaults.crafting_shards.refund_uncommon == 3);
	CHECK(defaults.crafting_shards.refund_rare == 8);
	CHECK(defaults.crafting_shards.cost_common == 24);
	CHECK(defaults.crafting_shards.cost_uncommon == 64);
	CHECK(defaults.crafting_shards.cost_rare == 160);
	CHECK(defaults.limited_entry_fees.keeper_draft_fee == 200);
	CHECK(defaults.limited_entry_fees.keeper_sealed_fee == 250);

	// Standard Keeper Draft (3x10 = 18C/9U/3R): 96 dup + ceil(69 * 2 / 23) = 102 EV < 200 fee.
	world::BoosterDef std_draft;
	std_draft.slots = {
		{ rules::CardRarity::common, 18, {} },
		{ rules::CardRarity::uncommon, 9, {} },
		{ rules::CardRarity::rare, 3, {} },
	};
	const std::int64_t draft_ev = world::booster_max_total_coin_ev(defaults, std_draft);
	CHECK(draft_ev == 102);
	CHECK(draft_ev < defaults.limited_entry_fees.keeper_draft_fee);

	// Standard Keeper Sealed (3x12 = 24C/9U/3R): 108 dup + ceil(75 * 2 / 23) = 115 EV < 250 fee.
	world::BoosterDef std_sealed;
	std_sealed.slots = {
		{ rules::CardRarity::common, 24, {} },
		{ rules::CardRarity::uncommon, 9, {} },
		{ rules::CardRarity::rare, 3, {} },
	};
	const std::int64_t sealed_ev = world::booster_max_total_coin_ev(defaults, std_sealed);
	CHECK(sealed_ev == 115);
	CHECK(sealed_ev < defaults.limited_entry_fees.keeper_sealed_fee);

	// A minimal valid pack relying on default PackData economy configs produces zero lint warnings/errors.
	const world::PackData clean_pack = make_valid_pack();
	CHECK(world::lint_pack(clean_pack).empty());

	// High legacy refund defaults under the same Keeper entry fees still emit lint warnings.
	world::PackData arbitrage_pack = make_valid_pack();
	arbitrage_pack.duplicate_refund = { 8, 20, 40 };
	arbitrage_pack.crafting_shards = { 5, 15, 40, 20, 60, 160 };
	const auto diags = world::lint_pack(arbitrage_pack);
	bool warned_draft = false;
	bool warned_sealed = false;
	for (const world::PackDiagnostic& d : diags)
	{
		if (d.severity == world::PackDiagnosticSeverity::warning)
		{
			if (d.field == "limited_entry_fees.keeper_draft_fee")
			{
				warned_draft = true;
			}
			else if (d.field == "limited_entry_fees.keeper_sealed_fee")
			{
				warned_sealed = true;
			}
		}
	}
	CHECK(warned_draft);
	CHECK(warned_sealed);
}

TEST_CASE("D4A emblem trigger event validation across pack and puzzle schemas (F0127)")
{
	constexpr std::array<rules::TriggerEvent, 8> supported_events = {
		rules::TriggerEvent::at_upkeep,
		rules::TriggerEvent::at_end_step,
		rules::TriggerEvent::when_cast_noncreature,
		rules::TriggerEvent::when_cast_creature,
		rules::TriggerEvent::when_gains_life,
		rules::TriggerEvent::when_any_creature_dies,
		rules::TriggerEvent::when_land_enters,
		rules::TriggerEvent::when_other_creature_enters,
	};
	constexpr std::array<rules::TriggerEvent, 8> unsupported_events = {
		rules::TriggerEvent::when_enters,
		rules::TriggerEvent::when_dies,
		rules::TriggerEvent::when_attacks,
		rules::TriggerEvent::when_deals_combat_damage,
		rules::TriggerEvent::when_blocks,
		rules::TriggerEvent::when_becomes_blocked,
		rules::TriggerEvent::when_cast_self,
		rules::TriggerEvent::when_leaves_battlefield,
	};

	for (const rules::TriggerEvent ev : supported_events)
	{
		CAPTURE(std::string(rules::to_string(ev)));
		CHECK(rules::is_supported_emblem_trigger_event(ev));
	}
	for (const rules::TriggerEvent ev : unsupported_events)
	{
		CAPTURE(std::string(rules::to_string(ev)));
		CHECK_FALSE(rules::is_supported_emblem_trigger_event(ev));
	}

	const auto make_emblem = [](rules::TriggerEvent ev) -> rules::EmblemDef
	{
		rules::EmblemDef emb;
		emb.id = "test_emb";
		emb.triggers.push_back({
			ev,
			{ { rules::EffectKind::gain_life, 1 } } });
		return emb;
	};

	SUBCASE("validate_pack accepts supported and rejects unsupported emblem events")
	{
		for (const rules::TriggerEvent ev : supported_events)
		{
			world::PackData p = make_v4_test_pack();
			p.clubs[0].npcs[0].rule_overrides.sides[0].emblems.push_back(make_emblem(ev));
			CAPTURE(std::string(rules::to_string(ev)));
			CHECK_NOTHROW(world::validate_pack(p));
		}
		for (const rules::TriggerEvent ev : unsupported_events)
		{
			world::PackData p = make_v4_test_pack();
			p.clubs[0].npcs[0].rule_overrides.sides[0].emblems.push_back(make_emblem(ev));
			CAPTURE(std::string(rules::to_string(ev)));
			CHECK_THROWS_WITH_AS(
				world::validate_pack(p),
				doctest::Contains(std::string(rules::to_string(ev)).c_str()),
				std::runtime_error);
		}
	}

	SUBCASE("validate_puzzle accepts supported and rejects unsupported emblem events")
	{
		const world::PackData pack = make_v4_test_pack();
		auto base_puzzle = []() -> world::PuzzleDef
		{
			world::PuzzleDef pz;
			pz.id = "pz_emb_check";
			pz.title = "Emblem Check";
			pz.player.life = 10;
			pz.opponent.life = 10;
			return pz;
		};

		for (const rules::TriggerEvent ev : supported_events)
		{
			world::PuzzleDef pz = base_puzzle();
			pz.overrides.sides[0].emblems.push_back(make_emblem(ev));
			CAPTURE(std::string(rules::to_string(ev)));
			CHECK_NOTHROW(world::validate_puzzle(pz, pack.cards));
		}
		for (const rules::TriggerEvent ev : unsupported_events)
		{
			world::PuzzleDef pz = base_puzzle();
			pz.overrides.sides[0].emblems.push_back(make_emblem(ev));
			CAPTURE(std::string(rules::to_string(ev)));
			CHECK_THROWS_WITH_AS(
				world::validate_puzzle(pz, pack.cards),
				doctest::Contains(std::string(rules::to_string(ev)).c_str()),
				std::runtime_error);
		}
	}
}

TEST_CASE("D4A BountyRollContext derivation and pool filtering (F0154, F0155)")
{
	SUBCASE("make_bounty_roll_context reflects puzzles, lesson filtering, solved status, and v3 mechanics")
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
		CHECK(ctx.solved_puzzle_ids == std::vector<std::string>{ "pz_real" });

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
			sg.cards[1].saga_chapters.push_back({ 1, "Chapter I", { { rules::EffectKind::gain_life, 1 } } });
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
			{ "tpl_pz_done", world::BountyKind::solve_puzzle, "Solved one", 1, 60, p_done },
			{ "tpl_pz_open", world::BountyKind::solve_puzzle, "Open one", 1, 60, p_open },
			{ "tpl_pz_wild", world::BountyKind::solve_puzzle, "Any puzzle", 1, 55, p_wild },
			{ "tpl_cyc_pred", world::BountyKind::win_duels, "Cycle pred", 2, 50, p_cyc },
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

		// All puzzles solved: built-in solve_puzzle, empty-id predicate, and solved id are excluded.
		world::BountyRollContext all_solved_ctx;
		all_solved_ctx.has_puzzles = true;
		all_solved_ctx.has_unsolved_puzzles = false;
		all_solved_ctx.has_cycling_or_flashback = true;
		all_solved_ctx.solved_puzzle_ids = { "pz_done", "pz_open" };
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

		// Partial solved set: solved puzzle template stays excluded while open puzzle template rolls.
		world::BountyRollContext partial_ctx;
		partial_ctx.has_puzzles = true;
		partial_ctx.has_unsolved_puzzles = true;
		partial_ctx.has_cycling_or_flashback = true;
		partial_ctx.solved_puzzle_ids = { "pz_done" };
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

		// claim_bounty with pack context respects pack capabilities when replacing the claimed slot.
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
	save.ng_plus_badge_club_ids = { pack.clubs[0].id, pack.clubs[1].id };
	CHECK_FALSE(world::can_enter_master_league(save));
	CHECK_FALSE(world::can_advance_master_league(save, pack));
	CHECK_FALSE(world::enter_master_league(save, pack));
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

TEST_CASE("D4A effective_npc_reward precedence and overflow clamping (F0238)")
{
	CHECK(world::effective_npc_reward(100, false, 0) == 100);
	CHECK(world::effective_npc_reward(100, true, 0) == 125);
	CHECK(world::effective_npc_reward(100, false, 1) == 150);
	// Master League (1.5x) takes precedence over Rematch (1.25x).
	CHECK(world::effective_npc_reward(100, true, 1) == 150);
	CHECK(world::effective_npc_reward(100, true, 3) == 150);
	CHECK(world::effective_npc_reward(-40, true, 1) == 0);
	CHECK(world::effective_npc_reward(
		std::numeric_limits<int>::max(), false, 1) == std::numeric_limits<int>::max());
	CHECK(world::effective_npc_reward(
		std::numeric_limits<int>::max(), true, 0) == std::numeric_limits<int>::max());

	const world::PackData pack = make_v4_test_pack();
	world::CampaignSave save = world::make_default_save(pack);
	const world::ClubDef& club = pack.clubs[0];
	const world::NpcDef& npc = club.npcs[0];
	save.defeated_npc_ids.push_back(npc.id);
	save.champion_defeated = true;
	save.master_league_tier = 1;
	save.currency = 0;

	const auto res = world::apply_duel_result(save, pack, club.id, npc.id, 1, true, {});
	const int expected = world::effective_npc_reward(npc.reward_currency, true, save.master_league_tier);
	CHECK(res.currency_earned == expected);
	CHECK(res.currency_earned == (npc.reward_currency * 3) / 2);
	CHECK(save.currency == expected);
}

TEST_CASE("D4A validate_deck_for_modifiers enforces sideboard rules and keeps Tribal maindeck-only (F0242)")
{
	const world::PackData pack = make_v4_test_pack();

	SUBCASE("Pauper rejects rare cards and rare lands in sideboard")
	{
		rules::ModifierFlags pauper;
		pauper.add(rules::ModifierFlag::pauper);
		CHECK(world::validate_deck_for_modifiers(
			{ { "plains", 10 }, { "w_c", 4 } },
			{ { "r_c", 2 }, { "plains", 2 } },
			pack,
			pauper).legal);
		const auto bad_rare = world::validate_deck_for_modifiers(
			{ { "plains", 10 }, { "w_c", 4 } },
			{ { "wr_r", 1 } },
			pack,
			pauper);
		CHECK_FALSE(bad_rare.legal);
		CHECK(bad_rare.offending_count == 1);
		const auto bad_land = world::validate_deck_for_modifiers(
			{ { "plains", 10 }, { "w_c", 4 } },
			{ { "dual_wr", 1 } },
			pack,
			pauper);
		CHECK_FALSE(bad_land.legal);
		CHECK(bad_land.offending_count == 1);
	}

	SUBCASE("Peasant counts uncommons and rejects rares across maindeck plus sideboard")
	{
		rules::ModifierFlags peasant;
		peasant.add(rules::ModifierFlag::peasant);
		CHECK(world::validate_deck_for_modifiers(
			{ { "plains", 10 }, { "u_u", 3 }, { "w_c", 4 } },
			{ { "u_u2", 2 } },
			pack,
			peasant).legal);
		const auto bad_6u = world::validate_deck_for_modifiers(
			{ { "plains", 10 }, { "u_u", 3 }, { "w_c", 4 } },
			{ { "u_u2", 3 } },
			pack,
			peasant);
		CHECK_FALSE(bad_6u.legal);
		CHECK(bad_6u.offending_count == 1);
		const auto bad_rare = world::validate_deck_for_modifiers(
			{ { "plains", 10 }, { "w_c", 4 } },
			{ { "r_rare2", 1 } },
			pack,
			peasant);
		CHECK_FALSE(bad_rare.legal);
		CHECK(bad_rare.offending_count == 1);
	}

	SUBCASE("Singleton counts non-basic copies across maindeck plus sideboard")
	{
		rules::ModifierFlags singleton;
		singleton.add(rules::ModifierFlag::singleton);
		CHECK(world::validate_deck_for_modifiers(
			{ { "plains", 6 }, { "w_c", 1 } },
			{ { "plains", 2 }, { "r_c", 1 } },
			pack,
			singleton).legal);
		const auto dup_split = world::validate_deck_for_modifiers(
			{ { "plains", 6 }, { "w_c", 1 } },
			{ { "w_c", 1 } },
			pack,
			singleton);
		CHECK_FALSE(dup_split.legal);
		CHECK(dup_split.offending_count == 1);
		const auto dup_sb = world::validate_deck_for_modifiers(
			{ { "plains", 6 }, { "w_c", 1 } },
			{ { "r_c", 2 } },
			pack,
			singleton);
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
				{ "plains", 10 },
				{ "knight_a", 4 },
				{ "knight_b", 3 },
				{ "knight_c", 3 },
				{ "w_c", 4 },
				{ "w_c2", 4 },
				{ "r_c", 4 },
			},
			{ { "knight_b", 1 }, { "knight_c", 1 } },
			pack,
			tribal);
		CHECK_FALSE(sb_cannot_help_12.legal);
		// 2/5 Knights in maindeck is illegal even with 2 Knights in sideboard.
		const auto sb_cannot_help_pct = world::validate_deck_for_modifiers(
			{ { "plains", 10 }, { "knight_a", 2 }, { "w_c", 2 }, { "r_c", 1 } },
			{ { "knight_c", 2 } },
			pack,
			tribal);
		CHECK_FALSE(sb_cannot_help_pct.legal);
		// 2/4 (50%) Knights in maindeck remains legal even with non-Knight creatures in sideboard.
		CHECK(world::validate_deck_for_modifiers(
			{ { "plains", 10 }, { "knight_a", 2 }, { "w_c", 1 }, { "r_c", 1 } },
			{ { "r_c", 3 }, { "w_c2", 3 } },
			pack,
			tribal).legal);
	}
}

TEST_CASE("M12.2: quest_only cosmetics blocked in shop, duplicate quest-cosmetic refunds Coins + 25 shards, legacy_4 modifier_cups_won")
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
	auto n_m_override = make_npc("m_master", "Override Member", "Member", "starter", "Hi", 20, world::NpcRole::member);
	n_m_override.ai_tier = rules::AiDifficulty::master;
	auto n_m_default = make_npc("m_default", "Default Member", "Member", "starter", "Hi", 20, world::NpcRole::member);
	auto n_l_override = make_npc("l_rookie", "Rookie Leader", "Leader", "starter", "Hi", 40, world::NpcRole::leader);
	n_l_override.ai_tier = rules::AiDifficulty::rookie;
	auto n_r_default = make_npc("r_default", "Club0 Rival", "Rival", "starter", "Hi", 50, world::NpcRole::rival);
	c0.npcs = { n_m_override, n_m_default, n_l_override, n_r_default };
	pack.clubs.push_back(c0);

	// Club 1: filler club so Club 2 has club_index == 2.
	world::ClubDef c1;
	c1.id = "c1";
	c1.name = "Club One";
	c1.badge_name = "B1";
	c1.npcs.push_back(make_npc("c1_l", "Club1 Leader", "Leader", "starter", "Hi", 40, world::NpcRole::leader));
	pack.clubs.push_back(c1);

	// Club 2: verify club_index >= 2 defaults and champion rematch_deck_id escalation.
	world::ClubDef c2;
	c2.id = "c2";
	c2.name = "Club Two";
	c2.badge_name = "B2";
	auto n_c2_m = make_npc("c2_m", "Club2 Member", "Member", "starter", "Hi", 30, world::NpcRole::member);
	auto n_c2_r = make_npc("c2_r", "Club2 Rival", "Rival", "starter", "Hi", 60, world::NpcRole::rival);
	auto n_boss = make_npc("boss_rematch", "Boss", "Champion", "starter", "Hi", 100, world::NpcRole::champion);
	n_boss.ai_tier = rules::AiDifficulty::veteran;
	n_boss.rematch_deck_id = "starter_rematch";
	c2.npcs = { n_c2_m, n_c2_r, n_boss };
	pack.clubs.push_back(c2);

	const auto verify_bracket = [&pack](const world::TournamentBracket& bracket)
	{
		REQUIRE(bracket.entrants.size() == static_cast<std::size_t>(world::tournament_entrant_count));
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
