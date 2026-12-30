#pragma once

#include "world/campaign.h"
#include "world/pack.h"

#include <string>
#include <string_view>

namespace manaclub::game
{
	std::string serialize_campaign_save(const world::CampaignSave& save);
	world::CampaignSave parse_campaign_save(
		std::string_view json,
		std::string_view source_name = "campaign_save");

	std::string campaign_save_path(std::string_view pack_id);
	bool campaign_save_exists(std::string_view pack_id);
	void delete_campaign_save(std::string_view pack_id);
	world::CampaignSave load_campaign_save(const world::PackData& pack);
	void save_campaign_save(const world::CampaignSave& save);
}
