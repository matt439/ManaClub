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

		world::CampaignSave parse_save_root(const labrador::JsonValue& root)
		{
			constexpr std::array<std::string_view, 9> allowed = {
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
			root.reject_unknown_keys(allowed);

			world::CampaignSave save;
			save.schema_version = root.integer("schema_version");
			if (save.schema_version != 1)
			{
				throw std::runtime_error(
					root.where() + ": unsupported save schema_version " +
					std::to_string(save.schema_version) + " (expected 1).");
			}
			save.pack_id = root.string("pack_id");
			save.selected_deck_id = root.string("selected_deck_id");
			save.currency = root.integer("currency");
			save.wins = root.integer("wins");
			save.losses = root.integer("losses");
			save.draws = root.integer("draws");
			save.defeated_npc_ids = read_string_array(root, "defeated_npc_ids");
			save.earned_badge_club_ids = read_string_array(root, "earned_badge_club_ids");
			return save;
		}
	}

	std::string serialize_campaign_save(const world::CampaignSave& save)
	{
		labrador::JsonWriter writer(true);
		writer.begin_object();
		writer.key("schema_version");
		writer.integer(static_cast<std::int64_t>(save.schema_version));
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
