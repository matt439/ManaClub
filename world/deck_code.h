#pragma once

#include "world/campaign.h"
#include "world/club.h"
#include "world/pack.h"

#include <string>
#include <string_view>
#include <vector>

namespace manaclub::world
{
	struct DeckCodeDecodeResult
	{
		bool ok = false;
		std::string error;
		std::string pack_id;
		std::vector<DeckEntry> entries;
	};

	struct DeckCodeImportSummary
	{
		bool ok = false;
		std::string error;
		std::vector<DeckEntry> entries;
		int total_imported = 0;
		int clamped_copies = 0;
		int missing_cards = 0;
	};

	// Encodes entries into a deterministic checksummed share code:
	// MC1:<pack_id>:<base64url_payload>:<crc32_hex>
	// Payload stores (card_index_varint, count_varint) sorted by pack.cards order.
	// Skips zero/negative counts and unknown/token cards; merges duplicate entries.
	std::string encode_deck_code(
		const PackData& pack,
		const std::vector<DeckEntry>& entries);

	// Decodes and validates a deck share code against the given pack.
	// Rejects bad prefix, malformed base64url, mismatched pack_id, invalid CRC32,
	// truncated/overflowed payload, zero counts, out-of-range indices, and token cards.
	DeckCodeDecodeResult decode_deck_code(
		std::string_view code,
		const PackData& pack);

	// Decodes a deck share code and clamps non-basic card counts to both
	// owned_card_count(save, pack, card_id) and pack.max_copies_per_card.
	// Unlimited basic lands are left unchanged.
	DeckCodeImportSummary import_deck_code_clamped(
		std::string_view code,
		const CampaignSave& save,
		const PackData& pack);
}
