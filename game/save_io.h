#pragma once

#include "world/campaign.h"
#include "world/pack.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace manaclub::game
{
inline constexpr std::size_t max_save_json_bytes = 1u * 1024u * 1024u;
inline constexpr std::size_t max_save_json_nesting_depth = 32u;

std::string serialize_campaign_save(const world::CampaignSave& save);
world::CampaignSave parse_campaign_save(std::string_view json,
										std::string_view source_name = "campaign_save");

std::string campaign_save_path(std::string_view pack_id);
bool campaign_save_exists(std::string_view pack_id);
void delete_campaign_save(std::string_view pack_id);
world::CampaignSave load_campaign_save(const world::PackData& pack,
									   std::string* out_warning = nullptr);
void save_campaign_save(const world::CampaignSave& save);
} // namespace manaclub::game
