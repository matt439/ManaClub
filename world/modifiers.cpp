#include "world/modifiers.h"

#include <map>
#include <string>
#include <vector>

namespace manaclub::world
{
	namespace
	{
		bool is_basic_land(const rules::CardDef& card) noexcept
		{
			if (card.type != rules::CardType::land)
			{
				return false;
			}
			if (card.produces_colors.size() > 1)
			{
				return false;
			}
			if (card.produces.has_value() && !card.produces_colors.empty())
			{
				for (const rules::ManaColor color : card.produces_colors)
				{
					if (color != *card.produces)
					{
						return false;
					}
				}
			}
			return true;
		}
	}

	const std::vector<ModifierInfo>& all_modifiers()
	{
		static const std::vector<ModifierInfo> modifiers = {
			{
				rules::DuelModifier::none,
				std::string(rules::to_string(rules::DuelModifier::none)),
				"Standard",
				"STD",
				"Standard duel rules with no special modifiers.",
			},
			{
				rules::DuelModifier::pauper,
				std::string(rules::to_string(rules::DuelModifier::pauper)),
				"Pauper",
				"PAUP",
				"Only common non-land cards are legal.",
			},
			{
				rules::DuelModifier::singleton,
				std::string(rules::to_string(rules::DuelModifier::singleton)),
				"Singleton",
				"1X",
				"At most 1 copy of each non-basic card.",
			},
			{
				rules::DuelModifier::turbo_mana,
				std::string(rules::to_string(rules::DuelModifier::turbo_mana)),
				"Turbo Mana",
				"2LND",
				"Players may play up to 2 lands each turn.",
			},
			{
				rules::DuelModifier::fast_start,
				std::string(rules::to_string(rules::DuelModifier::fast_start)),
				"Fast Start",
				"15HP",
				"Both players start the duel at 15 life.",
			},
			{
				rules::DuelModifier::emblem_power,
				std::string(rules::to_string(rules::DuelModifier::emblem_power)),
				"Power Emblem",
				"+1+1",
				"All creatures get +1/+1.",
			},
			{
				rules::DuelModifier::emblem_draw,
				std::string(rules::to_string(rules::DuelModifier::emblem_draw)),
				"Draw Emblem",
				"+DRW",
				"Players draw 1 extra card on their draw step.",
			},
		};
		return modifiers;
	}

	const ModifierInfo& modifier_info(rules::DuelModifier modifier) noexcept
	{
		const std::vector<ModifierInfo>& modifiers = all_modifiers();
		for (const ModifierInfo& info : modifiers)
		{
			if (info.modifier == modifier)
			{
				return info;
			}
		}
		return modifiers.front();
	}

	ModifierLegalityResult validate_deck_for_modifier(
		const std::vector<DeckEntry>& entries,
		const PackData& pack,
		rules::DuelModifier modifier)
	{
		ModifierLegalityResult result;
		if (modifier != rules::DuelModifier::pauper &&
			modifier != rules::DuelModifier::singleton)
		{
			return result;
		}

		std::map<std::string, int> merged_counts;
		for (const DeckEntry& entry : entries)
		{
			if (entry.count <= 0)
			{
				continue;
			}
			merged_counts[entry.card_id] += entry.count;
		}

		int offending_count = 0;
		std::string first_card_label;
		rules::CardRarity first_rarity = rules::CardRarity::common;
		int first_count = 0;

		for (const auto& [card_id, count] : merged_counts)
		{
			const rules::CardDef* card = find_card(pack, card_id);
			if (card == nullptr)
			{
				continue;
			}

			if (modifier == rules::DuelModifier::pauper)
			{
				if (card->type != rules::CardType::land &&
					card->rarity != rules::CardRarity::common)
				{
					if (offending_count == 0)
					{
						first_card_label = card->name.empty() ? card_id : card->name;
						first_rarity = card->rarity;
					}
					++offending_count;
				}
			}
			else if (modifier == rules::DuelModifier::singleton)
			{
				if (!is_basic_land(*card) && count > 1)
				{
					if (offending_count == 0)
					{
						first_card_label = card->name.empty() ? card_id : card->name;
						first_count = count;
					}
					++offending_count;
				}
			}
		}

		if (offending_count == 0)
		{
			return result;
		}

		result.legal = false;
		result.offending_count = offending_count;

		const std::string extra = offending_count > 1
			? " (+" + std::to_string(offending_count - 1) + " more)"
			: std::string{};

		if (modifier == rules::DuelModifier::pauper)
		{
			result.error =
				"Pauper allows only common non-land cards: '" +
				first_card_label + "' is " +
				std::string(rules::to_string(first_rarity)) + extra + ".";
		}
		else
		{
			result.error =
				"Singleton allows at most 1 copy of non-basic cards: '" +
				first_card_label + "' x" + std::to_string(first_count) + extra + ".";
		}

		return result;
	}
}
