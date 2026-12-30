#pragma once

#include "rules/card.h"
#include "world/club.h"

#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	struct PaletteInfo
	{
		std::string name;
		int max_colors = 256;
		std::string bg_hex;
		std::string panel_hex;
		std::string border_hex;
		std::string accent_hex;
		std::string text_hex;
	};

	struct PackData
	{
		std::string id;
		std::string display_name;
		std::string currency_name;
		int schema_version = 1;
		int min_deck_size = 40;
		int max_copies_per_card = 4;
		PaletteInfo palette;
		std::vector<rules::CardDef> cards;
		std::vector<DeckDef> decks;
		std::vector<std::string> starter_deck_ids;
		std::vector<ClubDef> clubs;
	};

	const rules::CardDef* find_card(const PackData& pack, std::string_view card_id) noexcept;
	const DeckDef* find_deck(const PackData& pack, std::string_view deck_id) noexcept;
	std::vector<std::string> expand_deck(const DeckDef& deck);

	// Validates schema version, palette constraints, unique IDs, card legality,
	// deck sizes/copy limits, starter deck references, and club NPC references.
	// Throws std::runtime_error naming the offending entity on failure.
	void validate_pack(const PackData& pack);
}
