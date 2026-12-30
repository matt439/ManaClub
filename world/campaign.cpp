#include "world/campaign.h"

#include <algorithm>

namespace manaclub::world
{
	namespace
	{
		bool contains_string(const std::vector<std::string>& list, std::string_view value) noexcept
		{
			return std::find(list.begin(), list.end(), value) != list.end();
		}

		const ClubDef* find_club(const PackData& pack, std::string_view club_id) noexcept
		{
			for (const ClubDef& club : pack.clubs)
			{
				if (club.id == club_id)
				{
					return &club;
				}
			}
			return nullptr;
		}

		const NpcDef* find_npc(const ClubDef& club, std::string_view npc_id) noexcept
		{
			for (const NpcDef& npc : club.npcs)
			{
				if (npc.id == npc_id)
				{
					return &npc;
				}
			}
			return nullptr;
		}
	}

	CampaignSave make_default_save(const PackData& pack)
	{
		CampaignSave save;
		save.schema_version = 1;
		save.pack_id = pack.id;
		if (!pack.starter_deck_ids.empty())
		{
			save.selected_deck_id = pack.starter_deck_ids.front();
		}
		else if (!pack.decks.empty())
		{
			save.selected_deck_id = pack.decks.front().id;
		}
		return save;
	}

	void sanitize_save(CampaignSave& save, const PackData& pack)
	{
		save.schema_version = 1;
		save.pack_id = pack.id;
		if (save.currency < 0) save.currency = 0;
		if (save.wins < 0) save.wins = 0;
		if (save.losses < 0) save.losses = 0;
		if (save.draws < 0) save.draws = 0;

		const bool valid_selected =
			find_deck(pack, save.selected_deck_id) != nullptr &&
			(pack.starter_deck_ids.empty() ||
				contains_string(pack.starter_deck_ids, save.selected_deck_id));
		if (!valid_selected)
		{
			if (!pack.starter_deck_ids.empty())
			{
				save.selected_deck_id = pack.starter_deck_ids.front();
			}
			else if (!pack.decks.empty())
			{
				save.selected_deck_id = pack.decks.front().id;
			}
		}

		// Filter defeated NPCs and earned badges to entries present in this pack, deduplicating.
		std::vector<std::string> valid_npcs;
		for (const std::string& id : save.defeated_npc_ids)
		{
			if (contains_string(valid_npcs, id))
			{
				continue;
			}
			bool found = false;
			for (const ClubDef& club : pack.clubs)
			{
				if (find_npc(club, id) != nullptr)
				{
					found = true;
					break;
				}
			}
			if (found)
			{
				valid_npcs.push_back(id);
			}
		}
		save.defeated_npc_ids = std::move(valid_npcs);

		std::vector<std::string> valid_badges;
		for (const std::string& id : save.earned_badge_club_ids)
		{
			if (!contains_string(valid_badges, id) && find_club(pack, id) != nullptr)
			{
				valid_badges.push_back(id);
			}
		}
		save.earned_badge_club_ids = std::move(valid_badges);
	}

	bool is_npc_defeated(const CampaignSave& save, std::string_view npc_id) noexcept
	{
		return contains_string(save.defeated_npc_ids, npc_id);
	}

	bool has_club_badge(const CampaignSave& save, std::string_view club_id) noexcept
	{
		return contains_string(save.earned_badge_club_ids, club_id);
	}

	DuelRewardSummary apply_duel_result(
		CampaignSave& save,
		const PackData& pack,
		std::string_view club_id,
		std::string_view npc_id,
		int outcome)
	{
		DuelRewardSummary summary;
		if (outcome < 0)
		{
			++save.losses;
			return summary;
		}
		if (outcome == 0)
		{
			++save.draws;
			return summary;
		}

		++save.wins;
		const ClubDef* club = find_club(pack, club_id);
		if (club == nullptr)
		{
			return summary;
		}
		const NpcDef* npc = find_npc(*club, npc_id);
		if (npc == nullptr)
		{
			return summary;
		}

		summary.currency_earned = std::max(0, npc->reward_currency);
		save.currency += summary.currency_earned;

		if (!is_npc_defeated(save, npc_id))
		{
			save.defeated_npc_ids.emplace_back(npc_id);
			summary.first_npc_win = true;
		}

		if (!club->npcs.empty() && !has_club_badge(save, club->id))
		{
			bool all_defeated = true;
			for (const NpcDef& member : club->npcs)
			{
				if (!is_npc_defeated(save, member.id))
				{
					all_defeated = false;
					break;
				}
			}
			if (all_defeated)
			{
				save.earned_badge_club_ids.push_back(club->id);
				summary.new_badge_name = club->badge_name;
			}
		}

		return summary;
	}
}
