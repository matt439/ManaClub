#include "game/pack_loader.h"

#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/mana.h"
#include "rules/match.h"
#include "world/puzzle.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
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

		constexpr std::array<std::string_view, 13> k_pack_manifest_allowed = {
			"schema_version",
			"id",
			"display_name",
			"currency_name",
			"min_deck_size",
			"max_copies_per_card",
			"max_creature_slots",
			"max_support_slots",
			"starter_decks",
			"audio",
			"art_sheets",
			"duplicate_refund",
			"singles_pricing",
		};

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

		labrador::JsonDocument read_json_file_bounded(
			const std::string& path,
			std::size_t max_bytes,
			std::size_t max_depth)
		{
			const std::filesystem::path native = labrador::path_from_utf8(path);
			std::error_code status_ec;
			const std::filesystem::file_status status =
				std::filesystem::status(native, status_ec);
			if (!status_ec && status.type() == std::filesystem::file_type::directory)
			{
				throw std::runtime_error("read_json_file - '" + path + "' is a directory");
			}
			if (!status_ec &&
				status.type() != std::filesystem::file_type::not_found &&
				status.type() != std::filesystem::file_type::regular)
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
			return labrador::parse_json(text, path);
		}

		bool is_symlink_entry(const std::filesystem::path& path) noexcept
		{
			std::error_code ec;
			const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
			return !ec && st.type() == std::filesystem::file_type::symlink;
		}

		std::filesystem::path resolve_canonical_like(const std::filesystem::path& path) noexcept
		{
			std::error_code ec;
			std::filesystem::path canon = std::filesystem::canonical(path, ec);
			if (!ec && !canon.empty())
			{
				return canon;
			}
			ec.clear();
			std::filesystem::path weak = std::filesystem::weakly_canonical(path, ec);
			if (!ec && !weak.empty())
			{
				return weak;
			}
			return std::filesystem::absolute(path).lexically_normal();
		}

		bool is_path_contained(
			const std::filesystem::path& root,
			const std::filesystem::path& candidate)
		{
			const std::filesystem::path root_norm = resolve_canonical_like(root);
			const std::filesystem::path cand_norm = resolve_canonical_like(candidate);
			auto r_it = root_norm.begin();
			auto c_it = cand_norm.begin();
			for (; r_it != root_norm.end(); ++r_it)
			{
				if (r_it->empty())
				{
					continue;
				}
				if (c_it == cand_norm.end() || *c_it != *r_it)
				{
					return false;
				}
				++c_it;
			}
			while (c_it != cand_norm.end() && c_it->empty())
			{
				++c_it;
			}
			return c_it != cand_norm.end();
		}

		void require_contained_regular_file(
			const std::filesystem::path& root_dir,
			const std::filesystem::path& file_path,
			const std::string& label)
		{
			if (is_symlink_entry(file_path))
			{
				throw std::runtime_error(label + ": symlinked file is not permitted.");
			}
			if (!is_path_contained(root_dir, file_path))
			{
				throw std::runtime_error(label + ": file path escapes pack directory.");
			}
			std::error_code ec;
			const std::filesystem::file_status st = std::filesystem::symlink_status(file_path, ec);
			if (!ec && st.type() != std::filesystem::file_type::not_found &&
				st.type() != std::filesystem::file_type::regular)
			{
				throw std::runtime_error(label + ": path is not a regular file.");
			}
		}

		void require_valid_slug(
			std::string_view value,
			const std::string& where,
			std::string_view field_name)
		{
			if (!world::is_valid_slug(value))
			{
				throw std::runtime_error(
					where + " field '" + std::string(field_name) + "' value '" +
					std::string(value) + "' must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
					std::to_string(world::max_slug_length) + " chars).");
			}
		}

		void validate_optional_asset_slug(
			std::string_view value,
			const std::string& where,
			std::string_view field_name)
		{
			if (!value.empty())
			{
				require_valid_slug(value, where, field_name);
			}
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
			throw std::invalid_argument("Unknown phase '" + std::string(text) + "'.");
		}

		std::string join_path(const std::string& dir, std::string_view file)
		{
			if (dir.empty() || dir.back() == '/' || dir.back() == '\\')
			{
				return dir + std::string(file);
			}
			return dir + "/" + std::string(file);
		}

		world::PackAudioConfig load_audio_config(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 6> allowed = {
				"club_bgm",
				"duel_bgm",
				"boss_bgm",
				"cup_bgm",
				"puzzle_bgm",
				"victory_bgm",
			};
			node.reject_unknown_keys(allowed);

			world::PackAudioConfig audio;
			audio.club_bgm = node.string_or("club_bgm", "");
			audio.duel_bgm = node.string_or("duel_bgm", "");
			audio.boss_bgm = node.string_or("boss_bgm", "");
			audio.cup_bgm = node.string_or("cup_bgm", "");
			audio.puzzle_bgm = node.string_or("puzzle_bgm", "");
			audio.victory_bgm = node.string_or("victory_bgm", "");
			return audio;
		}

		world::PackArtSheets load_art_sheets(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 4> allowed = {
				"card_art",
				"portraits",
				"badges",
				"overworld",
			};
			node.reject_unknown_keys(allowed);

			world::PackArtSheets sheets;
			sheets.card_art = node.string_or("card_art", "");
			sheets.portraits = node.string_or("portraits", "");
			sheets.badges = node.string_or("badges", "");
			sheets.overworld = node.string_or("overworld", "");
			return sheets;
		}

		world::DuplicateRefundConfig load_duplicate_refund(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 3> allowed = {
				"common",
				"uncommon",
				"rare",
			};
			node.reject_unknown_keys(allowed);

			world::DuplicateRefundConfig refund;
			refund.common = node.integer_or("common", refund.common);
			refund.uncommon = node.integer_or("uncommon", refund.uncommon);
			refund.rare = node.integer_or("rare", refund.rare);
			return refund;
		}

		world::SinglesPricing load_singles_pricing(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 3> allowed = {
				"common",
				"uncommon",
				"rare",
			};
			node.reject_unknown_keys(allowed);

			world::SinglesPricing pricing;
			pricing.common = node.integer_or("common", pricing.common);
			pricing.uncommon = node.integer_or("uncommon", pricing.uncommon);
			pricing.rare = node.integer_or("rare", pricing.rare);
			return pricing;
		}

		world::PaletteInfo load_palette(const std::string& path)
		{
			const labrador::JsonDocument doc = read_json_file_bounded(
				path, max_pack_json_bytes, max_json_nesting_depth);
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 7> allowed = {
				"name",
				"max_colors",
				"bg_hex",
				"panel_hex",
				"border_hex",
				"accent_hex",
				"text_hex",
			};
			root.reject_unknown_keys(allowed);

			world::PaletteInfo palette;
			palette.name = root.string("name");
			palette.max_colors = root.integer("max_colors");
			palette.bg_hex = root.string("bg_hex");
			palette.panel_hex = root.string("panel_hex");
			palette.border_hex = root.string("border_hex");
			palette.accent_hex = root.string("accent_hex");
			palette.text_hex = root.string("text_hex");
			return palette;
		}

		rules::SpellEffect load_effect(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 8> allowed = {
				"kind",
				"amount",
				"power_delta",
				"toughness_delta",
				"target",
				"token_id",
				"mana_color",
				"use_x",
			};
			node.reject_unknown_keys(allowed);

			rules::SpellEffect effect;
			const std::string kind_text = node.string("kind");
			try
			{
				effect.kind = rules::parse_effect_kind(kind_text);
			}
			catch (const std::invalid_argument& err)
			{
				throw std::runtime_error(node.where() + " field 'kind': " + err.what());
			}
			effect.amount = node.integer_or("amount", 0);
			effect.power_delta = node.integer_or("power_delta", 0);
			effect.toughness_delta = node.integer_or("toughness_delta", 0);
			effect.use_x = node.boolean_or("use_x", false);
			if (node.has("target"))
			{
				try
				{
					effect.target = rules::parse_effect_target(node.string("target"));
				}
				catch (const std::invalid_argument& err)
				{
					throw std::runtime_error(node.where() + ": " + err.what());
				}
			}
			if (node.has("token_id"))
			{
				effect.token_card_id = node.identifier("token_id");
			}
			if (node.has("mana_color"))
			{
				try
				{
					effect.mana_color = rules::parse_mana_color(node.string("mana_color"));
				}
				catch (const std::invalid_argument& err)
				{
					throw std::runtime_error(node.where() + ": " + err.what());
				}
			}
			return effect;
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
			if (node.has("effect"))
			{
				opt.effect = load_effect(node.object("effect"));
			}
			if (node.has("effects"))
			{
				const labrador::JsonValue effs = node.array("effects");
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
			try
			{
				cost.kind = rules::parse_additional_cost_kind(node.string("kind"));
			}
			catch (const std::invalid_argument& err)
			{
				throw std::runtime_error(node.where() + " field 'kind': " + err.what());
			}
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
			if (node.has("effect"))
			{
				ch.effect = load_effect(node.object("effect"));
			}
			if (node.has("effects"))
			{
				const labrador::JsonValue effs = node.array("effects");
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
			constexpr std::array<std::string_view, 8> allowed = {
				"label",
				"mana_cost",
				"tap",
				"sacrifice_self",
				"sorcery_speed",
				"once_per_turn",
				"effect",
				"effects",
			};
			node.reject_unknown_keys(allowed);

			rules::ActivatedAbilityDef ab;
			ab.label = node.string("label");
			if (node.has("mana_cost"))
			{
				try
				{
					ab.mana_cost = rules::parse_mana_cost(node.string("mana_cost"));
				}
				catch (const std::invalid_argument& err)
				{
					throw std::runtime_error(node.where() + ": " + err.what());
				}
			}
			ab.tap = node.boolean_or("tap", false);
			ab.sacrifice_self = node.boolean_or("sacrifice_self", false);
			ab.sorcery_speed = node.boolean_or("sorcery_speed", false);
			ab.once_per_turn = node.boolean_or("once_per_turn", false);
			if (node.has("effect"))
			{
				ab.effect = load_effect(node.object("effect"));
			}
			if (node.has("effects"))
			{
				const labrador::JsonValue effs = node.array("effects");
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
			constexpr std::array<std::string_view, 5> allowed = {
				"scope",
				"subtype",
				"power_delta",
				"toughness_delta",
				"keywords",
			};
			node.reject_unknown_keys(allowed);

			rules::StaticBuffDef buff;
			if (node.has("scope"))
			{
				try
				{
					buff.scope = rules::parse_static_buff_scope(node.string("scope"));
				}
				catch (const std::invalid_argument& err)
				{
					throw std::runtime_error(node.where() + ": " + err.what());
				}
			}
			buff.subtype = node.string_or("subtype", "");
			buff.power_delta = node.integer_or("power_delta", 0);
			buff.toughness_delta = node.integer_or("toughness_delta", 0);
			if (node.has("keywords"))
			{
				const labrador::JsonValue kws = node.array("keywords");
				for (std::size_t i = 0; i < kws.size(); ++i)
				{
					try
					{
						buff.keywords.add(rules::parse_keyword(kws.at(i).as_string()));
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(kws.at(i).where() + ": " + err.what());
					}
				}
			}
			return buff;
		}

		rules::TriggerDef load_trigger(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 2> allowed = {
				"event",
				"effect",
			};
			node.reject_unknown_keys(allowed);

			rules::TriggerDef trigger;
			try
			{
				trigger.event = rules::parse_trigger_event(node.string("event"));
			}
			catch (const std::invalid_argument& err)
			{
				throw std::runtime_error(node.where() + " field 'event': " + err.what());
			}
			trigger.effect = load_effect(node.object("effect"));
			return trigger;
		}

		std::vector<rules::CardDef> load_cards(const std::string& path)
		{
			const labrador::JsonDocument doc = read_json_file_bounded(
				path, max_pack_json_bytes, max_json_nesting_depth);
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "cards" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue cards_node = root.array("cards");
			constexpr std::array<std::string_view, 37> card_allowed = {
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
				"power",
				"toughness",
				"ward_cost",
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
				"triggers",
				"rules_text",
				"flavor_text",
				"art",
				"single_price",
				"purchasable_single",
			};

			std::vector<rules::CardDef> cards;
			cards.reserve(cards_node.size());
			for (std::size_t i = 0; i < cards_node.size(); ++i)
			{
				const labrador::JsonValue node = cards_node.at(i);
				node.reject_unknown_keys(card_allowed);

				rules::CardDef card;
				card.id = node.identifier("id");
				card.name = node.string("name");
				try
				{
					card.cost = rules::parse_mana_cost(node.string("cost"));
					card.type = rules::parse_card_type(node.string("type"));
				}
				catch (const std::invalid_argument& err)
				{
					throw std::runtime_error(node.where() + ": " + err.what());
				}

				if (node.has("rarity"))
				{
					try
					{
						card.rarity = rules::parse_card_rarity(node.string("rarity"));
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(node.where() + ": " + err.what());
					}
				}

				if (node.has("subtypes"))
				{
					const labrador::JsonValue subtypes = node.array("subtypes");
					for (std::size_t j = 0; j < subtypes.size(); ++j)
					{
						card.subtypes.push_back(subtypes.at(j).as_string());
					}
				}

				if (node.has("produces"))
				{
					try
					{
						card.produces = rules::parse_mana_color(node.string("produces"));
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(node.where() + ": " + err.what());
					}
				}

				if (node.has("produces_colors"))
				{
					const labrador::JsonValue colors = node.array("produces_colors");
					card.produces_colors.reserve(colors.size());
					for (std::size_t j = 0; j < colors.size(); ++j)
					{
						try
						{
							card.produces_colors.push_back(
								rules::parse_mana_color(colors.at(j).as_string()));
						}
						catch (const std::invalid_argument& err)
						{
							throw std::runtime_error(colors.at(j).where() + ": " + err.what());
						}
					}
				}

				card.enters_tapped = node.boolean_or("enters_tapped", false);

				if (node.has("color"))
				{
					try
					{
						card.color = rules::parse_mana_color(node.string("color"));
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(node.where() + ": " + err.what());
					}
				}

				card.is_token = node.boolean_or("is_token", false);
				card.is_equipment = node.boolean_or("is_equipment", false);
				card.is_aura = node.boolean_or("is_aura", false);
				if (node.has("equip_cost"))
				{
					try
					{
						card.equip_cost = rules::parse_mana_cost(node.string("equip_cost"));
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(node.where() + ": " + err.what());
					}
				}
				card.grants_power = node.integer_or("grants_power", 0);
				card.grants_toughness = node.integer_or("grants_toughness", 0);
				if (node.has("grants_keywords"))
				{
					const labrador::JsonValue granted = node.array("grants_keywords");
					for (std::size_t j = 0; j < granted.size(); ++j)
					{
						try
						{
							card.grants_keywords.add(rules::parse_keyword(granted.at(j).as_string()));
						}
						catch (const std::invalid_argument& err)
						{
							throw std::runtime_error(granted.at(j).where() + ": " + err.what());
						}
					}
				}
				card.power = node.integer_or("power", 0);
				card.toughness = node.integer_or("toughness", 0);
				card.ward_cost = node.integer_or("ward_cost", 0);
				if (card.ward_cost < 0)
				{
					throw std::runtime_error(
						node.where() + ": card '" + card.id +
						"' field 'ward_cost' must be >= 0 (got " +
						std::to_string(card.ward_cost) + ").");
				}

				if (node.has("keywords"))
				{
					const labrador::JsonValue keywords = node.array("keywords");
					for (std::size_t j = 0; j < keywords.size(); ++j)
					{
						try
						{
							card.keywords.add(rules::parse_keyword(keywords.at(j).as_string()));
						}
						catch (const std::invalid_argument& err)
						{
							throw std::runtime_error(keywords.at(j).where() + ": " + err.what());
						}
					}
				}

				if (node.has("effect"))
				{
					card.effect = load_effect(node.object("effect"));
				}

				if (node.has("effects"))
				{
					const labrador::JsonValue effs = node.array("effects");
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
							throw std::runtime_error(
								node.where() + ": card '" + card.id +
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
							throw std::runtime_error(
								node.where() + ": card '" + card.id +
								"' field 'flashback_cost': " + err.what());
						}
					}
				}
				if (node.has("modal_options"))
				{
					const labrador::JsonValue opts = node.array("modal_options");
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
					card.saga_chapters.reserve(chs.size());
					for (std::size_t j = 0; j < chs.size(); ++j)
					{
						card.saga_chapters.push_back(load_saga_chapter(chs.at(j)));
					}
				}

				if (node.has("activated_abilities"))
				{
					const labrador::JsonValue abs = node.array("activated_abilities");
					card.activated_abilities.reserve(abs.size());
					for (std::size_t j = 0; j < abs.size(); ++j)
					{
						card.activated_abilities.push_back(load_activated_ability(abs.at(j)));
					}
				}

				if (node.has("static_buffs"))
				{
					const labrador::JsonValue buffs = node.array("static_buffs");
					card.static_buffs.reserve(buffs.size());
					for (std::size_t j = 0; j < buffs.size(); ++j)
					{
						card.static_buffs.push_back(load_static_buff(buffs.at(j)));
					}
				}

				if (node.has("triggers"))
				{
					const labrador::JsonValue triggers = node.array("triggers");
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
						throw std::runtime_error(
							node.where() + ": card '" + card.id +
							"' field 'single_price' must be >= 0 (got " +
							std::to_string(price) + ").");
					}
					card.single_price = price;
				}
				card.purchasable_single = node.boolean_or("purchasable_single", true);
				cards.push_back(std::move(card));
			}

			return cards;
		}

		std::vector<world::DeckDef> load_decks(const std::string& path)
		{
			const labrador::JsonDocument doc = read_json_file_bounded(
				path, max_pack_json_bytes, max_json_nesting_depth);
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "decks" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue decks_node = root.array("decks");
			constexpr std::array<std::string_view, 3> deck_allowed = {
				"id",
				"name",
				"cards",
			};
			constexpr std::array<std::string_view, 2> entry_allowed = {
				"card_id",
				"count",
			};

			std::vector<world::DeckDef> decks;
			decks.reserve(decks_node.size());
			for (std::size_t i = 0; i < decks_node.size(); ++i)
			{
				const labrador::JsonValue node = decks_node.at(i);
				node.reject_unknown_keys(deck_allowed);

				world::DeckDef deck;
				deck.id = node.identifier("id");
				deck.name = node.string("name");
				const labrador::JsonValue entries = node.array("cards");
				deck.entries.reserve(entries.size());
				for (std::size_t j = 0; j < entries.size(); ++j)
				{
					const labrador::JsonValue entry_node = entries.at(j);
					entry_node.reject_unknown_keys(entry_allowed);
					world::DeckEntry entry;
					entry.card_id = entry_node.identifier("card_id");
					entry.count = entry_node.integer("count");
					deck.entries.push_back(std::move(entry));
				}
				decks.push_back(std::move(deck));
			}
			return decks;
		}

		std::vector<world::BoosterDef> load_boosters(const std::string& path)
		{
			const labrador::JsonDocument doc = read_json_file_bounded(
				path, max_pack_json_bytes, max_json_nesting_depth);
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "boosters" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue boosters_node = root.array("boosters");
			constexpr std::array<std::string_view, 5> booster_allowed = {
				"id",
				"name",
				"price",
				"required_badges",
				"slots",
			};
			constexpr std::array<std::string_view, 5> slot_allowed = {
				"rarity",
				"count",
				"colors",
				"allow_colorless",
				"allow_dual_lands",
			};

			std::vector<world::BoosterDef> boosters;
			boosters.reserve(boosters_node.size());
			for (std::size_t i = 0; i < boosters_node.size(); ++i)
			{
				const labrador::JsonValue node = boosters_node.at(i);
				node.reject_unknown_keys(booster_allowed);

				world::BoosterDef booster;
				booster.id = node.identifier("id");
				booster.name = node.string("name");
				booster.price = node.integer("price");
				booster.required_badges = node.integer_or("required_badges", 0);

				const labrador::JsonValue slots_node = node.array("slots");
				booster.slots.reserve(slots_node.size());
				for (std::size_t j = 0; j < slots_node.size(); ++j)
				{
					const labrador::JsonValue slot_node = slots_node.at(j);
					slot_node.reject_unknown_keys(slot_allowed);

					world::BoosterSlot slot;
					try
					{
						slot.rarity = rules::parse_card_rarity(slot_node.string("rarity"));
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(slot_node.where() + ": " + err.what());
					}
					slot.count = slot_node.integer("count");
					if (slot_node.has("colors"))
					{
						const labrador::JsonValue colors_node = slot_node.array("colors");
						slot.colors.reserve(colors_node.size());
						for (std::size_t k = 0; k < colors_node.size(); ++k)
						{
							try
							{
								slot.colors.push_back(
									rules::parse_mana_color(colors_node.at(k).as_string()));
							}
							catch (const std::invalid_argument& err)
							{
								throw std::runtime_error(
									colors_node.at(k).where() + ": " + err.what());
							}
						}
					}
					slot.allow_colorless = slot_node.boolean_or("allow_colorless", false);
					slot.allow_dual_lands = slot_node.boolean_or("allow_dual_lands", false);
					booster.slots.push_back(std::move(slot));
				}
				boosters.push_back(std::move(booster));
			}
			return boosters;
		}

		std::vector<world::ClubDef> load_clubs(const std::string& path)
		{
			const labrador::JsonDocument doc = read_json_file_bounded(
				path, max_pack_json_bytes, max_json_nesting_depth);
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "clubs" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue clubs_node = root.array("clubs");
			constexpr std::array<std::string_view, 8> club_allowed = {
				"id",
				"name",
				"badge_name",
				"required_badges",
				"is_champion",
				"badge_art",
				"modifier",
				"npcs",
			};
			constexpr std::array<std::string_view, 14> npc_allowed = {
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
			};

			std::vector<world::ClubDef> clubs;
			clubs.reserve(clubs_node.size());
			for (std::size_t i = 0; i < clubs_node.size(); ++i)
			{
				const labrador::JsonValue node = clubs_node.at(i);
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
					try
					{
						club.modifier = rules::parse_duel_modifier(node.string("modifier"));
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(
							node.where() + ": club '" + club.id +
							"' field 'modifier': " + err.what());
					}
				}

				const labrador::JsonValue npcs_node = node.array("npcs");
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
						try
						{
							npc.role = world::parse_npc_role(npc_node.string("role"));
						}
						catch (const std::invalid_argument& err)
						{
							throw std::runtime_error(npc_node.where() + ": " + err.what());
						}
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
						try
						{
							npc.ai_tier = rules::parse_ai_difficulty(npc_node.string("ai_tier"));
						}
						catch (const std::invalid_argument& err)
						{
							throw std::runtime_error(npc_node.where() + ": " + err.what());
						}
					}
					npc.rematch_greeting = npc_node.string_or("rematch_greeting", "");
					club.npcs.push_back(std::move(npc));
				}
				clubs.push_back(std::move(club));
			}
			return clubs;
		}

		std::vector<std::string> load_card_id_array_or_empty(
			const labrador::JsonValue& node,
			const char* key_name)
		{
			std::vector<std::string> result;
			if (!node.has(key_name))
			{
				return result;
			}
			const labrador::JsonValue arr = node.array(key_name);
			result.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				result.push_back(arr.at(i).as_identifier());
			}
			return result;
		}

		world::PuzzlePermanentSetup load_puzzle_permanent(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 7> perm_allowed = {
				"card_id",
				"tapped",
				"summoning_sick",
				"plus_one_counters",
				"damage",
				"attached_to_index",
				"is_token",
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
			return perm;
		}

		world::PuzzleSideSetup load_puzzle_side(const labrador::JsonValue& node)
		{
			constexpr std::array<std::string_view, 5> side_allowed = {
				"life",
				"hand",
				"battlefield",
				"graveyard",
				"library",
			};
			node.reject_unknown_keys(side_allowed);

			world::PuzzleSideSetup side;
			side.life = node.integer_or("life", 20);
			side.hand = load_card_id_array_or_empty(node, "hand");
			side.graveyard = load_card_id_array_or_empty(node, "graveyard");
			side.library = load_card_id_array_or_empty(node, "library");
			if (node.has("battlefield"))
			{
				const labrador::JsonValue bf = node.array("battlefield");
				side.battlefield.reserve(bf.size());
				for (std::size_t i = 0; i < bf.size(); ++i)
				{
					side.battlefield.push_back(load_puzzle_permanent(bf.at(i)));
				}
			}
			return side;
		}

		std::vector<world::PuzzleDef> load_puzzles(const std::string& path)
		{
			const labrador::JsonDocument doc = read_json_file_bounded(
				path, max_pack_json_bytes, max_json_nesting_depth);
			const labrador::JsonValue root = doc.root();
			constexpr std::array<std::string_view, 1> root_allowed = { "puzzles" };
			root.reject_unknown_keys(root_allowed);

			const labrador::JsonValue puzzles_node = root.array("puzzles");
			constexpr std::array<std::string_view, 11> puzzle_allowed = {
				"id",
				"title",
				"difficulty",
				"description",
				"hint",
				"reward_currency",
				"turn_limit",
				"starting_phase",
				"opponent_ai_tier",
				"player",
				"opponent",
			};

			std::vector<world::PuzzleDef> puzzles;
			puzzles.reserve(puzzles_node.size());
			for (std::size_t i = 0; i < puzzles_node.size(); ++i)
			{
				const labrador::JsonValue node = puzzles_node.at(i);
				node.reject_unknown_keys(puzzle_allowed);

				world::PuzzleDef puzzle;
				puzzle.id = node.identifier("id");
				puzzle.title = node.string("title");
				try
				{
					puzzle.difficulty = world::parse_puzzle_difficulty(node.string("difficulty"));
				}
				catch (const std::invalid_argument& err)
				{
					throw std::runtime_error(
						node.where() + ": puzzle '" + puzzle.id + "' field 'difficulty': " +
						err.what());
				}
				puzzle.description = node.string_or("description", "");
				puzzle.hint = node.string_or("hint", "");
				puzzle.reward_currency = node.integer_or("reward_currency", 25);
				puzzle.turn_limit = node.integer_or("turn_limit", 1);
				if (node.has("starting_phase"))
				{
					try
					{
						puzzle.starting_phase = parse_phase(node.string("starting_phase"));
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(
							node.where() + ": puzzle '" + puzzle.id +
							"' field 'starting_phase': " + err.what());
					}
				}
				if (node.has("opponent_ai_tier"))
				{
					try
					{
						puzzle.opponent_ai_tier =
							rules::parse_ai_difficulty(node.string("opponent_ai_tier"));
					}
					catch (const std::invalid_argument& err)
					{
						throw std::runtime_error(
							node.where() + ": puzzle '" + puzzle.id +
							"' field 'opponent_ai_tier': " + err.what());
					}
				}
				puzzle.player = load_puzzle_side(node.object("player"));
				puzzle.opponent = load_puzzle_side(node.object("opponent"));
				puzzles.push_back(std::move(puzzle));
			}
			return puzzles;
		}
	}

	std::string read_active_pack_id(const std::string& content_root)
	{
		const std::string path = join_path(content_root, "active_pack.json");
		const labrador::JsonDocument doc = read_json_file_bounded(
			path, max_pack_json_bytes, max_json_nesting_depth);
		const labrador::JsonValue root = doc.root();
		constexpr std::array<std::string_view, 1> allowed = { "active_pack" };
		root.reject_unknown_keys(allowed);

		const std::string active_pack = root.identifier("active_pack");
		require_valid_slug(active_pack, root.where(), "active_pack");
		return active_pack;
	}

	std::vector<StagedPackInfo> discover_staged_packs(const std::string& content_root)
	{
		std::vector<StagedPackInfo> packs;
		const std::filesystem::path packs_dir = std::filesystem::path(content_root) / "packs";
		std::error_code dir_ec;
		if (!std::filesystem::exists(packs_dir, dir_ec) || dir_ec ||
			!std::filesystem::is_directory(packs_dir, dir_ec) || dir_ec)
		{
			return packs;
		}

		std::set<std::string> seen_ids;
		for (const std::filesystem::directory_entry& entry :
			std::filesystem::directory_iterator(packs_dir))
		{
			std::error_code entry_ec;
			if (!entry.is_directory(entry_ec) || entry_ec)
			{
				continue;
			}
			const std::string folder_name = entry.path().filename().string();
			if (!folder_name.empty() && folder_name[0] == '.')
			{
				continue;
			}
			const std::filesystem::path manifest_path = entry.path() / "pack.json";
			std::error_code manifest_ec;
			if (!std::filesystem::exists(manifest_path, manifest_ec) || manifest_ec)
			{
				continue;
			}

			const std::string manifest_str = manifest_path.string();
			std::string parsed_display;
			try
			{
				if (is_symlink_entry(entry.path()))
				{
					throw std::runtime_error(
						manifest_str + ": symlinked pack directory is not permitted.");
				}
				if (!is_path_contained(packs_dir, entry.path()))
				{
					throw std::runtime_error(
						manifest_str + ": pack directory escapes packs root.");
				}
				if (is_symlink_entry(manifest_path))
				{
					throw std::runtime_error(
						manifest_str + ": symlinked pack manifest is not permitted.");
				}
				if (!is_path_contained(entry.path(), manifest_path))
				{
					throw std::runtime_error(
						manifest_str + ": pack manifest escapes pack directory.");
				}
				require_valid_slug(folder_name, manifest_str, "directory");

				const labrador::JsonDocument doc = read_json_file_bounded(
					manifest_str, max_pack_json_bytes, max_json_nesting_depth);
				const labrador::JsonValue root = doc.root();
				root.reject_unknown_keys(k_pack_manifest_allowed);

				StagedPackInfo info;
				info.id = root.identifier("id");
				info.display_name = root.string("display_name");
				parsed_display = info.display_name;
				info.dir = entry.path().string();

				require_valid_slug(info.id, root.where(), "id");
				if (info.id != folder_name)
				{
					throw std::runtime_error(
						root.where() + " field 'id' value '" + info.id +
						"' does not match folder name '" + folder_name + "'.");
				}
				if (root.has("audio"))
				{
					const world::PackAudioConfig audio = load_audio_config(root.object("audio"));
					validate_optional_asset_slug(audio.club_bgm, root.where(), "audio.club_bgm");
					validate_optional_asset_slug(audio.duel_bgm, root.where(), "audio.duel_bgm");
					validate_optional_asset_slug(audio.boss_bgm, root.where(), "audio.boss_bgm");
					validate_optional_asset_slug(audio.cup_bgm, root.where(), "audio.cup_bgm");
					validate_optional_asset_slug(audio.puzzle_bgm, root.where(), "audio.puzzle_bgm");
					validate_optional_asset_slug(audio.victory_bgm, root.where(), "audio.victory_bgm");
				}
				if (root.has("art_sheets"))
				{
					const world::PackArtSheets sheets = load_art_sheets(root.object("art_sheets"));
					validate_optional_asset_slug(sheets.card_art, root.where(), "art_sheets.card_art");
					validate_optional_asset_slug(sheets.portraits, root.where(), "art_sheets.portraits");
					validate_optional_asset_slug(sheets.badges, root.where(), "art_sheets.badges");
					validate_optional_asset_slug(sheets.overworld, root.where(), "art_sheets.overworld");
				}
				if (!seen_ids.insert(info.id).second)
				{
					info.valid = false;
					info.error_summary =
						manifest_str + ": duplicate staged pack id '" + info.id + "'.";
				}
				packs.push_back(std::move(info));
			}
			catch (const std::exception& err)
			{
				StagedPackInfo quarantined;
				quarantined.id = folder_name;
				quarantined.display_name = !parsed_display.empty() ? parsed_display : folder_name;
				quarantined.dir = entry.path().string();
				quarantined.valid = false;
				quarantined.error_summary = err.what();
				packs.push_back(std::move(quarantined));
			}
		}

		std::sort(packs.begin(), packs.end(),
			[](const StagedPackInfo& a, const StagedPackInfo& b)
			{
				if (a.id != b.id)
				{
					return a.id < b.id;
				}
				if (a.valid != b.valid)
				{
					return a.valid;
				}
				return a.dir < b.dir;
			});
		return packs;
	}

	world::PackData load_pack_from_directory_unvalidated(const std::string& pack_dir)
	{
		const std::filesystem::path pack_root = labrador::path_from_utf8(pack_dir);
		if (is_symlink_entry(pack_root))
		{
			throw std::runtime_error(
				pack_dir + ": symlinked pack directory is not permitted.");
		}
		auto checked_subfile = [&](std::string_view leaf) -> std::string
		{
			const std::filesystem::path sub = pack_root / leaf;
			const std::string sub_str = labrador::path_to_utf8(sub);
			require_contained_regular_file(pack_root, sub, sub_str);
			return sub_str;
		};

		const std::string pack_path = checked_subfile("pack.json");
		const labrador::JsonDocument doc = read_json_file_bounded(
			pack_path, max_pack_json_bytes, max_json_nesting_depth);
		const labrador::JsonValue root = doc.root();
		root.reject_unknown_keys(k_pack_manifest_allowed);

		world::PackData pack;
		pack.schema_version = root.integer("schema_version");
		pack.id = root.identifier("id");
		require_valid_slug(pack.id, root.where(), "id");
		pack.display_name = root.string("display_name");
		pack.currency_name = root.string("currency_name");
		pack.min_deck_size = root.integer("min_deck_size");
		pack.max_copies_per_card = root.integer("max_copies_per_card");
		pack.max_creature_slots = root.integer_or("max_creature_slots", pack.max_creature_slots);
		pack.max_support_slots = root.integer_or("max_support_slots", pack.max_support_slots);

		const labrador::JsonValue starters = root.array("starter_decks");
		pack.starter_deck_ids.reserve(starters.size());
		for (std::size_t i = 0; i < starters.size(); ++i)
		{
			pack.starter_deck_ids.push_back(starters.at(i).as_identifier());
		}

		if (root.has("audio"))
		{
			pack.audio = load_audio_config(root.object("audio"));
		}
		if (root.has("art_sheets"))
		{
			pack.art_sheets = load_art_sheets(root.object("art_sheets"));
		}
		if (root.has("duplicate_refund"))
		{
			pack.duplicate_refund = load_duplicate_refund(root.object("duplicate_refund"));
		}
		if (root.has("singles_pricing"))
		{
			pack.singles_pricing = load_singles_pricing(root.object("singles_pricing"));
		}

		pack.palette = load_palette(checked_subfile("palette.json"));
		pack.cards = load_cards(checked_subfile("cards.json"));
		pack.decks = load_decks(checked_subfile("decks.json"));
		pack.clubs = load_clubs(checked_subfile("clubs.json"));

		const std::string boosters_path = checked_subfile("boosters.json");
		if (std::filesystem::exists(labrador::path_from_utf8(boosters_path)))
		{
			pack.boosters = load_boosters(boosters_path);
		}
		else
		{
			world::synthesize_default_boosters(pack);
		}

		const std::string puzzles_path = checked_subfile("puzzles.json");
		if (std::filesystem::exists(labrador::path_from_utf8(puzzles_path)))
		{
			pack.puzzles = load_puzzles(puzzles_path);
		}

		return pack;
	}

	world::PackData load_pack_from_directory(const std::string& pack_dir)
	{
		world::PackData pack = load_pack_from_directory_unvalidated(pack_dir);
		const std::vector<world::PackDiagnostic> diags = world::lint_pack(pack);
		std::string combined_errors;
		std::size_t error_count = 0;
		for (const world::PackDiagnostic& diag : diags)
		{
			if (diag.severity != world::PackDiagnosticSeverity::error)
			{
				continue;
			}
			if (error_count == 0)
			{
				combined_errors = diag.message;
			}
			else
			{
				combined_errors += "\n- " + diag.message;
			}
			++error_count;
		}
		if (error_count > 0)
		{
			if (error_count > 1)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has " + std::to_string(error_count) +
					" validation errors:\n- " + combined_errors);
			}
			throw std::runtime_error(combined_errors);
		}
		return pack;
	}
}
