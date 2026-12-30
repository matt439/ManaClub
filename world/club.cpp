#include "world/club.h"

#include <stdexcept>
#include <string>

namespace manaclub::world
{
	std::string_view to_string(NpcRole role) noexcept
	{
		switch (role)
		{
		case NpcRole::member: return "member";
		case NpcRole::leader: return "leader";
		case NpcRole::champion: return "champion";
		}
		return "unknown";
	}

	NpcRole parse_npc_role(std::string_view text)
	{
		if (text == "member") return NpcRole::member;
		if (text == "leader") return NpcRole::leader;
		if (text == "champion") return NpcRole::champion;
		throw std::invalid_argument(
			"Unknown NPC role '" + std::string(text) + "'.");
	}
}
