#include "world/pack.h"

#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace manaclub::world
{
	namespace
	{
		bool is_valid_hex_string(std::string_view hex) noexcept
		{
			if (hex.size() != 6 && hex.size() != 8)
			{
				return false;
			}
			for (const char ch : hex)
			{
				const bool is_digit = ch >= '0' && ch <= '9';
				const bool is_lower = ch >= 'a' && ch <= 'f';
				const bool is_upper = ch >= 'A' && ch <= 'F';
				if (!is_digit && !is_lower && !is_upper)
				{
					return false;
				}
			}
			return true;
		}
	}

	const rules::CardDef* find_card(const PackData& pack, std::string_view card_id) noexcept
	{
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.id == card_id)
			{
				return &card;
			}
		}
		return nullptr;
	}

	const DeckDef* find_deck(const PackData& pack, std::string_view deck_id) noexcept
	{
		for (const DeckDef& deck : pack.decks)
		{
			if (deck.id == deck_id)
			{
				return &deck;
			}
		}
		return nullptr;
	}

	std::vector<std::string> expand_deck(const DeckDef& deck)
	{
		std::vector<std::string> expanded;
		for (const DeckEntry& entry : deck.entries)
		{
			if (entry.count > 0)
			{
				expanded.insert(expanded.end(), static_cast<std::size_t>(entry.count), entry.card_id);
			}
		}
		return expanded;
	}

	void validate_pack(const PackData& pack)
	{
		if (pack.schema_version != 1)
		{
			throw std::runtime_error(
				"Pack '" + pack.id + "' has unsupported schema_version " +
				std::to_string(pack.schema_version) + " (expected 1).");
		}
		if (pack.id.empty())
		{
			throw std::runtime_error("Pack 'id' must not be empty.");
		}
		if (pack.display_name.empty())
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'display_name' must not be empty.");
		}
		if (pack.currency_name.empty())
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'currency_name' must not be empty.");
		}
		if (pack.min_deck_size < 1)
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'min_deck_size' must be >= 1.");
		}
		if (pack.max_copies_per_card < 1)
		{
			throw std::runtime_error("Pack '" + pack.id + "' 'max_copies_per_card' must be >= 1.");
		}

		if (pack.palette.name.empty())
		{
			throw std::runtime_error("Pack '" + pack.id + "' palette 'name' must not be empty.");
		}
		if (pack.palette.max_colors < 2 || pack.palette.max_colors > 256)
		{
			throw std::runtime_error(
				"Pack '" + pack.id + "' palette 'max_colors' must be in [2, 256].");
		}
		const std::pair<const char*, std::string_view> palette_colors[] = {
			{ "bg_hex", pack.palette.bg_hex },
			{ "panel_hex", pack.palette.panel_hex },
			{ "border_hex", pack.palette.border_hex },
			{ "accent_hex", pack.palette.accent_hex },
			{ "text_hex", pack.palette.text_hex },
		};
		for (const auto& [field, value] : palette_colors)
		{
			if (!is_valid_hex_string(value))
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' palette '" + field + "' value '" +
					std::string(value) + "' must be RRGGBB or RRGGBBAA without '#'.");
			}
		}

		std::map<std::string, const rules::CardDef*> card_map;
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.id.empty())
			{
				throw std::runtime_error("Pack '" + pack.id + "' contains a card with empty id.");
			}
			if (card.name.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' card '" + card.id + "' has empty name.");
			}
			if (!card_map.emplace(card.id, &card).second)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has duplicate card id '" + card.id + "'.");
			}
			if (card.type == rules::CardType::land && !card.produces.has_value())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' land card '" + card.id +
					"' must define 'produces' mana color.");
			}
			if (card.type == rules::CardType::creature)
			{
				if (card.power < 0 || card.toughness < 1)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' creature card '" + card.id +
						"' must have power >= 0 and toughness >= 1.");
				}
			}
		}

		std::set<std::string> deck_ids;
		for (const DeckDef& deck : pack.decks)
		{
			if (deck.id.empty())
			{
				throw std::runtime_error("Pack '" + pack.id + "' contains a deck with empty id.");
			}
			if (deck.name.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' deck '" + deck.id + "' has empty name.");
			}
			if (!deck_ids.insert(deck.id).second)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has duplicate deck id '" + deck.id + "'.");
			}

			std::map<std::string, int> counts;
			int total_cards = 0;
			for (const DeckEntry& entry : deck.entries)
			{
				if (entry.count < 1)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' deck '" + deck.id + "' card '" +
						entry.card_id + "' count must be >= 1.");
				}
				const auto found = card_map.find(entry.card_id);
				if (found == card_map.end())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' deck '" + deck.id +
						"' references unknown card '" + entry.card_id + "'.");
				}
				const int new_count = (counts[entry.card_id] += entry.count);
				if (found->second->type != rules::CardType::land &&
					new_count > pack.max_copies_per_card)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' deck '" + deck.id + "' has " +
						std::to_string(new_count) + " copies of '" + entry.card_id +
						"' (max " + std::to_string(pack.max_copies_per_card) + ").");
				}
				total_cards += entry.count;
			}
			if (total_cards < pack.min_deck_size)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' deck '" + deck.id + "' has " +
					std::to_string(total_cards) + " cards (minimum " +
					std::to_string(pack.min_deck_size) + ").");
			}
		}

		if (pack.starter_deck_ids.empty())
		{
			throw std::runtime_error(
				"Pack '" + pack.id + "' 'starter_decks' must not be empty.");
		}
		for (const std::string& starter_id : pack.starter_deck_ids)
		{
			if (!deck_ids.contains(starter_id))
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' starter_decks references unknown deck '" +
					starter_id + "'.");
			}
		}

		std::set<std::string> club_ids;
		std::set<std::string> npc_ids;
		for (const ClubDef& club : pack.clubs)
		{
			if (club.id.empty())
			{
				throw std::runtime_error("Pack '" + pack.id + "' contains a club with empty id.");
			}
			if (club.name.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' club '" + club.id + "' has empty name.");
			}
			if (club.badge_name.empty())
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' club '" + club.id + "' has empty badge_name.");
			}
			if (!club_ids.insert(club.id).second)
			{
				throw std::runtime_error(
					"Pack '" + pack.id + "' has duplicate club id '" + club.id + "'.");
			}
			for (const NpcDef& npc : club.npcs)
			{
				if (npc.id.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' club '" + club.id +
						"' contains an NPC with empty id.");
				}
				if (npc.name.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id + "' has empty name.");
				}
				if (npc.title.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id + "' has empty title.");
				}
				if (npc.greeting.empty())
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id + "' has empty greeting.");
				}
				if (npc.reward_currency < 0)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id +
						"' reward_currency must be >= 0.");
				}
				if (!npc_ids.insert(npc.id).second)
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' has duplicate NPC id '" + npc.id + "'.");
				}
				if (!deck_ids.contains(npc.deck_id))
				{
					throw std::runtime_error(
						"Pack '" + pack.id + "' NPC '" + npc.id +
						"' references unknown deck '" + npc.deck_id + "'.");
				}
			}
		}
	}
}
