#pragma once

#include <string>
#include <vector>

namespace manaclub::world
{
	struct DeckEntry
	{
		std::string card_id;
		int count = 0;
	};

	struct DeckDef
	{
		std::string id;
		std::string name;
		std::vector<DeckEntry> entries;
	};

	struct NpcDef
	{
		std::string id;
		std::string name;
		std::string title;
		std::string deck_id;
		std::string greeting;
		int reward_currency = 0;
	};

	struct ClubDef
	{
		std::string id;
		std::string name;
		std::string badge_name;
		std::vector<NpcDef> npcs;
	};
}
