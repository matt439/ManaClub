#include "world/deck_code.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <unordered_map>

namespace manaclub::world
{
	namespace
	{
		inline constexpr std::string_view deck_code_prefix = "MC1";
		inline constexpr std::string_view base64url_alphabet =
			"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
		inline constexpr std::string_view lowercase_hex_digits = "0123456789abcdef";

		constexpr std::array<std::uint32_t, 256> make_crc32_table() noexcept
		{
			std::array<std::uint32_t, 256> table{};
			for (std::uint32_t i = 0u; i < 256u; ++i)
			{
				std::uint32_t value = i;
				for (int bit = 0; bit < 8; ++bit)
				{
					if ((value & 1u) != 0u)
					{
						value = (value >> 1u) ^ 0xEDB88320u;
					}
					else
					{
						value >>= 1u;
					}
				}
				table[i] = value;
			}
			return table;
		}

		inline constexpr std::array<std::uint32_t, 256> crc32_table = make_crc32_table();

		std::uint32_t compute_crc32(std::string_view data) noexcept
		{
			std::uint32_t crc = 0xFFFFFFFFu;
			for (const char ch : data)
			{
				const std::uint8_t byte = static_cast<std::uint8_t>(static_cast<unsigned char>(ch));
				crc = (crc >> 8u) ^ crc32_table[(crc ^ byte) & 0xFFu];
			}
			return crc ^ 0xFFFFFFFFu;
		}

		std::string format_crc32_hex(std::uint32_t crc)
		{
			std::string hex(8, '0');
			for (std::size_t i = 0; i < 8; ++i)
			{
				const unsigned shift = static_cast<unsigned>((7 - i) * 4);
				hex[i] = lowercase_hex_digits[(crc >> shift) & 0x0Fu];
			}
			return hex;
		}

		bool is_ascii_whitespace(char ch) noexcept
		{
			return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
		}

		std::string_view trim_ascii_whitespace(std::string_view text) noexcept
		{
			while (!text.empty() && is_ascii_whitespace(text.front()))
			{
				text.remove_prefix(1);
			}
			while (!text.empty() && is_ascii_whitespace(text.back()))
			{
				text.remove_suffix(1);
			}
			return text;
		}

		bool is_lowercase_hex(std::string_view text) noexcept
		{
			for (const char ch : text)
			{
				const bool digit = (ch >= '0' && ch <= '9');
				const bool lower_alpha = (ch >= 'a' && ch <= 'f');
				if (!digit && !lower_alpha)
				{
					return false;
				}
			}
			return true;
		}

		int decode_base64url_char(char ch) noexcept
		{
			if (ch >= 'A' && ch <= 'Z')
			{
				return static_cast<int>(ch - 'A');
			}
			if (ch >= 'a' && ch <= 'z')
			{
				return 26 + static_cast<int>(ch - 'a');
			}
			if (ch >= '0' && ch <= '9')
			{
				return 52 + static_cast<int>(ch - '0');
			}
			if (ch == '-')
			{
				return 62;
			}
			if (ch == '_')
			{
				return 63;
			}
			return -1;
		}

		std::string encode_base64url(const std::vector<std::uint8_t>& bytes)
		{
			std::string out;
			out.reserve(((bytes.size() + 2u) / 3u) * 4u);

			for (std::size_t i = 0; i < bytes.size(); i += 3u)
			{
				const std::size_t rem = bytes.size() - i;
				const std::uint32_t b0 = bytes[i];
				const std::uint32_t b1 = (rem > 1u) ? bytes[i + 1u] : 0u;
				const std::uint32_t b2 = (rem > 2u) ? bytes[i + 2u] : 0u;
				const std::uint32_t triple = (b0 << 16u) | (b1 << 8u) | b2;

				out.push_back(base64url_alphabet[(triple >> 18u) & 0x3Fu]);
				out.push_back(base64url_alphabet[(triple >> 12u) & 0x3Fu]);
				if (rem > 1u)
				{
					out.push_back(base64url_alphabet[(triple >> 6u) & 0x3Fu]);
				}
				if (rem > 2u)
				{
					out.push_back(base64url_alphabet[triple & 0x3Fu]);
				}
			}

			return out;
		}

		bool decode_base64url(std::string_view encoded, std::vector<std::uint8_t>& out)
		{
			out.clear();
			const std::size_t rem = encoded.size() % 4u;
			if (rem == 1u)
			{
				return false;
			}

			out.reserve((encoded.size() / 4u) * 3u + (rem == 0u ? 0u : rem - 1u));

			std::size_t i = 0;
			const std::size_t full_end = encoded.size() - rem;
			while (i < full_end)
			{
				const int v0 = decode_base64url_char(encoded[i]);
				const int v1 = decode_base64url_char(encoded[i + 1u]);
				const int v2 = decode_base64url_char(encoded[i + 2u]);
				const int v3 = decode_base64url_char(encoded[i + 3u]);
				if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0)
				{
					return false;
				}

				const std::uint32_t triple =
					(static_cast<std::uint32_t>(v0) << 18u) |
					(static_cast<std::uint32_t>(v1) << 12u) |
					(static_cast<std::uint32_t>(v2) << 6u) |
					static_cast<std::uint32_t>(v3);

				out.push_back(static_cast<std::uint8_t>((triple >> 16u) & 0xFFu));
				out.push_back(static_cast<std::uint8_t>((triple >> 8u) & 0xFFu));
				out.push_back(static_cast<std::uint8_t>(triple & 0xFFu));
				i += 4u;
			}

			if (rem == 2u)
			{
				const int v0 = decode_base64url_char(encoded[i]);
				const int v1 = decode_base64url_char(encoded[i + 1u]);
				if (v0 < 0 || v1 < 0 || (static_cast<std::uint32_t>(v1) & 0x0Fu) != 0u)
				{
					return false;
				}
				const std::uint32_t triple =
					(static_cast<std::uint32_t>(v0) << 18u) |
					(static_cast<std::uint32_t>(v1) << 12u);
				out.push_back(static_cast<std::uint8_t>((triple >> 16u) & 0xFFu));
			}
			else if (rem == 3u)
			{
				const int v0 = decode_base64url_char(encoded[i]);
				const int v1 = decode_base64url_char(encoded[i + 1u]);
				const int v2 = decode_base64url_char(encoded[i + 2u]);
				if (v0 < 0 || v1 < 0 || v2 < 0 || (static_cast<std::uint32_t>(v2) & 0x03u) != 0u)
				{
					return false;
				}
				const std::uint32_t triple =
					(static_cast<std::uint32_t>(v0) << 18u) |
					(static_cast<std::uint32_t>(v1) << 12u) |
					(static_cast<std::uint32_t>(v2) << 6u);
				out.push_back(static_cast<std::uint8_t>((triple >> 16u) & 0xFFu));
				out.push_back(static_cast<std::uint8_t>((triple >> 8u) & 0xFFu));
			}

			return true;
		}

		void append_varint(std::vector<std::uint8_t>& out, std::uint64_t value)
		{
			do
			{
				std::uint8_t byte = static_cast<std::uint8_t>(value & 0x7Fu);
				value >>= 7u;
				if (value != 0u)
				{
					byte |= 0x80u;
				}
				out.push_back(byte);
			} while (value != 0u);
		}

		bool read_varint(
			const std::vector<std::uint8_t>& bytes,
			std::size_t& offset,
			std::uint64_t& out_value) noexcept
		{
			out_value = 0u;
			unsigned shift = 0u;
			while (offset < bytes.size())
			{
				const std::uint8_t byte = bytes[offset++];
				const std::uint64_t payload = static_cast<std::uint64_t>(byte & 0x7Fu);
				if (shift == 63u && payload > 1u)
				{
					return false;
				}
				out_value |= (payload << shift);
				if ((byte & 0x80u) == 0u)
				{
					return true;
				}
				shift += 7u;
				if (shift > 63u)
				{
					return false;
				}
			}
			return false;
		}
	}

	std::string encode_deck_code(
		const PackData& pack,
		const std::vector<DeckEntry>& entries)
	{
		std::unordered_map<std::string_view, std::size_t> index_by_id;
		index_by_id.reserve(pack.cards.size());
		for (std::size_t i = 0; i < pack.cards.size(); ++i)
		{
			if (!pack.cards[i].is_token)
			{
				index_by_id.emplace(pack.cards[i].id, i);
			}
		}

		std::map<std::size_t, std::uint64_t> merged;
		for (const DeckEntry& entry : entries)
		{
			if (entry.count <= 0)
			{
				continue;
			}
			const auto it = index_by_id.find(entry.card_id);
			if (it == index_by_id.end())
			{
				continue;
			}
			std::uint64_t& total = merged[it->second];
			const std::uint64_t add = static_cast<std::uint64_t>(entry.count);
			const std::uint64_t max_int = static_cast<std::uint64_t>(std::numeric_limits<int>::max());
			if (add > max_int - total)
			{
				total = max_int;
			}
			else
			{
				total += add;
			}
		}

		std::vector<std::uint8_t> payload_bytes;
		payload_bytes.reserve(merged.size() * 3u);
		for (const auto& [card_index, count] : merged)
		{
			append_varint(payload_bytes, static_cast<std::uint64_t>(card_index));
			append_varint(payload_bytes, count);
		}

		const std::string payload_b64 = encode_base64url(payload_bytes);

		std::string body;
		body.reserve(deck_code_prefix.size() + 1u + pack.id.size() + 1u + payload_b64.size());
		body.append(deck_code_prefix);
		body.push_back(':');
		body.append(pack.id);
		body.push_back(':');
		body.append(payload_b64);

		const std::string crc_hex = format_crc32_hex(compute_crc32(body));

		std::string code;
		code.reserve(body.size() + 1u + crc_hex.size());
		code.append(body);
		code.push_back(':');
		code.append(crc_hex);
		return code;
	}

	DeckCodeDecodeResult decode_deck_code(
		std::string_view code,
		const PackData& pack)
	{
		DeckCodeDecodeResult result;
		const std::string_view trimmed = trim_ascii_whitespace(code);
		if (trimmed.size() > max_deck_code_length)
		{
			result.error = "Deck code exceeds maximum length (" +
				std::to_string(max_deck_code_length) + " chars).";
			return result;
		}

		std::array<std::string_view, 4> parts{};
		std::size_t part_index = 0;
		std::size_t pos = 0;
		while (true)
		{
			const std::size_t colon = trimmed.find(':', pos);
			if (colon == std::string_view::npos)
			{
				if (part_index != 3u)
				{
					result.error = "Invalid deck code format (expected MC1:<pack_id>:<payload>:<crc32>).";
					return result;
				}
				parts[part_index] = trimmed.substr(pos);
				break;
			}
			if (part_index >= 3u)
			{
				result.error = "Invalid deck code format (too many ':' separators).";
				return result;
			}
			parts[part_index++] = trimmed.substr(pos, colon - pos);
			pos = colon + 1u;
		}

		if (parts[0] != deck_code_prefix)
		{
			result.error = "Invalid deck code prefix (expected MC1).";
			return result;
		}

		if (parts[1].empty() || !is_valid_slug(parts[1]))
		{
			result.error = "Deck code has invalid pack_id slug.";
			return result;
		}

		result.pack_id = std::string(parts[1]);

		const std::string_view crc_part = parts[3];
		if (crc_part.size() != 8u || !is_lowercase_hex(crc_part))
		{
			result.error = "Invalid deck code CRC32 format (expected 8 lowercase hex chars).";
			return result;
		}

		const std::size_t body_len = parts[0].size() + 1u + parts[1].size() + 1u + parts[2].size();
		const std::string_view body = trimmed.substr(0, body_len);
		const std::string expected_crc = format_crc32_hex(compute_crc32(body));
		if (crc_part != expected_crc)
		{
			result.error = "Deck code checksum mismatch.";
			return result;
		}

		if (result.pack_id != pack.id)
		{
			result.error = "Deck code pack_id '" + result.pack_id + "' does not match active pack '" + pack.id + "'.";
			return result;
		}

		const std::size_t enc_rem = parts[2].size() % 4u;
		if (enc_rem == 1u)
		{
			result.error = "Invalid base64url payload in deck code.";
			return result;
		}
		const std::size_t est_payload_bytes =
			(parts[2].size() / 4u) * 3u + (enc_rem == 0u ? 0u : enc_rem - 1u);
		if (est_payload_bytes > max_deck_code_payload_bytes)
		{
			result.error = "Deck code payload exceeds maximum size (" +
				std::to_string(max_deck_code_payload_bytes) + " bytes).";
			return result;
		}

		std::vector<std::uint8_t> payload_bytes;
		if (!decode_base64url(parts[2], payload_bytes))
		{
			result.error = "Invalid base64url payload in deck code.";
			return result;
		}
		if (payload_bytes.size() > max_deck_code_payload_bytes)
		{
			result.error = "Deck code payload exceeds maximum size (" +
				std::to_string(max_deck_code_payload_bytes) + " bytes).";
			return result;
		}

		const int deck_cap = max_total_deck_cards(pack);
		const std::uint64_t deck_cap_u64 = static_cast<std::uint64_t>(deck_cap);
		std::int64_t total_cards = 0;
		std::map<std::size_t, int> merged;
		std::size_t offset = 0;
		while (offset < payload_bytes.size())
		{
			std::uint64_t raw_index = 0;
			std::uint64_t raw_count = 0;
			if (!read_varint(payload_bytes, offset, raw_index) ||
				!read_varint(payload_bytes, offset, raw_count))
			{
				result.error = "Truncated or invalid varint in deck code payload.";
				return result;
			}

			if (raw_index >= static_cast<std::uint64_t>(pack.cards.size()))
			{
				result.error = "Deck code references out-of-range card index " + std::to_string(raw_index) + ".";
				return result;
			}

			const std::size_t card_index = static_cast<std::size_t>(raw_index);
			const rules::CardDef& card = pack.cards[card_index];
			if (card.is_token)
			{
				result.error = "Deck code references invalid token card '" + card.id + "'.";
				return result;
			}

			if (raw_count == 0u || raw_count > deck_cap_u64)
			{
				result.error = "Deck code contains invalid count for card '" + card.id + "'.";
				return result;
			}

			const int add = static_cast<int>(raw_count);
			if (total_cards + add > deck_cap)
			{
				result.error = "Deck code exceeds maximum total card count (" +
					std::to_string(deck_cap) + ").";
				return result;
			}
			total_cards += add;

			merged[card_index] += add;
		}

		result.entries.reserve(merged.size());
		for (const auto& [card_index, count] : merged)
		{
			result.entries.push_back(DeckEntry{ pack.cards[card_index].id, count });
		}
		result.ok = true;
		return result;
	}

	DeckCodeImportSummary import_deck_code_clamped(
		std::string_view code,
		const CampaignSave& save,
		const PackData& pack)
	{
		DeckCodeImportSummary summary;
		const DeckCodeDecodeResult decoded = decode_deck_code(code, pack);
		if (!decoded.ok)
		{
			summary.error = decoded.error;
			return summary;
		}

		const int max_copies = std::max(1, pack.max_copies_per_card);
		const int deck_cap = max_total_deck_cards(pack);
		summary.entries.reserve(decoded.entries.size());

		for (const DeckEntry& entry : decoded.entries)
		{
			const rules::CardDef* card = find_card(pack, entry.card_id);
			if (card == nullptr || card->is_token)
			{
				summary.error = "Deck code references invalid card '" + entry.card_id + "'.";
				summary.entries.clear();
				summary.total_imported = 0;
				summary.clamped_copies = 0;
				summary.missing_cards = 0;
				return summary;
			}

			const int remaining = std::max(0, deck_cap - summary.total_imported);
			if (is_unlimited_land(*card))
			{
				const int allowed = std::min(entry.count, std::min(deck_cap, remaining));
				if (allowed < entry.count)
				{
					summary.clamped_copies += (entry.count - allowed);
				}
				if (allowed > 0)
				{
					summary.entries.push_back(DeckEntry{ entry.card_id, allowed });
					summary.total_imported += allowed;
				}
				continue;
			}

			const int owned = std::max(0, owned_card_count(save, pack, entry.card_id));
			const int allowed = std::min(entry.count, std::min(std::min(owned, max_copies), remaining));
			if (allowed < entry.count)
			{
				summary.clamped_copies += (entry.count - allowed);
			}
			if (allowed == 0)
			{
				++summary.missing_cards;
				continue;
			}

			summary.entries.push_back(DeckEntry{ entry.card_id, allowed });
			summary.total_imported += allowed;
		}

		summary.ok = true;
		return summary;
	}
}
