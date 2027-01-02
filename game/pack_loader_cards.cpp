#include "game/pack_loader_internal.h"

#include "engine/assets/json.h"
#include "game/json_codec.h"
#include "rules/card.h"
#include "rules/mana.h"
#include "rules/match.h"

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
rules::SpellEffect load_effect(const labrador::JsonValue& node)
{
	return codec::read_spell_effect(node);
}

rules::ModalOption load_modal_option(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 3> allowed = {
		"label",
		"effect",
		"effects",
	};
	node.reject_unknown_keys(allowed);

	rules::ModalOption opt;
	opt.label = node.string("label");
	if (node.has("effect") && node.has("effects"))
	{
		throw std::runtime_error(node.where() + ": cannot specify both 'effect' and 'effects'.");
	}
	if (node.has("effect"))
	{
		rules::SpellEffect eff = load_effect(node.object("effect"));
		if (eff.kind != rules::EffectKind::none)
		{
			opt.effects.push_back(std::move(eff));
		}
	}
	if (node.has("effects"))
	{
		const labrador::JsonValue effs = node.array("effects");
		codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
		opt.effects.reserve(effs.size());
		for (std::size_t i = 0; i < effs.size(); ++i)
		{
			opt.effects.push_back(load_effect(effs.at(i)));
		}
	}
	return opt;
}

rules::AdditionalCostDef load_additional_cost(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 2> allowed = {
		"kind",
		"count",
	};
	node.reject_unknown_keys(allowed);

	rules::AdditionalCostDef cost;
	cost.kind = codec::parse_enum_field(node, "kind", rules::parse_additional_cost_kind);
	cost.count = node.integer_or("count", 1);
	return cost;
}

rules::SagaChapterDef load_saga_chapter(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 4> allowed = {
		"chapter",
		"label",
		"effect",
		"effects",
	};
	node.reject_unknown_keys(allowed);

	rules::SagaChapterDef ch;
	ch.chapter = node.integer("chapter");
	ch.label = node.string("label");
	if (node.has("effect") && node.has("effects"))
	{
		throw std::runtime_error(node.where() + ": cannot specify both 'effect' and 'effects'.");
	}
	if (node.has("effect"))
	{
		rules::SpellEffect eff = load_effect(node.object("effect"));
		if (eff.kind != rules::EffectKind::none)
		{
			ch.effects.push_back(std::move(eff));
		}
	}
	if (node.has("effects"))
	{
		const labrador::JsonValue effs = node.array("effects");
		codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
		ch.effects.reserve(effs.size());
		for (std::size_t i = 0; i < effs.size(); ++i)
		{
			ch.effects.push_back(load_effect(effs.at(i)));
		}
	}
	return ch;
}

rules::ActivatedAbilityDef load_activated_ability(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 9> allowed = {
		"label",		 "mana_cost", "tap",	 "sacrifice_self", "sorcery_speed",
		"once_per_turn", "effect",	  "effects", "charge_cost",
	};
	node.reject_unknown_keys(allowed);

	rules::ActivatedAbilityDef ab;
	ab.label = node.string("label");
	if (node.has("mana_cost"))
	{
		ab.mana_cost = codec::parse_enum_field(node, "mana_cost", rules::parse_mana_cost);
	}
	ab.tap = node.boolean_or("tap", false);
	ab.sacrifice_self = node.boolean_or("sacrifice_self", false);
	ab.sorcery_speed = node.boolean_or("sorcery_speed", false);
	ab.once_per_turn = node.boolean_or("once_per_turn", false);
	ab.charge_cost = node.integer_or("charge_cost", 0);
	if (node.has("effect") && node.has("effects"))
	{
		throw std::runtime_error(node.where() + ": cannot specify both 'effect' and 'effects'.");
	}
	if (node.has("effect"))
	{
		rules::SpellEffect eff = load_effect(node.object("effect"));
		if (eff.kind != rules::EffectKind::none)
		{
			ab.effects.push_back(std::move(eff));
		}
	}
	if (node.has("effects"))
	{
		const labrador::JsonValue effs = node.array("effects");
		codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
		ab.effects.reserve(effs.size());
		for (std::size_t i = 0; i < effs.size(); ++i)
		{
			ab.effects.push_back(load_effect(effs.at(i)));
		}
	}
	return ab;
}

rules::StaticBuffDef load_static_buff(const labrador::JsonValue& node)
{
	return codec::read_static_buff_def(node);
}

rules::CostModifierDef load_cost_modifier(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 9> allowed = {
		"scope",		   "generic_delta",	   "card_type",
		"subtype",		   "noncreature_only", "scale_per_matching_permanent",
		"scale_card_type", "scale_subtype",	   "scale_controller_only",
	};
	node.reject_unknown_keys(allowed);

	rules::CostModifierDef mod;
	if (node.has("scope"))
	{
		mod.scope = codec::parse_enum_field(node, "scope", rules::parse_cost_modifier_scope);
	}
	mod.generic_delta = node.integer("generic_delta");
	if (node.has("card_type"))
	{
		mod.card_type = codec::parse_enum_field(node, "card_type", rules::parse_card_type);
	}
	mod.subtype = node.string_or("subtype", "");
	mod.noncreature_only = node.boolean_or("noncreature_only", false);
	mod.scale_per_matching_permanent = node.boolean_or("scale_per_matching_permanent", false);
	if (node.has("scale_card_type"))
	{
		mod.scale_card_type =
			codec::parse_enum_field(node, "scale_card_type", rules::parse_card_type);
	}
	mod.scale_subtype = node.string_or("scale_subtype", "");
	mod.scale_controller_only = node.boolean_or("scale_controller_only", true);
	return mod;
}

rules::StaticRuleDef load_static_rule(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 2> allowed = {
		"enters_tapped_scope",
		"prevent_opponent_lifegain",
	};
	node.reject_unknown_keys(allowed);

	rules::StaticRuleDef rule;
	if (node.has("enters_tapped_scope"))
	{
		rule.enters_tapped_scope =
			codec::parse_enum_field(node, "enters_tapped_scope", rules::parse_permanent_scope);
	}
	rule.prevent_opponent_lifegain = node.boolean_or("prevent_opponent_lifegain", false);
	return rule;
}

rules::TriggerDef load_trigger(const labrador::JsonValue& node)
{
	return codec::read_trigger_def(node);
}

rules::EmblemDef load_emblem(const labrador::JsonValue& node)
{
	return codec::read_emblem_def(node);
}

rules::LoyaltyAbilityDef load_loyalty_ability(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 4> allowed = {
		"label",
		"loyalty_delta",
		"effects",
		"creates_emblem",
	};
	node.reject_unknown_keys(allowed);

	rules::LoyaltyAbilityDef ab;
	ab.label = node.string_or("label", "");
	ab.loyalty_delta = node.integer_or("loyalty_delta", 0);
	if (node.has("effects"))
	{
		const labrador::JsonValue effs = node.array("effects");
		codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
		ab.effects.reserve(effs.size());
		for (std::size_t i = 0; i < effs.size(); ++i)
		{
			ab.effects.push_back(load_effect(effs.at(i)));
		}
	}
	if (node.has("creates_emblem"))
	{
		ab.creates_emblem = load_emblem(node.object("creates_emblem"));
	}
	return ab;
}

rules::CardFaceDef load_card_face(const labrador::JsonValue& node, std::string_view card_id)
{
	constexpr std::array<std::string_view, 23> allowed = {
		"name",
		"cost",
		"type",
		"subtypes",
		"produces",
		"produces_colors",
		"enters_tapped",
		"color",
		"power",
		"toughness",
		"starting_loyalty",
		"ward_cost",
		"keywords",
		"effects",
		"activated_abilities",
		"static_buffs",
		"triggers",
		"loyalty_abilities",
		"rules_text",
		"flavor_text",
		"art",
		"protection_colors",
		"replacements",
	};
	node.reject_unknown_keys(allowed);

	rules::CardFaceDef face;
	face.name = node.string("name");
	if (node.has("cost"))
	{
		face.cost = codec::parse_enum_field(node, "cost", rules::parse_mana_cost);
	}
	if (node.has("type"))
	{
		face.type = codec::parse_enum_field(node, "type", rules::parse_card_type);
	}
	if (node.has("subtypes"))
	{
		face.subtypes = codec::read_string_array(node, "subtypes");
	}
	auto push_unique_color = [&](rules::ManaColor c) noexcept
	{
		if (!face.produces_colors.contains(c))
		{
			face.produces_colors.push_back(c);
		}
	};
	if (node.has("produces"))
	{
		push_unique_color(codec::parse_enum_field(node, "produces", rules::parse_mana_color));
	}
	if (node.has("produces_colors"))
	{
		for (const rules::ManaColor c : codec::read_color_array(node, "produces_colors"))
		{
			push_unique_color(c);
		}
	}
	face.enters_tapped = node.boolean_or("enters_tapped", false);
	if (node.has("color"))
	{
		face.color = codec::parse_enum_field(node, "color", rules::parse_mana_color);
	}
	face.power = node.integer_or("power", 0);
	face.toughness = node.integer_or("toughness", 0);
	face.starting_loyalty = node.integer_or("starting_loyalty", 0);
	if (face.starting_loyalty < 0)
	{
		throw std::runtime_error(node.where() + ": card '" + std::string(card_id) +
								 "' back_face field 'starting_loyalty' must be >= 0 (got " +
								 std::to_string(face.starting_loyalty) + ").");
	}
	face.ward_cost = node.integer_or("ward_cost", 0);
	if (face.ward_cost < 0)
	{
		throw std::runtime_error(node.where() + ": card '" + std::string(card_id) +
								 "' back_face field 'ward_cost' must be >= 0 (got " +
								 std::to_string(face.ward_cost) + ").");
	}
	if (node.has("keywords"))
	{
		face.keywords = codec::read_keyword_array(node.array("keywords"), "keywords");
	}
	if (node.has("effects"))
	{
		const labrador::JsonValue effs = node.array("effects");
		codec::require_element_limit(effs, effs.size(), codec::k_max_array_items, "effects");
		face.effects.reserve(effs.size());
		for (std::size_t i = 0; i < effs.size(); ++i)
		{
			face.effects.push_back(load_effect(effs.at(i)));
		}
	}
	if (node.has("activated_abilities"))
	{
		const labrador::JsonValue abs = node.array("activated_abilities");
		codec::require_element_limit(abs, abs.size(), codec::k_max_array_items,
									 "activated_abilities");
		face.activated_abilities.reserve(abs.size());
		for (std::size_t i = 0; i < abs.size(); ++i)
		{
			face.activated_abilities.push_back(load_activated_ability(abs.at(i)));
		}
	}
	if (node.has("static_buffs"))
	{
		const labrador::JsonValue buffs = node.array("static_buffs");
		codec::require_element_limit(buffs, buffs.size(), codec::k_max_array_items, "static_buffs");
		face.static_buffs.reserve(buffs.size());
		for (std::size_t i = 0; i < buffs.size(); ++i)
		{
			face.static_buffs.push_back(load_static_buff(buffs.at(i)));
		}
	}
	if (node.has("triggers"))
	{
		const labrador::JsonValue triggers = node.array("triggers");
		codec::require_element_limit(triggers, triggers.size(), codec::k_max_array_items,
									 "triggers");
		face.triggers.reserve(triggers.size());
		for (std::size_t i = 0; i < triggers.size(); ++i)
		{
			face.triggers.push_back(load_trigger(triggers.at(i)));
		}
	}
	if (node.has("loyalty_abilities"))
	{
		const labrador::JsonValue labs = node.array("loyalty_abilities");
		codec::require_element_limit(labs, labs.size(), 16u, "loyalty_abilities");
		face.loyalty_abilities.reserve(labs.size());
		for (std::size_t i = 0; i < labs.size(); ++i)
		{
			face.loyalty_abilities.push_back(load_loyalty_ability(labs.at(i)));
		}
	}
	face.rules_text = node.string_or("rules_text", "");
	face.flavor_text = node.string_or("flavor_text", "");
	face.art = node.string_or("art", "");
	if (node.has("protection_colors"))
	{
		face.protection_colors =
			codec::read_mana_color_flags(node.array("protection_colors"), "protection_colors");
	}
	if (node.has("replacements"))
	{
		face.replacements =
			codec::read_replacement_defs(node.array("replacements"), "replacements");
	}
	return face;
}

rules::MatchSideOverrides load_match_side_overrides(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 3> allowed = {
		"starting_life",
		"starting_hand_size",
		"emblems",
	};
	node.reject_unknown_keys(allowed);

	rules::MatchSideOverrides side;
	if (node.has("starting_life"))
	{
		side.starting_life = node.integer("starting_life");
	}
	if (node.has("starting_hand_size"))
	{
		side.starting_hand_size = node.integer("starting_hand_size");
	}
	if (node.has("emblems"))
	{
		const labrador::JsonValue emblems = node.array("emblems");
		codec::require_element_limit(emblems, emblems.size(), 64u, "emblems");
		side.emblems.reserve(emblems.size());
		for (std::size_t i = 0; i < emblems.size(); ++i)
		{
			side.emblems.push_back(load_emblem(emblems.at(i)));
		}
	}
	return side;
}

rules::MatchRuleOverrides load_match_rule_overrides(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 1> allowed = {"sides"};
	node.reject_unknown_keys(allowed);

	rules::MatchRuleOverrides ov;
	const labrador::JsonValue sides = node.array("sides");
	if (sides.size() != 2u)
	{
		throw std::runtime_error(sides.where() +
								 ": field 'sides' must be an array of size 2 (got " +
								 std::to_string(sides.size()) + ").");
	}
	for (std::size_t i = 0; i < 2u; ++i)
	{
		ov.sides[i] = load_match_side_overrides(sides.at(i));
	}
	return ov;
}

std::vector<rules::CardDef> load_cards(const labrador::JsonDocument& doc,
									   std::vector<world::PackDiagnostic>& diags)
{
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 1> root_allowed = {"cards"};
	root.reject_unknown_keys(root_allowed);

	const labrador::JsonValue cards_node = root.array("cards");
	constexpr std::array<std::string_view, 54> card_allowed = {
		"id",
		"name",
		"cost",
		"type",
		"rarity",
		"subtypes",
		"produces",
		"produces_colors",
		"enters_tapped",
		"color",
		"is_token",
		"is_equipment",
		"is_aura",
		"equip_cost",
		"grants_power",
		"grants_toughness",
		"grants_keywords",
		"grants_ward_cost",
		"grants_protection_colors",
		"power",
		"toughness",
		"ward_cost",
		"protection_colors",
		"keywords",
		"effect",
		"effects",
		"has_x_cost",
		"cycling_cost",
		"flashback_cost",
		"modal_options",
		"additional_cost",
		"saga_chapters",
		"activated_abilities",
		"static_buffs",
		"cost_modifiers",
		"static_rules",
		"replacements",
		"triggers",
		"rules_text",
		"flavor_text",
		"art",
		"single_price",
		"purchasable_single",
		"has_delve",
		"has_convoke",
		"escape_cost",
		"escape_exile_count",
		"kicker_cost",
		"kicked_effects",
		"kicked_plus_counters",
		"starting_loyalty",
		"loyalty_abilities",
		"multi_face_kind",
		"back_face",
	};

	codec::require_element_limit(cards_node, cards_node.size(), codec::k_max_array_items, "cards");
	std::vector<rules::CardDef> cards;
	cards.reserve(cards_node.size());
	for (std::size_t i = 0; i < cards_node.size(); ++i)
	{
		std::string entity_id = "#" + std::to_string(i);
		try
		{
			const labrador::JsonValue node = cards_node.at(i);
			entity_id = extract_entity_id(node, i);
			node.reject_unknown_keys(card_allowed);

			rules::CardDef card;
			card.id = node.identifier("id");
			card.name = node.string("name");
			card.cost = codec::parse_enum_field(node, "cost", rules::parse_mana_cost);
			card.type = codec::parse_enum_field(node, "type", rules::parse_card_type);

			if (node.has("rarity"))
			{
				card.rarity = codec::parse_enum_field(node, "rarity", rules::parse_card_rarity);
			}

			if (node.has("subtypes"))
			{
				card.subtypes = codec::read_string_array(node, "subtypes");
			}

			auto push_unique_color = [&](rules::ManaColor c) noexcept
			{
				if (!card.produces_colors.contains(c))
				{
					card.produces_colors.push_back(c);
				}
			};
			if (node.has("produces"))
			{
				push_unique_color(
					codec::parse_enum_field(node, "produces", rules::parse_mana_color));
			}
			if (node.has("produces_colors"))
			{
				for (const rules::ManaColor c : codec::read_color_array(node, "produces_colors"))
				{
					push_unique_color(c);
				}
			}

			card.enters_tapped = node.boolean_or("enters_tapped", false);

			if (node.has("color"))
			{
				card.color = codec::parse_enum_field(node, "color", rules::parse_mana_color);
			}

			card.is_token = node.boolean_or("is_token", false);
			card.is_equipment = node.boolean_or("is_equipment", false);
			card.is_aura = node.boolean_or("is_aura", false);
			if (node.has("equip_cost"))
			{
				card.equip_cost =
					codec::parse_enum_field(node, "equip_cost", rules::parse_mana_cost);
			}
			card.grants_power = node.integer_or("grants_power", 0);
			card.grants_toughness = node.integer_or("grants_toughness", 0);
			if (node.has("grants_keywords"))
			{
				card.grants_keywords =
					codec::read_keyword_array(node.array("grants_keywords"), "grants_keywords");
			}
			if (node.has("grants_protection_colors"))
			{
				card.grants_protection_colors = codec::read_mana_color_flags(
					node.array("grants_protection_colors"), "grants_protection_colors");
			}
			card.grants_ward_cost = node.integer_or("grants_ward_cost", 0);
			if (card.grants_ward_cost < 0)
			{
				throw std::runtime_error(node.where() + ": card '" + card.id +
										 "' field 'grants_ward_cost' must be >= 0 (got " +
										 std::to_string(card.grants_ward_cost) + ").");
			}
			card.power = node.integer_or("power", 0);
			card.toughness = node.integer_or("toughness", 0);
			card.ward_cost = node.integer_or("ward_cost", 0);
			if (card.ward_cost < 0)
			{
				throw std::runtime_error(node.where() + ": card '" + card.id +
										 "' field 'ward_cost' must be >= 0 (got " +
										 std::to_string(card.ward_cost) + ").");
			}
			if (node.has("protection_colors"))
			{
				card.protection_colors = codec::read_mana_color_flags(
					node.array("protection_colors"), "protection_colors");
			}

			if (node.has("keywords"))
			{
				card.keywords = codec::read_keyword_array(node.array("keywords"), "keywords");
			}

			if (node.has("effect") && node.has("effects"))
			{
				throw std::runtime_error(node.where() + ": card '" + card.id +
										 "' cannot specify both 'effect' and 'effects'.");
			}
			if (node.has("effect"))
			{
				rules::SpellEffect eff = load_effect(node.object("effect"));
				if (eff.kind == rules::EffectKind::none)
				{
					if (card.is_aura)
					{
						card.aura_target = eff.target;
					}
				}
				else
				{
					card.effects.push_back(std::move(eff));
				}
			}
			if (node.has("effects"))
			{
				const labrador::JsonValue effs = node.array("effects");
				codec::require_element_limit(effs, effs.size(), codec::k_max_array_items,
											 "effects");
				card.effects.reserve(effs.size());
				for (std::size_t j = 0; j < effs.size(); ++j)
				{
					card.effects.push_back(load_effect(effs.at(j)));
				}
			}

			card.has_x_cost = node.boolean_or("has_x_cost", false);
			if (node.has("cycling_cost"))
			{
				const std::string text = node.string("cycling_cost");
				if (!text.empty())
				{
					try
					{
						card.cycling_cost = rules::parse_mana_cost(text);
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(node.where() + ": card '" + card.id +
												 "' field 'cycling_cost': " + err.what());
					}
				}
			}
			if (node.has("flashback_cost"))
			{
				const std::string text = node.string("flashback_cost");
				if (!text.empty())
				{
					try
					{
						card.flashback_cost = rules::parse_mana_cost(text);
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(node.where() + ": card '" + card.id +
												 "' field 'flashback_cost': " + err.what());
					}
				}
			}
			if (node.has("modal_options"))
			{
				const labrador::JsonValue opts = node.array("modal_options");
				codec::require_element_limit(opts, opts.size(), codec::k_max_array_items,
											 "modal_options");
				card.modal_options.reserve(opts.size());
				for (std::size_t j = 0; j < opts.size(); ++j)
				{
					card.modal_options.push_back(load_modal_option(opts.at(j)));
				}
			}
			if (node.has("additional_cost"))
			{
				card.additional_cost = load_additional_cost(node.object("additional_cost"));
			}
			if (node.has("saga_chapters"))
			{
				const labrador::JsonValue chs = node.array("saga_chapters");
				codec::require_element_limit(chs, chs.size(), codec::k_max_array_items,
											 "saga_chapters");
				card.saga_chapters.reserve(chs.size());
				for (std::size_t j = 0; j < chs.size(); ++j)
				{
					card.saga_chapters.push_back(load_saga_chapter(chs.at(j)));
				}
			}

			if (node.has("activated_abilities"))
			{
				const labrador::JsonValue abs = node.array("activated_abilities");
				codec::require_element_limit(abs, abs.size(), codec::k_max_array_items,
											 "activated_abilities");
				card.activated_abilities.reserve(abs.size());
				for (std::size_t j = 0; j < abs.size(); ++j)
				{
					card.activated_abilities.push_back(load_activated_ability(abs.at(j)));
				}
			}

			if (node.has("static_buffs"))
			{
				const labrador::JsonValue buffs = node.array("static_buffs");
				codec::require_element_limit(buffs, buffs.size(), codec::k_max_array_items,
											 "static_buffs");
				card.static_buffs.reserve(buffs.size());
				for (std::size_t j = 0; j < buffs.size(); ++j)
				{
					card.static_buffs.push_back(load_static_buff(buffs.at(j)));
				}
			}

			if (node.has("cost_modifiers"))
			{
				const labrador::JsonValue mods = node.array("cost_modifiers");
				codec::require_element_limit(mods, mods.size(), codec::k_max_array_items,
											 "cost_modifiers");
				card.cost_modifiers.reserve(mods.size());
				for (std::size_t j = 0; j < mods.size(); ++j)
				{
					card.cost_modifiers.push_back(load_cost_modifier(mods.at(j)));
				}
			}

			if (node.has("static_rules"))
			{
				const labrador::JsonValue srules = node.array("static_rules");
				codec::require_element_limit(srules, srules.size(), codec::k_max_array_items,
											 "static_rules");
				card.static_rules.reserve(srules.size());
				for (std::size_t j = 0; j < srules.size(); ++j)
				{
					card.static_rules.push_back(load_static_rule(srules.at(j)));
				}
			}

			if (node.has("replacements"))
			{
				card.replacements =
					codec::read_replacement_defs(node.array("replacements"), "replacements");
			}

			if (node.has("triggers"))
			{
				const labrador::JsonValue triggers = node.array("triggers");
				codec::require_element_limit(triggers, triggers.size(), codec::k_max_array_items,
											 "triggers");
				card.triggers.reserve(triggers.size());
				for (std::size_t j = 0; j < triggers.size(); ++j)
				{
					card.triggers.push_back(load_trigger(triggers.at(j)));
				}
			}

			card.rules_text = node.string_or("rules_text", "");
			card.flavor_text = node.string_or("flavor_text", "");
			card.art = node.string_or("art", "");
			if (node.has("single_price"))
			{
				const int price = node.integer("single_price");
				if (price < 0)
				{
					throw std::runtime_error(node.where() + ": card '" + card.id +
											 "' field 'single_price' must be >= 0 (got " +
											 std::to_string(price) + ").");
				}
				card.single_price = price;
			}
			card.purchasable_single = node.boolean_or("purchasable_single", true);
			card.has_delve = node.boolean_or("has_delve", false);
			card.has_convoke = node.boolean_or("has_convoke", false);
			if (node.has("escape_cost"))
			{
				const std::string text = node.string("escape_cost");
				if (!text.empty())
				{
					try
					{
						card.escape_cost = rules::parse_mana_cost(text);
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(node.where() + ": card '" + card.id +
												 "' field 'escape_cost': " + err.what());
					}
				}
			}
			card.escape_exile_count = node.integer_or("escape_exile_count", 0);
			if (card.escape_exile_count < 0)
			{
				throw std::runtime_error(node.where() + ": card '" + card.id +
										 "' field 'escape_exile_count' must be >= 0 (got " +
										 std::to_string(card.escape_exile_count) + ").");
			}
			if (node.has("kicker_cost"))
			{
				const std::string text = node.string("kicker_cost");
				if (!text.empty())
				{
					try
					{
						card.kicker_cost = rules::parse_mana_cost(text);
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(node.where() + ": card '" + card.id +
												 "' field 'kicker_cost': " + err.what());
					}
				}
			}
			if (node.has("kicked_effects"))
			{
				const labrador::JsonValue keffs = node.array("kicked_effects");
				codec::require_element_limit(keffs, keffs.size(), codec::k_max_array_items,
											 "kicked_effects");
				card.kicked_effects.reserve(keffs.size());
				for (std::size_t j = 0; j < keffs.size(); ++j)
				{
					card.kicked_effects.push_back(load_effect(keffs.at(j)));
				}
			}
			card.kicked_plus_counters = node.integer_or("kicked_plus_counters", 0);
			if (card.kicked_plus_counters < 0)
			{
				throw std::runtime_error(node.where() + ": card '" + card.id +
										 "' field 'kicked_plus_counters' must be >= 0 (got " +
										 std::to_string(card.kicked_plus_counters) + ").");
			}
			card.starting_loyalty = node.integer_or("starting_loyalty", 0);
			if (card.starting_loyalty < 0)
			{
				throw std::runtime_error(node.where() + ": card '" + card.id +
										 "' field 'starting_loyalty' must be >= 0 (got " +
										 std::to_string(card.starting_loyalty) + ").");
			}
			if (node.has("loyalty_abilities"))
			{
				const labrador::JsonValue labs = node.array("loyalty_abilities");
				codec::require_element_limit(labs, labs.size(), 16u, "loyalty_abilities");
				card.loyalty_abilities.reserve(labs.size());
				for (std::size_t j = 0; j < labs.size(); ++j)
				{
					card.loyalty_abilities.push_back(load_loyalty_ability(labs.at(j)));
				}
			}
			if (node.has("multi_face_kind"))
			{
				card.multi_face_kind =
					codec::parse_enum_field(node, "multi_face_kind", rules::parse_multi_face_kind);
			}
			if (node.has("back_face"))
			{
				card.back_face = load_card_face(node.object("back_face"), card.id);
			}
			cards.push_back(std::move(card));
		}
		catch (const std::exception& err)
		{
			add_error_diag(diags, "cards.json", std::move(entity_id), "", err.what());
		}
	}

	return cards;
}
} // namespace manaclub::game::pack_loader_detail
