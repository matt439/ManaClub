#pragma once

#include "world/pack.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	struct CampaignSave
	{
		int schema_version = 1;
		std::string pack_id;
		std::string selected_deck_id;
		int currency = 0;
		int wins = 0;
		int losses = 0;
		int draws = 0;
		std::vector<std::string> defeated_npc_ids;
		std::vector<std::string> earned_badge_club_ids;
	};

	struct DuelRewardSummary
	{
		int currency_earned = 0;
		bool first_npc_win = false;
		std::optional<std::string> new_badge_name;
	};

	CampaignSave make_default_save(const PackData& pack);

	// Ensures pack_id, deck selection, non-negative counters, and defeated/badge
	// IDs remain valid against the loaded pack data.
	void sanitize_save(CampaignSave& save, const PackData& pack);

	bool is_npc_defeated(const CampaignSave& save, std::string_view npc_id) noexcept;
	bool has_club_badge(const CampaignSave& save, std::string_view club_id) noexcept;

	// Records duel outcome: 1 = player win, -1 = player loss, 0 = draw.
	// On win, awards NPC reward currency, records first-time defeat, and grants
	// the club's badge once every NPC in that club has been defeated.
	DuelRewardSummary apply_duel_result(
		CampaignSave& save,
		const PackData& pack,
		std::string_view club_id,
		std::string_view npc_id,
		int outcome);
}
