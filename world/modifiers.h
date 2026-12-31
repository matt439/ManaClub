#pragma once

#include "rules/match.h"
#include "world/club.h"
#include "world/pack.h"

#include <string>
#include <vector>

namespace manaclub::world
{
	struct ModifierInfo
	{
		rules::DuelModifier modifier = rules::DuelModifier::none;
		std::string id;
		std::string label;
		std::string short_tag;
		std::string description;
	};

	struct ModifierLegalityResult
	{
		bool legal = true;
		std::string error;
		int offending_count = 0;
	};

	const std::vector<ModifierInfo>& all_modifiers();
	const ModifierInfo& modifier_info(rules::DuelModifier modifier) noexcept;

	ModifierLegalityResult validate_deck_for_modifier(
		const std::vector<DeckEntry>& entries,
		const PackData& pack,
		rules::DuelModifier modifier);
}
