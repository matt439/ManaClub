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

	rules::AiDifficulty effective_npc_ai_tier(
		std::size_t club_index,
		const NpcDef& npc,
		bool rematch_mode) noexcept
	{
		if (rematch_mode)
		{
			return rules::AiDifficulty::master;
		}
		if (npc.ai_tier.has_value())
		{
			return *npc.ai_tier;
		}
		switch (npc.role)
		{
		case NpcRole::champion:
			return rules::AiDifficulty::master;
		case NpcRole::leader:
			return rules::AiDifficulty::veteran;
		case NpcRole::member:
			return (club_index < 2) ? rules::AiDifficulty::rookie : rules::AiDifficulty::veteran;
		}
		return rules::AiDifficulty::veteran;
	}
}
