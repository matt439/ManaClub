#pragma once

#include "world/campaign.h"
#include "world/club.h"
#include "world/pack.h"

#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	inline constexpr std::size_t max_deck_code_name_bytes = 48;

	struct DeckCodeMetadata
	{
		std::string name;
	};

	struct DeckCodeDecodeResult
	{
		bool ok = false;
		std::string error;
		std::string pack_id;
		std::vector<DeckEntry> entries;
		int version = 1; // 1 for MC1, 2 for MC2
		std::vector<DeckEntry> sideboard;
		DeckCodeMetadata metadata;
	};

	struct DeckCodeImportSummary
	{
		bool ok = false;
		std::string error;
		std::vector<DeckEntry> entries;
		int total_imported = 0;
		int clamped_copies = 0;
		int missing_cards = 0;
		std::vector<DeckEntry> sideboard;
		DeckCodeMetadata metadata;
		int sideboard_imported = 0;
	};

	// Encodes entries into a deterministic checksummed MC1 share code:
	// MC1:<pack_id>:<base64url_payload>:<crc32_hex>
	// Payload stores (card_index_varint, count_varint) sorted by pack.cards order.
	// Skips zero/negative counts and unknown/token cards; merges duplicate entries.
	std::string encode_deck_code(
		const PackData& pack,
		const std::vector<DeckEntry>& entries);

	// Encodes a CustomDeck (maindeck, sideboard, name) into a checksummed MC2 share code.
	std::string encode_deck_code(
		const PackData& pack,
		const CustomDeck& deck);

	// Encodes maindeck, optional sideboard, and optional metadata into MC2 format:
	// MC2:<pack_id>:<base64url_payload>:<crc32_hex>
	std::string encode_deck_code_v2(
		const PackData& pack,
		const std::vector<DeckEntry>& entries,
		const std::vector<DeckEntry>& sideboard = {},
		const DeckCodeMetadata& metadata = {});

	// Decodes and validates an MC1 or MC2 deck share code against the given pack.
	// Rejects bad prefix, malformed base64url, mismatched pack_id, invalid CRC32,
	// truncated/overflowed payload, zero counts, out-of-range indices, oversized
	// sideboards, unknown flags, and token cards.
	DeckCodeDecodeResult decode_deck_code(
		std::string_view code,
		const PackData& pack);

	// Decodes an MC1 or MC2 deck share code and clamps non-basic card counts across
	// maindeck + sideboard jointly to owned_card_count(save, pack, card_id) and
	// pack.max_copies_per_card. Unlimited basic lands are left unchanged.
	DeckCodeImportSummary import_deck_code_clamped(
		std::string_view code,
		const CampaignSave& save,
		const PackData& pack);
}
