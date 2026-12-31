#include "game/save_io.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace manaclub::game
{
	namespace
	{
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

			std::vector<world::CustomDeck> decks;
			decks.reserve(arr.size());
			for (std::size_t i = 0; i < arr.size(); ++i)
			{
				const labrador::JsonValue deck_node = arr.at(i);
				deck_node.reject_unknown_keys(deck_allowed);

				world::CustomDeck deck;
				deck.name = deck_node.string("name");
				const labrador::JsonValue entries_node = deck_node.array("cards");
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
			else if (save.schema_version == world::current_save_schema_version)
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
			else
			{
				throw std::runtime_error(
					root.where() + ": unsupported save schema_version " +
					std::to_string(save.schema_version) + " (expected 1, 2, 3, 4, 5, or 6).");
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

			return save;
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
		writer.end_object();
		return writer.finish();
	}

	world::CampaignSave parse_campaign_save(
		std::string_view json,
		std::string_view source_name)
	{
		const labrador::JsonDocument doc =
			labrador::parse_json(json, std::string(source_name));
		return parse_save_root(doc.root());
	}

	std::string campaign_save_path(std::string_view pack_id)
	{
		const std::string dir = labrador::user_save_directory("ManaClub");
		return dir + "save_" + std::string(pack_id) + ".json";
	}

	bool campaign_save_exists(std::string_view pack_id)
	{
		const std::string path = campaign_save_path(pack_id);
		return std::filesystem::exists(path);
	}

	void delete_campaign_save(std::string_view pack_id)
	{
		const std::string path = campaign_save_path(pack_id);
		std::error_code ec;
		std::filesystem::remove(path, ec);
		if (ec)
		{
			throw std::runtime_error(
				"Failed to delete save file '" + path + "': " + ec.message());
		}
		labrador::sync_user_save_directory();
	}

	world::CampaignSave load_campaign_save(const world::PackData& pack)
	{
		const std::string path = campaign_save_path(pack.id);
		if (!std::filesystem::exists(path))
		{
			return world::make_default_save(pack);
		}
		const labrador::JsonDocument doc = labrador::read_json_file(path.c_str());
		world::CampaignSave save = parse_save_root(doc.root());
		world::sanitize_save(save, pack);
		return save;
	}

	void save_campaign_save(const world::CampaignSave& save)
	{
		const std::string path = campaign_save_path(save.pack_id);
		const std::string json = serialize_campaign_save(save);
		labrador::write_json_file(path.c_str(), json);
		labrador::sync_user_save_directory();
	}
}
