#pragma once

#include "rules/card.h"
#include "world/club.h"
#include "world/puzzle.h"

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

	struct BoosterSlot
	{
		rules::CardRarity rarity = rules::CardRarity::common;
		int count = 1;
		std::vector<rules::ManaColor> colors;
	};

	struct BoosterDef
	{
		std::string id;
		std::string name;
		int price = 100;
		int required_badges = 0;
		std::vector<BoosterSlot> slots;
	};

	struct PackAudioConfig
	{
		std::string club_bgm;
		std::string duel_bgm;
		std::string boss_bgm;
		std::string cup_bgm;
		std::string puzzle_bgm;
		std::string victory_bgm;
	};

	struct PackArtSheets
	{
		std::string card_art;
		std::string portraits;
		std::string badges;
		std::string overworld;
	};

	struct DuplicateRefundConfig
	{
		int common = 10;
		int uncommon = 25;
		int rare = 50;
	};

	struct PackData
	{
		std::string id;
		std::string display_name;
		std::string currency_name;
		int schema_version = 1;
		int min_deck_size = 40;
		int max_copies_per_card = 4;
		int max_creature_slots = 4;
		int max_support_slots = 4;
		PaletteInfo palette;
		PackAudioConfig audio;
		PackArtSheets art_sheets;
		DuplicateRefundConfig duplicate_refund;
		std::vector<rules::CardDef> cards;
		std::vector<DeckDef> decks;
		std::vector<std::string> starter_deck_ids;
		std::vector<BoosterDef> boosters;
		std::vector<ClubDef> clubs;
		std::vector<PuzzleDef> puzzles;
	};

	const rules::CardDef* find_card(const PackData& pack, std::string_view card_id) noexcept;
	const DeckDef* find_deck(const PackData& pack, std::string_view deck_id) noexcept;
	const ClubDef* find_club(const PackData& pack, std::string_view club_id) noexcept;
	const BoosterDef* find_booster(const PackData& pack, std::string_view booster_id) noexcept;
	const PuzzleDef* find_puzzle(const PackData& pack, std::string_view puzzle_id) noexcept;
	bool card_matches_booster_slot(const rules::CardDef& card, const BoosterSlot& slot) noexcept;
	std::vector<std::string> expand_deck(const DeckDef& deck);

	// Creates a safe "core_booster" from non-land cards when pack.boosters is
	// empty and at least one non-land card exists.
	void synthesize_default_boosters(PackData& pack);

	// Validates schema version, palette constraints, unique IDs, card legality,
	// effect/trigger constraints, duplicate refund config, deck sizes/copy limits,
	// starter deck references, boosters, and club NPC references.
	// Throws std::runtime_error naming the offending entity on failure.
	void validate_pack(const PackData& pack);
}
