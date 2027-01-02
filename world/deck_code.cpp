#include "world/deck_code.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>

namespace manaclub::world
{
	namespace
	{
		inline constexpr std::string_view deck_code_prefix_v1 = "MC1";
		inline constexpr std::string_view deck_code_prefix_v2 = "MC2";
		inline constexpr std::uint64_t deck_code_v2_flag_name = 1ULL;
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

		std::size_t utf8_sequence_length(std::uint8_t lead) noexcept
		{
			if (lead < 0x80u)
			{
				return 1u;
			}
			if (lead >= 0xC2u && lead <= 0xDFu)
			{
				return 2u;
			}
			if (lead >= 0xE0u && lead <= 0xEFu)
			{
				return 3u;
			}
			if (lead >= 0xF0u && lead <= 0xF4u)
			{
				return 4u;
			}
			return 0u;
		}

		bool utf8_valid_second(std::uint8_t lead, std::uint8_t byte) noexcept
		{
			switch (lead)
			{
			case 0xE0u: return byte >= 0xA0u && byte <= 0xBFu;
			case 0xEDu: return byte >= 0x80u && byte <= 0x9Fu;
			case 0xF0u: return byte >= 0x90u && byte <= 0xBFu;
			case 0xF4u: return byte >= 0x80u && byte <= 0x8Fu;
			default:    return byte >= 0x80u && byte <= 0xBFu;
			}
		}

		bool is_valid_utf8_char_at(
			std::string_view text,
			std::size_t pos,
			std::size_t& out_len) noexcept
		{
			if (pos >= text.size())
			{
				return false;
			}
			const std::uint8_t lead = static_cast<std::uint8_t>(static_cast<unsigned char>(text[pos]));
			const std::size_t len = utf8_sequence_length(lead);
			if (len == 0u || len > text.size() - pos)
			{
				return false;
			}
			if (len == 1u)
			{
				out_len = 1u;
				return true;
			}
			const std::uint8_t second =
				static_cast<std::uint8_t>(static_cast<unsigned char>(text[pos + 1u]));
			if (!utf8_valid_second(lead, second))
			{
				return false;
			}
			for (std::size_t i = 2u; i < len; ++i)
			{
				const std::uint8_t cont =
					static_cast<std::uint8_t>(static_cast<unsigned char>(text[pos + i]));
				if ((cont & 0xC0u) != 0x80u)
				{
					return false;
				}
			}
			out_len = len;
			return true;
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

	namespace
	{
		std::map<std::size_t, std::uint64_t> collect_merged_indices(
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
			return merged;
		}

		std::string finalize_deck_code(
			std::string_view prefix,
			std::string_view pack_id,
			const std::vector<std::uint8_t>& payload_bytes)
		{
			const std::string payload_b64 = encode_base64url(payload_bytes);

			std::string body;
			body.reserve(prefix.size() + 1u + pack_id.size() + 1u + payload_b64.size());
			body.append(prefix);
			body.push_back(':');
			body.append(pack_id);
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

		bool decode_entry_pairs(
			const std::vector<std::uint8_t>& payload_bytes,
			std::size_t& offset,
			const PackData& pack,
			int max_total,
			const char* section_label,
			std::optional<std::uint64_t> fixed_pair_count,
			std::vector<DeckEntry>& out_entries,
			std::string& out_error)
		{
			const std::uint64_t cap_u64 = static_cast<std::uint64_t>(max_total);
			std::int64_t total_cards = 0;
			std::map<std::size_t, int> merged;
			std::uint64_t read_pairs = 0;

			while (fixed_pair_count.has_value()
				? (read_pairs < *fixed_pair_count)
				: (offset < payload_bytes.size()))
			{
				std::uint64_t raw_index = 0;
				std::uint64_t raw_count = 0;
				if (!read_varint(payload_bytes, offset, raw_index) ||
					!read_varint(payload_bytes, offset, raw_count))
				{
					out_error = "Truncated or invalid varint in deck code payload.";
					return false;
				}
				if (raw_index >= static_cast<std::uint64_t>(pack.cards.size()))
				{
					out_error = "Deck code references out-of-range card index " +
						std::to_string(raw_index) + ".";
					return false;
				}
				const std::size_t card_index = static_cast<std::size_t>(raw_index);
				const rules::CardDef& card = pack.cards[card_index];
				if (card.is_token)
				{
					out_error = "Deck code references invalid token card '" + card.id + "'.";
					return false;
				}
				if (raw_count == 0u || raw_count > cap_u64)
				{
					out_error = "Deck code contains invalid count for card '" + card.id + "'.";
					return false;
				}
				const int add = static_cast<int>(raw_count);
				if (total_cards + add > max_total)
				{
					out_error = std::string("Deck code ") + section_label +
						" exceeds maximum total card count (" +
						std::to_string(max_total) + ").";
					return false;
				}
				total_cards += add;
				merged[card_index] += add;
				++read_pairs;
			}

			out_entries.clear();
			out_entries.reserve(merged.size());
			for (const auto& [card_index, count] : merged)
			{
				out_entries.push_back(DeckEntry{ pack.cards[card_index].id, count });
			}
			return true;
		}
	}

	std::string encode_deck_code(
		const PackData& pack,
		const std::vector<DeckEntry>& entries)
	{
		const std::map<std::size_t, std::uint64_t> merged = collect_merged_indices(pack, entries);
		std::vector<std::uint8_t> payload_bytes;
		payload_bytes.reserve(merged.size() * 3u);
		for (const auto& [card_index, count] : merged)
		{
			append_varint(payload_bytes, static_cast<std::uint64_t>(card_index));
			append_varint(payload_bytes, count);
		}
		return finalize_deck_code(deck_code_prefix_v1, pack.id, payload_bytes);
	}

	std::string encode_deck_code(
		const PackData& pack,
		const CustomDeck& deck)
	{
		return encode_deck_code_v2(
			pack,
			deck.entries,
			deck.sideboard,
			DeckCodeMetadata{ deck.name });
	}

	std::string encode_deck_code_v2(
		const PackData& pack,
		const std::vector<DeckEntry>& entries,
		const std::vector<DeckEntry>& sideboard,
		const DeckCodeMetadata& metadata)
	{
		const std::map<std::size_t, std::uint64_t> main_merged = collect_merged_indices(pack, entries);
		const std::map<std::size_t, std::uint64_t> sb_merged = collect_merged_indices(pack, sideboard);

		std::string clean_name;
		std::size_t name_pos = 0u;
		while (name_pos < metadata.name.size())
		{
			const std::uint8_t uch =
				static_cast<std::uint8_t>(static_cast<unsigned char>(metadata.name[name_pos]));
			if (uch < 0x20u || uch == 0x7Fu)
			{
				++name_pos;
				continue;
			}
			std::size_t seq_len = 0u;
			if (!is_valid_utf8_char_at(metadata.name, name_pos, seq_len))
			{
				++name_pos;
				continue;
			}
			if (clean_name.size() + seq_len > max_deck_code_name_bytes)
			{
				break;
			}
			clean_name.append(metadata.name, name_pos, seq_len);
			name_pos += seq_len;
		}

		std::vector<std::uint8_t> payload_bytes;
		payload_bytes.reserve(4u + (main_merged.size() + sb_merged.size()) * 3u + clean_name.size());
		append_varint(payload_bytes, static_cast<std::uint64_t>(main_merged.size()));
		for (const auto& [card_index, count] : main_merged)
		{
			append_varint(payload_bytes, static_cast<std::uint64_t>(card_index));
			append_varint(payload_bytes, count);
		}
		append_varint(payload_bytes, static_cast<std::uint64_t>(sb_merged.size()));
		for (const auto& [card_index, count] : sb_merged)
		{
			append_varint(payload_bytes, static_cast<std::uint64_t>(card_index));
			append_varint(payload_bytes, count);
		}
		const std::uint64_t flags = clean_name.empty() ? 0ULL : deck_code_v2_flag_name;
		append_varint(payload_bytes, flags);
		if ((flags & deck_code_v2_flag_name) != 0ULL)
		{
			append_varint(payload_bytes, static_cast<std::uint64_t>(clean_name.size()));
			for (const char ch : clean_name)
			{
				payload_bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
			}
		}
		return finalize_deck_code(deck_code_prefix_v2, pack.id, payload_bytes);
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
					result.error = "Invalid deck code format (expected MC1/MC2:<pack_id>:<payload>:<crc32>).";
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

		if (parts[0] == deck_code_prefix_v1)
		{
			result.version = 1;
		}
		else if (parts[0] == deck_code_prefix_v2)
		{
			result.version = 2;
		}
		else
		{
			result.error = "Invalid deck code prefix (expected MC1 or MC2).";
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
		std::size_t offset = 0;

		if (result.version == 1)
		{
			if (!decode_entry_pairs(
				payload_bytes, offset, pack, deck_cap, "maindeck",
				std::nullopt, result.entries, result.error))
			{
				return result;
			}
			result.ok = true;
			return result;
		}

		// MC2 payload decoding: main_count, main pairs, sb_count, sb pairs, flags, [name].
		std::uint64_t main_pairs = 0;
		if (!read_varint(payload_bytes, offset, main_pairs) ||
			main_pairs > static_cast<std::uint64_t>(deck_cap))
		{
			result.error = "Invalid MC2 maindeck entry count.";
			return result;
		}
		if (!decode_entry_pairs(
			payload_bytes, offset, pack, deck_cap, "maindeck",
			main_pairs, result.entries, result.error))
		{
			return result;
		}

		std::uint64_t sb_pairs = 0;
		if (!read_varint(payload_bytes, offset, sb_pairs) ||
			sb_pairs > static_cast<std::uint64_t>(max_sideboard_cards))
		{
			result.error = "Invalid MC2 sideboard entry count.";
			return result;
		}
		if (!decode_entry_pairs(
			payload_bytes, offset, pack, static_cast<int>(max_sideboard_cards), "sideboard",
			sb_pairs, result.sideboard, result.error))
		{
			return result;
		}

		std::uint64_t flags = 0;
		if (!read_varint(payload_bytes, offset, flags))
		{
			result.error = "Truncated MC2 metadata flags.";
			return result;
		}
		if ((flags & ~deck_code_v2_flag_name) != 0ULL)
		{
			result.error = "Unsupported MC2 metadata flags.";
			return result;
		}
		if ((flags & deck_code_v2_flag_name) != 0ULL)
		{
			std::uint64_t name_len = 0;
			if (!read_varint(payload_bytes, offset, name_len) ||
				name_len > max_deck_code_name_bytes ||
				static_cast<std::size_t>(name_len) > payload_bytes.size() - offset)
			{
				result.error = "Invalid MC2 deck name length.";
				return result;
			}
			std::string name;
			name.reserve(static_cast<std::size_t>(name_len));
			for (std::uint64_t i = 0; i < name_len; ++i)
			{
				const std::uint8_t byte = payload_bytes[offset++];
				if (byte < 0x20u || byte == 0x7Fu)
				{
					result.error = "Invalid control character in MC2 deck name.";
					return result;
				}
				name.push_back(static_cast<char>(byte));
			}
			std::size_t utf8_pos = 0u;
			while (utf8_pos < name.size())
			{
				std::size_t seq_len = 0u;
				if (!is_valid_utf8_char_at(name, utf8_pos, seq_len))
				{
					result.error = "Invalid UTF-8 sequence in MC2 deck name.";
					return result;
				}
				utf8_pos += seq_len;
			}
			result.metadata.name = std::move(name);
		}
		if (offset != payload_bytes.size())
		{
			result.error = "Unexpected trailing bytes in MC2 payload.";
			return result;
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

		summary.metadata = decoded.metadata;
		const int max_copies = std::max(1, pack.max_copies_per_card);
		const int deck_cap = max_total_deck_cards(pack);
		summary.entries.reserve(decoded.entries.size());
		summary.sideboard.reserve(decoded.sideboard.size());

		std::map<std::string, int> used_non_basic;
		std::set<std::string_view> missing_card_ids;

		const auto clamp_section = [&](
			const std::vector<DeckEntry>& source,
			int section_cap,
			std::vector<DeckEntry>& dest,
			int& section_imported) -> bool
		{
			for (const DeckEntry& entry : source)
			{
				const rules::CardDef* card = find_card(pack, entry.card_id);
				if (card == nullptr || card->is_token)
				{
					summary.error = "Deck code references invalid card '" + entry.card_id + "'.";
					summary.entries.clear();
					summary.sideboard.clear();
					summary.total_imported = 0;
					summary.sideboard_imported = 0;
					summary.clamped_copies = 0;
					summary.missing_cards = 0;
					return false;
				}

				const int remaining_section = std::max(0, section_cap - section_imported);
				if (is_unlimited_land(*card))
				{
					const int allowed = std::min(entry.count, remaining_section);
					if (allowed < entry.count)
					{
						summary.clamped_copies += (entry.count - allowed);
					}
					if (allowed > 0)
					{
						dest.push_back(DeckEntry{ entry.card_id, allowed });
						section_imported += allowed;
					}
					continue;
				}

				const int owned = std::max(0, owned_card_count(save, pack, entry.card_id));
				const int already_used = used_non_basic[entry.card_id];
				const int limit = std::max(0, std::min(owned, max_copies) - already_used);
				const int allowed = std::min(entry.count, std::min(limit, remaining_section));
				if (allowed < entry.count)
				{
					summary.clamped_copies += (entry.count - allowed);
				}
				if (allowed == 0)
				{
					if (owned == 0 && missing_card_ids.insert(entry.card_id).second)
					{
						++summary.missing_cards;
					}
					continue;
				}

				used_non_basic[entry.card_id] = already_used + allowed;
				dest.push_back(DeckEntry{ entry.card_id, allowed });
				section_imported += allowed;
			}
			return true;
		};

		if (!clamp_section(decoded.entries, deck_cap, summary.entries, summary.total_imported))
		{
			return summary;
		}
		if (!clamp_section(
			decoded.sideboard,
			static_cast<int>(max_sideboard_cards),
			summary.sideboard,
			summary.sideboard_imported))
		{
			return summary;
		}

		summary.ok = true;
		return summary;
	}
}
