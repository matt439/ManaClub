#include "game/save_io.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t k_read_chunk_size = 64u * 1024u;
		constexpr std::size_t k_max_collection_entries = 10000u;
		constexpr std::size_t k_max_custom_decks = 64u;
		constexpr std::size_t k_max_deck_entries = 1024u;
		constexpr std::size_t k_max_string_array_items = 4096u;
		constexpr std::size_t k_max_active_bounties = 32u;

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
			std::vector<std::string> result;
			const labrador::JsonValue arr = node.array(key_name);
			require_element_limit(arr, arr.size(), k_max_string_array_items, key_name);
			result.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				result.push_back(arr.at(i).as_string());
			}
			return result;
		}

		std::map<std::string, int> read_collection(const labrador::JsonValue& node)
		{
			std::map<std::string, int> collection;
			const std::vector<std::string> keys = node.keys();
			require_element_limit(node, keys.size(), k_max_collection_entries, "collection");
			for (const std::string& key : keys)
			{
				if (key.empty() || key.find('\0') != std::string::npos)
				{
					throw std::runtime_error(
						node.where() + ": collection card id must be non-empty without NUL bytes.");
				}
				collection[key] = node.integer(key.c_str());
			}
			return collection;
		}

		std::vector<world::CustomDeck> read_custom_decks(const labrador::JsonValue& arr)
		{
			constexpr std::array<std::string_view, 2> deck_allowed = {
				"name",
				"cards",
			};
			constexpr std::array<std::string_view, 2> entry_allowed = {
				"card_id",
				"count",
			};

			require_element_limit(arr, arr.size(), k_max_custom_decks, "custom_decks");
			std::vector<world::CustomDeck> decks;
			decks.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue deck_node = arr.at(i);
				deck_node.reject_unknown_keys(deck_allowed);

				world::CustomDeck deck;
				deck.name = deck_node.string("name");
				const labrador::JsonValue entries_node = deck_node.array("cards");
				require_element_limit(
					entries_node, entries_node.size(), k_max_deck_entries, "custom_decks.cards");
				deck.entries.reserve(entries_node.size());
				for (std::size_t j = 0; j < entries_node.size(); ++j)
				{
					const labrador::JsonValue entry_node = entries_node.at(j);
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

		std::vector<world::ActiveBounty> read_active_bounties(const labrador::JsonValue& arr)
		{
			constexpr std::array<std::string_view, 7> allowed = {
				"id",
				"kind",
				"label",
				"target_value",
				"progress",
				"reward_currency",
				"completed",
			};

			require_element_limit(arr, arr.size(), k_max_active_bounties, "active_bounties");

			std::vector<world::ActiveBounty> bounties;
			bounties.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue node = arr.at(i);
				node.reject_unknown_keys(allowed);

				world::ActiveBounty bounty;
				bounty.id = node.string("id");
				try
				{
					bounty.kind = world::parse_bounty_kind(node.string("kind"));
				}
				catch (const std::invalid_argument& err)
				{
					throw std::runtime_error(
						node.where() + " bounty '" + bounty.id + "' field 'kind': " + err.what());
				}
				bounty.label = node.string_or("label", "");
				bounty.target_value = node.integer("target_value");
				bounty.progress = node.integer("progress");
				bounty.reward_currency = node.integer("reward_currency");
				bounty.completed = node.boolean("completed");
				bounties.push_back(std::move(bounty));
			}
			return bounties;
		}

		world::CampaignSave parse_save_root(const labrador::JsonValue& root)
		{
			world::CampaignSave save;
			save.schema_version = root.integer("schema_version");

			if (save.schema_version == 1)
			{
				constexpr std::array<std::string_view, 9> allowed_v1 = {
					"schema_version",
					"pack_id",
					"selected_deck_id",
					"currency",
					"wins",
					"losses",
					"draws",
					"defeated_npc_ids",
					"earned_badge_club_ids",
				};
				root.reject_unknown_keys(allowed_v1);
			}
			else if (save.schema_version == 2)
			{
				constexpr std::array<std::string_view, 17> allowed_v2 = {
					"schema_version",
					"pack_id",
					"selected_deck_id",
					"currency",
					"wins",
					"losses",
					"draws",
					"defeated_npc_ids",
					"earned_badge_club_ids",
					"collection",
					"custom_decks",
					"active_deck_slot",
					"pending_bonus_boosters",
					"champion_defeated",
					"sfx_volume",
					"music_volume",
					"muted",
				};
				root.reject_unknown_keys(allowed_v2);
			}
			else if (save.schema_version == 3)
			{
				constexpr std::array<std::string_view, 27> allowed_v3 = {
					"schema_version",
					"pack_id",
					"selected_deck_id",
					"currency",
					"wins",
					"losses",
					"draws",
					"defeated_npc_ids",
					"earned_badge_club_ids",
					"collection",
					"custom_decks",
					"active_deck_slot",
					"pending_bonus_boosters",
					"champion_defeated",
					"sfx_volume",
					"music_volume",
					"muted",
					"display_filter",
					"reduce_motion",
					"tournaments_won",
					"best_tournament_round",
					"current_win_streak",
					"best_win_streak",
					"total_damage_dealt",
					"total_spells_cast",
					"total_creatures_summoned",
					"rematch_defeated_npc_ids",
				};
				root.reject_unknown_keys(allowed_v3);
			}
			else if (save.schema_version == 4)
			{
				constexpr std::array<std::string_view, 32> allowed_v4 = {
					"schema_version",
					"pack_id",
					"selected_deck_id",
					"currency",
					"wins",
					"losses",
					"draws",
					"defeated_npc_ids",
					"earned_badge_club_ids",
					"collection",
					"custom_decks",
					"active_deck_slot",
					"pending_bonus_boosters",
					"champion_defeated",
					"sfx_volume",
					"music_volume",
					"muted",
					"display_filter",
					"reduce_motion",
					"tournaments_won",
					"best_tournament_round",
					"current_win_streak",
					"best_win_streak",
					"total_damage_dealt",
					"total_spells_cast",
					"total_creatures_summoned",
					"rematch_defeated_npc_ids",
					"ai_speed",
					"solved_puzzle_ids",
					"limited_runs_completed",
					"limited_trophies",
					"best_limited_wins",
				};
				root.reject_unknown_keys(allowed_v4);
			}
			else if (save.schema_version == 5)
			{
				constexpr std::array<std::string_view, 39> allowed_v5 = {
					"schema_version",
					"pack_id",
					"selected_deck_id",
					"currency",
					"wins",
					"losses",
					"draws",
					"defeated_npc_ids",
					"earned_badge_club_ids",
					"collection",
					"custom_decks",
					"active_deck_slot",
					"pending_bonus_boosters",
					"champion_defeated",
					"sfx_volume",
					"music_volume",
					"muted",
					"display_filter",
					"reduce_motion",
					"tournaments_won",
					"best_tournament_round",
					"current_win_streak",
					"best_win_streak",
					"total_damage_dealt",
					"total_spells_cast",
					"total_creatures_summoned",
					"rematch_defeated_npc_ids",
					"ai_speed",
					"solved_puzzle_ids",
					"limited_runs_completed",
					"limited_trophies",
					"best_limited_wins",
					"unlocked_achievement_ids",
					"active_bounties",
					"bounty_rotation_seed",
					"bounty_reroll_available",
					"bounties_completed",
					"skirmishes_played",
					"modifier_cups_won",
				};
				root.reject_unknown_keys(allowed_v5);
			}
			else if (save.schema_version == 6)
			{
				constexpr std::array<std::string_view, 41> allowed_v6 = {
					"schema_version",
					"pack_id",
					"selected_deck_id",
					"currency",
					"wins",
					"losses",
					"draws",
					"defeated_npc_ids",
					"earned_badge_club_ids",
					"collection",
					"custom_decks",
					"active_deck_slot",
					"pending_bonus_boosters",
					"champion_defeated",
					"sfx_volume",
					"music_volume",
					"muted",
					"display_filter",
					"reduce_motion",
					"tournaments_won",
					"best_tournament_round",
					"current_win_streak",
					"best_win_streak",
					"total_damage_dealt",
					"total_spells_cast",
					"total_creatures_summoned",
					"rematch_defeated_npc_ids",
					"ai_speed",
					"solved_puzzle_ids",
					"limited_runs_completed",
					"limited_trophies",
					"best_limited_wins",
					"unlocked_achievement_ids",
					"active_bounties",
					"bounty_rotation_seed",
					"bounty_reroll_available",
					"bounties_completed",
					"skirmishes_played",
					"modifier_cups_won",
					"colorblind_mode",
					"rumble_enabled",
				};
				root.reject_unknown_keys(allowed_v6);
			}
			else if (save.schema_version == world::current_save_schema_version)
			{
				constexpr std::array<std::string_view, 44> allowed_v7 = {
					"schema_version",
					"pack_id",
					"selected_deck_id",
					"currency",
					"wins",
					"losses",
					"draws",
					"defeated_npc_ids",
					"earned_badge_club_ids",
					"collection",
					"custom_decks",
					"active_deck_slot",
					"pending_bonus_boosters",
					"champion_defeated",
					"sfx_volume",
					"music_volume",
					"muted",
					"display_filter",
					"reduce_motion",
					"tournaments_won",
					"best_tournament_round",
					"current_win_streak",
					"best_win_streak",
					"total_damage_dealt",
					"total_spells_cast",
					"total_creatures_summoned",
					"rematch_defeated_npc_ids",
					"ai_speed",
					"solved_puzzle_ids",
					"limited_runs_completed",
					"limited_trophies",
					"best_limited_wins",
					"unlocked_achievement_ids",
					"active_bounties",
					"bounty_rotation_seed",
					"bounty_reroll_available",
					"bounties_completed",
					"skirmishes_played",
					"modifier_cups_won",
					"colorblind_mode",
					"rumble_enabled",
					"bounty_streak",
					"pity_uncommon",
					"pity_rare",
				};
				root.reject_unknown_keys(allowed_v7);
			}
			else
			{
				throw std::runtime_error(
					root.where() + ": unsupported save schema_version " +
					std::to_string(save.schema_version) +
					" (expected 1, 2, 3, 4, 5, 6, or 7).");
			}

			save.pack_id = root.string("pack_id");
			save.selected_deck_id = root.string("selected_deck_id");
			save.currency = root.integer("currency");
			save.wins = root.integer("wins");
			save.losses = root.integer("losses");
			save.draws = root.integer("draws");
			save.defeated_npc_ids = read_string_array(root, "defeated_npc_ids");
			save.earned_badge_club_ids = read_string_array(root, "earned_badge_club_ids");

			if (save.schema_version >= 2)
			{
				save.collection = read_collection(root.object("collection"));
				save.custom_decks = read_custom_decks(root.array("custom_decks"));
				save.active_deck_slot = root.integer("active_deck_slot");
				save.pending_bonus_boosters = read_string_array(root, "pending_bonus_boosters");
				save.champion_defeated = root.boolean("champion_defeated");
				save.sfx_volume = root.number("sfx_volume");
				save.music_volume = root.number("music_volume");
				save.muted = root.boolean("muted");
			}
			if (save.schema_version >= 3)
			{
				try
				{
					save.display_filter = world::parse_display_filter(root.string("display_filter"));
				}
				catch (const std::invalid_argument& err)
				{
					throw std::runtime_error(root.where() + " field 'display_filter': " + err.what());
				}
				save.reduce_motion = root.boolean("reduce_motion");
				save.tournaments_won = root.integer("tournaments_won");
				save.best_tournament_round = root.integer("best_tournament_round");
				save.current_win_streak = root.integer("current_win_streak");
				save.best_win_streak = root.integer("best_win_streak");
				save.total_damage_dealt = root.integer("total_damage_dealt");
				save.total_spells_cast = root.integer("total_spells_cast");
				save.total_creatures_summoned = root.integer("total_creatures_summoned");
				save.rematch_defeated_npc_ids = read_string_array(root, "rematch_defeated_npc_ids");
			}
			if (save.schema_version >= 4)
			{
				try
				{
					save.ai_speed = world::parse_ai_speed(root.string("ai_speed"));
				}
				catch (const std::invalid_argument& err)
				{
					throw std::runtime_error(root.where() + " field 'ai_speed': " + err.what());
				}
				save.solved_puzzle_ids = read_string_array(root, "solved_puzzle_ids");
				save.limited_runs_completed = root.integer("limited_runs_completed");
				save.limited_trophies = root.integer("limited_trophies");
				save.best_limited_wins = root.integer("best_limited_wins");
			}
			if (save.schema_version >= 5)
			{
				save.unlocked_achievement_ids = read_string_array(root, "unlocked_achievement_ids");
				save.active_bounties = read_active_bounties(root.array("active_bounties"));
				save.bounty_rotation_seed = root.uinteger64("bounty_rotation_seed");
				save.bounty_reroll_available = root.boolean("bounty_reroll_available");
				save.bounties_completed = root.integer("bounties_completed");
				save.skirmishes_played = root.integer("skirmishes_played");
				save.modifier_cups_won = root.integer("modifier_cups_won");
			}
			if (save.schema_version >= 6)
			{
				save.colorblind_mode = root.boolean("colorblind_mode");
				save.rumble_enabled = root.boolean("rumble_enabled");
			}
			if (save.schema_version >= 7)
			{
				save.bounty_streak = root.integer("bounty_streak");
				save.pity_uncommon = root.integer("pity_uncommon");
				save.pity_rare = root.integer("pity_rare");
			}

			return save;
		}

		world::CampaignSave load_and_verify_save_file(
			const std::string& candidate_path,
			const world::PackData& pack)
		{
			const labrador::JsonDocument doc = read_json_file_bounded(
				candidate_path, max_save_json_bytes, max_save_json_nesting_depth);
			world::CampaignSave save = parse_save_root(doc.root());
			if (save.pack_id != pack.id)
			{
				throw std::runtime_error(
					candidate_path + ": field 'pack_id' is '" + save.pack_id +
					"', expected '" + pack.id + "'.");
			}
			world::sanitize_save(save, pack);
			return save;
		}

		void rotate_verified_save_backup(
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
					path, max_save_json_bytes, max_save_json_nesting_depth, &existing_text);
				const world::CampaignSave existing_save = parse_save_root(existing_doc.root());
				if (existing_save.pack_id != expected_pack_id)
				{
					return;
				}
				const std::string bak_path = backup_path_for(path);
				labrador::write_json_file(bak_path.c_str(), existing_text);
			}
			catch (const std::exception&)
			{
				// Never overwrite a valid .bak with an unreadable or corrupt primary.
			}
		}
	}

	std::string serialize_campaign_save(const world::CampaignSave& save)
	{
		labrador::JsonWriter writer(true);
		writer.begin_object();
		writer.key("schema_version");
		writer.integer(static_cast<std::int64_t>(world::current_save_schema_version));
		writer.key("pack_id");
		writer.string(save.pack_id);
		writer.key("selected_deck_id");
		writer.string(save.selected_deck_id);
		writer.key("currency");
		writer.integer(static_cast<std::int64_t>(save.currency));
		writer.key("wins");
		writer.integer(static_cast<std::int64_t>(save.wins));
		writer.key("losses");
		writer.integer(static_cast<std::int64_t>(save.losses));
		writer.key("draws");
		writer.integer(static_cast<std::int64_t>(save.draws));
		write_string_array(writer, "defeated_npc_ids", save.defeated_npc_ids);
		write_string_array(writer, "earned_badge_club_ids", save.earned_badge_club_ids);

		writer.key("collection");
		writer.begin_object();
		for (const auto& [card_id, count] : save.collection)
		{
			writer.key(card_id);
			writer.integer(static_cast<std::int64_t>(count));
		}
		writer.end_object();

		writer.key("custom_decks");
		writer.begin_array();
		for (const world::CustomDeck& deck : save.custom_decks)
		{
			writer.begin_object();
			writer.key("name");
			writer.string(deck.name);
			writer.key("cards");
			writer.begin_array();
			for (const world::DeckEntry& entry : deck.entries)
			{
				writer.begin_object();
				writer.key("card_id");
				writer.string(entry.card_id);
				writer.key("count");
				writer.integer(static_cast<std::int64_t>(entry.count));
				writer.end_object();
			}
			writer.end_array();
			writer.end_object();
		}
		writer.end_array();

		writer.key("active_deck_slot");
		writer.integer(static_cast<std::int64_t>(save.active_deck_slot));
		write_string_array(writer, "pending_bonus_boosters", save.pending_bonus_boosters);
		writer.key("champion_defeated");
		writer.boolean(save.champion_defeated);
		writer.key("sfx_volume");
		writer.number(static_cast<double>(save.sfx_volume));
		writer.key("music_volume");
		writer.number(static_cast<double>(save.music_volume));
		writer.key("muted");
		writer.boolean(save.muted);
		writer.key("display_filter");
		writer.string(world::to_string(save.display_filter));
		writer.key("reduce_motion");
		writer.boolean(save.reduce_motion);
		writer.key("tournaments_won");
		writer.integer(static_cast<std::int64_t>(save.tournaments_won));
		writer.key("best_tournament_round");
		writer.integer(static_cast<std::int64_t>(save.best_tournament_round));
		writer.key("current_win_streak");
		writer.integer(static_cast<std::int64_t>(save.current_win_streak));
		writer.key("best_win_streak");
		writer.integer(static_cast<std::int64_t>(save.best_win_streak));
		writer.key("total_damage_dealt");
		writer.integer(static_cast<std::int64_t>(save.total_damage_dealt));
		writer.key("total_spells_cast");
		writer.integer(static_cast<std::int64_t>(save.total_spells_cast));
		writer.key("total_creatures_summoned");
		writer.integer(static_cast<std::int64_t>(save.total_creatures_summoned));
		write_string_array(writer, "rematch_defeated_npc_ids", save.rematch_defeated_npc_ids);
		writer.key("ai_speed");
		writer.string(world::to_string(save.ai_speed));
		write_string_array(writer, "solved_puzzle_ids", save.solved_puzzle_ids);
		writer.key("limited_runs_completed");
		writer.integer(static_cast<std::int64_t>(save.limited_runs_completed));
		writer.key("limited_trophies");
		writer.integer(static_cast<std::int64_t>(save.limited_trophies));
		writer.key("best_limited_wins");
		writer.integer(static_cast<std::int64_t>(save.best_limited_wins));
		write_string_array(writer, "unlocked_achievement_ids", save.unlocked_achievement_ids);
		writer.key("active_bounties");
		writer.begin_array();
		for (const world::ActiveBounty& bounty : save.active_bounties)
		{
			writer.begin_object();
			writer.key("id");
			writer.string(bounty.id);
			writer.key("kind");
			writer.string(world::to_string(bounty.kind));
			writer.key("label");
			writer.string(bounty.label);
			writer.key("target_value");
			writer.integer(static_cast<std::int64_t>(bounty.target_value));
			writer.key("progress");
			writer.integer(static_cast<std::int64_t>(bounty.progress));
			writer.key("reward_currency");
			writer.integer(static_cast<std::int64_t>(bounty.reward_currency));
			writer.key("completed");
			writer.boolean(bounty.completed);
			writer.end_object();
		}
		writer.end_array();
		writer.key("bounty_rotation_seed");
		writer.uinteger(save.bounty_rotation_seed);
		writer.key("bounty_reroll_available");
		writer.boolean(save.bounty_reroll_available);
		writer.key("bounties_completed");
		writer.integer(static_cast<std::int64_t>(save.bounties_completed));
		writer.key("skirmishes_played");
		writer.integer(static_cast<std::int64_t>(save.skirmishes_played));
		writer.key("modifier_cups_won");
		writer.integer(static_cast<std::int64_t>(save.modifier_cups_won));
		writer.key("colorblind_mode");
		writer.boolean(save.colorblind_mode);
		writer.key("rumble_enabled");
		writer.boolean(save.rumble_enabled);
		writer.key("bounty_streak");
		writer.integer(static_cast<std::int64_t>(save.bounty_streak));
		writer.key("pity_uncommon");
		writer.integer(static_cast<std::int64_t>(save.pity_uncommon));
		writer.key("pity_rare");
		writer.integer(static_cast<std::int64_t>(save.pity_rare));
		writer.end_object();
		return writer.finish();
	}

	world::CampaignSave parse_campaign_save(
		std::string_view json,
		std::string_view source_name)
	{
		check_json_depth_and_size(
			json, source_name, max_save_json_bytes, max_save_json_nesting_depth);
		const labrador::JsonDocument doc =
			labrador::parse_json(json, std::string(source_name));
		return parse_save_root(doc.root());
	}

	std::string campaign_save_path(std::string_view pack_id)
	{
		if (!world::is_valid_slug(pack_id))
		{
			throw std::runtime_error(
				"Invalid save pack_id '" + std::string(pack_id) +
				"': must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
				std::to_string(world::max_slug_length) + " chars).");
		}
		const std::string dir = labrador::user_save_directory("ManaClub");
		return dir + "save_" + std::string(pack_id) + ".json";
	}

	bool campaign_save_exists(std::string_view pack_id)
	{
		const std::string path = campaign_save_path(pack_id);
		const std::string bak_path = backup_path_for(path);
		std::error_code ec;
		const bool has_primary =
			std::filesystem::exists(labrador::path_from_utf8(path), ec) && !ec;
		ec.clear();
		const bool has_backup =
			std::filesystem::exists(labrador::path_from_utf8(bak_path), ec) && !ec;
		return has_primary || has_backup;
	}

	void delete_campaign_save(std::string_view pack_id)
	{
		const std::string path = campaign_save_path(pack_id);
		const std::string bak_path = backup_path_for(path);
		std::error_code ec;
		std::filesystem::remove(labrador::path_from_utf8(path), ec);
		if (ec)
		{
			throw std::runtime_error(
				"Failed to delete save file '" + path + "': " + ec.message());
		}
		std::error_code bak_ec;
		std::filesystem::remove(labrador::path_from_utf8(bak_path), bak_ec);
		if (bak_ec)
		{
			throw std::runtime_error(
				"Failed to delete save backup '" + bak_path + "': " + bak_ec.message());
		}
		labrador::sync_user_save_directory();
	}

	world::CampaignSave load_campaign_save(
		const world::PackData& pack,
		std::string* out_warning)
	{
		if (out_warning != nullptr)
		{
			out_warning->clear();
		}

		const std::string path = campaign_save_path(pack.id);
		const std::string bak_path = backup_path_for(path);
		std::error_code ec;
		const bool has_primary =
			std::filesystem::exists(labrador::path_from_utf8(path), ec) && !ec;
		ec.clear();
		const bool has_backup =
			std::filesystem::exists(labrador::path_from_utf8(bak_path), ec) && !ec;

		if (has_primary)
		{
			try
			{
				return load_and_verify_save_file(path, pack);
			}
			catch (const std::exception& primary_err)
			{
				if (has_backup)
				{
					try
					{
						world::CampaignSave recovered = load_and_verify_save_file(bak_path, pack);
						if (out_warning != nullptr)
						{
							*out_warning =
								"Save file was unreadable; restored backup. (" +
								std::string(primary_err.what()) + ")";
						}
						return recovered;
					}
					catch (const std::exception& bak_err)
					{
						if (out_warning != nullptr)
						{
							*out_warning =
								"Save file and backup were unreadable; starting fresh. (" +
								std::string(primary_err.what()) + " | " + bak_err.what() + ")";
						}
						return world::make_default_save(pack);
					}
				}
				if (out_warning != nullptr)
				{
					*out_warning =
						"Save file was unreadable; starting fresh. (" +
						std::string(primary_err.what()) + ")";
				}
				return world::make_default_save(pack);
			}
		}

		if (has_backup)
		{
			try
			{
				world::CampaignSave recovered = load_and_verify_save_file(bak_path, pack);
				if (out_warning != nullptr)
				{
					*out_warning = "Primary save missing; restored backup.";
				}
				return recovered;
			}
			catch (const std::exception& bak_err)
			{
				if (out_warning != nullptr)
				{
					*out_warning =
						"Primary save missing and backup unreadable; starting fresh. (" +
						std::string(bak_err.what()) + ")";
				}
				return world::make_default_save(pack);
			}
		}

		return world::make_default_save(pack);
	}

	void save_campaign_save(const world::CampaignSave& save)
	{
		const std::string path = campaign_save_path(save.pack_id);
		const std::string json = serialize_campaign_save(save);
		rotate_verified_save_backup(path, save.pack_id);
		labrador::write_json_file(path.c_str(), json);
		labrador::sync_user_save_directory();
	}
}
