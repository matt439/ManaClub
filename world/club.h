#pragma once

#include "rules/ai.h"
#include "rules/match.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	enum class NpcRole : std::uint8_t
	{
		member,
		leader,
		champion,
	};

	std::string_view to_string(NpcRole role) noexcept;
	NpcRole parse_npc_role(std::string_view text);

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
		NpcRole role = NpcRole::member;
		std::string portrait;
		std::string reward_booster_id;
		std::string victory_line;
		std::string defeat_line;
		std::string rematch_deck_id;
		std::optional<rules::AiDifficulty> ai_tier;
		std::string rematch_greeting;
	};

	rules::AiDifficulty effective_npc_ai_tier(
		std::size_t club_index,
		const NpcDef& npc,
		bool rematch_mode) noexcept;

	struct ClubDef
	{
		std::string id;
		std::string name;
		std::string badge_name;
		std::vector<NpcDef> npcs;
		int required_badges = 0;
		bool is_champion = false;
		std::string badge_art;
		rules::DuelModifier modifier = rules::DuelModifier::none;
	};
}
