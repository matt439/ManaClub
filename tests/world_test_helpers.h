#pragma once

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
#include <ostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::test_helpers
{
inline world::NpcDef make_npc(std::string id, std::string name, std::string title,
							  std::string deck_id, std::string greeting, int reward_currency,
							  world::NpcRole role = world::NpcRole::member,
							  std::string portrait = {}, std::string reward_booster_id = {},
							  std::string victory_line = {}, std::string defeat_line = {})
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

inline world::PackData make_valid_pack()
{
	world::PackData pack;
	pack.schema_version = 1;
	pack.id = "unit_pack";
	pack.display_name = "Unit Pack";
	pack.currency_name = "Tokens";
	pack.min_deck_size = 4;
	pack.max_copies_per_card = 2;
	pack.palette = {"Unit 256", 256, "111111", "222222", "333333", "444444", "ffffff", {}};

	rules::CardDef land;
	land.id = "land_r";
	land.name = "Peak";
	land.type = rules::CardType::land;
	land.produces_colors = {rules::ManaColor::red};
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
		{"land_r", 2},
		{"imp", 2},
	};
	pack.decks.push_back(deck);
	pack.starter_deck_ids = {"starter"};

	world::ClubDef club;
	club.id = "hall";
	club.name = "Test Hall";
	club.badge_name = "Badge";
	club.npcs.push_back(make_npc("npc_1", "Alex", "Host", "starter", "Hello!", 25));
	club.npcs.push_back(make_npc("npc_2", "Jamie", "Champ", "starter", "Ready!", 40));
	pack.clubs.push_back(club);
	return pack;
}

inline world::PackData make_progression_pack()
{
	world::PackData pack;
	pack.schema_version = 1;
	pack.id = "prog_pack";
	pack.display_name = "Progression Pack";
	pack.currency_name = "Coins";
	pack.min_deck_size = 4;
	pack.max_copies_per_card = 2;
	pack.palette = {"Prog 256", 256, "111111", "222222", "333333", "444444", "ffffff", {}};
	pack.duplicate_refund = {10, 25, 50};

	rules::CardDef land;
	land.id = "plains";
	land.name = "Plains";
	land.type = rules::CardType::land;
	land.rarity = rules::CardRarity::common;
	land.produces_colors = {rules::ManaColor::white};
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
		{"plains", 3},
		{"w_c", 1},
	};
	pack.decks.push_back(deck);
	pack.starter_deck_ids = {"starter_w"};

	world::BoosterDef ember;
	ember.id = "ember_pack";
	ember.name = "Ember Pack";
	ember.price = 100;
	ember.required_badges = 0;
	ember.slots = {
		{rules::CardRarity::common, 2, {rules::ManaColor::red}},
		{rules::CardRarity::rare, 1, {rules::ManaColor::white}},
	};
	pack.boosters.push_back(ember);

	world::BoosterDef tide;
	tide.id = "tide_pack";
	tide.name = "Tide Pack";
	tide.price = 120;
	tide.required_badges = 1;
	tide.slots = {
		{rules::CardRarity::uncommon, 1, {rules::ManaColor::blue}},
	};
	pack.boosters.push_back(tide);

	world::ClubDef club1;
	club1.id = "club_1";
	club1.name = "First Club";
	club1.badge_name = "First Crest";
	club1.required_badges = 0;
	club1.npcs.push_back(make_npc("c1_m1", "Rowan", "Member", "starter_w", "Hi!", 50,
								  world::NpcRole::member, "", "ember_pack", "GG!", "Try again!"));
	club1.npcs.push_back(
		make_npc("c1_m2", "Bren", "Member", "starter_w", "Go!", 60, world::NpcRole::member));
	club1.npcs.push_back(make_npc("c1_l1", "Mira", "Leader", "starter_w", "Leader!", 100,
								  world::NpcRole::leader, "", "tide_pack"));
	pack.clubs.push_back(club1);

	world::ClubDef champ;
	champ.id = "citadel";
	champ.name = "Grand Citadel";
	champ.badge_name = "Crown";
	champ.required_badges = 1;
	champ.is_champion = true;
	champ.npcs.push_back(
		make_npc("ch_guard", "Guard", "Sentry", "starter_w", "Halt!", 120, world::NpcRole::member));
	champ.npcs.push_back(make_npc("ch_boss", "Aurelius", "Champion", "starter_w", "Face me!", 300,
								  world::NpcRole::champion, "", "tide_pack"));
	pack.clubs.push_back(champ);

	return pack;
}

inline world::PackData make_wave2_pack()
{
	world::PackData pack;
	pack.id = "wave2_test";
	pack.display_name = "Wave 2 Test Pack";
	pack.currency_name = "Coins";
	pack.schema_version = 1;
	pack.min_deck_size = 12;
	pack.max_copies_per_card = 4;
	pack.palette = {"Test", 16, "000000", "111111", "222222", "333333", "FFFFFF", {}};

	auto add_land = [&](const char* id, const char* name, rules::ManaColor c)
	{
		rules::CardDef card;
		card.id = id;
		card.name = name;
		card.type = rules::CardType::land;
		card.produces_colors = {c};
		pack.cards.push_back(std::move(card));
	};
	add_land("plains", "Plains", rules::ManaColor::white);
	add_land("island", "Island", rules::ManaColor::blue);
	add_land("swamp", "Swamp", rules::ManaColor::black);
	add_land("mountain", "Mountain", rules::ManaColor::red);
	add_land("forest", "Forest", rules::ManaColor::green);

	auto add_creature = [&](const char* id, const char* name, const char* cost,
							rules::CardRarity rarity, int p, int t, int ward = 0)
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
		const rules::CardRarity rar =
			(i == 0) ? rules::CardRarity::rare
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
		{"plains", 6},
		{"w_0", 2},
		{"w_1", 2},
		{"w_2", 2},
	};
	pack.decks.push_back(starter);
	pack.starter_deck_ids = {"starter_w"};
	world::synthesize_default_boosters(pack);
	return pack;
}

inline std::uint32_t test_crc32(std::string_view data) noexcept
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

inline std::string test_crc32_hex(std::string_view data)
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

inline std::string test_base64url_encode(const std::vector<std::uint8_t>& bytes)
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
		if (rem > 1u)
			out.push_back(alpha[(triple >> 6u) & 0x3Fu]);
		if (rem > 2u)
			out.push_back(alpha[triple & 0x3Fu]);
	}
	return out;
}

inline void test_append_varint(std::vector<std::uint8_t>& out, std::uint64_t value)
{
	do
	{
		std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7Fu);
		value >>= 7u;
		if (value != 0u)
			byte |= 0x80u;
		out.push_back(byte);
	} while (value != 0u);
}

inline std::string sign_mc1(std::string_view prefix, std::string_view pack_id,
							std::string_view payload)
{
	std::string body(prefix);
	body.push_back(':');
	body.append(pack_id);
	body.push_back(':');
	body.append(payload);
	return body + ":" + test_crc32_hex(body);
}

inline std::string sign_mc1_bytes(std::string_view pack_id, const std::vector<std::uint8_t>& bytes)
{
	return sign_mc1("MC1", pack_id, test_base64url_encode(bytes));
}

inline world::PackData make_v4_test_pack()
{
	world::PackData pack = make_progression_pack();
	pack.max_copies_per_card = 4;

	rules::CardDef island;
	island.id = "island";
	island.name = "Island";
	island.type = rules::CardType::land;
	island.rarity = rules::CardRarity::common;
	island.produces_colors = {rules::ManaColor::blue};
	pack.cards.push_back(island);

	rules::CardDef mountain;
	mountain.id = "mountain";
	mountain.name = "Mountain";
	mountain.type = rules::CardType::land;
	mountain.rarity = rules::CardRarity::common;
	mountain.produces_colors = {rules::ManaColor::red};
	pack.cards.push_back(mountain);

	rules::CardDef dual;
	dual.id = "dual_wr";
	dual.name = "Sunridge";
	dual.type = rules::CardType::land;
	dual.rarity = rules::CardRarity::rare;
	dual.produces_colors = {rules::ManaColor::white, rules::ManaColor::red};
	dual.enters_tapped = true;
	pack.cards.push_back(dual);

	rules::CardDef knight_a;
	knight_a.id = "knight_a";
	knight_a.name = "Knight Alpha";
	knight_a.cost = rules::parse_mana_cost("1W");
	knight_a.type = rules::CardType::creature;
	knight_a.rarity = rules::CardRarity::common;
	knight_a.subtypes = {"Knight"};
	knight_a.power = 2;
	knight_a.toughness = 2;
	pack.cards.push_back(knight_a);

	rules::CardDef knight_b;
	knight_b.id = "knight_b";
	knight_b.name = "Knight Beta";
	knight_b.cost = rules::parse_mana_cost("2W");
	knight_b.type = rules::CardType::creature;
	knight_b.rarity = rules::CardRarity::uncommon;
	knight_b.subtypes = {"knight"};
	knight_b.power = 3;
	knight_b.toughness = 2;
	pack.cards.push_back(knight_b);

	rules::CardDef knight_c;
	knight_c.id = "knight_c";
	knight_c.name = "Knight Gamma";
	knight_c.cost = rules::parse_mana_cost("1W");
	knight_c.type = rules::CardType::creature;
	knight_c.rarity = rules::CardRarity::common;
	knight_c.subtypes = {"KNIGHT"};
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
	heal_inst.effects = {{rules::EffectKind::gain_life, 4}};
	pack.cards.push_back(heal_inst);

	rules::CardDef burn_inst;
	burn_inst.id = "burn_inst";
	burn_inst.name = "Bolt";
	burn_inst.cost = rules::parse_mana_cost("R");
	burn_inst.type = rules::CardType::instant;
	if (burn_inst.effects.empty())
		burn_inst.effects.emplace_back();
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
		{"Heal", {{rules::EffectKind::gain_life, 2}}},
		{"Draw", {{rules::EffectKind::draw_cards, 1}}},
	};
	pack.cards.push_back(modal);

	rules::CardDef saga;
	saga.id = "tale_saga";
	saga.name = "Tale";
	saga.cost = rules::parse_mana_cost("1W");
	saga.type = rules::CardType::enchantment;
	saga.saga_chapters = {
		{1, "I", {{rules::EffectKind::gain_life, 2}}},
		{2, "II", {{rules::EffectKind::draw_cards, 1}}},
	};
	pack.cards.push_back(saga);

	world::DeckDef deck_master;
	deck_master.id = "master_w";
	deck_master.name = "Master Deck";
	deck_master.entries = {{"plains", 4}, {"knight_a", 2}, {"wr_r", 2}};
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
		"#########", "#..N....#", "#..C....#", "#..C....#",
		"#..C....#", "#..C....#", "#..C....#", "####D####",
	};
	room.npc_slots = {{3, 1, world::FacingDirection::down}};
	pack.clubs[0].room = room;

	pack.clubs[0].npcs[0].post_defeat_greeting = "Rematch anytime.";
	pack.clubs[0].npcs[0].ambient_lines = {"Line A", "Line B"};
	pack.clubs[0].npcs[0].master_deck_id = "master_w";
	pack.clubs[0].npcs[0].master_ai_tier = rules::AiDifficulty::master;
	pack.clubs[0].master_modifier = rules::DuelModifier::turbo_mana;
	pack.clubs[0].master_modifiers.add(rules::ModifierFlag::fast_start);

	return pack;
}
} // namespace manaclub::test_helpers
