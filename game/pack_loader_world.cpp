#include "game/pack_loader_internal.h"

#include "engine/assets/json.h"
#include "game/json_codec.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/match.h"
#include "world/club.h"
#include "world/pack.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game::pack_loader_detail
{
namespace
{
	// Mirrors world/pack.cpp limits to reject oversized untrusted packs before allocation.
	constexpr std::size_t k_max_booster_slots = 32u;
	constexpr int k_max_booster_slot_count = 64;
	constexpr int k_max_booster_total_cards = 64;
} // namespace

std::vector<world::DeckDef> load_decks(const labrador::JsonDocument& doc,
									   std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"decks"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue decks_node = root.array("decks");
	constexpr std::array<std::string_view, 6> deck_allowed = {
		"id", "name", "cards", "archetype_tag", "difficulty_tag", "summary",
	};

	codec::require_element_limit(decks_node, decks_node.size(), codec::k_max_array_items, "decks");
	std::vector<world::DeckDef> decks;
	decks.reserve(decks_node.size());
	for (std::size_t i = 0; i < decks_node.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = decks_node.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(deck_allowed);

			world::DeckDef deck;
			deck.id = node.identifier("id");
			deck.name = node.string("name");
			deck.entries = codec::read_deck_entries(node, "cards", "decks.cards");
			deck.archetype_tag = node.string_or("archetype_tag", "");
			deck.difficulty_tag = node.string_or("difficulty_tag", "");
			deck.summary = node.string_or("summary", "");
			decks.push_back(std::move(deck));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "decks.json", std::move(entity_id), "", err.what());
		}
	}
	return decks;
}

std::vector<world::BoosterDef> load_boosters(const labrador::JsonDocument& doc,
											 std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"boosters"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue boosters_node = root.array("boosters");
	constexpr std::array<std::string_view, 5> booster_allowed = {
		"id", "name", "price", "required_badges", "slots",
	};
	constexpr std::array<std::string_view, 5> slot_allowed = {
		"rarity", "count", "colors", "allow_colorless", "allow_dual_lands",
	};

	codec::require_element_limit(boosters_node, boosters_node.size(), codec::k_max_array_items,
								 "boosters");
	std::vector<world::BoosterDef> boosters;
	boosters.reserve(boosters_node.size());
	for (std::size_t i = 0; i < boosters_node.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = boosters_node.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(booster_allowed);

			world::BoosterDef booster;
			booster.id = node.identifier("id");
			booster.name = node.string("name");
			booster.price = node.integer("price");
			booster.required_badges = node.integer_or("required_badges", 0);

			const labrador::JsonValue slots_node = node.array("slots");
			codec::require_element_limit(slots_node, slots_node.size(), k_max_booster_slots,
										 "slots");
			booster.slots.reserve(slots_node.size());
			std::int64_t total_slot_cards = 0;
			for (std::size_t j = 0; j < slots_node.size(); ++j)
			{
				const labrador::JsonValue slot_node = slots_node.at(j);
				slot_node.reject_unknown_keys(slot_allowed);

				world::BoosterSlot slot;
				slot.rarity =
					codec::parse_enum_field(slot_node, "rarity", rules::parse_card_rarity);
				slot.count = slot_node.integer("count");
				if (slot.count > k_max_booster_slot_count)
				{
					throw std::runtime_error(slot_node.where() + ": booster '" + booster.id +
											 "' slot " + std::to_string(j) + " field 'count' (" +
											 std::to_string(slot.count) + ") exceeds max (" +
											 std::to_string(k_max_booster_slot_count) + ").");
				}
				if (slot.count > 0)
				{
					total_slot_cards += static_cast<std::int64_t>(slot.count);
				}
				if (slot_node.has("colors"))
				{
					slot.colors = codec::read_color_array(slot_node, "colors");
				}
				slot.allow_colorless = slot_node.boolean_or("allow_colorless", false);
				slot.allow_dual_lands = slot_node.boolean_or("allow_dual_lands", false);
				booster.slots.push_back(std::move(slot));
			}
			if (total_slot_cards > static_cast<std::int64_t>(k_max_booster_total_cards))
			{
				throw std::runtime_error(node.where() + ": booster '" + booster.id +
										 "' total slot cards (" + std::to_string(total_slot_cards) +
										 ") exceeds max (" +
										 std::to_string(k_max_booster_total_cards) + ").");
			}
			boosters.push_back(std::move(booster));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "boosters.json", std::move(entity_id), "", err.what());
		}
	}
	return boosters;
}

world::RoomNpcSlotDef load_room_npc_slot(const labrador::JsonValue& snode)
{
	constexpr std::array<std::string_view, 3> slot_allowed = {
		"x",
		"y",
		"facing",
	};
	snode.reject_unknown_keys(slot_allowed);
	world::RoomNpcSlotDef slot;
	slot.x = snode.integer("x");
	slot.y = snode.integer("y");
	if (snode.has("facing"))
	{
		slot.facing = codec::parse_enum_field(snode, "facing", world::parse_facing_direction);
	}
	return slot;
}

world::RoomLayoutDef load_room_layout(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 7> allowed = {
		"theme_hex",	  "carpet_hex", "felt_hex",	 "floor_tile_key",
		"table_tile_key", "grid",		"npc_slots",
	};
	node.reject_unknown_keys(allowed);

	world::RoomLayoutDef room;
	room.theme_hex = node.string_or("theme_hex", "");
	room.carpet_hex = node.string_or("carpet_hex", "");
	room.felt_hex = node.string_or("felt_hex", "");
	room.floor_tile_key = node.string_or("floor_tile_key", "");
	room.table_tile_key = node.string_or("table_tile_key", "");
	if (node.has("grid"))
	{
		room.grid = codec::read_string_array(node, "grid");
	}
	if (node.has("npc_slots"))
	{
		const labrador::JsonValue slots = node.array("npc_slots");
		codec::require_element_limit(slots, slots.size(), 64u, "npc_slots");
		room.npc_slots.reserve(slots.size());
		for (std::size_t i = 0; i < slots.size(); ++i)
		{
			room.npc_slots.push_back(load_room_npc_slot(slots.at(i)));
		}
	}
	return room;
}

world::ClubProp load_club_prop(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 8> allowed = {
		"id", "kind", "x", "y", "label", "tip_line", "sprite_key", "solid",
	};
	node.reject_unknown_keys(allowed);

	world::ClubProp prop;
	prop.id = node.identifier("id");
	prop.kind = codec::parse_enum_field(node, "kind", world::parse_club_prop_kind);
	prop.x = node.integer("x");
	prop.y = node.integer("y");
	prop.label = node.string_or("label", "");
	prop.tip_line = node.string_or("tip_line", "");
	prop.sprite_key = node.string_or("sprite_key", "");
	prop.solid = node.boolean_or("solid", true);
	return prop;
}

world::NpcUnlockCondition load_unlock_condition(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 6> allowed = {
		"min_badges",	  "require_champion",	"min_tournaments_won",
		"min_win_streak", "min_collection_pct", "hidden_until_unlocked",
	};
	node.reject_unknown_keys(allowed);

	world::NpcUnlockCondition cond;
	cond.min_badges = node.integer_or("min_badges", 0);
	cond.require_champion = node.boolean_or("require_champion", false);
	cond.min_tournaments_won = node.integer_or("min_tournaments_won", 0);
	cond.min_win_streak = node.integer_or("min_win_streak", 0);
	cond.min_collection_pct = node.integer_or("min_collection_pct", 0);
	cond.hidden_until_unlocked = node.boolean_or("hidden_until_unlocked", false);
	return cond;
}

rules::AiProfile load_ai_profile(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 13> allowed = {
		"base_difficulty",
		"aggression",
		"card_advantage",
		"tempo",
		"patience",
		"risk_tolerance",
		"mulligan_min_lands",
		"mulligan_max_lands",
		"mulligan_curve_cap",
		"max_mulligans",
		"use_lookahead",
		"hold_creatures_main2",
		"max_instant_lookahead_sims",
	};
	node.reject_unknown_keys(allowed);
	rules::AiProfile p;
	if (node.has("base_difficulty"))
	{
		p = rules::AiProfile::from_difficulty(
			codec::parse_enum_field(node, "base_difficulty", rules::parse_ai_difficulty));
	}
	p.aggression = node.number_or("aggression", p.aggression);
	p.card_advantage = node.number_or("card_advantage", p.card_advantage);
	p.tempo = node.number_or("tempo", p.tempo);
	p.patience = node.number_or("patience", p.patience);
	p.risk_tolerance = node.number_or("risk_tolerance", p.risk_tolerance);
	p.mulligan_min_lands = node.integer_or("mulligan_min_lands", p.mulligan_min_lands);
	p.mulligan_max_lands = node.integer_or("mulligan_max_lands", p.mulligan_max_lands);
	p.mulligan_curve_cap = node.integer_or("mulligan_curve_cap", p.mulligan_curve_cap);
	p.max_mulligans = node.integer_or("max_mulligans", p.max_mulligans);
	p.use_lookahead = node.boolean_or("use_lookahead", p.use_lookahead);
	p.hold_creatures_main2 = node.boolean_or("hold_creatures_main2", p.hold_creatures_main2);
	p.max_instant_lookahead_sims =
		node.integer_or("max_instant_lookahead_sims", p.max_instant_lookahead_sims);
	p.clamp_to_valid_ranges();
	return p;
}

std::vector<world::AiTellLine> load_ai_tells(const labrador::JsonValue& arr)
{
	constexpr std::array<std::string_view, 2> allowed = {"trigger", "text"};
	codec::require_element_limit(arr, arr.size(), 16u, "ai_tells");
	std::vector<world::AiTellLine> tells;
	tells.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		const labrador::JsonValue tnode = arr.at(i);
		tnode.reject_unknown_keys(allowed);
		world::AiTellLine tell;
		tell.trigger = codec::parse_enum_field(tnode, "trigger", rules::parse_ai_tell_kind);
		tell.text = tnode.string("text");
		if (tell.text.empty() || tell.text.size() > 46u)
		{
			throw std::runtime_error(tnode.where() + ": ai_tells[" + std::to_string(i) +
									 "].text length must be in [1, 46] (got " +
									 std::to_string(tell.text.size()) + ").");
		}
		tells.push_back(std::move(tell));
	}
	return tells;
}

std::vector<world::ClubDef> load_clubs(const labrador::JsonDocument& doc,
									   std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"clubs"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue clubs_node = root.array("clubs");
	constexpr std::array<std::string_view, 16> club_allowed = {
		"id",		 "name",	 "badge_name", "required_badges", "is_champion",
		"badge_art", "modifier", "modifiers",  "master_modifier", "master_modifiers",
		"room",		 "props",	 "room_bgm",   "duel_bgm",		  "mood_id",
		"npcs",
	};
	constexpr std::array<std::string_view, 26> npc_allowed = {
		"id",
		"name",
		"title",
		"role",
		"portrait",
		"deck_id",
		"greeting",
		"victory_line",
		"defeat_line",
		"reward_currency",
		"reward_booster_id",
		"rematch_deck_id",
		"ai_tier",
		"rematch_greeting",
		"dialogue_variants",
		"duel_bgm",
		"post_defeat_greeting",
		"ambient_lines",
		"unlock_condition",
		"rule_overrides",
		"secret_slot",
		"master_deck_id",
		"master_ai_tier",
		"ai_profile",
		"master_ai_profile",
		"ai_tells",
	};

	codec::require_element_limit(clubs_node, clubs_node.size(), codec::k_max_array_items, "clubs");
	std::vector<world::ClubDef> clubs;
	clubs.reserve(clubs_node.size());
	for (std::size_t i = 0; i < clubs_node.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = clubs_node.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(club_allowed);

			world::ClubDef club;
			club.id = node.identifier("id");
			club.name = node.string("name");
			club.badge_name = node.string("badge_name");
			club.required_badges = node.integer_or("required_badges", 0);
			club.is_champion = node.boolean_or("is_champion", false);
			club.badge_art = node.string_or("badge_art", "");
			if (node.has("modifier"))
			{
				club.modifier =
					codec::parse_enum_field(node, "modifier", rules::parse_duel_modifier);
			}
			if (node.has("modifiers"))
			{
				club.modifiers = codec::read_modifier_flags(node.array("modifiers"), "modifiers");
			}
			if (node.has("master_modifier"))
			{
				club.master_modifier =
					codec::parse_enum_field(node, "master_modifier", rules::parse_duel_modifier);
			}
			if (node.has("master_modifiers"))
			{
				club.master_modifiers =
					codec::read_modifier_flags(node.array("master_modifiers"), "master_modifiers");
			}
			if (node.has("room"))
			{
				club.room = load_room_layout(node.object("room"));
			}
			if (node.has("props"))
			{
				const labrador::JsonValue props_node = node.array("props");
				codec::require_element_limit(props_node, props_node.size(), 64u, "props");
				club.props.reserve(props_node.size());
				for (std::size_t p = 0; p < props_node.size(); ++p)
				{
					club.props.push_back(load_club_prop(props_node.at(p)));
				}
			}
			club.room_bgm = node.string_or("room_bgm", "");
			club.duel_bgm = node.string_or("duel_bgm", "");
			club.mood_id = node.string_or("mood_id", "");

			const labrador::JsonValue npcs_node = node.array("npcs");
			codec::require_element_limit(npcs_node, npcs_node.size(), codec::k_max_array_items,
										 "npcs");
			club.npcs.reserve(npcs_node.size());
			for (std::size_t j = 0; j < npcs_node.size(); ++j)
			{
				const labrador::JsonValue npc_node = npcs_node.at(j);
				npc_node.reject_unknown_keys(npc_allowed);
				world::NpcDef npc;
				npc.id = npc_node.identifier("id");
				npc.name = npc_node.string("name");
				npc.title = npc_node.string("title");
				if (npc_node.has("role"))
				{
					npc.role = codec::parse_enum_field(npc_node, "role", world::parse_npc_role);
				}
				npc.portrait = npc_node.string_or("portrait", "");
				npc.deck_id = npc_node.identifier("deck_id");
				npc.greeting = npc_node.string("greeting");
				npc.victory_line = npc_node.string_or("victory_line", "");
				npc.defeat_line = npc_node.string_or("defeat_line", "");
				npc.reward_currency = npc_node.integer("reward_currency");
				npc.reward_booster_id = npc_node.string_or("reward_booster_id", "");
				npc.rematch_deck_id = npc_node.string_or("rematch_deck_id", "");
				if (npc_node.has("ai_tier"))
				{
					npc.ai_tier =
						codec::parse_enum_field(npc_node, "ai_tier", rules::parse_ai_difficulty);
				}
				npc.rematch_greeting = npc_node.string_or("rematch_greeting", "");
				if (npc_node.has("dialogue_variants"))
				{
					npc.dialogue_variants =
						codec::read_dialogue_variants(npc_node.array("dialogue_variants"));
				}
				npc.duel_bgm = npc_node.string_or("duel_bgm", "");
				npc.post_defeat_greeting = npc_node.string_or("post_defeat_greeting", "");
				if (npc_node.has("ambient_lines"))
				{
					npc.ambient_lines = codec::read_string_array(npc_node, "ambient_lines");
				}
				if (npc_node.has("unlock_condition"))
				{
					npc.unlock_condition =
						load_unlock_condition(npc_node.object("unlock_condition"));
				}
				if (npc_node.has("rule_overrides"))
				{
					npc.rule_overrides =
						load_match_rule_overrides(npc_node.object("rule_overrides"));
				}
				if (npc_node.has("secret_slot"))
				{
					npc.secret_slot = load_room_npc_slot(npc_node.object("secret_slot"));
				}
				npc.master_deck_id = npc_node.string_or("master_deck_id", "");
				if (npc_node.has("master_ai_tier"))
				{
					npc.master_ai_tier = codec::parse_enum_field(npc_node, "master_ai_tier",
																 rules::parse_ai_difficulty);
				}
				if (npc_node.has("ai_profile"))
				{
					npc.ai_profile = load_ai_profile(npc_node.object("ai_profile"));
				}
				if (npc_node.has("master_ai_profile"))
				{
					npc.master_ai_profile = load_ai_profile(npc_node.object("master_ai_profile"));
				}
				if (npc_node.has("ai_tells"))
				{
					npc.ai_tells = load_ai_tells(npc_node.array("ai_tells"));
				}
				club.npcs.push_back(std::move(npc));
			}
			clubs.push_back(std::move(club));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "clubs.json", std::move(entity_id), "", err.what());
		}
	}
	return clubs;
}
} // namespace manaclub::game::pack_loader_detail
