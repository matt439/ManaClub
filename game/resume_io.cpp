#include "game/resume_io.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "rules/catalog.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t k_read_chunk_size = 64u * 1024u;
		constexpr std::size_t k_max_array_items = 4096u;
		constexpr std::size_t k_max_battlefield_parse_items = 1024u;
		constexpr std::size_t k_max_rounds = 64u;
		constexpr std::size_t k_max_deck_entries = 1024u;

		void check_json_depth_and_size(
			std::string_view text,
			std::string_view source_name,
			std::size_t max_bytes,
			std::size_t max_depth)
		{
			if (text.size() > max_bytes)
			{
				throw std::runtime_error(
					"'" + std::string(source_name) + "': JSON size " +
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
						throw std::runtime_error(
							"'" + std::string(source_name) +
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

		void require_element_limit(
			const labrador::JsonValue& node,
			std::size_t count,
			std::size_t limit,
			std::string_view label)
		{
			if (count > limit)
			{
				throw std::runtime_error(
					node.where() + ": " + std::string(label) + " count " +
					std::to_string(count) + " exceeds limit of " +
					std::to_string(limit) + ".");
			}
		}

		labrador::JsonDocument read_json_file_bounded(
			const std::string& path,
			std::size_t max_bytes,
			std::size_t max_depth,
			std::string* out_raw = nullptr)
		{
			const std::filesystem::path native = labrador::path_from_utf8(path);
			std::error_code status_ec;
			const std::filesystem::file_status sym_status =
				std::filesystem::symlink_status(native, status_ec);
			if (!status_ec && sym_status.type() == std::filesystem::file_type::symlink)
			{
				throw std::runtime_error("read_json_file - symlink is not permitted: '" + path + "'");
			}
			if (!status_ec && sym_status.type() == std::filesystem::file_type::directory)
			{
				throw std::runtime_error("read_json_file - '" + path + "' is a directory");
			}
			if (!status_ec &&
				sym_status.type() != std::filesystem::file_type::not_found &&
				sym_status.type() != std::filesystem::file_type::regular)
			{
				throw std::runtime_error(
					"read_json_file - '" + path + "' is not a regular file");
			}

			std::ifstream file(native, std::ios::binary);
			if (!file)
			{
				throw std::runtime_error("read_json_file - cannot open '" + path + "'");
			}

			std::string text;
			std::vector<char> chunk(k_read_chunk_size);
			while (file.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) ||
				file.gcount() > 0)
			{
				const std::size_t got = static_cast<std::size_t>(file.gcount());
				if (got > max_bytes || text.size() > max_bytes - got)
				{
					throw std::runtime_error(
						"'" + path + "': JSON size exceeds limit of " +
						std::to_string(max_bytes) + " bytes.");
				}
				text.append(chunk.data(), got);
			}
			if (file.bad() || !file.eof())
			{
				throw std::runtime_error("read_json_file - read error in '" + path + "'");
			}

			check_json_depth_and_size(text, path, max_bytes, max_depth);
			labrador::JsonDocument doc = labrador::parse_json(text, path);
			if (out_raw != nullptr)
			{
				*out_raw = std::move(text);
			}
			return doc;
		}

		std::string backup_path_for(const std::string& path)
		{
			return path + ".bak";
		}

		bool is_valid_duel_modifier(rules::DuelModifier modifier) noexcept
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

		bool is_valid_ai_difficulty(rules::AiDifficulty difficulty) noexcept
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

		std::string_view to_string(rules::TargetKind kind) noexcept
		{
			switch (kind)
			{
			case rules::TargetKind::none: return "none";
			case rules::TargetKind::player: return "player";
			case rules::TargetKind::permanent: return "permanent";
			case rules::TargetKind::stack_item: return "stack_item";
			case rules::TargetKind::graveyard_card: return "graveyard_card";
			}
			return "unknown";
		}

		rules::TargetKind parse_target_kind(std::string_view text)
		{
			if (text == "none") return rules::TargetKind::none;
			if (text == "player") return rules::TargetKind::player;
			if (text == "permanent") return rules::TargetKind::permanent;
			if (text == "stack_item") return rules::TargetKind::stack_item;
			if (text == "graveyard_card") return rules::TargetKind::graveyard_card;
			throw std::invalid_argument(
				"Unknown target kind '" + std::string(text) + "'.");
		}

		std::string_view to_string(rules::StackItemKind kind) noexcept
		{
			switch (kind)
			{
			case rules::StackItemKind::spell: return "spell";
			case rules::StackItemKind::triggered_ability: return "triggered_ability";
			case rules::StackItemKind::activated_ability: return "activated_ability";
			}
			return "unknown";
		}

		rules::StackItemKind parse_stack_item_kind(std::string_view text)
		{
			if (text == "spell") return rules::StackItemKind::spell;
			if (text == "triggered_ability") return rules::StackItemKind::triggered_ability;
			if (text == "activated_ability") return rules::StackItemKind::activated_ability;
			throw std::invalid_argument(
				"Unknown stack item kind '" + std::string(text) + "'.");
		}

		rules::Phase parse_phase(std::string_view text)
		{
			if (text == "mulligan") return rules::Phase::mulligan;
			if (text == "untap") return rules::Phase::untap;
			if (text == "upkeep") return rules::Phase::upkeep;
			if (text == "draw") return rules::Phase::draw;
			if (text == "main_1") return rules::Phase::main_1;
			if (text == "combat_attackers") return rules::Phase::combat_attackers;
			if (text == "combat_blockers") return rules::Phase::combat_blockers;
			if (text == "combat_first_strike_damage") return rules::Phase::combat_first_strike_damage;
			if (text == "combat_damage") return rules::Phase::combat_damage;
			if (text == "main_2") return rules::Phase::main_2;
			if (text == "end") return rules::Phase::end;
			if (text == "cleanup") return rules::Phase::cleanup;
			throw std::invalid_argument(
				"Unknown phase '" + std::string(text) + "'.");
		}

		std::string mana_color_string(rules::ManaColor color)
		{
			return std::string(1, rules::to_char(color));
		}

		template <typename ParseFn>
		auto parse_enum_field(
			const labrador::JsonValue& node,
			const char* key_name,
			ParseFn parse_fn)
		{
			const std::string text = node.string(key_name);
			try
			{
				return parse_fn(text);
			}
			catch (const std::invalid_argument& err)
			{
				throw std::runtime_error(
					node.where() + " field '" + key_name + "': " + err.what());
			}
		}

		template <typename ParseFn>
		auto parse_enum_element(
			const labrador::JsonValue& elem,
			const char* field_name,
			ParseFn parse_fn)
		{
			const std::string text = elem.as_string();
			try
			{
				return parse_fn(text);
			}
			catch (const std::invalid_argument& err)
			{
				throw std::runtime_error(
					elem.where() + " (" + field_name + "): " + err.what());
			}
		}

		std::uint32_t read_uint32(const labrador::JsonValue& node, const char* key_name)
		{
			const std::uint64_t val = node.uinteger64(key_name);
			if (val > std::numeric_limits<std::uint32_t>::max())
			{
				throw std::runtime_error(
					node.where() + " field '" + key_name + "': value " +
					std::to_string(val) + " exceeds uint32 range.");
			}
			return static_cast<std::uint32_t>(val);
		}

		void write_string_array(
			labrador::JsonWriter& writer,
			std::string_view key_name,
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

		std::vector<std::string> read_string_array(
			const labrador::JsonValue& node,
			const char* key_name)
		{
			const labrador::JsonValue arr = node.array(key_name);
			require_element_limit(arr, arr.size(), k_max_array_items, key_name);
			std::vector<std::string> result;
			result.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				result.push_back(arr.at(i).as_string());
			}
			return result;
		}

		std::vector<std::string> read_string_array_node(const labrador::JsonValue& arr)
		{
			require_element_limit(arr, arr.size(), k_max_array_items, "card_array");
			std::vector<std::string> result;
			result.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				result.push_back(arr.at(i).as_string());
			}
			return result;
		}

		void write_int_array(
			labrador::JsonWriter& writer,
			std::string_view key_name,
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

		std::vector<int> read_int_array(
			const labrador::JsonValue& node,
			const char* key_name)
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
		void write_fixed_int_array(
			labrador::JsonWriter& writer,
			std::string_view key_name,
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
		std::array<int, N> read_fixed_int_array(
			const labrador::JsonValue& node,
			const char* key_name)
		{
			const labrador::JsonValue arr = node.array(key_name);
			if (arr.size() != N)
			{
				throw std::runtime_error(
					arr.where() + ": expected array of size " + std::to_string(N) +
					", got " + std::to_string(arr.size()) + ".");
			}
			std::array<int, N> result{};
			for (std::size_t i = 0; i < N; ++i)
			{
				result[i] = arr.at(i).as_integer();
			}
			return result;
		}

		void write_color_array(
			labrador::JsonWriter& writer,
			std::string_view key_name,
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

		std::vector<rules::ManaColor> read_color_array(
			const labrador::JsonValue& node,
			const char* key_name)
		{
			const labrador::JsonValue arr = node.array(key_name);
			require_element_limit(arr, arr.size(), k_max_array_items, key_name);
			std::vector<rules::ManaColor> result;
			result.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				result.push_back(parse_enum_element(
					arr.at(i),
					key_name,
					rules::parse_mana_color));
			}
			return result;
		}

		void write_mana_pool(labrador::JsonWriter& writer, const rules::ManaPool& pool)
		{
			writer.begin_object();
			write_fixed_int_array(writer, "colored", pool.colored);
			writer.key("colorless");
			writer.integer(static_cast<std::int64_t>(pool.colorless));
			writer.end_object();
		}

		rules::ManaPool read_mana_pool(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 2> allowed = {
				"colored",
				"colorless",
			};
			node.reject_unknown_keys(allowed);

			rules::ManaPool pool;
			pool.colored = read_fixed_int_array<rules::mana_color_count>(node, "colored");
			pool.colorless = node.integer("colorless");
			return pool;
		}

		void write_target(labrador::JsonWriter& writer, const rules::Target& target)
		{
			writer.begin_object();
			writer.key("kind");
			writer.string(to_string(target.kind));
			writer.key("id");
			writer.integer(static_cast<std::int64_t>(target.id));
			writer.end_object();
		}

		rules::Target read_target(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 2> allowed = {
				"kind",
				"id",
			};
			node.reject_unknown_keys(allowed);

			rules::Target target;
			target.kind = parse_enum_field(node, "kind", parse_target_kind);
			target.id = node.integer("id");
			return target;
		}

		void write_spell_effect(labrador::JsonWriter& writer, const rules::SpellEffect& effect)
		{
			writer.begin_object();
			writer.key("kind");
			writer.string(rules::to_string(effect.kind));
			writer.key("amount");
			writer.integer(static_cast<std::int64_t>(effect.amount));
			writer.key("power_delta");
			writer.integer(static_cast<std::int64_t>(effect.power_delta));
			writer.key("toughness_delta");
			writer.integer(static_cast<std::int64_t>(effect.toughness_delta));
			writer.key("target");
			writer.string(rules::to_string(effect.target));
			writer.key("token_card_id");
			writer.string(effect.token_card_id);
			if (effect.mana_color.has_value())
			{
				writer.key("mana_color");
				writer.string(mana_color_string(*effect.mana_color));
			}
			writer.key("use_x");
			writer.boolean(effect.use_x);
			writer.end_object();
		}

		rules::SpellEffect read_spell_effect(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 8> allowed = {
				"kind",
				"amount",
				"power_delta",
				"toughness_delta",
				"target",
				"token_card_id",
				"mana_color",
				"use_x",
			};
			node.reject_unknown_keys(allowed);

			rules::SpellEffect effect;
			effect.kind = parse_enum_field(node, "kind", rules::parse_effect_kind);
			effect.amount = node.integer("amount");
			effect.power_delta = node.integer("power_delta");
			effect.toughness_delta = node.integer("toughness_delta");
			effect.target = parse_enum_field(node, "target", rules::parse_effect_target);
			effect.token_card_id = node.string("token_card_id");
			if (node.has("mana_color"))
			{
				effect.mana_color = parse_enum_field(
					node,
					"mana_color",
					rules::parse_mana_color);
			}
			effect.use_x = node.boolean("use_x");
			return effect;
		}

		void write_effect_array(
			labrador::JsonWriter& writer,
			std::string_view key_name,
			const std::vector<rules::SpellEffect>& effects)
		{
			writer.key(key_name);
			writer.begin_array();
			for (const rules::SpellEffect& effect : effects)
			{
				write_spell_effect(writer, effect);
			}
			writer.end_array();
		}

		std::vector<rules::SpellEffect> read_effect_array(
			const labrador::JsonValue& node,
			const char* key_name)
		{
			const labrador::JsonValue arr = node.array(key_name);
			require_element_limit(arr, arr.size(), k_max_array_items, key_name);
			std::vector<rules::SpellEffect> result;
			result.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				result.push_back(read_spell_effect(arr.at(i)));
			}
			return result;
		}

		void write_stack_item(labrador::JsonWriter& writer, const rules::StackItem& item)
		{
			writer.begin_object();
			writer.key("stack_id");
			writer.integer(static_cast<std::int64_t>(item.stack_id));
			writer.key("card_id");
			writer.string(item.card_id);
			writer.key("controller");
			writer.integer(static_cast<std::int64_t>(item.controller));
			writer.key("target");
			write_target(writer, item.target);
			writer.key("secondary_target");
			write_target(writer, item.secondary_target);
			writer.key("kind");
			writer.string(to_string(item.kind));
			writer.key("trigger_event");
			writer.string(rules::to_string(item.trigger_event));
			writer.key("trigger_effect");
			write_spell_effect(writer, item.trigger_effect);
			writer.key("source_permanent_id");
			writer.integer(static_cast<std::int64_t>(item.source_permanent_id));
			writer.key("ability_index");
			writer.integer(static_cast<std::int64_t>(item.ability_index));
			writer.key("target_card_id");
			writer.string(item.target_card_id);
			write_effect_array(writer, "extra_effects", item.extra_effects);
			writer.key("chosen_x");
			writer.integer(static_cast<std::int64_t>(item.chosen_x));
			writer.key("chosen_mode");
			writer.integer(static_cast<std::int64_t>(item.chosen_mode));
			writer.key("from_flashback");
			writer.boolean(item.from_flashback);
			writer.key("saga_chapter");
			writer.integer(static_cast<std::int64_t>(item.saga_chapter));
			writer.end_object();
		}

		rules::StackItem read_stack_item(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 16> allowed = {
				"stack_id",
				"card_id",
				"controller",
				"target",
				"secondary_target",
				"kind",
				"trigger_event",
				"trigger_effect",
				"source_permanent_id",
				"ability_index",
				"target_card_id",
				"extra_effects",
				"chosen_x",
				"chosen_mode",
				"from_flashback",
				"saga_chapter",
			};
			node.reject_unknown_keys(allowed);

			rules::StackItem item;
			item.stack_id = node.integer("stack_id");
			item.card_id = node.string("card_id");
			item.controller = node.integer("controller");
			item.target = read_target(node.object("target"));
			item.secondary_target = read_target(node.object("secondary_target"));
			item.kind = parse_enum_field(node, "kind", parse_stack_item_kind);
			item.trigger_event = parse_enum_field(
				node,
				"trigger_event",
				rules::parse_trigger_event);
			item.trigger_effect = read_spell_effect(node.object("trigger_effect"));
			item.source_permanent_id = node.integer("source_permanent_id");
			item.ability_index = node.integer("ability_index");
			item.target_card_id = node.string("target_card_id");
			item.extra_effects = read_effect_array(node, "extra_effects");
			item.chosen_x = node.integer("chosen_x");
			item.chosen_mode = node.integer("chosen_mode");
			item.from_flashback = node.boolean("from_flashback");
			item.saga_chapter = node.integer("saga_chapter");
			return item;
		}

		void write_pending_trigger(
			labrador::JsonWriter& writer,
			const rules::PendingTrigger& trigger)
		{
			writer.begin_object();
			writer.key("controller");
			writer.integer(static_cast<std::int64_t>(trigger.controller));
			writer.key("source_card_id");
			writer.string(trigger.source_card_id);
			writer.key("source_permanent_id");
			writer.integer(static_cast<std::int64_t>(trigger.source_permanent_id));
			writer.key("event");
			writer.string(rules::to_string(trigger.event));
			writer.key("effect");
			write_spell_effect(writer, trigger.effect);
			writer.key("saga_chapter");
			writer.integer(static_cast<std::int64_t>(trigger.saga_chapter));
			write_effect_array(writer, "extra_effects", trigger.extra_effects);
			writer.end_object();
		}

		rules::PendingTrigger read_pending_trigger(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 7> allowed = {
				"controller",
				"source_card_id",
				"source_permanent_id",
				"event",
				"effect",
				"saga_chapter",
				"extra_effects",
			};
			node.reject_unknown_keys(allowed);

			rules::PendingTrigger trigger;
			trigger.controller = node.integer("controller");
			trigger.source_card_id = node.string("source_card_id");
			trigger.source_permanent_id = node.integer("source_permanent_id");
			trigger.event = parse_enum_field(node, "event", rules::parse_trigger_event);
			trigger.effect = read_spell_effect(node.object("effect"));
			trigger.saga_chapter = node.integer("saga_chapter");
			trigger.extra_effects = read_effect_array(node, "extra_effects");
			return trigger;
		}

		void write_pending_scry(labrador::JsonWriter& writer, const rules::PendingScry& scry)
		{
			writer.begin_object();
			writer.key("player");
			writer.integer(static_cast<std::int64_t>(scry.player));
			write_string_array(writer, "cards", scry.cards);
			write_effect_array(writer, "after_effects", scry.after_effects);
			writer.key("after_target");
			write_target(writer, scry.after_target);
			writer.key("after_secondary_target");
			write_target(writer, scry.after_secondary_target);
			writer.key("after_source_permanent_id");
			writer.integer(static_cast<std::int64_t>(scry.after_source_permanent_id));
			writer.key("after_source_label");
			writer.string(scry.after_source_label);
			writer.key("after_target_card_id");
			writer.string(scry.after_target_card_id);
			writer.end_object();
		}

		rules::PendingScry read_pending_scry(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 8> allowed = {
				"player",
				"cards",
				"after_effects",
				"after_target",
				"after_secondary_target",
				"after_source_permanent_id",
				"after_source_label",
				"after_target_card_id",
			};
			node.reject_unknown_keys(allowed);

			rules::PendingScry scry;
			scry.player = node.integer("player");
			scry.cards = read_string_array(node, "cards");
			scry.after_effects = read_effect_array(node, "after_effects");
			scry.after_target = read_target(node.object("after_target"));
			scry.after_secondary_target = read_target(node.object("after_secondary_target"));
			scry.after_source_permanent_id = node.integer("after_source_permanent_id");
			scry.after_source_label = node.string("after_source_label");
			scry.after_target_card_id = node.string("after_target_card_id");
			return scry;
		}

		void write_pending_discard(
			labrador::JsonWriter& writer,
			const rules::PendingDiscard& discard)
		{
			writer.begin_object();
			writer.key("player");
			writer.integer(static_cast<std::int64_t>(discard.player));
			writer.key("remaining");
			writer.integer(static_cast<std::int64_t>(discard.remaining));
			writer.end_object();
		}

		rules::PendingDiscard read_pending_discard(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 2> allowed = {
				"player",
				"remaining",
			};
			node.reject_unknown_keys(allowed);

			rules::PendingDiscard discard;
			discard.player = node.integer("player");
			discard.remaining = node.integer("remaining");
			return discard;
		}

		void write_pending_sacrifice(
			labrador::JsonWriter& writer,
			const rules::PendingSacrifice& sacrifice)
		{
			writer.begin_object();
			writer.key("player");
			writer.integer(static_cast<std::int64_t>(sacrifice.player));
			writer.key("remaining");
			writer.integer(static_cast<std::int64_t>(sacrifice.remaining));
			writer.end_object();
		}

		rules::PendingSacrifice read_pending_sacrifice(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 2> allowed = {
				"player",
				"remaining",
			};
			node.reject_unknown_keys(allowed);

			rules::PendingSacrifice sacrifice;
			sacrifice.player = node.integer("player");
			sacrifice.remaining = node.integer("remaining");
			return sacrifice;
		}

		void write_pending_land_fetch(
			labrador::JsonWriter& writer,
			const rules::PendingLandFetch& fetch)
		{
			writer.begin_object();
			writer.key("player");
			writer.integer(static_cast<std::int64_t>(fetch.player));
			write_color_array(writer, "available_colors", fetch.available_colors);
			write_effect_array(writer, "after_effects", fetch.after_effects);
			writer.key("after_target");
			write_target(writer, fetch.after_target);
			writer.key("after_secondary_target");
			write_target(writer, fetch.after_secondary_target);
			writer.key("after_source_permanent_id");
			writer.integer(static_cast<std::int64_t>(fetch.after_source_permanent_id));
			writer.key("after_source_label");
			writer.string(fetch.after_source_label);
			writer.key("after_target_card_id");
			writer.string(fetch.after_target_card_id);
			writer.end_object();
		}

		rules::PendingLandFetch read_pending_land_fetch(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 8> allowed = {
				"player",
				"available_colors",
				"after_effects",
				"after_target",
				"after_secondary_target",
				"after_source_permanent_id",
				"after_source_label",
				"after_target_card_id",
			};
			node.reject_unknown_keys(allowed);

			rules::PendingLandFetch fetch;
			fetch.player = node.integer("player");
			fetch.available_colors = read_color_array(node, "available_colors");
			if (node.has("after_effects"))
			{
				fetch.after_effects = read_effect_array(node, "after_effects");
			}
			if (node.has("after_target"))
			{
				fetch.after_target = read_target(node.object("after_target"));
			}
			if (node.has("after_secondary_target"))
			{
				fetch.after_secondary_target = read_target(node.object("after_secondary_target"));
			}
			if (node.has("after_source_permanent_id"))
			{
				fetch.after_source_permanent_id = node.integer("after_source_permanent_id");
			}
			if (node.has("after_source_label"))
			{
				fetch.after_source_label = node.string("after_source_label");
			}
			if (node.has("after_target_card_id"))
			{
				fetch.after_target_card_id = node.string("after_target_card_id");
			}
			return fetch;
		}

		void write_combat(labrador::JsonWriter& writer, const rules::CombatState& combat)
		{
			writer.begin_object();
			write_int_array(writer, "attackers", combat.attackers);
			writer.key("blocks");
			writer.begin_array();
			for (const rules::BlockAssignment& block : combat.blocks)
			{
				writer.begin_object();
				writer.key("blocker_id");
				writer.integer(static_cast<std::int64_t>(block.blocker_id));
				writer.key("attacker_id");
				writer.integer(static_cast<std::int64_t>(block.attacker_id));
				writer.end_object();
			}
			writer.end_array();
			write_int_array(writer, "blocked_attackers", combat.blocked_attackers);
			write_int_array(writer, "dealt_first_strike", combat.dealt_first_strike);
			writer.key("attackers_declared");
			writer.boolean(combat.attackers_declared);
			writer.key("blockers_declared");
			writer.boolean(combat.blockers_declared);
			writer.end_object();
		}

		rules::CombatState read_combat(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 6> allowed = {
				"attackers",
				"blocks",
				"blocked_attackers",
				"dealt_first_strike",
				"attackers_declared",
				"blockers_declared",
			};
			constexpr std::array<std::string_view, 2> block_allowed = {
				"blocker_id",
				"attacker_id",
			};
			node.reject_unknown_keys(allowed);

			rules::CombatState combat;
			combat.attackers = read_int_array(node, "attackers");
			const labrador::JsonValue blocks_arr = node.array("blocks");
			require_element_limit(blocks_arr, blocks_arr.size(), k_max_array_items, "blocks");
			combat.blocks.reserve(blocks_arr.size());
			for (std::size_t i = 0; i < blocks_arr.size(); ++i)
			{
				const labrador::JsonValue bnode = blocks_arr.at(i);
				bnode.reject_unknown_keys(block_allowed);
				rules::BlockAssignment block;
				block.blocker_id = bnode.integer("blocker_id");
				block.attacker_id = bnode.integer("attacker_id");
				combat.blocks.push_back(block);
			}
			combat.blocked_attackers = read_int_array(node, "blocked_attackers");
			combat.dealt_first_strike = read_int_array(node, "dealt_first_strike");
			combat.attackers_declared = node.boolean("attackers_declared");
			combat.blockers_declared = node.boolean("blockers_declared");
			return combat;
		}

		void write_permanent(labrador::JsonWriter& writer, const rules::Permanent& perm)
		{
			writer.begin_object();
			writer.key("instance_id");
			writer.integer(static_cast<std::int64_t>(perm.instance_id));
			writer.key("card_id");
			writer.string(perm.card_id);
			writer.key("controller");
			writer.integer(static_cast<std::int64_t>(perm.controller));
			writer.key("tapped");
			writer.boolean(perm.tapped);
			writer.key("summoning_sick");
			writer.boolean(perm.summoning_sick);
			writer.key("is_token");
			writer.boolean(perm.is_token);
			writer.key("damage");
			writer.integer(static_cast<std::int64_t>(perm.damage));
			writer.key("plus_one_counters");
			writer.integer(static_cast<std::int64_t>(perm.plus_one_counters));
			writer.key("temp_power");
			writer.integer(static_cast<std::int64_t>(perm.temp_power));
			writer.key("temp_toughness");
			writer.integer(static_cast<std::int64_t>(perm.temp_toughness));
			writer.key("dealt_deathtouch_damage");
			writer.boolean(perm.dealt_deathtouch_damage);
			writer.key("attached_to");
			writer.integer(static_cast<std::int64_t>(perm.attached_to));
			writer.key("activated_mask_this_turn");
			writer.uinteger(static_cast<std::uint64_t>(perm.activated_mask_this_turn));
			writer.key("saga_lore_counters");
			writer.integer(static_cast<std::int64_t>(perm.saga_lore_counters));
			writer.key("saga_final_chapter_queued");
			writer.boolean(perm.saga_final_chapter_queued);
			writer.end_object();
		}

		rules::Permanent read_permanent(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 15> allowed = {
				"instance_id",
				"card_id",
				"controller",
				"tapped",
				"summoning_sick",
				"is_token",
				"damage",
				"plus_one_counters",
				"temp_power",
				"temp_toughness",
				"dealt_deathtouch_damage",
				"attached_to",
				"activated_mask_this_turn",
				"saga_lore_counters",
				"saga_final_chapter_queued",
			};
			node.reject_unknown_keys(allowed);

			rules::Permanent perm;
			perm.instance_id = node.integer("instance_id");
			perm.card_id = node.string("card_id");
			perm.controller = node.integer("controller");
			perm.tapped = node.boolean("tapped");
			perm.summoning_sick = node.boolean("summoning_sick");
			perm.is_token = node.boolean("is_token");
			perm.damage = node.integer("damage");
			perm.plus_one_counters = node.integer("plus_one_counters");
			perm.temp_power = node.integer("temp_power");
			perm.temp_toughness = node.integer("temp_toughness");
			perm.dealt_deathtouch_damage = node.boolean("dealt_deathtouch_damage");
			perm.attached_to = node.integer("attached_to");
			perm.activated_mask_this_turn = read_uint32(node, "activated_mask_this_turn");
			perm.saga_lore_counters = node.integer("saga_lore_counters");
			perm.saga_final_chapter_queued = node.boolean("saga_final_chapter_queued");
			return perm;
		}

		void write_player_state(labrador::JsonWriter& writer, const rules::PlayerState& player)
		{
			writer.begin_object();
			writer.key("life");
			writer.integer(static_cast<std::int64_t>(player.life));
			write_string_array(writer, "library", player.library);
			write_string_array(writer, "hand", player.hand);
			write_string_array(writer, "graveyard", player.graveyard);
			if (!player.graveyard_ids.empty())
			{
				write_int_array(writer, "graveyard_ids", player.graveyard_ids);
			}
			write_string_array(writer, "exile", player.exile);
			writer.key("mana_pool");
			write_mana_pool(writer, player.mana_pool);
			writer.key("lands_played_this_turn");
			writer.integer(static_cast<std::int64_t>(player.lands_played_this_turn));
			writer.key("lost_by_empty_draw");
			writer.boolean(player.lost_by_empty_draw);
			writer.key("mulligans_taken");
			writer.integer(static_cast<std::int64_t>(player.mulligans_taken));
			writer.key("mulligan_kept");
			writer.boolean(player.mulligan_kept);
			writer.key("bottom_cards_needed");
			writer.integer(static_cast<std::int64_t>(player.bottom_cards_needed));
			write_int_array(writer, "manual_tapped_lands", player.manual_tapped_lands);
			write_color_array(writer, "manual_tapped_colors", player.manual_tapped_colors);
			writer.end_object();
		}

		rules::PlayerState read_player_state(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 14> allowed = {
				"life",
				"library",
				"hand",
				"graveyard",
				"graveyard_ids",
				"exile",
				"mana_pool",
				"lands_played_this_turn",
				"lost_by_empty_draw",
				"mulligans_taken",
				"mulligan_kept",
				"bottom_cards_needed",
				"manual_tapped_lands",
				"manual_tapped_colors",
			};
			node.reject_unknown_keys(allowed);

			rules::PlayerState player;
			player.life = node.integer("life");
			player.library = read_string_array(node, "library");
			player.hand = read_string_array(node, "hand");
			player.graveyard = read_string_array(node, "graveyard");
			if (node.has("graveyard_ids"))
			{
				player.graveyard_ids = read_int_array(node, "graveyard_ids");
			}
			player.exile = read_string_array(node, "exile");
			player.mana_pool = read_mana_pool(node.object("mana_pool"));
			player.lands_played_this_turn = node.integer("lands_played_this_turn");
			player.lost_by_empty_draw = node.boolean("lost_by_empty_draw");
			player.mulligans_taken = node.integer("mulligans_taken");
			player.mulligan_kept = node.boolean("mulligan_kept");
			player.bottom_cards_needed = node.integer("bottom_cards_needed");
			player.manual_tapped_lands = read_int_array(node, "manual_tapped_lands");
			player.manual_tapped_colors = read_color_array(node, "manual_tapped_colors");
			return player;
		}

		void write_match_state(labrador::JsonWriter& writer, const rules::MatchState& state)
		{
			writer.begin_object();
			writer.key("players");
			writer.begin_array();
			for (const rules::PlayerState& player : state.players)
			{
				write_player_state(writer, player);
			}
			writer.end_array();

			writer.key("battlefield");
			writer.begin_array();
			for (const rules::Permanent& perm : state.battlefield)
			{
				write_permanent(writer, perm);
			}
			writer.end_array();

			writer.key("stack");
			writer.begin_array();
			for (const rules::StackItem& item : state.stack)
			{
				write_stack_item(writer, item);
			}
			writer.end_array();

			writer.key("pending_triggers");
			writer.begin_array();
			for (const rules::PendingTrigger& trig : state.pending_triggers)
			{
				write_pending_trigger(writer, trig);
			}
			writer.end_array();

			if (state.pending_scry.has_value())
			{
				writer.key("pending_scry");
				write_pending_scry(writer, *state.pending_scry);
			}
			if (state.pending_discard.has_value())
			{
				writer.key("pending_discard");
				write_pending_discard(writer, *state.pending_discard);
			}
			if (state.pending_sacrifice.has_value())
			{
				writer.key("pending_sacrifice");
				write_pending_sacrifice(writer, *state.pending_sacrifice);
			}
			if (state.pending_land_fetch.has_value())
			{
				writer.key("pending_land_fetch");
				write_pending_land_fetch(writer, *state.pending_land_fetch);
			}

			writer.key("combat");
			write_combat(writer, state.combat);
			writer.key("active_player");
			writer.integer(static_cast<std::int64_t>(state.active_player));
			writer.key("priority_player");
			writer.integer(static_cast<std::int64_t>(state.priority_player));
			writer.key("consecutive_passes");
			writer.integer(static_cast<std::int64_t>(state.consecutive_passes));
			writer.key("starting_player");
			writer.integer(static_cast<std::int64_t>(state.starting_player));
			writer.key("turn_number");
			writer.integer(static_cast<std::int64_t>(state.turn_number));
			writer.key("phase");
			writer.string(rules::to_string(state.phase));
			if (state.winner.has_value())
			{
				writer.key("winner");
				writer.integer(static_cast<std::int64_t>(*state.winner));
			}
			writer.key("is_draw");
			writer.boolean(state.is_draw);
			writer.key("rng_state");
			writer.uinteger(state.rng_state);
			writer.key("next_instance_id");
			writer.integer(static_cast<std::int64_t>(state.next_instance_id));
			writer.key("next_stack_id");
			writer.integer(static_cast<std::int64_t>(state.next_stack_id));
			writer.key("triggers_queued_this_turn");
			writer.integer(static_cast<std::int64_t>(state.triggers_queued_this_turn));
			writer.key("max_creature_slots");
			writer.integer(static_cast<std::int64_t>(state.max_creature_slots));
			writer.key("max_support_slots");
			writer.integer(static_cast<std::int64_t>(state.max_support_slots));
			writer.key("modifier");
			writer.string(rules::to_string(state.modifier));
			write_fixed_int_array(writer, "total_damage_dealt", state.total_damage_dealt);
			write_fixed_int_array(writer, "total_spells_cast", state.total_spells_cast);
			write_fixed_int_array(writer, "total_creatures_summoned", state.total_creatures_summoned);
			write_fixed_int_array(writer, "total_cyclings", state.total_cyclings);
			write_fixed_int_array(writer, "total_flashbacks", state.total_flashbacks);
			write_fixed_int_array(writer, "total_saga_chapters", state.total_saga_chapters);
			write_string_array(writer, "action_log", state.action_log);
			writer.end_object();
		}

		rules::MatchState read_match_state(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 31> allowed = {
				"players",
				"battlefield",
				"stack",
				"pending_triggers",
				"pending_scry",
				"pending_discard",
				"pending_sacrifice",
				"pending_land_fetch",
				"combat",
				"active_player",
				"priority_player",
				"consecutive_passes",
				"starting_player",
				"turn_number",
				"phase",
				"winner",
				"is_draw",
				"rng_state",
				"next_instance_id",
				"next_stack_id",
				"triggers_queued_this_turn",
				"max_creature_slots",
				"max_support_slots",
				"modifier",
				"total_damage_dealt",
				"total_spells_cast",
				"total_creatures_summoned",
				"total_cyclings",
				"total_flashbacks",
				"total_saga_chapters",
				"action_log",
			};
			node.reject_unknown_keys(allowed);

			rules::MatchState state;
			const labrador::JsonValue players_arr = node.array("players");
			if (players_arr.size() != state.players.size())
			{
				throw std::runtime_error(
					players_arr.where() + ": expected array of size 2, got " +
					std::to_string(players_arr.size()) + ".");
			}
			for (std::size_t i = 0; i < state.players.size(); ++i)
			{
				state.players[i] = read_player_state(players_arr.at(i));
			}

			const labrador::JsonValue bf_arr = node.array("battlefield");
			require_element_limit(bf_arr, bf_arr.size(), k_max_battlefield_parse_items, "battlefield");
			state.battlefield.reserve(bf_arr.size());
			for (std::size_t i = 0; i < bf_arr.size(); ++i)
			{
				state.battlefield.push_back(read_permanent(bf_arr.at(i)));
			}

			const labrador::JsonValue stack_arr = node.array("stack");
			require_element_limit(stack_arr, stack_arr.size(), k_max_array_items, "stack");
			state.stack.reserve(stack_arr.size());
			for (std::size_t i = 0; i < stack_arr.size(); ++i)
			{
				state.stack.push_back(read_stack_item(stack_arr.at(i)));
			}

			const labrador::JsonValue trig_arr = node.array("pending_triggers");
			require_element_limit(trig_arr, trig_arr.size(), k_max_array_items, "pending_triggers");
			state.pending_triggers.reserve(trig_arr.size());
			for (std::size_t i = 0; i < trig_arr.size(); ++i)
			{
				state.pending_triggers.push_back(read_pending_trigger(trig_arr.at(i)));
			}

			if (node.has("pending_scry"))
			{
				state.pending_scry = read_pending_scry(node.object("pending_scry"));
			}
			if (node.has("pending_discard"))
			{
				state.pending_discard = read_pending_discard(node.object("pending_discard"));
			}
			if (node.has("pending_sacrifice"))
			{
				state.pending_sacrifice = read_pending_sacrifice(node.object("pending_sacrifice"));
			}
			if (node.has("pending_land_fetch"))
			{
				state.pending_land_fetch = read_pending_land_fetch(node.object("pending_land_fetch"));
			}

			state.combat = read_combat(node.object("combat"));
			state.active_player = node.integer("active_player");
			state.priority_player = node.integer("priority_player");
			state.consecutive_passes = node.integer("consecutive_passes");
			state.starting_player = node.integer("starting_player");
			state.turn_number = node.integer("turn_number");
			state.phase = parse_enum_field(node, "phase", parse_phase);
			if (node.has("winner"))
			{
				state.winner = node.integer("winner");
			}
			state.is_draw = node.boolean("is_draw");
			state.rng_state = node.uinteger64("rng_state");
			state.next_instance_id = node.integer("next_instance_id");
			state.next_stack_id = node.integer("next_stack_id");
			state.triggers_queued_this_turn = node.integer("triggers_queued_this_turn");
			state.max_creature_slots = node.integer("max_creature_slots");
			state.max_support_slots = node.integer("max_support_slots");
			state.modifier = parse_enum_field(node, "modifier", rules::parse_duel_modifier);
			state.total_damage_dealt = read_fixed_int_array<2>(node, "total_damage_dealt");
			state.total_spells_cast = read_fixed_int_array<2>(node, "total_spells_cast");
			state.total_creatures_summoned = read_fixed_int_array<2>(node, "total_creatures_summoned");
			state.total_cyclings = read_fixed_int_array<2>(node, "total_cyclings");
			state.total_flashbacks = read_fixed_int_array<2>(node, "total_flashbacks");
			state.total_saga_chapters = read_fixed_int_array<2>(node, "total_saga_chapters");
			state.action_log = read_string_array(node, "action_log");
			return state;
		}

		void write_npc(labrador::JsonWriter& writer, const world::NpcDef& npc)
		{
			writer.begin_object();
			writer.key("id");
			writer.string(npc.id);
			writer.key("name");
			writer.string(npc.name);
			writer.key("title");
			writer.string(npc.title);
			writer.key("deck_id");
			writer.string(npc.deck_id);
			writer.key("greeting");
			writer.string(npc.greeting);
			writer.key("reward_currency");
			writer.integer(static_cast<std::int64_t>(npc.reward_currency));
			writer.key("role");
			writer.string(world::to_string(npc.role));
			writer.key("portrait");
			writer.string(npc.portrait);
			writer.key("reward_booster_id");
			writer.string(npc.reward_booster_id);
			writer.key("victory_line");
			writer.string(npc.victory_line);
			writer.key("defeat_line");
			writer.string(npc.defeat_line);
			writer.key("rematch_deck_id");
			writer.string(npc.rematch_deck_id);
			if (npc.ai_tier.has_value())
			{
				writer.key("ai_tier");
				writer.string(rules::to_string(*npc.ai_tier));
			}
			writer.key("rematch_greeting");
			writer.string(npc.rematch_greeting);
			writer.end_object();
		}

		world::NpcDef read_npc(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 14> allowed = {
				"id",
				"name",
				"title",
				"deck_id",
				"greeting",
				"reward_currency",
				"role",
				"portrait",
				"reward_booster_id",
				"victory_line",
				"defeat_line",
				"rematch_deck_id",
				"ai_tier",
				"rematch_greeting",
			};
			node.reject_unknown_keys(allowed);

			world::NpcDef npc;
			npc.id = node.string("id");
			npc.name = node.string("name");
			npc.title = node.string("title");
			npc.deck_id = node.string("deck_id");
			npc.greeting = node.string("greeting");
			npc.reward_currency = node.integer("reward_currency");
			npc.role = parse_enum_field(node, "role", world::parse_npc_role);
			npc.portrait = node.string("portrait");
			npc.reward_booster_id = node.string("reward_booster_id");
			npc.victory_line = node.string("victory_line");
			npc.defeat_line = node.string("defeat_line");
			npc.rematch_deck_id = node.string("rematch_deck_id");
			if (node.has("ai_tier"))
			{
				npc.ai_tier = parse_enum_field(node, "ai_tier", rules::parse_ai_difficulty);
			}
			npc.rematch_greeting = node.string("rematch_greeting");
			return npc;
		}

		void write_duel_context(labrador::JsonWriter& writer, const DuelResumeContext& ctx)
		{
			writer.begin_object();
			writer.key("kind");
			writer.string(to_string(ctx.kind));
			writer.key("club_id");
			writer.string(ctx.club_id);
			writer.key("npc");
			write_npc(writer, ctx.npc);
			writer.key("seed");
			writer.uinteger(ctx.seed);
			writer.key("ai_tier");
			writer.string(rules::to_string(ctx.ai_tier));
			writer.key("boss_bgm");
			writer.boolean(ctx.boss_bgm);
			writer.key("rematch_mode");
			writer.boolean(ctx.rematch_mode);
			writer.key("round_index");
			writer.integer(static_cast<std::int64_t>(ctx.round_index));
			writer.key("player_deck_name");
			writer.string(ctx.player_deck_name);
			write_string_array(writer, "player_deck_cards", ctx.player_deck_cards);
			write_string_array(writer, "opp_deck_cards", ctx.opp_deck_cards);
			writer.end_object();
		}

		DuelResumeContext read_duel_context(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 11> allowed = {
				"kind",
				"club_id",
				"npc",
				"seed",
				"ai_tier",
				"boss_bgm",
				"rematch_mode",
				"round_index",
				"player_deck_name",
				"player_deck_cards",
				"opp_deck_cards",
			};
			node.reject_unknown_keys(allowed);

			DuelResumeContext ctx;
			ctx.kind = parse_enum_field(node, "kind", parse_duel_resume_kind);
			ctx.club_id = node.string("club_id");
			ctx.npc = read_npc(node.object("npc"));
			ctx.seed = node.uinteger64("seed");
			ctx.ai_tier = parse_enum_field(node, "ai_tier", rules::parse_ai_difficulty);
			ctx.boss_bgm = node.boolean("boss_bgm");
			ctx.rematch_mode = node.boolean("rematch_mode");
			ctx.round_index = node.integer("round_index");
			ctx.player_deck_name = node.string("player_deck_name");
			ctx.player_deck_cards = read_string_array(node, "player_deck_cards");
			ctx.opp_deck_cards = read_string_array(node, "opp_deck_cards");
			return ctx;
		}

		void write_seat_card_arrays(
			labrador::JsonWriter& writer,
			std::string_view key_name,
			const std::array<std::vector<std::string>, world::limited_seat_count>& seats)
		{
			writer.key(key_name);
			writer.begin_array();
			for (const std::vector<std::string>& pool : seats)
			{
				writer.begin_array();
				for (const std::string& card_id : pool)
				{
					writer.string(card_id);
				}
				writer.end_array();
			}
			writer.end_array();
		}

		std::array<std::vector<std::string>, world::limited_seat_count> read_seat_card_arrays(
			const labrador::JsonValue& node,
			const char* key_name)
		{
			const labrador::JsonValue arr = node.array(key_name);
			if (arr.size() != world::limited_seat_count)
			{
				throw std::runtime_error(
					arr.where() + ": expected array of size " +
					std::to_string(world::limited_seat_count) + ", got " +
					std::to_string(arr.size()) + ".");
			}
			std::array<std::vector<std::string>, world::limited_seat_count> result;
			for (std::size_t i = 0; i < world::limited_seat_count; ++i)
			{
				result[i] = read_string_array_node(arr.at(i));
			}
			return result;
		}

		void write_limited_run(labrador::JsonWriter& writer, const world::LimitedRunState& run)
		{
			writer.begin_object();
			writer.key("format");
			writer.string(world::to_string(run.format));
			writer.key("stage");
			writer.string(world::to_string(run.stage));
			writer.key("seed");
			writer.uinteger(run.seed);
			write_string_array(writer, "player_pool", run.player_pool);
			writer.key("pack_index");
			writer.integer(static_cast<std::int64_t>(run.pack_index));
			writer.key("pick_index");
			writer.integer(static_cast<std::int64_t>(run.pick_index));
			write_seat_card_arrays(writer, "seat_pools", run.seat_pools);
			write_seat_card_arrays(writer, "current_packs", run.current_packs);

			writer.key("player_deck");
			writer.begin_array();
			for (const world::DeckEntry& entry : run.player_deck)
			{
				writer.begin_object();
				writer.key("card_id");
				writer.string(entry.card_id);
				writer.key("count");
				writer.integer(static_cast<std::int64_t>(entry.count));
				writer.end_object();
			}
			writer.end_array();

			writer.key("rounds");
			writer.begin_array();
			for (const world::LimitedMatchup& round : run.rounds)
			{
				writer.begin_object();
				writer.key("round_index");
				writer.integer(static_cast<std::int64_t>(round.round_index));
				writer.key("opponent_name");
				writer.string(round.opponent_name);
				write_string_array(writer, "deck", round.deck);
				writer.key("ai_tier");
				writer.string(rules::to_string(round.ai_tier));
				writer.key("reward_currency");
				writer.integer(static_cast<std::int64_t>(round.reward_currency));
				writer.key("completed");
				writer.boolean(round.completed);
				writer.key("won");
				writer.boolean(round.won);
				writer.end_object();
			}
			writer.end_array();

			writer.key("current_round");
			writer.integer(static_cast<std::int64_t>(run.current_round));
			writer.key("wins");
			writer.integer(static_cast<std::int64_t>(run.wins));
			writer.key("losses");
			writer.integer(static_cast<std::int64_t>(run.losses));
			writer.key("finished");
			writer.boolean(run.finished);
			writer.key("won");
			writer.boolean(run.won);
			writer.end_object();
		}

		world::LimitedRunState read_limited_run(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 15> allowed = {
				"format",
				"stage",
				"seed",
				"player_pool",
				"pack_index",
				"pick_index",
				"seat_pools",
				"current_packs",
				"player_deck",
				"rounds",
				"current_round",
				"wins",
				"losses",
				"finished",
				"won",
			};
			constexpr std::array<std::string_view, 2> entry_allowed = {
				"card_id",
				"count",
			};
			constexpr std::array<std::string_view, 7> round_allowed = {
				"round_index",
				"opponent_name",
				"deck",
				"ai_tier",
				"reward_currency",
				"completed",
				"won",
			};
			node.reject_unknown_keys(allowed);

			world::LimitedRunState run;
			run.format = parse_enum_field(node, "format", world::parse_limited_format);
			run.stage = parse_enum_field(node, "stage", world::parse_limited_stage);
			run.seed = node.uinteger64("seed");
			run.player_pool = read_string_array(node, "player_pool");
			run.pack_index = node.integer("pack_index");
			run.pick_index = node.integer("pick_index");
			run.seat_pools = read_seat_card_arrays(node, "seat_pools");
			run.current_packs = read_seat_card_arrays(node, "current_packs");

			const labrador::JsonValue deck_arr = node.array("player_deck");
			require_element_limit(deck_arr, deck_arr.size(), k_max_deck_entries, "player_deck");
			run.player_deck.reserve(deck_arr.size());
			for (std::size_t i = 0; i < deck_arr.size(); ++i)
			{
				const labrador::JsonValue enode = deck_arr.at(i);
				enode.reject_unknown_keys(entry_allowed);
				world::DeckEntry entry;
				entry.card_id = enode.identifier("card_id");
				entry.count = enode.integer("count");
				run.player_deck.push_back(std::move(entry));
			}

			const labrador::JsonValue rounds_arr = node.array("rounds");
			require_element_limit(rounds_arr, rounds_arr.size(), k_max_rounds, "rounds");
			run.rounds.reserve(rounds_arr.size());
			for (std::size_t i = 0; i < rounds_arr.size(); ++i)
			{
				const labrador::JsonValue rnode = rounds_arr.at(i);
				rnode.reject_unknown_keys(round_allowed);
				world::LimitedMatchup round;
				round.round_index = rnode.integer("round_index");
				round.opponent_name = rnode.string("opponent_name");
				round.deck = read_string_array(rnode, "deck");
				round.ai_tier = parse_enum_field(rnode, "ai_tier", rules::parse_ai_difficulty);
				round.reward_currency = rnode.integer("reward_currency");
				round.completed = rnode.boolean("completed");
				round.won = rnode.boolean("won");
				run.rounds.push_back(std::move(round));
			}

			run.current_round = node.integer("current_round");
			run.wins = node.integer("wins");
			run.losses = node.integer("losses");
			run.finished = node.boolean("finished");
			run.won = node.boolean("won");
			return run;
		}

		void write_tournament_bracket(
			labrador::JsonWriter& writer,
			const world::TournamentBracket& bracket)
		{
			writer.begin_object();
			writer.key("seed");
			writer.uinteger(bracket.seed);
			writer.key("rounds");
			writer.begin_array();
			for (const world::TournamentMatchup& round : bracket.rounds)
			{
				writer.begin_object();
				writer.key("round_index");
				writer.integer(static_cast<std::int64_t>(round.round_index));
				writer.key("club_id");
				writer.string(round.club_id);
				writer.key("npc_id");
				writer.string(round.npc_id);
				writer.key("npc_name");
				writer.string(round.npc_name);
				writer.key("npc_title");
				writer.string(round.npc_title);
				writer.key("portrait");
				writer.string(round.portrait);
				writer.key("deck_id");
				writer.string(round.deck_id);
				writer.key("ai_tier");
				writer.string(rules::to_string(round.ai_tier));
				writer.key("reward_currency");
				writer.integer(static_cast<std::int64_t>(round.reward_currency));
				writer.key("is_final");
				writer.boolean(round.is_final);
				writer.end_object();
			}
			writer.end_array();
			writer.key("current_round");
			writer.integer(static_cast<std::int64_t>(bracket.current_round));
			writer.key("finished");
			writer.boolean(bracket.finished);
			writer.key("won");
			writer.boolean(bracket.won);
			writer.end_object();
		}

		world::TournamentBracket read_tournament_bracket(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 5> allowed = {
				"seed",
				"rounds",
				"current_round",
				"finished",
				"won",
			};
			constexpr std::array<std::string_view, 10> round_allowed = {
				"round_index",
				"club_id",
				"npc_id",
				"npc_name",
				"npc_title",
				"portrait",
				"deck_id",
				"ai_tier",
				"reward_currency",
				"is_final",
			};
			node.reject_unknown_keys(allowed);

			world::TournamentBracket bracket;
			bracket.seed = node.uinteger64("seed");
			const labrador::JsonValue rounds_arr = node.array("rounds");
			require_element_limit(rounds_arr, rounds_arr.size(), k_max_rounds, "tournament.rounds");
			bracket.rounds.reserve(rounds_arr.size());
			for (std::size_t i = 0; i < rounds_arr.size(); ++i)
			{
				const labrador::JsonValue rnode = rounds_arr.at(i);
				rnode.reject_unknown_keys(round_allowed);
				world::TournamentMatchup round;
				round.round_index = rnode.integer("round_index");
				round.club_id = rnode.string("club_id");
				round.npc_id = rnode.string("npc_id");
				round.npc_name = rnode.string("npc_name");
				round.npc_title = rnode.string("npc_title");
				round.portrait = rnode.string("portrait");
				round.deck_id = rnode.string("deck_id");
				round.ai_tier = parse_enum_field(rnode, "ai_tier", rules::parse_ai_difficulty);
				round.reward_currency = rnode.integer("reward_currency");
				round.is_final = rnode.boolean("is_final");
				bracket.rounds.push_back(std::move(round));
			}
			bracket.current_round = node.integer("current_round");
			bracket.finished = node.boolean("finished");
			bracket.won = node.boolean("won");
			return bracket;
		}

		ResumeSnapshot parse_resume_root(const labrador::JsonValue& root)
		{
			constexpr std::array<std::string_view, 7> allowed = {
				"schema_version",
				"pack_id",
				"duel_context",
				"match_state",
				"limited_run",
				"tournament",
				"cup_modifier",
			};

			ResumeSnapshot snapshot;
			snapshot.schema_version = root.integer("schema_version");
			if (snapshot.schema_version != current_resume_schema_version)
			{
				throw std::runtime_error(
					root.where() + ": unsupported resume schema_version " +
					std::to_string(snapshot.schema_version) + " (expected " +
					std::to_string(current_resume_schema_version) + ").");
			}
			root.reject_unknown_keys(allowed);

			snapshot.pack_id = root.string("pack_id");
			if (root.has("duel_context"))
			{
				snapshot.duel_context = read_duel_context(root.object("duel_context"));
			}
			if (root.has("match_state"))
			{
				snapshot.match_state = read_match_state(root.object("match_state"));
			}
			if (root.has("limited_run"))
			{
				snapshot.limited_run = read_limited_run(root.object("limited_run"));
			}
			if (root.has("tournament"))
			{
				snapshot.tournament = read_tournament_bracket(root.object("tournament"));
			}
			if (root.has("cup_modifier"))
			{
				snapshot.cup_modifier =
					parse_enum_field(root, "cup_modifier", rules::parse_duel_modifier);
			}
			return snapshot;
		}

		void rotate_verified_resume_backup(
			const std::string& path,
			std::string_view expected_pack_id)
		{
			const std::filesystem::path native = labrador::path_from_utf8(path);
			std::error_code ec;
			const std::filesystem::file_status st =
				std::filesystem::symlink_status(native, ec);
			if (ec || st.type() != std::filesystem::file_type::regular)
			{
				return;
			}
			try
			{
				std::string existing_text;
				const labrador::JsonDocument existing_doc = read_json_file_bounded(
					path, max_resume_json_bytes, max_resume_json_nesting_depth, &existing_text);
				const ResumeSnapshot existing = parse_resume_root(existing_doc.root());
				if (existing.schema_version != current_resume_schema_version ||
					existing.pack_id != expected_pack_id)
				{
					return;
				}
				const std::string bak_path = backup_path_for(path);
				labrador::write_json_file(bak_path.c_str(), existing_text);
			}
			catch (const std::exception&)
			{
				// Never overwrite a valid .bak with corrupt or outdated resume data.
			}
		}

		void require_card(
			const world::PackData& pack,
			std::string_view card_id,
			const std::string& field_path)
		{
			if (card_id.empty() || world::find_card(pack, card_id) == nullptr)
			{
				throw std::runtime_error(
					"Resume snapshot field '" + field_path + "' references unknown card_id '" +
					std::string(card_id) + "' for pack '" + pack.id + "'.");
			}
		}

		void require_optional_card(
			const world::PackData& pack,
			std::string_view card_id,
			const std::string& field_path)
		{
			if (!card_id.empty())
			{
				require_card(pack, card_id, field_path);
			}
		}

		void require_player_index(int player, std::string_view field_path)
		{
			if (player < 0 || player > 1)
			{
				throw std::runtime_error(
					"Resume snapshot field '" + std::string(field_path) +
					"' has invalid player index " + std::to_string(player) + " (expected 0 or 1).");
			}
		}

		void validate_card_list(
			const world::PackData& pack,
			const std::vector<std::string>& cards,
			std::string_view field_prefix)
		{
			for (std::size_t i = 0; i < cards.size(); ++i)
			{
				require_card(
					pack,
					cards[i],
					std::string(field_prefix) + "[" + std::to_string(i) + "]");
			}
		}
	}

	std::string_view to_string(DuelResumeKind kind) noexcept
	{
		switch (kind)
		{
		case DuelResumeKind::campaign: return "campaign";
		case DuelResumeKind::tournament: return "tournament";
		case DuelResumeKind::limited: return "limited";
		}
		return "unknown";
	}

	DuelResumeKind parse_duel_resume_kind(std::string_view text)
	{
		if (text == "campaign") return DuelResumeKind::campaign;
		if (text == "tournament") return DuelResumeKind::tournament;
		if (text == "limited") return DuelResumeKind::limited;
		throw std::invalid_argument(
			"Unknown duel resume kind '" + std::string(text) + "'.");
	}

	std::string resume_snapshot_path(std::string_view pack_id)
	{
		if (!world::is_valid_slug(pack_id))
		{
			throw std::runtime_error(
				"Invalid resume pack_id '" + std::string(pack_id) +
				"': must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
				std::to_string(world::max_slug_length) + " chars).");
		}
		const std::string dir = labrador::user_save_directory("ManaClub");
		return dir + "resume_" + std::string(pack_id) + ".json";
	}

	std::string serialize_resume_snapshot(const ResumeSnapshot& snapshot)
	{
		labrador::JsonWriter writer(true);
		writer.begin_object();
		writer.key("schema_version");
		writer.integer(static_cast<std::int64_t>(current_resume_schema_version));
		writer.key("pack_id");
		writer.string(snapshot.pack_id);
		if (snapshot.duel_context.has_value())
		{
			writer.key("duel_context");
			write_duel_context(writer, *snapshot.duel_context);
		}
		if (snapshot.match_state.has_value())
		{
			writer.key("match_state");
			write_match_state(writer, *snapshot.match_state);
		}
		if (snapshot.limited_run.has_value())
		{
			writer.key("limited_run");
			write_limited_run(writer, *snapshot.limited_run);
		}
		if (snapshot.tournament.has_value())
		{
			writer.key("tournament");
			write_tournament_bracket(writer, *snapshot.tournament);
		}
		if (snapshot.cup_modifier != rules::DuelModifier::none ||
			snapshot.tournament.has_value())
		{
			writer.key("cup_modifier");
			writer.string(rules::to_string(snapshot.cup_modifier));
		}
		writer.end_object();
		return writer.finish();
	}

	ResumeSnapshot parse_resume_snapshot(
		std::string_view json,
		std::string_view source_name)
	{
		check_json_depth_and_size(
			json, source_name, max_resume_json_bytes, max_resume_json_nesting_depth);
		const labrador::JsonDocument doc =
			labrador::parse_json(json, std::string(source_name));
		return parse_resume_root(doc.root());
	}

	void validate_resume_snapshot(
		const ResumeSnapshot& snapshot,
		const world::PackData& pack)
	{
		if (snapshot.schema_version != current_resume_schema_version)
		{
			throw std::runtime_error(
				"Resume snapshot field 'schema_version' is " +
				std::to_string(snapshot.schema_version) + " (expected " +
				std::to_string(current_resume_schema_version) + ").");
		}
		if (snapshot.pack_id != pack.id)
		{
			throw std::runtime_error(
				"Resume snapshot field 'pack_id' is '" + snapshot.pack_id +
				"', which does not match active pack '" + pack.id + "'.");
		}
		if (!is_valid_duel_modifier(snapshot.cup_modifier))
		{
			throw std::runtime_error(
				"Resume snapshot field 'cup_modifier' has invalid modifier value " +
				std::to_string(static_cast<int>(snapshot.cup_modifier)) + ".");
		}

		if (snapshot.duel_context.has_value())
		{
			const DuelResumeContext& ctx = *snapshot.duel_context;
			if (!is_valid_ai_difficulty(ctx.ai_tier))
			{
				throw std::runtime_error(
					"Resume snapshot field 'duel_context.ai_tier' has invalid value.");
			}
			if (!ctx.club_id.empty())
			{
				const world::ClubDef* club = world::find_club(pack, ctx.club_id);
				if (club == nullptr)
				{
					throw std::runtime_error(
						"Resume snapshot field 'duel_context.club_id' references unknown club_id '" +
						ctx.club_id + "' for pack '" + pack.id + "'.");
				}
				if (!ctx.npc.id.empty() && ctx.kind == DuelResumeKind::campaign)
				{
					bool found_npc = false;
					for (const world::NpcDef& npc : club->npcs)
					{
						if (npc.id == ctx.npc.id)
						{
							found_npc = true;
							break;
						}
					}
					if (!found_npc)
					{
						throw std::runtime_error(
							"Resume snapshot field 'duel_context.npc.id' references unknown npc_id '" +
							ctx.npc.id + "' in club '" + ctx.club_id + "'.");
					}
				}
			}
			validate_card_list(pack, ctx.player_deck_cards, "duel_context.player_deck_cards");
			validate_card_list(pack, ctx.opp_deck_cards, "duel_context.opp_deck_cards");
		}

		if (snapshot.match_state.has_value())
		{
			const rules::MatchState& state = *snapshot.match_state;
			require_player_index(state.active_player, "match_state.active_player");
			require_player_index(state.priority_player, "match_state.priority_player");
			require_player_index(state.starting_player, "match_state.starting_player");
			if (state.winner.has_value())
			{
				require_player_index(*state.winner, "match_state.winner");
			}
			if (state.turn_number < 1)
			{
				throw std::runtime_error(
					"Resume snapshot field 'match_state.turn_number' must be >= 1 (got " +
					std::to_string(state.turn_number) + ").");
			}
			if (state.max_creature_slots < 1)
			{
				throw std::runtime_error(
					"Resume snapshot field 'match_state.max_creature_slots' must be >= 1 (got " +
					std::to_string(state.max_creature_slots) + ").");
			}
			if (state.max_support_slots < 1)
			{
				throw std::runtime_error(
					"Resume snapshot field 'match_state.max_support_slots' must be >= 1 (got " +
					std::to_string(state.max_support_slots) + ").");
			}
			if (static_cast<int>(state.battlefield.size()) > rules::max_battlefield_permanents)
			{
				throw std::runtime_error(
					"Resume snapshot field 'match_state.battlefield' size " +
					std::to_string(state.battlefield.size()) + " exceeds limit of " +
					std::to_string(rules::max_battlefield_permanents) + ".");
			}
			if (!is_valid_duel_modifier(state.modifier))
			{
				throw std::runtime_error(
					"Resume snapshot field 'match_state.modifier' has invalid modifier value.");
			}

			int max_instance_id_used = 0;
			int max_stack_id_used = 0;
			auto validate_target = [](const rules::Target& t, const std::string& field)
			{
				switch (t.kind)
				{
				case rules::TargetKind::none:
					break;
				case rules::TargetKind::player:
					if (t.id != 0 && t.id != 1)
					{
						throw std::runtime_error(
							"Resume snapshot field '" + field + "' player id must be 0 or 1 (got " +
							std::to_string(t.id) + ").");
					}
					break;
				case rules::TargetKind::permanent:
				case rules::TargetKind::stack_item:
					if (t.id <= 0)
					{
						throw std::runtime_error(
							"Resume snapshot field '" + field + "' id must be > 0 (got " +
							std::to_string(t.id) + ").");
					}
					break;
				case rules::TargetKind::graveyard_card:
					if (t.id < 0)
					{
						throw std::runtime_error(
							"Resume snapshot field '" + field + "' graveyard id must be >= 0 (got " +
							std::to_string(t.id) + ").");
					}
					break;
				}
			};

			for (std::size_t p = 0; p < state.players.size(); ++p)
			{
				const std::string prefix = "match_state.players[" + std::to_string(p) + "]";
				const rules::PlayerState& player = state.players[p];
				if (player.life < -10000 || player.life > 10000)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".life' is out of valid range (got " +
						std::to_string(player.life) + ").");
				}
				if (player.lands_played_this_turn < 0 ||
					player.mulligans_taken < 0 ||
					player.bottom_cards_needed < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + "' has negative turn/mulligan counter.");
				}
				if (player.mana_pool.colorless < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".mana_pool.colorless' must be >= 0.");
				}
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					if (player.mana_pool.colored[c] < 0)
					{
						throw std::runtime_error(
							"Resume snapshot field '" + prefix + ".mana_pool.colored[" +
							std::to_string(c) + "]' must be >= 0.");
					}
				}
				validate_card_list(pack, player.library, prefix + ".library");
				validate_card_list(pack, player.hand, prefix + ".hand");
				validate_card_list(pack, player.graveyard, prefix + ".graveyard");
				validate_card_list(pack, player.exile, prefix + ".exile");
				if (!player.graveyard_ids.empty())
				{
					if (player.graveyard_ids.size() != player.graveyard.size())
					{
						throw std::runtime_error(
							"Resume snapshot field '" + prefix +
							".graveyard_ids' length does not match graveyard length.");
					}
					std::set<int> gy_id_set;
					for (std::size_t gi = 0; gi < player.graveyard_ids.size(); ++gi)
					{
						const int gid = player.graveyard_ids[gi];
						if (gid <= 0)
						{
							throw std::runtime_error(
								"Resume snapshot field '" + prefix + ".graveyard_ids[" +
								std::to_string(gi) + "]' must be > 0.");
						}
						if (!gy_id_set.insert(gid).second)
						{
							throw std::runtime_error(
								"Resume snapshot field '" + prefix + ".graveyard_ids[" +
								std::to_string(gi) + "]' duplicates id " + std::to_string(gid) + ".");
						}
						max_instance_id_used = std::max(max_instance_id_used, gid);
					}
				}
			}

			std::set<int> perm_ids;
			for (std::size_t i = 0; i < state.battlefield.size(); ++i)
			{
				const std::string prefix = "match_state.battlefield[" + std::to_string(i) + "]";
				const rules::Permanent& perm = state.battlefield[i];
				require_player_index(perm.controller, prefix + ".controller");
				require_card(pack, perm.card_id, prefix + ".card_id");
				if (perm.instance_id <= 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".instance_id' must be > 0 (got " +
						std::to_string(perm.instance_id) + ").");
				}
				if (perm.damage < 0 || perm.plus_one_counters < 0 || perm.saga_lore_counters < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + "' has negative damage or counter value.");
				}
				if (!perm_ids.insert(perm.instance_id).second)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".instance_id' duplicates instance_id " +
						std::to_string(perm.instance_id) + ".");
				}
				max_instance_id_used = std::max(max_instance_id_used, perm.instance_id);
			}
			if (state.next_instance_id <= max_instance_id_used)
			{
				throw std::runtime_error(
					"Resume snapshot field 'match_state.next_instance_id' (" +
					std::to_string(state.next_instance_id) + ") must be > max used id (" +
					std::to_string(max_instance_id_used) + ").");
			}

			for (std::size_t i = 0; i < state.battlefield.size(); ++i)
			{
				const rules::Permanent& perm = state.battlefield[i];
				if (perm.attached_to != 0 &&
					(perm.attached_to == perm.instance_id || !perm_ids.contains(perm.attached_to)))
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.battlefield[" + std::to_string(i) +
						"].attached_to' references invalid permanent id " +
						std::to_string(perm.attached_to) + ".");
				}
			}

			const rules::CardCatalog catalog(pack.cards);
			for (int p = 0; p < 2; ++p)
			{
				const int creature_slots = rules::occupied_creature_slots(state, catalog, p);
				if (creature_slots > state.max_creature_slots)
				{
					throw std::runtime_error(
						"Resume snapshot player " + std::to_string(p) + " occupies " +
						std::to_string(creature_slots) + " creature slots (limit " +
						std::to_string(state.max_creature_slots) + ").");
				}
				const int support_slots = rules::occupied_support_slots(state, catalog, p);
				if (support_slots > state.max_support_slots)
				{
					throw std::runtime_error(
						"Resume snapshot player " + std::to_string(p) + " occupies " +
						std::to_string(support_slots) + " support slots (limit " +
						std::to_string(state.max_support_slots) + ").");
				}
			}

			std::set<int> attacker_ids;
			for (std::size_t i = 0; i < state.combat.attackers.size(); ++i)
			{
				const int id = state.combat.attackers[i];
				const rules::Permanent* atk = rules::find_permanent(state, id);
				if (atk == nullptr)
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.combat.attackers[" + std::to_string(i) +
						"]' references unknown permanent id " + std::to_string(id) + ".");
				}
				if (atk->controller != state.active_player)
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.combat.attackers[" + std::to_string(i) +
						"]' references permanent not controlled by active player.");
				}
				if (!attacker_ids.insert(id).second)
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.combat.attackers[" + std::to_string(i) +
						"]' duplicates permanent id " + std::to_string(id) + ".");
				}
			}
			for (std::size_t i = 0; i < state.combat.blocked_attackers.size(); ++i)
			{
				const int id = state.combat.blocked_attackers[i];
				if (!perm_ids.contains(id) || !attacker_ids.contains(id))
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.combat.blocked_attackers[" +
						std::to_string(i) + "]' references non-attacker permanent id " +
						std::to_string(id) + ".");
				}
			}
			for (std::size_t i = 0; i < state.combat.dealt_first_strike.size(); ++i)
			{
				const int id = state.combat.dealt_first_strike[i];
				if (!perm_ids.contains(id))
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.combat.dealt_first_strike[" +
						std::to_string(i) + "]' references unknown permanent id " +
						std::to_string(id) + ".");
				}
			}
			std::set<int> blocker_ids;
			for (std::size_t i = 0; i < state.combat.blocks.size(); ++i)
			{
				const rules::BlockAssignment& block = state.combat.blocks[i];
				const std::string prefix = "match_state.combat.blocks[" + std::to_string(i) + "]";
				const rules::Permanent* blk = rules::find_permanent(state, block.blocker_id);
				if (blk == nullptr)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".blocker_id' references unknown permanent id " +
						std::to_string(block.blocker_id) + ".");
				}
				if (blk->controller != 1 - state.active_player)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix +
						".blocker_id' references permanent not controlled by defending player.");
				}
				if (!blocker_ids.insert(block.blocker_id).second)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".blocker_id' duplicates blocker id " +
						std::to_string(block.blocker_id) + ".");
				}
				if (!perm_ids.contains(block.attacker_id) || !attacker_ids.contains(block.attacker_id))
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".attacker_id' references non-attacker permanent id " +
						std::to_string(block.attacker_id) + ".");
				}
				if (block.blocker_id == block.attacker_id)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + "' references the same permanent " +
						std::to_string(block.blocker_id) + " as blocker and attacker.");
				}
			}

			std::set<int> stack_ids;
			for (std::size_t i = 0; i < state.stack.size(); ++i)
			{
				const std::string prefix = "match_state.stack[" + std::to_string(i) + "]";
				const rules::StackItem& item = state.stack[i];
				require_player_index(item.controller, prefix + ".controller");
				if (item.stack_id <= 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".stack_id' must be > 0 (got " +
						std::to_string(item.stack_id) + ").");
				}
				if (item.source_permanent_id < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".source_permanent_id' must be >= 0.");
				}
				if (!stack_ids.insert(item.stack_id).second)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".stack_id' duplicates stack_id " +
						std::to_string(item.stack_id) + ".");
				}
				max_stack_id_used = std::max(max_stack_id_used, item.stack_id);
				validate_target(item.target, prefix + ".target");
				validate_target(item.secondary_target, prefix + ".secondary_target");
				require_optional_card(pack, item.card_id, prefix + ".card_id");
				require_optional_card(pack, item.target_card_id, prefix + ".target_card_id");
				require_optional_card(
					pack,
					item.trigger_effect.token_card_id,
					prefix + ".trigger_effect.token_card_id");
				for (std::size_t j = 0; j < item.extra_effects.size(); ++j)
				{
					require_optional_card(
						pack,
						item.extra_effects[j].token_card_id,
						prefix + ".extra_effects[" + std::to_string(j) + "].token_card_id");
				}
			}
			if (state.next_stack_id <= max_stack_id_used)
			{
				throw std::runtime_error(
					"Resume snapshot field 'match_state.next_stack_id' (" +
					std::to_string(state.next_stack_id) + ") must be > max used stack_id (" +
					std::to_string(max_stack_id_used) + ").");
			}

			for (std::size_t i = 0; i < state.pending_triggers.size(); ++i)
			{
				const std::string prefix = "match_state.pending_triggers[" + std::to_string(i) + "]";
				const rules::PendingTrigger& trig = state.pending_triggers[i];
				require_player_index(trig.controller, prefix + ".controller");
				if (trig.source_permanent_id < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".source_permanent_id' must be >= 0.");
				}
				require_optional_card(pack, trig.source_card_id, prefix + ".source_card_id");
				require_optional_card(
					pack,
					trig.effect.token_card_id,
					prefix + ".effect.token_card_id");
				for (std::size_t j = 0; j < trig.extra_effects.size(); ++j)
				{
					require_optional_card(
						pack,
						trig.extra_effects[j].token_card_id,
						prefix + ".extra_effects[" + std::to_string(j) + "].token_card_id");
				}
			}

			if (state.pending_scry.has_value())
			{
				const rules::PendingScry& scry = *state.pending_scry;
				require_player_index(scry.player, "match_state.pending_scry.player");
				if (scry.after_source_permanent_id < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.pending_scry.after_source_permanent_id' must be >= 0.");
				}
				validate_target(scry.after_target, "match_state.pending_scry.after_target");
				validate_target(scry.after_secondary_target, "match_state.pending_scry.after_secondary_target");
				validate_card_list(pack, scry.cards, "match_state.pending_scry.cards");
				require_optional_card(
					pack,
					scry.after_target_card_id,
					"match_state.pending_scry.after_target_card_id");
				for (std::size_t j = 0; j < scry.after_effects.size(); ++j)
				{
					require_optional_card(
						pack,
						scry.after_effects[j].token_card_id,
						"match_state.pending_scry.after_effects[" + std::to_string(j) +
							"].token_card_id");
				}
			}

			if (state.pending_discard.has_value())
			{
				require_player_index(
					state.pending_discard->player,
					"match_state.pending_discard.player");
				if (state.pending_discard->remaining <= 0)
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.pending_discard.remaining' must be > 0 (got " +
						std::to_string(state.pending_discard->remaining) + ").");
				}
			}

			if (state.pending_sacrifice.has_value())
			{
				require_player_index(
					state.pending_sacrifice->player,
					"match_state.pending_sacrifice.player");
				if (state.pending_sacrifice->remaining <= 0)
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.pending_sacrifice.remaining' must be > 0 (got " +
						std::to_string(state.pending_sacrifice->remaining) + ").");
				}
			}

			if (state.pending_land_fetch.has_value())
			{
				const rules::PendingLandFetch& fetch = *state.pending_land_fetch;
				require_player_index(
					fetch.player,
					"match_state.pending_land_fetch.player");
				if (fetch.after_source_permanent_id < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.pending_land_fetch.after_source_permanent_id' must be >= 0.");
				}
				validate_target(fetch.after_target, "match_state.pending_land_fetch.after_target");
				validate_target(fetch.after_secondary_target, "match_state.pending_land_fetch.after_secondary_target");
				require_optional_card(
					pack,
					fetch.after_target_card_id,
					"match_state.pending_land_fetch.after_target_card_id");
				for (std::size_t j = 0; j < fetch.after_effects.size(); ++j)
				{
					require_optional_card(
						pack,
						fetch.after_effects[j].token_card_id,
						"match_state.pending_land_fetch.after_effects[" + std::to_string(j) +
							"].token_card_id");
				}
				if (fetch.available_colors.empty())
				{
					throw std::runtime_error(
						"Resume snapshot field 'match_state.pending_land_fetch.available_colors' must not be empty.");
				}
				const auto& lib =
					state.players[static_cast<std::size_t>(fetch.player)].library;
				for (const rules::ManaColor color : fetch.available_colors)
				{
					bool has_match = false;
					for (const std::string& cid : lib)
					{
						const rules::CardDef* def = world::find_card(pack, cid);
						if (def != nullptr &&
							def->type == rules::CardType::land &&
							!def->enters_tapped &&
							!rules::card_has_subtype(*def, "Nonbasic") &&
							rules::card_mana_colors(*def).size() == 1 &&
							rules::card_produces_color(*def, color))
						{
							has_match = true;
							break;
						}
					}
					if (!has_match)
					{
						throw std::runtime_error(
							"Resume snapshot field 'match_state.pending_land_fetch.available_colors' lists color '" +
							std::string(1, rules::to_char(color)) +
							"' with no matching basic land in player library.");
					}
				}
			}
		}

		if (snapshot.limited_run.has_value())
		{
			const world::LimitedRunState& run = *snapshot.limited_run;
			validate_card_list(pack, run.player_pool, "limited_run.player_pool");
			for (std::size_t s = 0; s < world::limited_seat_count; ++s)
			{
				const std::string s_idx = std::to_string(s);
				validate_card_list(
					pack,
					run.seat_pools[s],
					"limited_run.seat_pools[" + s_idx + "]");
				validate_card_list(
					pack,
					run.current_packs[s],
					"limited_run.current_packs[" + s_idx + "]");
			}
			for (std::size_t i = 0; i < run.player_deck.size(); ++i)
			{
				require_card(
					pack,
					run.player_deck[i].card_id,
					"limited_run.player_deck[" + std::to_string(i) + "].card_id");
			}
			for (std::size_t r = 0; r < run.rounds.size(); ++r)
			{
				validate_card_list(
					pack,
					run.rounds[r].deck,
					"limited_run.rounds[" + std::to_string(r) + "].deck");
			}
			if (run.wins < 0 || run.losses < 0 ||
				static_cast<std::size_t>(run.wins) > run.rounds.size() ||
				static_cast<std::size_t>(run.losses) > run.rounds.size() ||
				static_cast<std::size_t>(run.wins + run.losses) > run.rounds.size())
			{
				throw std::runtime_error(
					"Resume snapshot field 'limited_run' has invalid wins/losses (" +
					std::to_string(run.wins) + "/" + std::to_string(run.losses) +
					" for " + std::to_string(run.rounds.size()) + " rounds).");
			}
			if (run.stage == world::LimitedStage::deck_building)
			{
				if (run.current_round < 0 ||
					static_cast<std::size_t>(run.current_round) > run.rounds.size())
				{
					throw std::runtime_error(
						"Resume snapshot field 'limited_run.current_round' is " +
						std::to_string(run.current_round) + " (out of range for " +
						std::to_string(run.rounds.size()) + " rounds).");
				}
			}
			if (run.stage == world::LimitedStage::drafting)
			{
				if (run.pack_index < 0 || run.pack_index >= world::draft_pack_count)
				{
					throw std::runtime_error(
						"Resume snapshot field 'limited_run.pack_index' is " +
						std::to_string(run.pack_index) + " (expected [0, " +
						std::to_string(world::draft_pack_count - 1) + "]).");
				}
				if (run.pick_index < 0 || run.pick_index >= world::draft_pack_size)
				{
					throw std::runtime_error(
						"Resume snapshot field 'limited_run.pick_index' is " +
						std::to_string(run.pick_index) + " (expected [0, " +
						std::to_string(world::draft_pack_size - 1) + "]).");
				}
				const std::size_t expected_pack_size = run.current_packs[0].size();
				if (expected_pack_size == 0 ||
					expected_pack_size > static_cast<std::size_t>(world::draft_pack_size))
				{
					throw std::runtime_error(
						"Resume snapshot field 'limited_run.current_packs[0]' must have size in [1, " +
						std::to_string(world::draft_pack_size) + "] while drafting (got " +
						std::to_string(expected_pack_size) + ").");
				}
				for (std::size_t s = 1; s < world::limited_seat_count; ++s)
				{
					if (run.current_packs[s].size() != expected_pack_size)
					{
						throw std::runtime_error(
							"Resume snapshot field 'limited_run.current_packs[" +
							std::to_string(s) + "]' size " +
							std::to_string(run.current_packs[s].size()) +
							" does not match seat 0 size " +
							std::to_string(expected_pack_size) + ".");
					}
				}
			}
			else if (run.stage == world::LimitedStage::gauntlet)
			{
				if (run.rounds.empty() || run.current_round < 0 ||
					static_cast<std::size_t>(run.current_round) >= run.rounds.size())
				{
					throw std::runtime_error(
						"Resume snapshot field 'limited_run.current_round' is " +
						std::to_string(run.current_round) + " (expected [0, " +
						std::to_string(run.rounds.size()) + ")) during gauntlet.");
				}
			}
			else if (run.stage == world::LimitedStage::finished)
			{
				if (run.current_round < 0 ||
					static_cast<std::size_t>(run.current_round) > run.rounds.size())
				{
					throw std::runtime_error(
						"Resume snapshot field 'limited_run.current_round' is " +
						std::to_string(run.current_round) + " (out of range for " +
						std::to_string(run.rounds.size()) + " rounds).");
				}
			}
		}

		if (snapshot.tournament.has_value())
		{
			const world::TournamentBracket& bracket = *snapshot.tournament;
			if (bracket.rounds.empty())
			{
				throw std::runtime_error(
					"Resume snapshot field 'tournament.rounds' must not be empty.");
			}
			if (bracket.current_round < 0)
			{
				throw std::runtime_error(
					"Resume snapshot field 'tournament.current_round' must be >= 0 (got " +
					std::to_string(bracket.current_round) + ").");
			}
			if (!bracket.finished &&
				static_cast<std::size_t>(bracket.current_round) >= bracket.rounds.size())
			{
				throw std::runtime_error(
					"Resume snapshot field 'tournament.current_round' is " +
					std::to_string(bracket.current_round) + " (expected [0, " +
					std::to_string(bracket.rounds.size()) + ")).");
			}
			if (bracket.finished &&
				static_cast<std::size_t>(bracket.current_round) > bracket.rounds.size())
			{
				throw std::runtime_error(
					"Resume snapshot field 'tournament.current_round' is " +
					std::to_string(bracket.current_round) + " (exceeds rounds size " +
					std::to_string(bracket.rounds.size()) + ").");
			}
			for (std::size_t r = 0; r < bracket.rounds.size(); ++r)
			{
				const world::TournamentMatchup& round = bracket.rounds[r];
				const std::string prefix = "tournament.rounds[" + std::to_string(r) + "]";
				if (round.round_index != static_cast<int>(r))
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".round_index' is " +
						std::to_string(round.round_index) + " (expected " +
						std::to_string(r) + ").");
				}
				if (round.reward_currency < 0)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".reward_currency' must be >= 0 (got " +
						std::to_string(round.reward_currency) + ").");
				}
				if (!is_valid_ai_difficulty(round.ai_tier))
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".ai_tier' has invalid value.");
				}
				if (round.deck_id.empty() || world::find_deck(pack, round.deck_id) == nullptr)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".deck_id' references unknown deck_id '" +
						round.deck_id + "' for pack '" + pack.id + "'.");
				}
				if (!round.club_id.empty() && world::find_club(pack, round.club_id) == nullptr)
				{
					throw std::runtime_error(
						"Resume snapshot field '" + prefix + ".club_id' references unknown club_id '" +
						round.club_id + "' for pack '" + pack.id + "'.");
				}
			}
			if (snapshot.duel_context.has_value() &&
				snapshot.duel_context->kind == DuelResumeKind::tournament &&
				!bracket.finished &&
				snapshot.duel_context->round_index != bracket.current_round)
			{
				throw std::runtime_error(
					"Resume snapshot field 'duel_context.round_index' (" +
					std::to_string(snapshot.duel_context->round_index) +
					") does not match tournament.current_round (" +
					std::to_string(bracket.current_round) + ").");
			}
		}
	}

	bool resume_snapshot_exists(std::string_view pack_id)
	{
		const std::string path = resume_snapshot_path(pack_id);
		const std::string bak_path = backup_path_for(path);
		std::error_code ec;
		const bool has_primary =
			std::filesystem::exists(labrador::path_from_utf8(path), ec) && !ec;
		ec.clear();
		const bool has_backup =
			std::filesystem::exists(labrador::path_from_utf8(bak_path), ec) && !ec;
		return has_primary || has_backup;
	}

	std::optional<ResumeSnapshot> load_resume_snapshot(
		const world::PackData& pack,
		std::string* out_error)
	{
		if (out_error != nullptr)
		{
			out_error->clear();
		}

		const std::string path = resume_snapshot_path(pack.id);
		const std::string bak_path = backup_path_for(path);
		std::error_code ec;
		const bool has_primary =
			std::filesystem::exists(labrador::path_from_utf8(path), ec) && !ec;
		ec.clear();
		const bool has_backup =
			std::filesystem::exists(labrador::path_from_utf8(bak_path), ec) && !ec;

		if (!has_primary && !has_backup)
		{
			return std::nullopt;
		}

		std::string primary_error;
		if (has_primary)
		{
			try
			{
				const labrador::JsonDocument doc = read_json_file_bounded(
					path, max_resume_json_bytes, max_resume_json_nesting_depth);
				const labrador::JsonValue root = doc.root();
				if (root.is_object() &&
					root.has("schema_version") &&
					root.integer("schema_version") == 1)
				{
					// Legacy v1 resume snapshot: safely discard (and sibling .bak) without touching campaign save.
					std::error_code rm_ec;
					std::filesystem::remove(labrador::path_from_utf8(path), rm_ec);
					rm_ec.clear();
					std::filesystem::remove(labrador::path_from_utf8(bak_path), rm_ec);
					labrador::sync_user_save_directory();
					if (out_error != nullptr)
					{
						*out_error =
							"Previous mid-duel snapshot (v1) was outdated and safely discarded.";
					}
					return std::nullopt;
				}
				ResumeSnapshot snapshot = parse_resume_root(root);
				validate_resume_snapshot(snapshot, pack);
				return snapshot;
			}
			catch (const std::exception& err)
			{
				primary_error = path + ": " + err.what();
			}
		}

		if (has_backup)
		{
			try
			{
				const labrador::JsonDocument doc = read_json_file_bounded(
					bak_path, max_resume_json_bytes, max_resume_json_nesting_depth);
				ResumeSnapshot snapshot = parse_resume_root(doc.root());
				validate_resume_snapshot(snapshot, pack);
				if (out_error != nullptr)
				{
					*out_error = has_primary
						? ("Primary resume snapshot was unreadable; restored backup. (" +
							primary_error + ")")
						: "Primary resume snapshot missing; restored backup.";
				}
				return snapshot;
			}
			catch (const std::exception& bak_err)
			{
				if (out_error != nullptr)
				{
					*out_error = has_primary
						? (primary_error + " | backup: " + bak_path + ": " + bak_err.what())
						: (bak_path + ": " + bak_err.what());
				}
				return std::nullopt;
			}
		}

		if (out_error != nullptr)
		{
			*out_error = primary_error;
		}
		return std::nullopt;
	}

	void save_resume_snapshot(const ResumeSnapshot& snapshot)
	{
		const std::string path = resume_snapshot_path(snapshot.pack_id);
		const std::string json = serialize_resume_snapshot(snapshot);
		rotate_verified_resume_backup(path, snapshot.pack_id);
		labrador::write_json_file(path.c_str(), json);
		labrador::sync_user_save_directory();
	}

	void clear_resume_snapshot(std::string_view pack_id)
	{
		const std::string path = resume_snapshot_path(pack_id);
		const std::string bak_path = backup_path_for(path);
		std::error_code ec;
		std::filesystem::remove(labrador::path_from_utf8(path), ec);
		if (ec)
		{
			throw std::runtime_error(
				"Failed to delete resume snapshot '" + path + "': " + ec.message());
		}
		std::error_code bak_ec;
		std::filesystem::remove(labrador::path_from_utf8(bak_path), bak_ec);
		if (bak_ec)
		{
			throw std::runtime_error(
				"Failed to delete resume snapshot backup '" + bak_path + "': " + bak_ec.message());
		}
		labrador::sync_user_save_directory();
	}
}
