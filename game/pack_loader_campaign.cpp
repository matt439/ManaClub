#include "game/pack_loader_internal.h"

#include "engine/assets/json.h"
#include "game/json_codec.h"
#include "rules/ai.h"
#include "rules/match.h"
#include "world/achievements.h"
#include "world/bounties.h"
#include "world/club.h"
#include "world/localization.h"
#include "world/narrative.h"
#include "world/pack.h"
#include "world/puzzle.h"
#include "world/spire.h"

#include <array>
#include <cstddef>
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
	constexpr std::size_t k_max_puzzle_zone_cards = 256u;

	std::vector<std::string> load_card_id_array_or_empty(const labrador::JsonValue& node,
														 const char* key_name)
	{
		std::vector<std::string> result;
		if (!node.has(key_name))
		{
			return result;
		}
		const labrador::JsonValue arr = node.array(key_name);
		codec::require_element_limit(arr, arr.size(), k_max_puzzle_zone_cards, key_name);
		result.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			result.push_back(arr.at(i).as_identifier());
		}
		return result;
	}

	rules::Target load_puzzle_target(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 2> allowed = {"kind", "id"};
		node.reject_unknown_keys(allowed);

		rules::Target target;
		target.kind = codec::parse_enum_field(node, "kind", codec::parse_target_kind);
		target.id = node.integer_or("id", -1);
		return target;
	}

	world::PuzzleStackItemSetup load_puzzle_stack_item(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 7> allowed = {
			"card_id",	"controller",  "target",		 "secondary_target",
			"chosen_x", "chosen_mode", "from_flashback",
		};
		node.reject_unknown_keys(allowed);

		world::PuzzleStackItemSetup item;
		item.card_id = node.identifier("card_id");
		item.controller = node.integer_or("controller", 0);
		if (node.has("target"))
		{
			item.target = load_puzzle_target(node.object("target"));
		}
		if (node.has("secondary_target"))
		{
			item.secondary_target = load_puzzle_target(node.object("secondary_target"));
		}
		item.chosen_x = node.integer_or("chosen_x", 0);
		item.chosen_mode = node.integer_or("chosen_mode", -1);
		item.from_flashback = node.boolean_or("from_flashback", false);
		return item;
	}

	world::PuzzlePermanentSetup load_puzzle_permanent(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 13> perm_allowed = {
			"card_id",
			"tapped",
			"summoning_sick",
			"plus_one_counters",
			"damage",
			"attached_to_index",
			"is_token",
			"minus_one_counters",
			"saga_lore_counters",
			"shield_counters",
			"keyword_counters",
			"stun_counters",
			"charge_counters",
		};
		node.reject_unknown_keys(perm_allowed);

		world::PuzzlePermanentSetup perm;
		perm.card_id = node.identifier("card_id");
		perm.tapped = node.boolean_or("tapped", false);
		perm.summoning_sick = node.boolean_or("summoning_sick", false);
		perm.plus_one_counters = node.integer_or("plus_one_counters", 0);
		perm.damage = node.integer_or("damage", 0);
		perm.attached_to_index = node.integer_or("attached_to_index", -1);
		perm.is_token = node.boolean_or("is_token", false);
		perm.minus_one_counters = node.integer_or("minus_one_counters", 0);
		perm.saga_lore_counters = node.integer_or("saga_lore_counters", 0);
		perm.shield_counters = node.integer_or("shield_counters", 0);
		if (node.has("keyword_counters"))
		{
			perm.keyword_counters =
				codec::read_keyword_array(node.array("keyword_counters"), "keyword_counters");
		}
		perm.stun_counters = node.integer_or("stun_counters", 0);
		perm.charge_counters = node.integer_or("charge_counters", 0);
		return perm;
	}

	world::PuzzleSideSetup load_puzzle_side(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 6> side_allowed = {
			"life", "hand", "battlefield", "graveyard", "library", "exile",
		};
		node.reject_unknown_keys(side_allowed);

		world::PuzzleSideSetup side;
		side.life = node.integer_or("life", 20);
		side.hand = load_card_id_array_or_empty(node, "hand");
		side.graveyard = load_card_id_array_or_empty(node, "graveyard");
		side.library = load_card_id_array_or_empty(node, "library");
		side.exile = load_card_id_array_or_empty(node, "exile");
		if (node.has("battlefield"))
		{
			const labrador::JsonValue bf = node.array("battlefield");
			codec::require_element_limit(bf, bf.size(), codec::k_max_battlefield_parse_items,
										 "battlefield");
			side.battlefield.reserve(bf.size());
			for (std::size_t i = 0; i < bf.size(); ++i)
			{
				side.battlefield.push_back(load_puzzle_permanent(bf.at(i)));
			}
		}
		return side;
	}

	world::NpcDef load_tutorial_npc(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 10> allowed = {
			"id",		"name",			"title",	   "role",	  "portrait",
			"greeting", "victory_line", "defeat_line", "ai_tier", "duel_bgm",
		};
		node.reject_unknown_keys(allowed);

		world::NpcDef npc;
		npc.id = node.identifier("id");
		npc.name = node.string("name");
		npc.title = node.string_or("title", "Club Tutor");
		if (node.has("role"))
		{
			npc.role = codec::parse_enum_field(node, "role", world::parse_npc_role);
		}
		npc.portrait = node.string_or("portrait", "");
		npc.greeting = node.string_or("greeting", "Let's practice the basics in a quick duel!");
		npc.victory_line =
			node.string_or("victory_line", "Nice win! You're ready for the Club Hall.");
		npc.defeat_line = node.string_or("defeat_line", "Good practice! Challenge Coach anytime.");
		if (node.has("ai_tier"))
		{
			npc.ai_tier = codec::parse_enum_field(node, "ai_tier", rules::parse_ai_difficulty);
		}
		npc.duel_bgm = node.string_or("duel_bgm", "");
		npc.reward_currency = 0;
		return npc;
	}

	world::TutorialHintRule load_tutorial_hint_rule(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 10> allowed = {
			"phase",
			"min_turn",
			"max_turn",
			"targeting",
			"has_selected_hand",
			"stack_nonempty",
			"has_playable_land",
			"has_castable_spell",
			"has_attackers",
			"text",
		};
		node.reject_unknown_keys(allowed);

		world::TutorialHintRule rule;
		if (node.has("phase"))
		{
			rule.phase = codec::parse_enum_field(node, "phase", codec::parse_phase);
		}
		if (node.has("min_turn"))
		{
			rule.min_turn = node.integer("min_turn");
		}
		if (node.has("max_turn"))
		{
			rule.max_turn = node.integer("max_turn");
		}
		if (node.has("targeting"))
		{
			rule.targeting = node.boolean("targeting");
		}
		if (node.has("has_selected_hand"))
		{
			rule.has_selected_hand = node.boolean("has_selected_hand");
		}
		if (node.has("stack_nonempty"))
		{
			rule.stack_nonempty = node.boolean("stack_nonempty");
		}
		if (node.has("has_playable_land"))
		{
			rule.has_playable_land = node.boolean("has_playable_land");
		}
		if (node.has("has_castable_spell"))
		{
			rule.has_castable_spell = node.boolean("has_castable_spell");
		}
		if (node.has("has_attackers"))
		{
			rule.has_attackers = node.boolean("has_attackers");
		}
		rule.text = node.string("text");
		return rule;
	}

	rules::AiProfile load_stage_ai_profile(const labrador::JsonValue& node)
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

	std::vector<world::AiTellLine> load_stage_ai_tells(const labrador::JsonValue& arr)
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

	world::QuestChoiceDef load_quest_choice(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 8> allowed = {
			"id",
			"label",
			"summary",
			"sets_story_flag",
			"next_quest_id",
			"reward_currency",
			"reward_booster_id",
			"reward_cosmetic_id",
		};
		node.reject_unknown_keys(allowed);

		world::QuestChoiceDef ch;
		ch.id = node.identifier("id");
		ch.label = node.string("label");
		ch.summary = node.string_or("summary", "");
		ch.sets_story_flag = node.string_or("sets_story_flag", "");
		ch.next_quest_id = node.string_or("next_quest_id", "");
		ch.reward_currency = node.integer_or("reward_currency", 0);
		ch.reward_booster_id = node.string_or("reward_booster_id", "");
		ch.reward_cosmetic_id = node.string_or("reward_cosmetic_id", "");
		return ch;
	}

	world::BeatConditionDef load_beat_condition(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 7> allowed = {
			"min_badges",
			"max_badges",
			"require_champion",
			"min_spire_clears",
			"requires_story_flag",
			"forbids_story_flag",
			"requires_completed_quest_id",
		};
		node.reject_unknown_keys(allowed);

		world::BeatConditionDef cond;
		cond.min_badges = node.integer_or("min_badges", cond.min_badges);
		cond.max_badges = node.integer_or("max_badges", cond.max_badges);
		cond.require_champion = node.boolean_or("require_champion", cond.require_champion);
		cond.min_spire_clears = node.integer_or("min_spire_clears", cond.min_spire_clears);
		cond.requires_story_flag = node.string_or("requires_story_flag", "");
		cond.forbids_story_flag = node.string_or("forbids_story_flag", "");
		cond.requires_completed_quest_id = node.string_or("requires_completed_quest_id", "");
		return cond;
	}

	world::BeatChoiceDef load_beat_choice(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 6> allowed = {
			"id",
			"label",
			"response_line",
			"sets_story_flag",
			"reward_currency",
			"unlocks_quest_id",
		};
		node.reject_unknown_keys(allowed);

		world::BeatChoiceDef ch;
		ch.id = node.identifier("id");
		ch.label = node.string("label");
		ch.response_line = node.string_or("response_line", "");
		ch.sets_story_flag = node.string_or("sets_story_flag", "");
		ch.reward_currency = node.integer_or("reward_currency", 0);
		ch.unlocks_quest_id = node.string_or("unlocks_quest_id", "");
		return ch;
	}

	world::BeatStepDef load_beat_step(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 6> allowed = {
			"speaker_name",
			"speaker_portrait",
			"speaker_npc_id",
			"line",
			"choices",
			"mood_id",
		};
		node.reject_unknown_keys(allowed);

		world::BeatStepDef step;
		step.speaker_name = node.string_or("speaker_name", "");
		step.speaker_portrait = node.string_or("speaker_portrait", "");
		step.speaker_npc_id = node.string_or("speaker_npc_id", "");
		step.line = node.string("line");
		step.mood_id = node.string_or("mood_id", "");
		if (node.has("choices"))
		{
			const labrador::JsonValue choices = node.array("choices");
			codec::require_element_limit(choices, choices.size(), 16u, "choices");
			step.choices.reserve(choices.size());
			for (std::size_t i = 0; i < choices.size(); ++i)
			{
				step.choices.push_back(load_beat_choice(choices.at(i)));
			}
		}
		return step;
	}

	world::SpireRelicDef load_spire_relic(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 9> allowed = {
			"id",
			"name",
			"description",
			"rarity",
			"icon_key",
			"emblem",
			"life_bonus",
			"starting_hand_bonus",
			"shop_price",
		};
		node.reject_unknown_keys(allowed);

		world::SpireRelicDef relic;
		relic.id = node.identifier("id");
		relic.name = node.string("name");
		relic.description = node.string_or("description", "");
		if (node.has("rarity"))
		{
			relic.rarity = codec::parse_enum_field(node, "rarity", rules::parse_card_rarity);
		}
		relic.icon_key = node.string_or("icon_key", "");
		if (node.has("emblem"))
		{
			relic.emblem = codec::read_emblem_def(node.object("emblem"));
		}
		relic.life_bonus = node.integer_or("life_bonus", relic.life_bonus);
		relic.starting_hand_bonus =
			node.integer_or("starting_hand_bonus", relic.starting_hand_bonus);
		relic.shop_price = node.integer_or("shop_price", relic.shop_price);
		return relic;
	}

	world::SpireEncounterDef load_spire_encounter(const labrador::JsonValue& node)
	{
		constexpr std::array<std::string_view, 14> allowed = {
			"id",
			"floor_min",
			"floor_max",
			"tier",
			"name",
			"title",
			"portrait",
			"deck_id",
			"ai_tier",
			"ai_profile",
			"modifiers",
			"enemy_emblems",
			"reward_currency",
			"mood_id",
		};
		node.reject_unknown_keys(allowed);

		world::SpireEncounterDef enc;
		enc.id = node.identifier("id");
		enc.floor_min = node.integer_or("floor_min", enc.floor_min);
		enc.floor_max = node.integer_or("floor_max", enc.floor_max);
		enc.tier = node.string_or("tier", "standard");
		enc.name = node.string("name");
		enc.title = node.string_or("title", "");
		enc.portrait = node.string_or("portrait", "");
		enc.deck_id = node.string_or("deck_id", "");
		if (node.has("ai_tier"))
		{
			enc.ai_tier = codec::parse_enum_field(node, "ai_tier", rules::parse_ai_difficulty);
		}
		if (node.has("ai_profile"))
		{
			enc.ai_profile = load_ai_profile(node.object("ai_profile"));
		}
		if (node.has("modifiers"))
		{
			enc.modifiers = codec::read_modifier_flags(node.array("modifiers"), "modifiers");
		}
		if (node.has("enemy_emblems"))
		{
			const labrador::JsonValue emblems = node.array("enemy_emblems");
			codec::require_element_limit(emblems, emblems.size(), 64u, "enemy_emblems");
			enc.enemy_emblems.reserve(emblems.size());
			for (std::size_t i = 0; i < emblems.size(); ++i)
			{
				enc.enemy_emblems.push_back(codec::read_emblem_def(emblems.at(i)));
			}
		}
		enc.reward_currency = node.integer_or("reward_currency", enc.reward_currency);
		enc.mood_id = node.string_or("mood_id", "");
		return enc;
	}
} // namespace

std::vector<world::PuzzleDef> load_puzzles(const labrador::JsonDocument& doc,
										   std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"puzzles"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue puzzles_node = root.array("puzzles");
	constexpr std::array<std::string_view, 19> puzzle_allowed = {
		"id",
		"title",
		"difficulty",
		"description",
		"hint",
		"hints",
		"par_actions",
		"reward_currency",
		"turn_limit",
		"starting_phase",
		"opponent_ai_tier",
		"goal",
		"starting_active_player",
		"starting_stack",
		"modifiers",
		"overrides",
		"is_lesson",
		"player",
		"opponent",
	};

	codec::require_element_limit(puzzles_node, puzzles_node.size(), codec::k_max_array_items,
								 "puzzles");
	std::vector<world::PuzzleDef> puzzles;
	puzzles.reserve(puzzles_node.size());
	for (std::size_t i = 0; i < puzzles_node.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = puzzles_node.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(puzzle_allowed);

			world::PuzzleDef puzzle;
			puzzle.id = node.identifier("id");
			puzzle.title = node.string("title");
			puzzle.difficulty =
				codec::parse_enum_field(node, "difficulty", world::parse_puzzle_difficulty);
			puzzle.description = node.string_or("description", "");
			puzzle.hint = node.string_or("hint", "");
			if (node.has("hints"))
			{
				puzzle.hints = codec::read_string_array(node, "hints");
			}
			puzzle.par_actions = node.integer_or("par_actions", 0);
			puzzle.reward_currency = node.integer_or("reward_currency", 25);
			puzzle.turn_limit = node.integer_or("turn_limit", 1);
			if (node.has("starting_phase"))
			{
				puzzle.starting_phase =
					codec::parse_enum_field(node, "starting_phase", codec::parse_phase);
			}
			if (node.has("opponent_ai_tier"))
			{
				puzzle.opponent_ai_tier =
					codec::parse_enum_field(node, "opponent_ai_tier", rules::parse_ai_difficulty);
			}
			if (node.has("goal"))
			{
				puzzle.goal = codec::parse_enum_field(node, "goal", rules::parse_puzzle_goal);
			}
			if (node.has("starting_active_player"))
			{
				puzzle.starting_active_player = node.integer("starting_active_player");
			}
			if (node.has("starting_stack"))
			{
				const labrador::JsonValue stack_node = node.array("starting_stack");
				codec::require_element_limit(stack_node, stack_node.size(), 64u, "starting_stack");
				puzzle.starting_stack.reserve(stack_node.size());
				for (std::size_t s = 0; s < stack_node.size(); ++s)
				{
					puzzle.starting_stack.push_back(load_puzzle_stack_item(stack_node.at(s)));
				}
			}
			if (node.has("modifiers"))
			{
				puzzle.modifiers = codec::read_modifier_flags(node.array("modifiers"), "modifiers");
			}
			if (node.has("overrides"))
			{
				puzzle.overrides = load_match_rule_overrides(node.object("overrides"));
			}
			puzzle.is_lesson = node.boolean_or("is_lesson", false);
			puzzle.player = load_puzzle_side(node.object("player"));
			puzzle.opponent = load_puzzle_side(node.object("opponent"));
			puzzles.push_back(std::move(puzzle));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "puzzles.json", std::move(entity_id), "", err.what());
		}
	}
	return puzzles;
}

std::vector<world::AchievementDef> load_achievements(const labrador::JsonDocument& doc,
													 std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"achievements"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue arr = root.array("achievements");
	codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "achievements");
	constexpr std::array<std::string_view, 5> allowed = {
		"id", "name", "description", "reward_currency", "predicate",
	};

	std::vector<world::AchievementDef> items;
	items.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = arr.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(allowed);

			world::AchievementDef ach;
			ach.id = node.identifier("id");
			ach.name = node.string("name");
			ach.description = node.string_or("description", "");
			ach.reward_currency = node.integer_or("reward_currency", ach.reward_currency);
			if (node.has("predicate"))
			{
				ach.predicate = codec::read_progression_predicate(node.object("predicate"));
			}
			items.push_back(std::move(ach));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "achievements.json", std::move(entity_id), "", err.what());
		}
	}
	return items;
}

std::vector<world::BountyTemplateDef> load_bounties(const labrador::JsonDocument& doc,
													std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"bounties"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue arr = root.array("bounties");
	codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "bounties");
	constexpr std::array<std::string_view, 6> allowed = {
		"id", "kind", "label", "target_value", "reward_currency", "predicate",
	};

	std::vector<world::BountyTemplateDef> items;
	items.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = arr.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(allowed);

			world::BountyTemplateDef tpl;
			tpl.id = node.identifier("id");
			tpl.kind = codec::parse_enum_field(node, "kind", world::parse_bounty_kind);
			tpl.label = node.string_or("label", "");
			tpl.target_value = node.integer_or("target_value", tpl.target_value);
			tpl.reward_currency = node.integer_or("reward_currency", tpl.reward_currency);
			if (node.has("predicate"))
			{
				tpl.predicate = codec::read_progression_predicate(node.object("predicate"));
			}
			items.push_back(std::move(tpl));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "bounties.json", std::move(entity_id), "", err.what());
		}
	}
	return items;
}

std::vector<world::QuestDef> load_quests(const labrador::JsonDocument& doc,
										 std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"quests"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue arr = root.array("quests");
	codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "quests");
	constexpr std::array<std::string_view, 14> allowed = {
		"id",
		"title",
		"description",
		"club_id",
		"required_badges",
		"objective",
		"reward_currency",
		"reward_booster_id",
		"reward_cosmetic_id",
		"unlocks_npc_id",
		"prerequisite_quest_id",
		"exclusive_group_id",
		"requires_story_flag",
		"choices",
	};

	std::vector<world::QuestDef> items;
	items.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = arr.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(allowed);

			world::QuestDef quest;
			quest.id = node.identifier("id");
			quest.title = node.string("title");
			quest.description = node.string_or("description", "");
			quest.club_id = node.string_or("club_id", "");
			quest.required_badges = node.integer_or("required_badges", 0);
			quest.objective = codec::read_progression_predicate(node.object("objective"));
			quest.reward_currency = node.integer_or("reward_currency", quest.reward_currency);
			quest.reward_booster_id = node.string_or("reward_booster_id", "");
			quest.reward_cosmetic_id = node.string_or("reward_cosmetic_id", "");
			quest.unlocks_npc_id = node.string_or("unlocks_npc_id", "");
			quest.prerequisite_quest_id = node.string_or("prerequisite_quest_id", "");
			quest.exclusive_group_id = node.string_or("exclusive_group_id", "");
			quest.requires_story_flag = node.string_or("requires_story_flag", "");
			if (node.has("choices"))
			{
				const labrador::JsonValue choices_node = node.array("choices");
				codec::require_element_limit(choices_node, choices_node.size(), 16u, "choices");
				quest.choices.reserve(choices_node.size());
				for (std::size_t j = 0; j < choices_node.size(); ++j)
				{
					quest.choices.push_back(load_quest_choice(choices_node.at(j)));
				}
			}
			items.push_back(std::move(quest));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "quests.json", std::move(entity_id), "", err.what());
		}
	}
	return items;
}

std::vector<world::RivalArcDef> load_rivals(const labrador::JsonDocument& doc,
											std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"rivals"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue arr = root.array("rivals");
	codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "rivals");
	constexpr std::array<std::string_view, 5> arc_allowed = {
		"id", "name", "title", "portrait", "stages",
	};
	constexpr std::array<std::string_view, 16> stage_allowed = {
		"id",
		"stage_index",
		"min_badges",
		"required_prev_stage_won",
		"club_id",
		"deck_id",
		"ai_tier",
		"reward_currency",
		"reward_booster_id",
		"greeting",
		"victory_line",
		"defeat_line",
		"dialogue_variants",
		"duel_bgm",
		"ai_profile",
		"ai_tells",
	};

	std::vector<world::RivalArcDef> arcs;
	arcs.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = arr.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(arc_allowed);

			world::RivalArcDef arc;
			arc.id = node.identifier("id");
			arc.name = node.string("name");
			arc.title = node.string("title");
			arc.portrait = node.string_or("portrait", "");

			const labrador::JsonValue stages_node = node.array("stages");
			codec::require_element_limit(stages_node, stages_node.size(), codec::k_max_array_items,
										 "stages");
			arc.stages.reserve(stages_node.size());
			for (std::size_t j = 0; j < stages_node.size(); ++j)
			{
				const labrador::JsonValue snode = stages_node.at(j);
				snode.reject_unknown_keys(stage_allowed);

				world::RivalStageDef stage;
				stage.id = snode.identifier("id");
				stage.stage_index = snode.integer_or("stage_index", static_cast<int>(j));
				stage.min_badges = snode.integer_or("min_badges", 0);
				stage.required_prev_stage_won = snode.boolean_or("required_prev_stage_won", false);
				stage.club_id = snode.identifier("club_id");
				stage.deck_id = snode.identifier("deck_id");
				if (snode.has("ai_tier"))
				{
					stage.ai_tier =
						codec::parse_enum_field(snode, "ai_tier", rules::parse_ai_difficulty);
				}
				stage.reward_currency = snode.integer_or("reward_currency", 0);
				stage.reward_booster_id = snode.string_or("reward_booster_id", "");
				stage.greeting = snode.string("greeting");
				stage.victory_line = snode.string_or("victory_line", "");
				stage.defeat_line = snode.string_or("defeat_line", "");
				if (snode.has("dialogue_variants"))
				{
					stage.dialogue_variants =
						codec::read_dialogue_variants(snode.array("dialogue_variants"));
				}
				stage.duel_bgm = snode.string_or("duel_bgm", "");
				if (snode.has("ai_profile"))
				{
					stage.ai_profile = load_stage_ai_profile(snode.object("ai_profile"));
				}
				if (snode.has("ai_tells"))
				{
					stage.ai_tells = load_stage_ai_tells(snode.array("ai_tells"));
				}
				arc.stages.push_back(std::move(stage));
			}
			arcs.push_back(std::move(arc));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "rivals.json", std::move(entity_id), "", err.what());
		}
	}
	return arcs;
}

world::TutorialDef load_tutorial(const labrador::JsonDocument& doc,
								 std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 5> allowed = {
		"seed", "tutor_npc", "player", "opponent", "hints",
	};
	root.reject_unknown_keys(allowed);

	world::TutorialDef tutorial;
	if (root.has("seed"))
	{
		tutorial.seed = root.uinteger64("seed");
	}
	tutorial.tutor_npc = load_tutorial_npc(root.object("tutor_npc"));
	tutorial.player = load_puzzle_side(root.object("player"));
	tutorial.opponent = load_puzzle_side(root.object("opponent"));
	if (root.has("hints"))
	{
		const labrador::JsonValue hints_node = root.array("hints");
		codec::require_element_limit(hints_node, hints_node.size(), codec::k_max_array_items,
									 "hints");
		tutorial.hints.reserve(hints_node.size());
		for (std::size_t i = 0; i < hints_node.size(); ++i)
		{
			std::string entity_id = "#" + std::to_string(i);
			try
			{
				const labrador::JsonValue hnode = hints_node.at(i);
				entity_id = extract_entity_id(hnode, i);
				tutorial.hints.push_back(load_tutorial_hint_rule(hnode));
			}
			catch (const std::exception& err)
			{
				add_error_diag(diags, "tutorial.json", std::move(entity_id), "", err.what());
			}
		}
	}
	return tutorial;
}

std::vector<world::BeatSheetDef> load_beats(const labrador::JsonDocument& doc,
											std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"beats"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue arr = root.array("beats");
	codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "beats");
	constexpr std::array<std::string_view, 6> beat_allowed = {
		"id",
		"club_id",
		"priority",
		"repeatable",
		"condition",
		"steps",
	};

	std::vector<world::BeatSheetDef> beats;
	beats.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = arr.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(beat_allowed);

			world::BeatSheetDef beat;
			beat.id = node.identifier("id");
			beat.club_id = node.string_or("club_id", "");
			beat.priority = node.integer_or("priority", 0);
			beat.repeatable = node.boolean_or("repeatable", false);
			if (node.has("condition"))
			{
				beat.condition = load_beat_condition(node.object("condition"));
			}
			if (node.has("steps"))
			{
				const labrador::JsonValue steps_node = node.array("steps");
				codec::require_element_limit(steps_node, steps_node.size(), 128u, "steps");
				beat.steps.reserve(steps_node.size());
				for (std::size_t j = 0; j < steps_node.size(); ++j)
				{
					beat.steps.push_back(load_beat_step(steps_node.at(j)));
				}
			}
			beats.push_back(std::move(beat));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "beats.json", std::move(entity_id), "", err.what());
		}
	}
	return beats;
}

void load_spire(const labrador::JsonDocument& doc, std::vector<world::SpireRelicDef>& out_relics,
				std::vector<world::SpireEncounterDef>& out_encounters,
				std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 2> root_allowed = {"relics", "encounters"};
	root.reject_unknown_keys(root_allowed);

	if (root.has("relics"))
	{
		const labrador::JsonValue arr = root.array("relics");
		codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "relics");
		out_relics.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			std::string entity_id = "#" + std::to_string(i);
			try
			{
				const labrador::JsonValue node = arr.at(i);
				entity_id = extract_entity_id(node, i);
				out_relics.push_back(load_spire_relic(node));
			}
			catch (const std::exception& err)
			{
				add_error_diag(diags, "spire.json", std::move(entity_id), "", err.what());
			}
		}
	}

	if (root.has("encounters"))
	{
		const labrador::JsonValue arr = root.array("encounters");
		codec::require_element_limit(arr, arr.size(), codec::k_max_array_items, "encounters");
		out_encounters.reserve(arr.size());
		for (std::size_t i = 0; i < arr.size(); ++i)
		{
			std::string entity_id = "#" + std::to_string(i);
			try
			{
				const labrador::JsonValue node = arr.at(i);
				entity_id = extract_entity_id(node, i);
				out_encounters.push_back(load_spire_encounter(node));
			}
			catch (const std::exception& err)
			{
				add_error_diag(diags, "spire.json", std::move(entity_id), "", err.what());
			}
		}
	}
}

world::LocaleTable load_locale_table(const labrador::JsonDocument& doc,
									 const world::LocaleManifestEntry& entry)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 13> allowed = {
		"code",
		"display_name",
		"font_file",
		"ui_strings",
		"card_names",
		"card_rules",
		"card_flavors",
		"club_names",
		"npc_names",
		"npc_greetings",
		"quest_titles",
		"quest_descriptions",
		"beat_lines",
	};
	root.reject_unknown_keys(allowed);

	auto read_locale_map = [&](std::string_view key)
	{
		std::map<std::string, std::string, std::less<>> out;
		for (auto& [k, v] : codec::read_string_string_map(root, key))
		{
			out.emplace(std::move(k), std::move(v));
		}
		return out;
	};

	world::LocaleTable table;
	table.code = root.string_or("code", entry.code);
	table.display_name = root.string_or("display_name", entry.display_name);
	table.font_file = root.string_or("font_file", entry.font_file);
	if (root.has("ui_strings"))
	{
		table.ui_strings = read_locale_map("ui_strings");
	}
	if (root.has("card_names"))
	{
		table.card_names = read_locale_map("card_names");
	}
	if (root.has("card_rules"))
	{
		table.card_rules = read_locale_map("card_rules");
	}
	if (root.has("card_flavors"))
	{
		table.card_flavors = read_locale_map("card_flavors");
	}
	if (root.has("club_names"))
	{
		table.club_names = read_locale_map("club_names");
	}
	if (root.has("npc_names"))
	{
		table.npc_names = read_locale_map("npc_names");
	}
	if (root.has("npc_greetings"))
	{
		table.npc_greetings = read_locale_map("npc_greetings");
	}
	if (root.has("quest_titles"))
	{
		table.quest_titles = read_locale_map("quest_titles");
	}
	if (root.has("quest_descriptions"))
	{
		table.quest_descriptions = read_locale_map("quest_descriptions");
	}
	if (root.has("beat_lines"))
	{
		table.beat_lines = read_locale_map("beat_lines");
	}
	return table;
}
} // namespace manaclub::game::pack_loader_detail
