#pragma once

#include "rules/match.h"
#include "world/club.h"
#include "world/pack.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::world
{
inline constexpr int peasant_max_uncommons = 5;
inline constexpr int tribal_min_nonlands = 12;

struct ModifierInfo
{
	rules::DuelModifier modifier = rules::DuelModifier::none;
	std::string id;
	std::string label;
	std::string short_tag;
	std::string description;
	std::optional<rules::ModifierFlag> flag{};
	std::uint32_t conflicts_mask = 0;
};

struct ModifierLegalityResult
{
	bool legal = true;
	std::string error;
	int offending_count = 0;
	std::vector<std::string> errors;
};

// Legacy 7-entry catalog matching rules::DuelModifier (includes 'none').
const std::vector<ModifierInfo>& all_modifiers();
const ModifierInfo& modifier_info(rules::DuelModifier modifier) noexcept;

// v4.0 8-entry bitmask catalog matching rules::ModifierFlag (includes peasant/tribal).
const std::vector<ModifierInfo>& all_modifier_flags();
const ModifierInfo& modifier_flag_info(rules::ModifierFlag flag) noexcept;

std::uint32_t modifier_conflicts_mask(rules::ModifierFlag flag) noexcept;
bool modifiers_conflict(rules::ModifierFlags flags, std::string* out_reason = nullptr);
rules::ModifierFlags toggle_modifier_flag(rules::ModifierFlags current,
										  rules::ModifierFlag flag) noexcept;

std::string format_modifiers_label(rules::ModifierFlags flags);
std::string format_modifiers_short(rules::ModifierFlags flags);

ModifierLegalityResult validate_deck_for_modifier(const std::vector<DeckEntry>& entries,
												  const PackData& pack,
												  rules::DuelModifier modifier);

ModifierLegalityResult validate_deck_for_modifiers(const std::vector<DeckEntry>& entries,
												   const PackData& pack,
												   rules::ModifierFlags modifiers);

ModifierLegalityResult validate_deck_for_modifiers(const std::vector<DeckEntry>& maindeck,
												   const std::vector<DeckEntry>& sideboard,
												   const PackData& pack,
												   rules::ModifierFlags modifiers);
} // namespace manaclub::world
