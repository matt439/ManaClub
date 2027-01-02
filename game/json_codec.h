#pragma once

#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/hardened_fs.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/mana.h"
#include "rules/match.h"
#include "world/achievements.h"
#include "world/club.h"
#include "world/pack.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace manaclub::game::codec
{
inline constexpr std::size_t k_read_chunk_size = 64u * 1024u;
inline constexpr std::size_t k_max_array_items = 4096u;
inline constexpr std::size_t k_max_map_entries = 4096u;
inline constexpr std::size_t k_max_collection_entries = 10000u;
inline constexpr std::size_t k_max_custom_decks = 64u;
inline constexpr std::size_t k_max_deck_entries = 1024u;
inline constexpr std::size_t k_max_active_bounties = 32u;
inline constexpr std::size_t k_max_battlefield_parse_items = 1024u;
inline constexpr std::size_t k_max_rounds = 64u;
inline constexpr std::size_t k_max_command_log_items = 4096u;

// -------------------------------------------------------------------------
// Bounded JSON IO & common parsing helpers
// -------------------------------------------------------------------------

inline void check_json_depth_and_size(std::string_view text, std::string_view source_name,
									  std::size_t max_bytes, std::size_t max_depth)
{
	if (text.size() > max_bytes)
	{
		throw std::runtime_error("'" + std::string(source_name) + "': JSON size " +
								 std::to_string(text.size()) + " bytes exceeds limit of " +
								 std::to_string(max_bytes) + " bytes.");
	}

	std::size_t depth = 0;
	bool in_string = false;
	bool escaped = false;
	for (const char ch : text)
	{
		if (in_string)
		{
			if (escaped)
			{
				escaped = false;
			}
			else if (ch == '\\')
			{
				escaped = true;
			}
			else if (ch == '"')
			{
				in_string = false;
			}
			continue;
		}
		if (ch == '"')
		{
			in_string = true;
		}
		else if (ch == '{' || ch == '[')
		{
			++depth;
			if (depth > max_depth)
			{
				throw std::runtime_error("'" + std::string(source_name) +
										 "': JSON nesting depth exceeds limit of " +
										 std::to_string(max_depth) + ".");
			}
		}
		else if (ch == '}' || ch == ']')
		{
			if (depth > 0)
			{
				--depth;
			}
		}
	}
}

inline void require_element_limit(const labrador::JsonValue& node, std::size_t count,
								  std::size_t limit, std::string_view label)
{
	if (count > limit)
	{
		throw std::runtime_error(node.where() + ": " + std::string(label) + " count " +
								 std::to_string(count) + " exceeds limit of " +
								 std::to_string(limit) + ".");
	}
}

inline std::string backup_path_for(const std::string& path)
{
	return path + ".bak";
}

inline std::string mana_color_string(rules::ManaColor color)
{
	return std::string(1, rules::to_char(color));
}

inline rules::Phase parse_phase(std::string_view text)
{
	if (text == "mulligan")
		return rules::Phase::mulligan;
	if (text == "untap")
		return rules::Phase::untap;
	if (text == "upkeep")
		return rules::Phase::upkeep;
	if (text == "draw")
		return rules::Phase::draw;
	if (text == "main_1")
		return rules::Phase::main_1;
	if (text == "combat_attackers")
		return rules::Phase::combat_attackers;
	if (text == "combat_blockers")
		return rules::Phase::combat_blockers;
	if (text == "combat_first_strike_damage")
		return rules::Phase::combat_first_strike_damage;
	if (text == "combat_damage")
		return rules::Phase::combat_damage;
	if (text == "main_2")
		return rules::Phase::main_2;
	if (text == "end")
		return rules::Phase::end;
	if (text == "cleanup")
		return rules::Phase::cleanup;
	throw std::invalid_argument("Unknown phase '" + std::string(text) + "'.");
}

inline bool is_valid_duel_modifier(rules::DuelModifier modifier) noexcept
{
	switch (modifier)
	{
	case rules::DuelModifier::none:
	case rules::DuelModifier::pauper:
	case rules::DuelModifier::singleton:
	case rules::DuelModifier::turbo_mana:
	case rules::DuelModifier::fast_start:
	case rules::DuelModifier::emblem_power:
	case rules::DuelModifier::emblem_draw:
		return true;
	}
	return false;
}

inline bool is_valid_modifier_flags(rules::ModifierFlags flags) noexcept
{
	constexpr std::uint32_t k_valid_bits =
		rules::ModifierFlags::mask(rules::ModifierFlag::pauper) |
		rules::ModifierFlags::mask(rules::ModifierFlag::singleton) |
		rules::ModifierFlags::mask(rules::ModifierFlag::turbo_mana) |
		rules::ModifierFlags::mask(rules::ModifierFlag::fast_start) |
		rules::ModifierFlags::mask(rules::ModifierFlag::emblem_power) |
		rules::ModifierFlags::mask(rules::ModifierFlag::emblem_draw) |
		rules::ModifierFlags::mask(rules::ModifierFlag::peasant) |
		rules::ModifierFlags::mask(rules::ModifierFlag::tribal);
	return (flags.bits & ~k_valid_bits) == 0u;
}

inline std::string_view to_string_target_kind(rules::TargetKind kind) noexcept
{
	switch (kind)
	{
	case rules::TargetKind::none:
		return "none";
	case rules::TargetKind::player:
		return "player";
	case rules::TargetKind::permanent:
		return "permanent";
	case rules::TargetKind::stack_item:
		return "stack_item";
	case rules::TargetKind::graveyard_card:
		return "graveyard_card";
	}
	return "unknown";
}

inline rules::TargetKind parse_target_kind(std::string_view text)
{
	if (text == "none")
		return rules::TargetKind::none;
	if (text == "player")
		return rules::TargetKind::player;
	if (text == "permanent")
		return rules::TargetKind::permanent;
	if (text == "stack_item")
		return rules::TargetKind::stack_item;
	if (text == "graveyard_card")
		return rules::TargetKind::graveyard_card;
	throw std::invalid_argument("Unknown target kind '" + std::string(text) + "'.");
}

inline bool is_valid_ai_difficulty(rules::AiDifficulty difficulty) noexcept
{
	switch (difficulty)
	{
	case rules::AiDifficulty::rookie:
	case rules::AiDifficulty::veteran:
	case rules::AiDifficulty::master:
		return true;
	}
	return false;
}

namespace detail
{
	inline void append_enum_suggestion(std::string& msg, std::string_view text,
									   std::span<const std::string_view> known_values)
	{
#if !defined(__EMSCRIPTEN__)
		if (!known_values.empty())
		{
			const std::string_view match = world::closest_match(text, known_values);
			if (!match.empty())
			{
				msg += " Did you mean '";
				msg += match;
				msg += "'?";
			}
		}
#else
		(void)msg;
		(void)text;
		(void)known_values;
#endif
	}
} // namespace detail

// Rejects duplicate or unknown object keys using node.keys(), appending a
// Damerau-Levenshtein typo suggestion on native builds.
inline void reject_unknown_keys_suggest(const labrador::JsonValue& node,
										std::span<const std::string_view> allowed)
{
#if defined(__EMSCRIPTEN__)
	node.reject_unknown_keys(allowed);
#else
	const std::vector<std::string> keys = node.keys();
	std::set<std::string_view> seen;
	for (const std::string& key : keys)
	{
		if (!seen.insert(key).second)
		{
			throw std::runtime_error(node.where() + ": duplicate key '" + key + "'.");
		}
		bool found = false;
		for (const std::string_view ok : allowed)
		{
			if (ok == key)
			{
				found = true;
				break;
			}
		}
		if (!found)
		{
			std::string msg = node.where() + ": unknown key '" + key + "'.";
			const std::string_view match = world::closest_match(key, allowed);
			if (!match.empty())
			{
				msg += " Did you mean '";
				msg += match;
				msg += "'?";
			}
			throw std::runtime_error(std::move(msg));
		}
	}
#endif
}

template <typename ParseFn>
auto parse_enum_field(const labrador::JsonValue& node, const char* key_name, ParseFn parse_fn,
					  std::span<const std::string_view> known_values = {})
{
	const std::string text = node.string(key_name);
	try
	{
		return parse_fn(text);
	}
	catch (const std::invalid_argument& err)
	{
		std::string msg = node.where() + " field '" + key_name + "': " + err.what();
#if !defined(__EMSCRIPTEN__)
		detail::append_enum_suggestion(msg, text, known_values);
#else
		(void)known_values;
#endif
		throw std::runtime_error(std::move(msg));
	}
}

template <typename ParseFn>
auto parse_enum_element(const labrador::JsonValue& elem, const char* field_name, ParseFn parse_fn,
						std::span<const std::string_view> known_values = {})
{
	const std::string text = elem.as_string();
	try
	{
		return parse_fn(text);
	}
	catch (const std::invalid_argument& err)
	{
		std::string msg = elem.where() + " (" + field_name + "): " + err.what();
#if !defined(__EMSCRIPTEN__)
		detail::append_enum_suggestion(msg, text, known_values);
#else
		(void)known_values;
#endif
		throw std::runtime_error(std::move(msg));
	}
}

// JSON strings may carry escaped NUL characters; free-form identifiers that later feed
// C-string APIs or map keys must not.
inline void require_no_embedded_nul(const labrador::JsonValue& node, std::string_view key_name,
									std::string_view value)
{
	if (value.find('\0') != std::string_view::npos)
	{
		throw std::runtime_error(node.where() + " field '" + std::string(key_name) +
								 "': value must not contain embedded NUL bytes.");
	}
}

inline std::uint32_t read_uint32(const labrador::JsonValue& node, const char* key_name)
{
	const std::uint64_t val = node.uinteger64(key_name);
	if (val > std::numeric_limits<std::uint32_t>::max())
	{
		throw std::runtime_error(node.where() + " field '" + key_name + "': value " +
								 std::to_string(val) + " exceeds uint32 range.");
	}
	return static_cast<std::uint32_t>(val);
}

inline std::size_t read_size_t(const labrador::JsonValue& node, const char* key_name)
{
	const std::uint64_t val = node.uinteger64(key_name);
	if (val > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()))
	{
		throw std::runtime_error(node.where() + " field '" + key_name + "': value " +
								 std::to_string(val) + " exceeds size_t range.");
	}
	return static_cast<std::size_t>(val);
}

// -------------------------------------------------------------------------
// Shared JSON primitive & DTO writers / readers
// -------------------------------------------------------------------------

inline void write_string_array(labrador::JsonWriter& writer, std::string_view key_name,
							   const std::vector<std::string>& items)
{
	writer.key(key_name);
	writer.begin_array();
	for (const std::string& item : items)
	{
		writer.string(item);
	}
	writer.end_array();
}

inline std::vector<std::string> read_string_array_node(const labrador::JsonValue& arr,
													   std::string_view label = "string_array")
{
	require_element_limit(arr, arr.size(), k_max_array_items, label);
	std::vector<std::string> result;
	result.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		result.push_back(arr.at(i).as_string());
	}
	return result;
}

inline std::vector<std::string> read_string_array(const labrador::JsonValue& node,
												  const char* key_name)
{
	return read_string_array_node(node.array(key_name), key_name);
}

inline void write_int_array(labrador::JsonWriter& writer, std::string_view key_name,
							const std::vector<int>& items)
{
	writer.key(key_name);
	writer.begin_array();
	for (const int item : items)
	{
		writer.integer(static_cast<std::int64_t>(item));
	}
	writer.end_array();
}

inline std::vector<int> read_int_array(const labrador::JsonValue& node, const char* key_name)
{
	const labrador::JsonValue arr = node.array(key_name);
	require_element_limit(arr, arr.size(), k_max_array_items, key_name);
	std::vector<int> result;
	result.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		result.push_back(arr.at(i).as_integer());
	}
	return result;
}

template <std::size_t N>
void write_fixed_int_array(labrador::JsonWriter& writer, std::string_view key_name,
						   const std::array<int, N>& items)
{
	writer.key(key_name);
	writer.begin_array();
	for (const int item : items)
	{
		writer.integer(static_cast<std::int64_t>(item));
	}
	writer.end_array();
}

template <std::size_t N>
std::array<int, N> read_fixed_int_array(const labrador::JsonValue& node, const char* key_name)
{
	const labrador::JsonValue arr = node.array(key_name);
	if (arr.size() != N)
	{
		throw std::runtime_error(arr.where() + ": expected array of size " + std::to_string(N) +
								 ", got " + std::to_string(arr.size()) + ".");
	}
	std::array<int, N> result{};
	for (std::size_t i = 0; i < N; ++i)
	{
		result[i] = arr.at(i).as_integer();
	}
	return result;
}

inline void write_color_array(labrador::JsonWriter& writer, std::string_view key_name,
							  const std::vector<rules::ManaColor>& colors)
{
	writer.key(key_name);
	writer.begin_array();
	for (const rules::ManaColor color : colors)
	{
		writer.string(mana_color_string(color));
	}
	writer.end_array();
}

inline std::vector<rules::ManaColor> read_color_array(const labrador::JsonValue& node,
													  const char* key_name)
{
	const labrador::JsonValue arr = node.array(key_name);
	require_element_limit(arr, arr.size(), k_max_array_items, key_name);
	std::vector<rules::ManaColor> result;
	result.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		result.push_back(parse_enum_element(arr.at(i), key_name, rules::parse_mana_color));
	}
	return result;
}

inline void write_keyword_array(labrador::JsonWriter& writer, std::string_view key_name,
								const rules::KeywordFlags& flags)
{
	writer.key(key_name);
	writer.begin_array();
	for (int i = 0; i <= static_cast<int>(rules::Keyword::cant_block); ++i)
	{
		const auto kw = static_cast<rules::Keyword>(i);
		if (flags.has(kw))
		{
			writer.string(rules::to_string(kw));
		}
	}
	writer.end_array();
}

inline rules::KeywordFlags read_keyword_array(const labrador::JsonValue& arr,
											  const char* label = "keywords")
{
	require_element_limit(arr, arr.size(), 64u, label);
	rules::KeywordFlags flags{};
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		flags.add(parse_enum_element(arr.at(i), label, rules::parse_keyword));
	}
	return flags;
}

inline void write_mana_color_flags(labrador::JsonWriter& writer, std::string_view key_name,
								   const rules::ManaColorFlags& flags)
{
	writer.key(key_name);
	writer.begin_array();
	for (std::size_t i = 0; i < rules::mana_color_count; ++i)
	{
		const auto color = static_cast<rules::ManaColor>(i);
		if (flags.has(color))
		{
			writer.string(mana_color_string(color));
		}
	}
	writer.end_array();
}

inline rules::ManaColorFlags read_mana_color_flags(const labrador::JsonValue& arr,
												   const char* label = "protection_colors")
{
	require_element_limit(arr, arr.size(), 16u, label);
	rules::ManaColorFlags flags{};
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		flags.add(parse_enum_element(arr.at(i), label, rules::parse_mana_color));
	}
	return flags;
}

inline void write_modifier_flags(labrador::JsonWriter& writer, std::string_view key_name,
								 const rules::ModifierFlags& flags)
{
	writer.key(key_name);
	writer.begin_array();
	for (int i = 0; i <= static_cast<int>(rules::ModifierFlag::tribal); ++i)
	{
		const auto flag = static_cast<rules::ModifierFlag>(i);
		if (flags.has(flag))
		{
			writer.string(rules::to_string(flag));
		}
	}
	writer.end_array();
}

inline rules::ModifierFlags read_modifier_flags(const labrador::JsonValue& arr,
												const char* label = "modifiers")
{
	require_element_limit(arr, arr.size(), 32u, label);
	rules::ModifierFlags flags{};
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		flags.add(parse_enum_element(arr.at(i), label, rules::parse_modifier_flag));
	}
	return flags;
}

inline void write_replacement_def(labrador::JsonWriter& writer, const rules::ReplacementDef& rep)
{
	writer.begin_object();
	writer.key("kind");
	writer.string(rules::to_string(rep.kind));
	writer.key("amount");
	writer.integer(static_cast<std::int64_t>(rep.amount));
	writer.key("controller_only");
	writer.boolean(rep.controller_only);
	writer.key("self_only");
	writer.boolean(rep.self_only);
	writer.end_object();
}

inline rules::ReplacementDef read_replacement_def(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 4> allowed = {
		"kind",
		"amount",
		"controller_only",
		"self_only",
	};
	node.reject_unknown_keys(allowed);

	rules::ReplacementDef rep;
	rep.kind = parse_enum_field(node, "kind", rules::parse_replacement_kind);
	rep.amount = node.integer_or("amount", 0);
	rep.controller_only = node.boolean_or("controller_only", true);
	rep.self_only = node.boolean_or("self_only", true);
	return rep;
}

inline void write_replacement_defs(labrador::JsonWriter& writer, std::string_view key_name,
								   const std::vector<rules::ReplacementDef>& reps)
{
	writer.key(key_name);
	writer.begin_array();
	for (const rules::ReplacementDef& rep : reps)
	{
		write_replacement_def(writer, rep);
	}
	writer.end_array();
}

inline std::vector<rules::ReplacementDef> read_replacement_defs(const labrador::JsonValue& arr,
																const char* label = "replacements")
{
	require_element_limit(arr, arr.size(), k_max_array_items, label);
	std::vector<rules::ReplacementDef> reps;
	reps.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		reps.push_back(read_replacement_def(arr.at(i)));
	}
	return reps;
}

inline void write_spell_effect(labrador::JsonWriter& writer, const rules::SpellEffect& effect)
{
	writer.begin_object();
	writer.key("kind");
	writer.string(rules::to_string(effect.kind));
	if (effect.amount != 0)
	{
		writer.key("amount");
		writer.integer(static_cast<std::int64_t>(effect.amount));
	}
	if (effect.power_delta != 0)
	{
		writer.key("power_delta");
		writer.integer(static_cast<std::int64_t>(effect.power_delta));
	}
	if (effect.toughness_delta != 0)
	{
		writer.key("toughness_delta");
		writer.integer(static_cast<std::int64_t>(effect.toughness_delta));
	}
	if (effect.target != rules::EffectTarget::default_target)
	{
		writer.key("target");
		writer.string(rules::to_string(effect.target));
	}
	if (!effect.token_card_id.empty())
	{
		writer.key("token_id");
		writer.string(effect.token_card_id);
	}
	if (effect.mana_color.has_value())
	{
		writer.key("mana_color");
		writer.string(mana_color_string(*effect.mana_color));
	}
	if (effect.use_x)
	{
		writer.key("use_x");
		writer.boolean(true);
	}
	if (effect.enters_tapped)
	{
		writer.key("enters_tapped");
		writer.boolean(true);
	}
	if (effect.haste)
	{
		writer.key("haste");
		writer.boolean(true);
	}
	if (effect.sacrifice_at_end_step)
	{
		writer.key("sacrifice_at_end_step");
		writer.boolean(true);
	}
	if (!effect.grants_keywords.empty())
	{
		write_keyword_array(writer, "grants_keywords", effect.grants_keywords);
	}
	writer.end_object();
}

inline rules::SpellEffect read_spell_effect(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 12> allowed = {
		"kind",
		"amount",
		"power_delta",
		"toughness_delta",
		"target",
		"token_id",
		"mana_color",
		"use_x",
		"enters_tapped",
		"haste",
		"sacrifice_at_end_step",
		"grants_keywords",
	};
	node.reject_unknown_keys(allowed);

	rules::SpellEffect effect;
	effect.kind = parse_enum_field(node, "kind", rules::parse_effect_kind);
	effect.amount = node.integer_or("amount", 0);
	effect.power_delta = node.integer_or("power_delta", 0);
	effect.toughness_delta = node.integer_or("toughness_delta", 0);
	effect.use_x = node.boolean_or("use_x", false);
	effect.enters_tapped = node.boolean_or("enters_tapped", false);
	effect.haste = node.boolean_or("haste", false);
	effect.sacrifice_at_end_step = node.boolean_or("sacrifice_at_end_step", false);
	if (node.has("grants_keywords"))
	{
		effect.grants_keywords =
			read_keyword_array(node.array("grants_keywords"), "grants_keywords");
	}
	if (node.has("target"))
	{
		effect.target = parse_enum_field(node, "target", rules::parse_effect_target);
	}
	if (node.has("token_id"))
	{
		effect.token_card_id = node.identifier("token_id");
	}
	if (node.has("mana_color"))
	{
		effect.mana_color = parse_enum_field(node, "mana_color", rules::parse_mana_color);
	}
	return effect;
}

inline void write_static_buff_def(labrador::JsonWriter& writer, const rules::StaticBuffDef& buff)
{
	writer.begin_object();
	writer.key("scope");
	writer.string(rules::to_string(buff.scope));
	writer.key("subtype");
	writer.string(buff.subtype);
	writer.key("power_delta");
	writer.integer(static_cast<std::int64_t>(buff.power_delta));
	writer.key("toughness_delta");
	writer.integer(static_cast<std::int64_t>(buff.toughness_delta));
	write_keyword_array(writer, "keywords", buff.keywords);
	writer.key("ward_delta");
	writer.integer(static_cast<std::int64_t>(buff.ward_delta));
	if (!buff.protection_colors.empty())
	{
		write_mana_color_flags(writer, "protection_colors", buff.protection_colors);
	}
	writer.end_object();
}

inline rules::StaticBuffDef read_static_buff_def(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 7> allowed = {
		"scope",	"subtype",	  "power_delta",	   "toughness_delta",
		"keywords", "ward_delta", "protection_colors",
	};
	node.reject_unknown_keys(allowed);

	rules::StaticBuffDef buff;
	if (node.has("scope"))
	{
		buff.scope = parse_enum_field(node, "scope", rules::parse_static_buff_scope);
	}
	buff.subtype = node.string_or("subtype", "");
	require_no_embedded_nul(node, "subtype", buff.subtype);
	buff.power_delta = node.integer_or("power_delta", 0);
	buff.toughness_delta = node.integer_or("toughness_delta", 0);
	buff.ward_delta = node.integer_or("ward_delta", 0);
	if (node.has("keywords"))
	{
		buff.keywords = read_keyword_array(node.array("keywords"), "keywords");
	}
	if (node.has("protection_colors"))
	{
		buff.protection_colors =
			read_mana_color_flags(node.array("protection_colors"), "protection_colors");
	}
	return buff;
}

inline void write_trigger_def(labrador::JsonWriter& writer, const rules::TriggerDef& trigger)
{
	writer.begin_object();
	writer.key("event");
	writer.string(rules::to_string(trigger.event));
	writer.key("effects");
	writer.begin_array();
	for (const rules::SpellEffect& eff : trigger.effects)
	{
		write_spell_effect(writer, eff);
	}
	writer.end_array();
	writer.end_object();
}

inline rules::TriggerDef read_trigger_def(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 3> allowed = {
		"event",
		"effect",
		"effects",
	};
	node.reject_unknown_keys(allowed);

	rules::TriggerDef trigger;
	trigger.event = parse_enum_field(node, "event", rules::parse_trigger_event);
	if (node.has("effect") && node.has("effects"))
	{
		throw std::runtime_error(node.where() + ": cannot specify both 'effect' and 'effects'.");
	}
	if (node.has("effect"))
	{
		rules::SpellEffect eff = read_spell_effect(node.object("effect"));
		// EffectKind::none is a no-op placeholder; drop it in both the singular and the array
		// form so `effect: {kind: none}` and `effects: [{kind: none}]` load identically.
		if (eff.kind != rules::EffectKind::none)
		{
			trigger.effects.push_back(std::move(eff));
		}
	}
	if (node.has("effects"))
	{
		const labrador::JsonValue effs = node.array("effects");
		require_element_limit(effs, effs.size(), k_max_array_items, "effects");
		trigger.effects.reserve(effs.size());
		for (std::size_t i = 0; i < effs.size(); ++i)
		{
			rules::SpellEffect eff = read_spell_effect(effs.at(i));
			if (eff.kind != rules::EffectKind::none)
			{
				trigger.effects.push_back(std::move(eff));
			}
		}
	}
	return trigger;
}

inline void write_emblem_def(labrador::JsonWriter& writer, const rules::EmblemDef& emb)
{
	writer.begin_object();
	writer.key("id");
	writer.string(emb.id);
	writer.key("label");
	writer.string(emb.label);
	if (!emb.static_buffs.empty())
	{
		writer.key("static_buffs");
		writer.begin_array();
		for (const rules::StaticBuffDef& buff : emb.static_buffs)
		{
			write_static_buff_def(writer, buff);
		}
		writer.end_array();
	}
	if (!emb.triggers.empty())
	{
		writer.key("triggers");
		writer.begin_array();
		for (const rules::TriggerDef& trig : emb.triggers)
		{
			write_trigger_def(writer, trig);
		}
		writer.end_array();
	}
	writer.end_object();
}

inline rules::EmblemDef read_emblem_def(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 4> allowed = {
		"id",
		"label",
		"static_buffs",
		"triggers",
	};
	node.reject_unknown_keys(allowed);

	rules::EmblemDef emb;
	emb.id = node.string_or("id", "");
	require_no_embedded_nul(node, "id", emb.id);
	emb.label = node.string_or("label", "");
	if (node.has("static_buffs"))
	{
		const labrador::JsonValue buffs = node.array("static_buffs");
		require_element_limit(buffs, buffs.size(), 64u, "static_buffs");
		emb.static_buffs.reserve(buffs.size());
		for (std::size_t i = 0; i < buffs.size(); ++i)
		{
			emb.static_buffs.push_back(read_static_buff_def(buffs.at(i)));
		}
	}
	if (node.has("triggers"))
	{
		const labrador::JsonValue triggers = node.array("triggers");
		require_element_limit(triggers, triggers.size(), 64u, "triggers");
		emb.triggers.reserve(triggers.size());
		for (std::size_t i = 0; i < triggers.size(); ++i)
		{
			emb.triggers.push_back(read_trigger_def(triggers.at(i)));
		}
	}
	return emb;
}

inline void write_string_string_map(labrador::JsonWriter& writer, std::string_view key_name,
									const std::map<std::string, std::string>& items)
{
	writer.key(key_name);
	writer.begin_object();
	for (const auto& [k, v] : items)
	{
		writer.key(k);
		writer.string(v);
	}
	writer.end_object();
}

inline std::map<std::string, std::string>
read_string_string_map(const labrador::JsonValue& node, const char* key_name,
					   std::size_t limit = k_max_map_entries)
{
	const labrador::JsonValue obj = node.object(key_name);
	const std::vector<std::string> keys = obj.keys();
	require_element_limit(obj, keys.size(), limit, key_name);
	std::map<std::string, std::string> result;
	for (const std::string& k : keys)
	{
		if (k.empty() || k.find('\0') != std::string::npos)
		{
			throw std::runtime_error(obj.where() + ": " + std::string(key_name) +
									 " key must be non-empty without NUL bytes.");
		}
		const std::pair<std::map<std::string, std::string>::iterator, bool> inserted =
			result.try_emplace(k, "");
		if (!inserted.second)
		{
			throw std::runtime_error(obj.where() + ": " + std::string(key_name) +
									 " contains duplicate key '" + k + "'.");
		}
		inserted.first->second = obj.string(k.c_str());
	}
	return result;
}

inline void write_string_int_map(labrador::JsonWriter& writer, std::string_view key_name,
								 const std::map<std::string, int>& items)
{
	writer.key(key_name);
	writer.begin_object();
	for (const auto& [k, v] : items)
	{
		writer.key(k);
		writer.integer(static_cast<std::int64_t>(v));
	}
	writer.end_object();
}

inline std::map<std::string, int> read_string_int_map(const labrador::JsonValue& node,
													  const char* key_name,
													  std::size_t limit = k_max_map_entries)
{
	const labrador::JsonValue obj = node.object(key_name);
	const std::vector<std::string> keys = obj.keys();
	require_element_limit(obj, keys.size(), limit, key_name);
	std::map<std::string, int> result;
	for (const std::string& k : keys)
	{
		if (k.empty() || k.find('\0') != std::string::npos)
		{
			throw std::runtime_error(obj.where() + ": " + std::string(key_name) +
									 " key must be non-empty without NUL bytes.");
		}
		const std::pair<std::map<std::string, int>::iterator, bool> inserted =
			result.try_emplace(k, 0);
		if (!inserted.second)
		{
			throw std::runtime_error(obj.where() + ": " + std::string(key_name) +
									 " contains duplicate key '" + k + "'.");
		}
		inserted.first->second = obj.integer(k.c_str());
	}
	return result;
}

inline void write_deck_entries(labrador::JsonWriter& writer, std::string_view key_name,
							   const std::vector<world::DeckEntry>& entries)
{
	writer.key(key_name);
	writer.begin_array();
	for (const world::DeckEntry& entry : entries)
	{
		writer.begin_object();
		writer.key("card_id");
		writer.string(entry.card_id);
		writer.key("count");
		writer.integer(static_cast<std::int64_t>(entry.count));
		writer.end_object();
	}
	writer.end_array();
}

inline std::vector<world::DeckEntry> read_deck_entries(const labrador::JsonValue& node,
													   const char* key_name,
													   std::string_view limit_label)
{
	constexpr std::array<std::string_view, 2> entry_allowed = {
		"card_id",
		"count",
	};
	const labrador::JsonValue arr = node.array(key_name);
	require_element_limit(arr, arr.size(), k_max_deck_entries, limit_label);
	std::vector<world::DeckEntry> entries;
	entries.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		const labrador::JsonValue enode = arr.at(i);
		enode.reject_unknown_keys(entry_allowed);
		world::DeckEntry entry;
		entry.card_id = enode.identifier("card_id");
		entry.count = enode.integer("count");
		entries.push_back(std::move(entry));
	}
	return entries;
}

// -------------------------------------------------------------------------
// Declarative C++20 Field<Struct, MemberPtr, MinVersion> codec
// -------------------------------------------------------------------------

enum class FieldPresence : std::uint8_t
{
	required,
	optional,
	optional_omit_default,
};

template <typename T> struct MemberPointerTraits;

template <typename Struct, typename Value> struct MemberPointerTraits<Value Struct::*>
{
	using StructType = Struct;
	using ValueType = Value;
};

template <typename T> struct IsOptional : std::false_type
{
};

template <typename T> struct IsOptional<std::optional<T>> : std::true_type
{
};

template <typename T> struct IsVector : std::false_type
{
};

template <typename T, typename Alloc> struct IsVector<std::vector<T, Alloc>> : std::true_type
{
};

template <typename T> struct IsMap : std::false_type
{
};

template <typename K, typename V, typename Cmp, typename Alloc>
struct IsMap<std::map<K, V, Cmp, Alloc>> : std::true_type
{
};

template <typename T> struct IsStdIntArray : std::false_type
{
};

template <std::size_t N> struct IsStdIntArray<std::array<int, N>> : std::true_type
{
};

template <typename T>
inline constexpr bool is_supported_default_value_v =
	std::is_same_v<T, bool> || std::is_same_v<T, int> || std::is_same_v<T, std::uint32_t> ||
	std::is_same_v<T, std::uint64_t> || std::is_same_v<T, std::size_t> ||
	std::is_same_v<T, float> || std::is_same_v<T, double> || std::is_same_v<T, std::string> ||
	std::is_same_v<T, std::vector<std::string>> || std::is_same_v<T, std::vector<int>> ||
	std::is_same_v<T, std::vector<rules::ManaColor>> || std::is_same_v<T, rules::KeywordFlags> ||
	std::is_same_v<T, rules::ManaColorFlags> || std::is_same_v<T, rules::ModifierFlags> ||
	std::is_same_v<T, std::map<std::string, int>> ||
	std::is_same_v<T, std::vector<world::DeckEntry>> || IsStdIntArray<T>::value;

template <typename T>
struct HasDefaultJsonCodec : std::bool_constant<is_supported_default_value_v<std::decay_t<T>>>
{
};

template <typename T>
struct HasDefaultJsonCodec<std::optional<T>>
	: std::bool_constant<is_supported_default_value_v<std::decay_t<T>>>
{
};

template <typename Struct, auto MemberPtr, int MinVersion = 1> struct Field
{
	static_assert(std::is_member_object_pointer_v<decltype(MemberPtr)>,
				  "codec::Field MemberPtr must be a pointer to a data member.");
	static_assert(
		std::is_same_v<typename MemberPointerTraits<decltype(MemberPtr)>::StructType, Struct>,
		"codec::Field MemberPtr must belong to Struct.");
	static_assert(MinVersion >= 1, "codec::Field MinVersion must be >= 1.");

	using StructType = Struct;
	using ValueType = typename MemberPointerTraits<decltype(MemberPtr)>::ValueType;
	using WriteFn = void (*)(labrador::JsonWriter&, std::string_view, const ValueType&);
	using ReadFn = void (*)(const labrador::JsonValue&, const char*, ValueType&, int);

	static constexpr auto member = MemberPtr;
	static constexpr int min_version = MinVersion;

	const char* key = "";
	FieldPresence presence = FieldPresence::required;
	WriteFn custom_write = nullptr;
	ReadFn custom_read = nullptr;
};

template <std::size_t N>
constexpr bool has_no_duplicate_keys(const std::array<std::string_view, N>& keys) noexcept
{
	for (std::size_t i = 0; i < N; ++i)
	{
		for (std::size_t j = i + 1; j < N; ++j)
		{
			if (keys[i] == keys[j])
			{
				return false;
			}
		}
	}
	return true;
}

// Field keys become JSON object keys verbatim: require non-empty printable ASCII without
// quotes or backslashes so a typo can never produce ambiguous or escaped output.
constexpr bool is_valid_field_key(std::string_view key) noexcept
{
	if (key.empty())
	{
		return false;
	}
	for (const char ch : key)
	{
		if (ch <= ' ' || ch >= 0x7f || ch == '"' || ch == '\\')
		{
			return false;
		}
	}
	return true;
}
template <typename FieldT> constexpr bool is_field_codec_valid(const FieldT& field) noexcept
{
	using ValueT = typename FieldT::ValueType;
	if (field.key == nullptr || std::string_view(field.key).empty())
	{
		return false;
	}
	if (!is_valid_field_key(std::string_view(field.key)))
	{
		return false;
	}
	// The version override in write_field() emits an integer, so a schema_version field of
	// any other type would write a value the default reader cannot read back.
	if (std::string_view(field.key) == "schema_version" &&
		!(std::is_integral_v<ValueT> && !std::is_same_v<ValueT, bool>))
	{
		return false;
	}
	// Half-custom codecs (a custom hook for one direction only) are permitted, but the other
	// direction must then be covered by a default codec for the value type; each direction
	// is checked independently so a missing hook can never fall through to a runtime throw.
	const bool can_write = HasDefaultJsonCodec<ValueT>::value || (field.custom_write != nullptr);
	const bool can_read = HasDefaultJsonCodec<ValueT>::value || (field.custom_read != nullptr);
	return can_write && can_read;
}

template <typename... Fields> consteval int max_field_min_version() noexcept
{
	if constexpr (sizeof...(Fields) == 0)
	{
		return 1;
	}
	else
	{
		int max_ver = 1;
		const std::array<int, sizeof...(Fields)> versions{Fields::min_version...};
		for (const int ver : versions)
		{
			if (ver > max_ver)
			{
				max_ver = ver;
			}
		}
		return max_ver;
	}
}

template <int Version, typename... Fields> consteval std::size_t count_keys_for_version() noexcept
{
	return (std::size_t{0} + ... +
			(Fields::min_version <= Version ? std::size_t{1} : std::size_t{0}));
}

template <int Version, std::size_t N, typename FieldT>
constexpr void collect_key_if_visible(std::array<std::string_view, N>& keys, std::size_t& idx,
									  const FieldT& field) noexcept
{
	if constexpr (FieldT::min_version <= Version)
	{
		keys[idx++] = std::string_view(field.key);
	}
	else
	{
		(void)keys;
		(void)idx;
		(void)field;
	}
}

template <int Version, typename... Fields>
constexpr auto allowed_keys_for_version(const std::tuple<Fields...>& table) noexcept
{
	constexpr std::size_t count = count_keys_for_version<Version, Fields...>();
	std::array<std::string_view, count> keys{};
	std::size_t idx = 0;
	std::apply([&](const auto&... f) { (collect_key_if_visible<Version>(keys, idx, f), ...); },
			   table);
	return keys;
}

template <typename ExpectedStruct, typename... Fields>
constexpr bool validate_schema_tuple(const std::tuple<Fields...>& table) noexcept
{
	constexpr bool structs_match =
		(std::is_same_v<typename Fields::StructType, ExpectedStruct> && ...);
	if constexpr (!structs_match)
	{
		return false;
	}
	else
	{
		bool fields_ok = true;
		std::apply([&](const auto&... f) { fields_ok = (is_field_codec_valid(f) && ...); }, table);
		if (!fields_ok)
		{
			return false;
		}
		constexpr int max_ver = max_field_min_version<Fields...>();
		return has_no_duplicate_keys(allowed_keys_for_version<max_ver>(table));
	}
}

template <typename Schema, typename ExpectedStruct> consteval bool validate_schema() noexcept
{
	return validate_schema_tuple<ExpectedStruct>(Schema::fields);
}

template <typename Tuple> struct FirstFieldStruct;

template <typename First, typename... Rest> struct FirstFieldStruct<std::tuple<First, Rest...>>
{
	using type = typename First::StructType;
};

template <typename Schema> consteval bool validate_schema_self_consistent() noexcept
{
	using FieldsTuple = std::remove_cv_t<decltype(Schema::fields)>;
	if constexpr (std::tuple_size_v<FieldsTuple> == 0)
	{
		return true;
	}
	else
	{
		using FirstStruct = typename FirstFieldStruct<FieldsTuple>::type;
		return validate_schema<Schema, FirstStruct>();
	}
}

template <int MinVer, int MaxVer, typename Schema>
void reject_unknown_keys_for_version(const labrador::JsonValue& node, int version)
{
	static_assert(validate_schema_self_consistent<Schema>(),
				  "JSON codec schema failed compile-time validation (struct mismatch, missing "
				  "codec, empty key, or duplicate key).");
	if (version == MinVer)
	{
		static constexpr auto keys = allowed_keys_for_version<MinVer>(Schema::fields);
		static_assert(has_no_duplicate_keys(keys),
					  "JSON codec schema contains duplicate keys for this version.");
		node.reject_unknown_keys(keys);
		return;
	}
	if constexpr (MinVer < MaxVer)
	{
		reject_unknown_keys_for_version<MinVer + 1, MaxVer, Schema>(node, version);
	}
	else
	{
		throw std::runtime_error(node.where() + ": unsupported schema_version " +
								 std::to_string(version) + ".");
	}
}

template <typename Value> bool is_default_omittable(const Value& value) noexcept
{
	using V = std::decay_t<Value>;
	if constexpr (IsOptional<V>::value)
	{
		return !value.has_value();
	}
	else if constexpr (std::is_same_v<V, bool>)
	{
		return !value;
	}
	else if constexpr (std::is_same_v<V, std::string>)
	{
		return value.empty();
	}
	else if constexpr (IsVector<V>::value || IsMap<V>::value)
	{
		return value.empty();
	}
	else if constexpr (std::is_same_v<V, rules::KeywordFlags> ||
					   std::is_same_v<V, rules::ManaColorFlags> ||
					   std::is_same_v<V, rules::ModifierFlags>)
	{
		return value.empty();
	}
	else if constexpr (std::is_integral_v<V>)
	{
		return value == V{0};
	}
	else
	{
		return false;
	}
}

template <typename Value>
void write_default_value(labrador::JsonWriter& writer, std::string_view key, const Value& value)
{
	using V = std::decay_t<Value>;
	if constexpr (std::is_same_v<V, bool>)
	{
		writer.key(key);
		writer.boolean(value);
	}
	else if constexpr (std::is_same_v<V, int>)
	{
		writer.key(key);
		writer.integer(static_cast<std::int64_t>(value));
	}
	else if constexpr (std::is_same_v<V, std::uint32_t>)
	{
		writer.key(key);
		writer.uinteger(static_cast<std::uint64_t>(value));
	}
	else if constexpr (std::is_same_v<V, std::uint64_t>)
	{
		writer.key(key);
		writer.uinteger(value);
	}
	else if constexpr (std::is_same_v<V, std::size_t>)
	{
		writer.key(key);
		writer.uinteger(static_cast<std::uint64_t>(value));
	}
	else if constexpr (std::is_same_v<V, float>)
	{
		writer.key(key);
		writer.number(static_cast<double>(value));
	}
	else if constexpr (std::is_same_v<V, double>)
	{
		writer.key(key);
		writer.number(value);
	}
	else if constexpr (std::is_same_v<V, std::string>)
	{
		writer.key(key);
		writer.string(value);
	}
	else if constexpr (std::is_same_v<V, std::vector<std::string>>)
	{
		write_string_array(writer, key, value);
	}
	else if constexpr (std::is_same_v<V, std::vector<int>>)
	{
		write_int_array(writer, key, value);
	}
	else if constexpr (std::is_same_v<V, std::vector<rules::ManaColor>>)
	{
		write_color_array(writer, key, value);
	}
	else if constexpr (std::is_same_v<V, rules::KeywordFlags>)
	{
		write_keyword_array(writer, key, value);
	}
	else if constexpr (std::is_same_v<V, rules::ManaColorFlags>)
	{
		write_mana_color_flags(writer, key, value);
	}
	else if constexpr (std::is_same_v<V, rules::ModifierFlags>)
	{
		write_modifier_flags(writer, key, value);
	}
	else if constexpr (std::is_same_v<V, std::map<std::string, int>>)
	{
		write_string_int_map(writer, key, value);
	}
	else if constexpr (std::is_same_v<V, std::vector<world::DeckEntry>>)
	{
		write_deck_entries(writer, key, value);
	}
	else if constexpr (IsStdIntArray<V>::value)
	{
		write_fixed_int_array(writer, key, value);
	}
	else if constexpr (IsOptional<V>::value)
	{
		if (value.has_value())
		{
			write_default_value(writer, key, *value);
		}
	}
	else
	{
		static_assert(HasDefaultJsonCodec<V>::value,
					  "No default JSON writer for this field type; supply custom_write.");
	}
}

template <typename Value>
void read_default_value(const labrador::JsonValue& node, const char* key, Value& out)
{
	using V = std::decay_t<Value>;
	if constexpr (std::is_same_v<V, bool>)
	{
		out = node.boolean(key);
	}
	else if constexpr (std::is_same_v<V, int>)
	{
		out = node.integer(key);
	}
	else if constexpr (std::is_same_v<V, std::uint32_t>)
	{
		out = read_uint32(node, key);
	}
	else if constexpr (std::is_same_v<V, std::uint64_t>)
	{
		out = node.uinteger64(key);
	}
	else if constexpr (std::is_same_v<V, std::size_t>)
	{
		out = read_size_t(node, key);
	}
	else if constexpr (std::is_same_v<V, float>)
	{
		out = node.number(key);
	}
	else if constexpr (std::is_same_v<V, double>)
	{
		out = node.number_double(key);
	}
	else if constexpr (std::is_same_v<V, std::string>)
	{
		out = node.string(key);
	}
	else if constexpr (std::is_same_v<V, std::vector<std::string>>)
	{
		out = read_string_array(node, key);
	}
	else if constexpr (std::is_same_v<V, std::vector<int>>)
	{
		out = read_int_array(node, key);
	}
	else if constexpr (std::is_same_v<V, std::vector<rules::ManaColor>>)
	{
		out = read_color_array(node, key);
	}
	else if constexpr (std::is_same_v<V, rules::KeywordFlags>)
	{
		out = read_keyword_array(node.array(key), key);
	}
	else if constexpr (std::is_same_v<V, rules::ManaColorFlags>)
	{
		out = read_mana_color_flags(node.array(key), key);
	}
	else if constexpr (std::is_same_v<V, rules::ModifierFlags>)
	{
		out = read_modifier_flags(node.array(key), key);
	}
	else if constexpr (std::is_same_v<V, std::map<std::string, int>>)
	{
		out = read_string_int_map(node, key);
	}
	else if constexpr (std::is_same_v<V, std::vector<world::DeckEntry>>)
	{
		out = read_deck_entries(node, key, key);
	}
	else if constexpr (IsStdIntArray<V>::value)
	{
		out = read_fixed_int_array<std::tuple_size_v<V>>(node, key);
	}
	else if constexpr (IsOptional<V>::value)
	{
		if (node.has(key))
		{
			typename V::value_type inner{};
			read_default_value(node, key, inner);
			out = std::move(inner);
		}
		else
		{
			out.reset();
		}
	}
	else
	{
		static_assert(HasDefaultJsonCodec<V>::value,
					  "No default JSON reader for this field type; supply custom_read.");
	}
}

template <typename Struct, typename FieldT>
void write_field(labrador::JsonWriter& writer, const Struct& obj, const FieldT& field,
				 int write_version, int schema_version_override)
{
	if (FieldT::min_version > write_version)
	{
		return;
	}
	if (schema_version_override >= 0 && std::string_view(field.key) == "schema_version")
	{
		writer.key("schema_version");
		writer.integer(static_cast<std::int64_t>(schema_version_override));
		return;
	}
	const auto& value = obj.*(FieldT::member);
	if (field.presence == FieldPresence::optional_omit_default && is_default_omittable(value))
	{
		return;
	}
	if (field.custom_write != nullptr)
	{
		field.custom_write(writer, std::string_view(field.key), value);
	}
	else if constexpr (HasDefaultJsonCodec<std::decay_t<decltype(value)>>::value)
	{
		write_default_value(writer, std::string_view(field.key), value);
	}
	else
	{
		throw std::logic_error("Missing custom JSON writer for field '" + std::string(field.key) +
							   "'.");
	}
}

template <typename Struct, typename FieldT>
void read_field(const labrador::JsonValue& node, Struct& obj, const FieldT& field, int version)
{
	if (FieldT::min_version > version)
	{
		return;
	}
	if (field.presence != FieldPresence::required && !node.has(field.key))
	{
		return;
	}
	auto& value = obj.*(FieldT::member);
	if (field.custom_read != nullptr)
	{
		field.custom_read(node, field.key, value, version);
	}
	else if constexpr (HasDefaultJsonCodec<std::decay_t<decltype(value)>>::value)
	{
		read_default_value(node, field.key, value);
	}
	else
	{
		throw std::logic_error("Missing custom JSON reader for field '" + std::string(field.key) +
							   "'.");
	}
}

template <typename Schema, typename Struct>
void write_fields(labrador::JsonWriter& writer, const Struct& obj, int write_version,
				  int schema_version_override = -1)
{
	static_assert(validate_schema<Schema, std::decay_t<Struct>>(),
				  "JSON codec schema failed compile-time validation (struct mismatch, missing "
				  "codec, empty key, or duplicate key).");
	std::apply([&](const auto&... f)
			   { (write_field(writer, obj, f, write_version, schema_version_override), ...); },
			   Schema::fields);
}

template <typename Schema, typename Struct>
void read_fields(const labrador::JsonValue& node, Struct& obj, int version)
{
	static_assert(validate_schema<Schema, std::decay_t<Struct>>(),
				  "JSON codec schema failed compile-time validation (struct mismatch, missing "
				  "codec, empty key, or duplicate key).");
	std::apply([&](const auto&... f) { (read_field(node, obj, f, version), ...); }, Schema::fields);
}

// -------------------------------------------------------------------------
// Shared world DTO codecs (ProgressionPredicate, DialogueVariant, NpcDef)
// -------------------------------------------------------------------------

inline void write_progression_predicate(labrador::JsonWriter& writer,
										const world::ProgressionPredicate& pred)
{
	writer.begin_object();
	writer.key("metric");
	writer.string(world::to_string(pred.metric));
	writer.key("min_value");
	writer.integer(static_cast<std::int64_t>(pred.min_value));
	if (pred.modifier.has_value())
	{
		writer.key("modifier");
		writer.string(rules::to_string(*pred.modifier));
	}
	if (pred.color.has_value())
	{
		writer.key("color");
		writer.string(mana_color_string(*pred.color));
	}
	if (!pred.subtype.empty())
	{
		writer.key("subtype");
		writer.string(pred.subtype);
	}
	if (!pred.club_id.empty())
	{
		writer.key("club_id");
		writer.string(pred.club_id);
	}
	if (!pred.npc_id.empty())
	{
		writer.key("npc_id");
		writer.string(pred.npc_id);
	}
	if (!pred.puzzle_id.empty())
	{
		writer.key("puzzle_id");
		writer.string(pred.puzzle_id);
	}
	writer.end_object();
}

inline world::ProgressionPredicate read_progression_predicate(const labrador::JsonValue& node)
{
	constexpr std::array<std::string_view, 8> allowed = {
		"metric", "min_value", "modifier", "color", "subtype", "club_id", "npc_id", "puzzle_id",
	};
	node.reject_unknown_keys(allowed);

	world::ProgressionPredicate pred;
	pred.metric = parse_enum_field(node, "metric", world::parse_predicate_metric);
	pred.min_value = node.integer_or("min_value", 1);
	if (node.has("modifier"))
	{
		pred.modifier = parse_enum_field(node, "modifier", rules::parse_duel_modifier);
	}
	if (node.has("color"))
	{
		pred.color = parse_enum_field(node, "color", rules::parse_mana_color);
	}
	pred.subtype = node.string_or("subtype", "");
	pred.club_id = node.string_or("club_id", "");
	pred.npc_id = node.string_or("npc_id", "");
	pred.puzzle_id = node.string_or("puzzle_id", "");
	return pred;
}

inline void write_dialogue_variants(labrador::JsonWriter& writer, std::string_view key_name,
									const std::vector<world::DialogueVariant>& variants)
{
	writer.key(key_name);
	writer.begin_array();
	for (const world::DialogueVariant& variant : variants)
	{
		writer.begin_object();
		writer.key("trigger");
		writer.string(world::to_string(variant.trigger));
		writer.key("line");
		writer.string(variant.line);
		writer.end_object();
	}
	writer.end_array();
}

inline std::vector<world::DialogueVariant> read_dialogue_variants(const labrador::JsonValue& arr)
{
	constexpr std::array<std::string_view, 2> allowed = {
		"trigger",
		"line",
	};
	require_element_limit(arr, arr.size(), 64u, "dialogue_variants");
	std::vector<world::DialogueVariant> variants;
	variants.reserve(arr.size());
	for (std::size_t i = 0; i < arr.size(); ++i)
	{
		const labrador::JsonValue node = arr.at(i);
		node.reject_unknown_keys(allowed);
		world::DialogueVariant variant;
		variant.trigger = parse_enum_field(node, "trigger", world::parse_dialogue_trigger);
		variant.line = node.string("line");
		variants.push_back(std::move(variant));
	}
	return variants;
}
} // namespace manaclub::game::codec
