#include "game/pack_loader.h"
#include "game/resume_io.h"
#include "game/save_io.h"
#if defined(MANACLUB_FUZZ_ZIP_IMPORT)
#include "game/zip_import.h"
#endif
#include "rules/ai.h"
#include "rules/match.h"
#include "world/campaign.h"
#include "world/deck_code.h"
#include "world/pack.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <vector>

#if !defined(MANACLUB_LIBFUZZER_HARNESS)
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
#endif

namespace
{
	using namespace manaclub;

#if !defined(MANACLUB_LIBFUZZER_HARNESS)
	inline constexpr std::string_view k_b64url_alphabet =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
	inline constexpr std::string_view k_hex_digits = "0123456789abcdef";
#endif

	class TempPackDir
	{
	public:
		explicit TempPackDir(std::string_view label)
		{
			static std::atomic<std::uint64_t> counter{ 0 };
			const std::uint64_t id = counter.fetch_add(1, std::memory_order_relaxed);
			path_ = std::filesystem::temp_directory_path() /
				("manaclub_adv_fuzz_" + std::string(label) + "_" + std::to_string(id));
			std::error_code ec;
			std::filesystem::remove_all(path_, ec);
			ec.clear();
			std::filesystem::create_directories(path_, ec);
		}

		~TempPackDir()
		{
			std::error_code ec;
			std::filesystem::remove_all(path_, ec);
		}

		TempPackDir(const TempPackDir&) = delete;
		TempPackDir& operator=(const TempPackDir&) = delete;

		const std::filesystem::path& path() const noexcept
		{
			return path_;
		}

		bool write_file(std::string_view rel_path, std::string_view content) const
		{
			const std::filesystem::path full = path_ / rel_path;
			std::error_code ec;
			std::filesystem::create_directories(full.parent_path(), ec);
			std::ofstream out(full, std::ios::binary | std::ios::trunc);
			if (!out.is_open())
			{
				return false;
			}
			out.write(content.data(), static_cast<std::streamsize>(content.size()));
			out.flush();
			return out.good();
		}

		void remove_entry(std::string_view rel_path) const noexcept
		{
			std::error_code ec;
			std::filesystem::remove_all(path_ / rel_path, ec);
		}

	private:
		std::filesystem::path path_;
	};

#if !defined(MANACLUB_LIBFUZZER_HARNESS) || defined(MANACLUB_FUZZ_ZIP_IMPORT)
	constexpr std::array<std::uint32_t, 256> make_crc32_table() noexcept
	{
		std::array<std::uint32_t, 256> table{};
		for (std::uint32_t i = 0u; i < 256u; ++i)
		{
			std::uint32_t val = i;
			for (int bit = 0; bit < 8; ++bit)
			{
				val = ((val & 1u) != 0u) ? ((val >> 1u) ^ 0xEDB88320u) : (val >> 1u);
			}
			table[i] = val;
		}
		return table;
	}

	inline constexpr std::array<std::uint32_t, 256> k_crc32_table = make_crc32_table();
#endif

#if !defined(MANACLUB_LIBFUZZER_HARNESS)
	struct DeterministicRng
	{
		std::uint64_t state = 0xD1B54A32D192ED03ULL;

		std::uint64_t next() noexcept
		{
			std::uint64_t x = state;
			x ^= x << 13u;
			x ^= x >> 7u;
			x ^= x << 17u;
			state = x;
			return x;
		}

		std::size_t index(std::size_t bound) noexcept
		{
			if (bound == 0u)
			{
				return 0u;
			}
			return static_cast<std::size_t>(next() % bound);
		}
	};

	std::uint32_t crc32_of(std::string_view data) noexcept
	{
		std::uint32_t crc = 0xFFFFFFFFu;
		for (const char ch : data)
		{
			const std::uint8_t byte = static_cast<std::uint8_t>(static_cast<unsigned char>(ch));
			crc = (crc >> 8u) ^ k_crc32_table[(crc ^ byte) & 0xFFu];
		}
		return crc ^ 0xFFFFFFFFu;
	}

	std::string format_crc32_hex(std::uint32_t crc)
	{
		std::string hex(8, '0');
		for (std::size_t i = 0; i < 8u; ++i)
		{
			hex[i] = k_hex_digits[(crc >> ((7u - i) * 4u)) & 0x0Fu];
		}
		return hex;
	}

	std::string encode_b64url(const std::vector<std::uint8_t>& bytes)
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
			out.push_back(k_b64url_alphabet[(triple >> 18u) & 0x3Fu]);
			out.push_back(k_b64url_alphabet[(triple >> 12u) & 0x3Fu]);
			if (rem > 1u)
			{
				out.push_back(k_b64url_alphabet[(triple >> 6u) & 0x3Fu]);
			}
			if (rem > 2u)
			{
				out.push_back(k_b64url_alphabet[triple & 0x3Fu]);
			}
		}
		return out;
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

	std::string build_signed_deck_code(
		std::string_view prefix,
		std::string_view pack_id,
		const std::vector<std::uint8_t>& payload)
	{
		std::string body;
		body.append(prefix);
		body.push_back(':');
		body.append(pack_id);
		body.push_back(':');
		body.append(encode_b64url(payload));
		const std::uint32_t crc = crc32_of(body);
		body.push_back(':');
		body.append(format_crc32_hex(crc));
		return body;
	}
#endif

	void write_minimal_valid_pack(const TempPackDir& dir, std::string_view pack_id = "adv_pack")
	{
		for (const std::string_view optional_file : {
				"boosters.json",
				"puzzles.json",
				"achievements.json",
				"bounties.json",
				"quests.json",
				"rivals.json",
				"tutorial.json" })
		{
			dir.remove_entry(optional_file);
		}
		dir.write_file("pack.json",
			std::string("{\n"
				"  \"schema_version\": 1,\n"
				"  \"id\": \"") + std::string(pack_id) + "\",\n"
				"  \"display_name\": \"Adversarial Pack\",\n"
				"  \"currency_name\": \"Coins\",\n"
				"  \"min_deck_size\": 4,\n"
				"  \"max_copies_per_card\": 4,\n"
				"  \"starter_decks\": [\"starter_one\"]\n"
				"}\n");
		dir.write_file("palette.json", R"({
  "name": "Adv Palette",
  "max_colors": 16,
  "bg_hex": "101018",
  "panel_hex": "202030",
  "border_hex": "404060",
  "accent_hex": "d0a040",
  "text_hex": "f0f0f8"
})");
		dir.write_file("cards.json", R"({
  "cards": [
    { "id": "land_w", "name": "Adv Plains", "cost": "0", "type": "land", "produces": "W" },
    { "id": "unit_w", "name": "Adv Guard", "cost": "1W", "type": "creature", "power": 2, "toughness": 2 }
  ]
})");
		dir.write_file("decks.json", R"({
  "decks": [
    {
      "id": "starter_one",
      "name": "Starter One",
      "cards": [
        { "card_id": "land_w", "count": 2 },
        { "card_id": "unit_w", "count": 2 }
      ]
    }
  ]
})");
		dir.write_file("clubs.json", R"({
  "clubs": [
    {
      "id": "hall_one",
      "name": "Hall One",
      "badge_name": "First Crest",
      "npcs": [
        {
          "id": "npc_one",
          "name": "Rowan",
          "title": "Host",
          "deck_id": "starter_one",
          "greeting": "Ready?",
          "reward_currency": 25
        }
      ]
    }
  ]
})");
	}

#if !defined(MANACLUB_LIBFUZZER_HARNESS)
	std::string mutate_string(const std::string& seed, DeterministicRng& rng)
	{
		if (seed.empty())
		{
			return std::string(1, '\0');
		}
		std::string out = seed;
		const std::size_t op = rng.index(6u);
		if (op == 0u)
		{
			out.resize(rng.index(out.size() + 1u));
		}
		else if (op == 1u)
		{
			const std::size_t pos = rng.index(out.size());
			out[pos] = static_cast<char>(rng.next() & 0xFFu);
		}
		else if (op == 2u)
		{
			const std::size_t pos = rng.index(out.size());
			out[pos] = '\0';
		}
		else if (op == 3u)
		{
			const std::size_t pos = rng.index(out.size());
			out.insert(pos, 1u, static_cast<char>(rng.next() & 0xFFu));
		}
		else if (op == 4u)
		{
			const std::size_t pos = rng.index(out.size());
			out.replace(pos, std::min<std::size_t>(4u, out.size() - pos), "2147483647");
		}
		else
		{
			const std::size_t depth = 35u + rng.index(40u);
			out = std::string(depth, '{') + out + std::string(depth, '}');
		}
		return out;
	}
#endif

	bool try_parse_and_sanitize_save(
		std::string_view input,
		const world::PackData& pack,
		world::CampaignSave* out_save = nullptr)
	{
		try
		{
			world::CampaignSave save = game::parse_campaign_save(input, "adversarial_save.json");
			world::sanitize_save(save, pack);
			if (out_save != nullptr)
			{
				*out_save = std::move(save);
			}
			return true;
		}
		catch (const std::bad_alloc&)
		{
			std::abort();
		}
		catch (const std::exception&)
		{
			return false;
		}
	}

	bool try_parse_and_validate_resume(std::string_view input, const world::PackData& pack)
	{
		try
		{
			const game::ResumeSnapshot snap =
				game::parse_resume_snapshot(input, "adversarial_resume.json");
			game::validate_resume_snapshot(snap, pack);
			return true;
		}
		catch (const std::bad_alloc&)
		{
			std::abort();
		}
		catch (const std::exception&)
		{
			return false;
		}
	}

	bool try_load_pack(const std::string& dir)
	{
		try
		{
			(void)game::load_pack_from_directory(dir);
			return true;
		}
		catch (const std::bad_alloc&)
		{
			std::abort();
		}
		catch (const std::exception&)
		{
			return false;
		}
	}

	void check_deck_code_no_throw(
		std::string_view code,
		const world::CampaignSave& save,
		const world::PackData& pack)
	{
		try
		{
			(void)world::decode_deck_code(code, pack);
			(void)world::import_deck_code_clamped(code, save, pack);
		}
		catch (const std::bad_alloc&)
		{
			std::abort();
		}
		catch (const std::exception&)
		{
			std::abort();
		}
	}

#if !defined(MANACLUB_LIBFUZZER_HARNESS)
	game::ResumeSnapshot make_valid_resume_snapshot(const world::PackData& pack)
	{
		game::ResumeSnapshot snap;
		snap.schema_version = game::current_resume_schema_version;
		snap.pack_id = pack.id;

		const std::string starter_id = pack.starter_deck_ids.front();
		const world::DeckDef* starter = world::find_deck(pack, starter_id);
		const std::vector<std::string> deck_cards =
			starter != nullptr ? world::expand_deck(*starter) : std::vector<std::string>{};

		game::DuelResumeContext ctx;
		ctx.kind = game::DuelResumeKind::campaign;
		ctx.club_id = pack.clubs.front().id;
		ctx.npc = pack.clubs.front().npcs.front();
		ctx.seed = 42u;
		ctx.ai_tier = rules::AiDifficulty::veteran;
		ctx.player_deck_name = "Starter";
		ctx.player_deck_cards = deck_cards;
		ctx.opp_deck_cards = deck_cards;
		snap.duel_context = ctx;

		snap.match_state = rules::create_match(
			deck_cards,
			deck_cards,
			42u,
			pack.max_creature_slots,
			pack.max_support_slots);
		return snap;
	}
#endif

	std::vector<std::string> expand_pack_deck(
		const world::PackData& pack,
		std::string_view deck_id)
	{
		std::vector<std::string> out;
		const world::DeckDef* def = world::find_deck(pack, deck_id);
		if (def == nullptr)
		{
			return out;
		}
		for (const world::DeckEntry& e : def->entries)
		{
			out.insert(out.end(), static_cast<std::size_t>(std::max(0, e.count)), e.card_id);
		}
		return out;
	}

	void fuzz_match_command_replay(
		std::string_view payload,
		const world::PackData& pack,
		const rules::CardCatalog& catalog)
	{
		if (pack.starter_deck_ids.empty())
		{
			return;
		}
		const std::vector<std::string> d0 = expand_pack_deck(pack, pack.starter_deck_ids.front());
		const std::vector<std::string> d1 = expand_pack_deck(pack, pack.starter_deck_ids.back());
		if (d0.empty() || d1.empty())
		{
			return;
		}

		std::uint64_t seed = 0xC0FFEE11ULL;
		for (std::size_t i = 0; i < std::min<std::size_t>(payload.size(), 8u); ++i)
		{
			seed = (seed << 8u) | static_cast<std::uint64_t>(static_cast<unsigned char>(payload[i]));
		}

		rules::MatchState initial = rules::create_match(
			d0, d1, seed, pack.max_creature_slots, pack.max_support_slots);
		if (!payload.empty() && (static_cast<unsigned char>(payload[0]) & 0x01u) != 0u)
		{
			// Seed post-mulligan state on half of inputs so random command
			// streams reach main-phase, stack, and combat execution readily.
			(void)rules::keep_hand(initial, 0);
			(void)rules::keep_hand(initial, 1);
		}

		constexpr std::size_t k_stride = 10u;
		constexpr std::size_t k_max_cmds = 64u;
		std::vector<rules::MatchCommand> commands;
		const std::size_t available = payload.size() / k_stride;
		const std::size_t count = std::min(available, k_max_cmds);
		commands.reserve(count);

		auto byte_at = [&](std::size_t idx) noexcept -> std::uint8_t
		{
			return static_cast<std::uint8_t>(static_cast<unsigned char>(payload[idx]));
		};

		for (std::size_t i = 0; i < count; ++i)
		{
			const std::size_t base = i * k_stride;
			rules::MatchCommand cmd;
			cmd.command_seq = static_cast<std::uint64_t>(i + 1u);
			cmd.turn_number = static_cast<int>(byte_at(base + 0u) % 8u) + 1;
			cmd.phase = static_cast<rules::Phase>(byte_at(base + 1u) % 12u);
			cmd.kind = static_cast<rules::CommandKind>(byte_at(base + 2u) % 25u);
			cmd.player = static_cast<int>(byte_at(base + 3u) % 4u) - 1; // exercises -1, 0, 1, 2
			cmd.zone_index = static_cast<std::size_t>(byte_at(base + 4u) % 16u);
			cmd.permanent_id = static_cast<int>(byte_at(base + 5u)) - 4;
			cmd.secondary_permanent_id = static_cast<int>(byte_at(base + 6u)) - 4;
			cmd.ability_index = static_cast<std::size_t>(byte_at(base + 7u) % 6u);
			cmd.target.kind = static_cast<rules::TargetKind>(byte_at(base + 8u) % 5u);
			cmd.target.id = static_cast<int>(byte_at(base + 9u)) - 4;
			cmd.cast_options.target = cmd.target;
			cmd.cast_options.chosen_x = static_cast<int>(byte_at(base + 7u) % 6u) - 1;
			cmd.cast_options.chosen_mode = static_cast<int>(byte_at(base + 8u) % 5u) - 1;
			if ((byte_at(base + 9u) & 0x01u) != 0u)
			{
				cmd.mana_color = static_cast<rules::ManaColor>(byte_at(base + 4u) % 5u);
			}
			cmd.flag = (byte_at(base + 0u) & 0x01u) != 0u;
			cmd.target_phase = static_cast<rules::Phase>(byte_at(base + 6u) % 12u);
			cmd.own_turn = (byte_at(base + 1u) & 0x01u) != 0u;
			cmd.auto_pass_mode = static_cast<rules::AutoPassMode>(byte_at(base + 2u) % 3u);
			if (cmd.kind == rules::CommandKind::declare_attackers && (byte_at(base + 5u) & 0x03u) != 0u)
			{
				cmd.attacker_ids = { cmd.permanent_id, cmd.secondary_permanent_id };
			}
			else if (cmd.kind == rules::CommandKind::declare_blockers && (byte_at(base + 5u) & 0x03u) != 0u)
			{
				cmd.blocks = { rules::BlockAssignment{ cmd.permanent_id, cmd.secondary_permanent_id } };
			}
			else if (cmd.kind == rules::CommandKind::order_blockers && (byte_at(base + 5u) & 0x03u) != 0u)
			{
				cmd.ordered_blocker_ids = { cmd.permanent_id, cmd.secondary_permanent_id };
			}
			commands.push_back(std::move(cmd));
		}

		try
		{
			rules::MatchState replayed;
			const rules::ReplayResult res =
				rules::replay_commands(initial, catalog, commands, replayed, true);
			std::string inv_err;
			if (res.error.find("Invariant violation") != std::string::npos ||
				res.error.find("invariant violation") != std::string::npos ||
				!rules::check_match_invariants(replayed, catalog, &inv_err))
			{
				std::abort();
			}
		}
		catch (const std::bad_alloc&)
		{
			std::abort();
		}
		catch (const std::exception&)
		{
			// Non-OOM rejections must not abort; invariant violations above always abort.
		}
	}

#if defined(MANACLUB_FUZZ_ZIP_IMPORT)
	std::uint32_t crc32_bytes(const std::vector<std::uint8_t>& bytes) noexcept
	{
		std::uint32_t crc = 0xFFFFFFFFu;
		for (const std::uint8_t byte : bytes)
		{
			crc = (crc >> 8u) ^ k_crc32_table[(crc ^ byte) & 0xFFu];
		}
		return crc ^ 0xFFFFFFFFu;
	}

	std::uint32_t adler32_bytes(const std::vector<std::uint8_t>& bytes) noexcept
	{
		std::uint32_t s1 = 1u;
		std::uint32_t s2 = 0u;
		for (const std::uint8_t byte : bytes)
		{
			s1 = (s1 + byte) % 65521u;
			s2 = (s2 + s1) % 65521u;
		}
		return (s2 << 16u) | s1;
	}

	void append_u16_le(std::vector<std::uint8_t>& out, std::uint16_t val)
	{
		out.push_back(static_cast<std::uint8_t>(val & 0xFFu));
		out.push_back(static_cast<std::uint8_t>((val >> 8u) & 0xFFu));
	}

	void append_u32_le(std::vector<std::uint8_t>& out, std::uint32_t val)
	{
		out.push_back(static_cast<std::uint8_t>(val & 0xFFu));
		out.push_back(static_cast<std::uint8_t>((val >> 8u) & 0xFFu));
		out.push_back(static_cast<std::uint8_t>((val >> 16u) & 0xFFu));
		out.push_back(static_cast<std::uint8_t>((val >> 24u) & 0xFFu));
	}

	void append_u32_be(std::vector<std::uint8_t>& out, std::uint32_t val)
	{
		out.push_back(static_cast<std::uint8_t>((val >> 24u) & 0xFFu));
		out.push_back(static_cast<std::uint8_t>((val >> 16u) & 0xFFu));
		out.push_back(static_cast<std::uint8_t>((val >> 8u) & 0xFFu));
		out.push_back(static_cast<std::uint8_t>(val & 0xFFu));
	}

	std::vector<std::uint8_t> to_zip_bytes(std::string_view text)
	{
		if (text.empty())
		{
			return {};
		}
		return std::vector<std::uint8_t>(
			reinterpret_cast<const std::uint8_t*>(text.data()),
			reinterpret_cast<const std::uint8_t*>(text.data()) + text.size());
	}

	std::vector<std::uint8_t> deflate_store_raw(const std::vector<std::uint8_t>& input)
	{
		std::vector<std::uint8_t> out;
		std::size_t offset = 0u;
		do
		{
			const std::size_t chunk = std::min<std::size_t>(65535u, input.size() - offset);
			const bool is_final = (offset + chunk) >= input.size();
			out.push_back(is_final ? 0x01u : 0x00u);
			const auto block_len = static_cast<std::uint16_t>(chunk);
			const auto block_nlen = static_cast<std::uint16_t>(~block_len);
			append_u16_le(out, block_len);
			append_u16_le(out, block_nlen);
			out.insert(
				out.end(),
				input.begin() + static_cast<std::ptrdiff_t>(offset),
				input.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
			offset += chunk;
		} while (offset < input.size());
		return out;
	}

	std::vector<std::uint8_t> deflate_fixed_huffman(const std::vector<std::uint8_t>& input)
	{
		std::vector<std::uint8_t> out;
		std::uint32_t bit_buf = 0u;
		int bit_count = 0;

		const auto write_bits_lsb = [&](std::uint32_t bits, int count)
		{
			bit_buf |= (bits << static_cast<unsigned>(bit_count));
			bit_count += count;
			while (bit_count >= 8)
			{
				out.push_back(static_cast<std::uint8_t>(bit_buf & 0xFFu));
				bit_buf >>= 8u;
				bit_count -= 8;
			}
		};

		const auto write_huff_msb = [&](std::uint32_t code, int length)
		{
			for (int bit = length - 1; bit >= 0; --bit)
			{
				write_bits_lsb((code >> static_cast<unsigned>(bit)) & 1u, 1);
			}
		};

		// BFINAL=1 (1 bit), BTYPE=01 fixed Huffman (2 bits, LSB-first).
		write_bits_lsb(1u, 1);
		write_bits_lsb(1u, 2);

		for (const std::uint8_t byte : input)
		{
			if (byte <= 143u)
			{
				write_huff_msb(0x30u + byte, 8);
			}
			else
			{
				write_huff_msb(0x190u + static_cast<std::uint32_t>(byte - 144u), 9);
			}
		}
		write_huff_msb(0u, 7);

		if (bit_count > 0)
		{
			out.push_back(static_cast<std::uint8_t>(bit_buf & 0xFFu));
		}
		return out;
	}

	void append_png_chunk(
		std::vector<std::uint8_t>& out,
		const char type[4],
		const std::vector<std::uint8_t>& chunk_data)
	{
		append_u32_be(out, static_cast<std::uint32_t>(chunk_data.size()));
		std::vector<std::uint8_t> crc_input;
		crc_input.reserve(4u + chunk_data.size());
		crc_input.insert(crc_input.end(), type, type + 4);
		crc_input.insert(crc_input.end(), chunk_data.begin(), chunk_data.end());
		out.insert(out.end(), crc_input.begin(), crc_input.end());
		append_u32_be(out, crc32_bytes(crc_input));
	}

	std::vector<std::uint8_t> make_zlib_stored(const std::vector<std::uint8_t>& raw)
	{
		std::vector<std::uint8_t> zstream;
		zstream.push_back(0x78u);
		zstream.push_back(0x01u);
		const std::vector<std::uint8_t> blocks = deflate_store_raw(raw);
		zstream.insert(zstream.end(), blocks.begin(), blocks.end());
		append_u32_be(zstream, adler32_bytes(raw));
		return zstream;
	}

	std::vector<std::uint8_t> make_fuzz_png(std::string_view body)
	{
		if (body.empty())
		{
			std::vector<std::uint8_t> png = { 137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u };
			const std::vector<std::uint8_t> ihdr = {
				0u, 0u, 0u, 1u, 0u, 0u, 0u, 1u, 8u, 3u, 0u, 0u, 0u
			};
			append_png_chunk(png, "IHDR", ihdr);
			append_png_chunk(png, "PLTE", { 16u, 24u, 32u });
			append_png_chunk(png, "IDAT", make_zlib_stored({ 0u, 0u }));
			append_png_chunk(png, "IEND", {});
			return png;
		}

		const auto byte_at = [&](std::size_t idx) noexcept -> std::uint8_t
		{
			return static_cast<std::uint8_t>(static_cast<unsigned char>(body[idx % body.size()]));
		};
		const std::uint8_t flags = byte_at(0u);
		const std::uint8_t png_mode = flags & 0x03u;
		if (png_mode == 0u)
		{
			return to_zip_bytes(body);
		}

		std::vector<std::uint8_t> png = { 137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u };
		if (png_mode == 1u)
		{
			static constexpr std::array<std::uint8_t, 5> k_bit_depths = { 1u, 2u, 4u, 8u, 16u };
			static constexpr std::array<std::uint8_t, 5> k_color_types = { 0u, 2u, 3u, 4u, 6u };
			const std::uint32_t width = ((flags & 0x10u) != 0u)
				? 4097u
				: (static_cast<std::uint32_t>(byte_at(1u) % 16u) + 1u);
			const std::uint32_t height = static_cast<std::uint32_t>(byte_at(2u) % 16u) + 1u;
			const std::uint8_t bit_depth = ((flags & 0x04u) != 0u)
				? byte_at(3u)
				: k_bit_depths[byte_at(3u) % k_bit_depths.size()];
			const std::uint8_t color_type = ((flags & 0x08u) != 0u)
				? byte_at(4u)
				: k_color_types[byte_at(4u) % k_color_types.size()];
			const std::uint8_t interlace = byte_at(5u) % 3u;

			std::vector<std::uint8_t> ihdr;
			append_u32_be(ihdr, width);
			append_u32_be(ihdr, height);
			ihdr.push_back(bit_depth);
			ihdr.push_back(color_type);
			ihdr.push_back(0u);
			ihdr.push_back(0u);
			ihdr.push_back(interlace);
			append_png_chunk(png, "IHDR", ihdr);

			if (color_type == 3u || (flags & 0x20u) != 0u)
			{
				const std::size_t pal_entries = static_cast<std::size_t>(byte_at(5u) % 16u) + 1u;
				std::vector<std::uint8_t> plte;
				plte.reserve(pal_entries * 3u);
				for (std::size_t k = 0u; k < pal_entries * 3u; ++k)
				{
					plte.push_back(byte_at(6u + k));
				}
				append_png_chunk(png, "PLTE", plte);
			}

			const std::string_view rest = (body.size() > 6u) ? body.substr(6u) : std::string_view{};
			const std::vector<std::uint8_t> idat_raw = to_zip_bytes(rest);
			const std::vector<std::uint8_t> idat = ((flags & 0x40u) != 0u)
				? idat_raw
				: make_zlib_stored(idat_raw);
			append_png_chunk(png, "IDAT", idat);
			append_png_chunk(png, "IEND", {});
			return png;
		}

		if (png_mode == 2u)
		{
			const std::uint32_t width = static_cast<std::uint32_t>(byte_at(1u) % 8u) + 1u;
			const std::uint32_t height = static_cast<std::uint32_t>(byte_at(2u) % 8u) + 1u;
			const std::size_t pal_entries = static_cast<std::size_t>(byte_at(3u)) + 1u;

			std::vector<std::uint8_t> ihdr;
			append_u32_be(ihdr, width);
			append_u32_be(ihdr, height);
			ihdr.push_back(8u);
			ihdr.push_back(3u);
			ihdr.push_back(0u);
			ihdr.push_back(0u);
			ihdr.push_back(0u);
			append_png_chunk(png, "IHDR", ihdr);

			std::vector<std::uint8_t> plte;
			plte.reserve(pal_entries * 3u);
			for (std::size_t k = 0u; k < pal_entries * 3u; ++k)
			{
				plte.push_back(byte_at(4u + k));
			}
			append_png_chunk(png, "PLTE", plte);

			if ((flags & 0x20u) != 0u)
			{
				const std::size_t trns_len = (static_cast<std::size_t>(byte_at(4u)) % pal_entries) + 1u;
				std::vector<std::uint8_t> trns;
				trns.reserve(trns_len);
				for (std::size_t k = 0u; k < trns_len; ++k)
				{
					trns.push_back(byte_at(5u + k));
				}
				append_png_chunk(png, "tRNS", trns);
			}

			std::vector<std::uint8_t> scanlines;
			scanlines.reserve(static_cast<std::size_t>(height) * (static_cast<std::size_t>(width) + 1u));
			std::size_t cursor = 6u;
			for (std::uint32_t y = 0u; y < height; ++y)
			{
				scanlines.push_back(0u);
				for (std::uint32_t x = 0u; x < width; ++x)
				{
					scanlines.push_back(static_cast<std::uint8_t>(byte_at(cursor++) % pal_entries));
				}
			}
			append_png_chunk(png, "IDAT", make_zlib_stored(scanlines));
			append_png_chunk(png, "IEND", {});
			return png;
		}

		// png_mode == 3: valid RGBA PNG up to 18x18 (324 pixels) to exercise <=256-color cap.
		const std::uint32_t width = static_cast<std::uint32_t>(byte_at(1u) % 18u) + 1u;
		const std::uint32_t height = static_cast<std::uint32_t>(byte_at(2u) % 18u) + 1u;
		std::vector<std::uint8_t> ihdr;
		append_u32_be(ihdr, width);
		append_u32_be(ihdr, height);
		ihdr.push_back(8u);
		ihdr.push_back(6u);
		ihdr.push_back(0u);
		ihdr.push_back(0u);
		ihdr.push_back(0u);
		append_png_chunk(png, "IHDR", ihdr);

		std::vector<std::uint8_t> scanlines;
		scanlines.reserve(static_cast<std::size_t>(height) * (static_cast<std::size_t>(width) * 4u + 1u));
		std::size_t cursor = 3u;
		for (std::uint32_t y = 0u; y < height; ++y)
		{
			scanlines.push_back(0u);
			for (std::uint32_t x = 0u; x < width; ++x)
			{
				scanlines.push_back(static_cast<std::uint8_t>(byte_at(cursor++) ^ static_cast<std::uint8_t>(x * 13u)));
				scanlines.push_back(static_cast<std::uint8_t>(byte_at(cursor++) ^ static_cast<std::uint8_t>(y * 17u)));
				scanlines.push_back(byte_at(cursor++));
				scanlines.push_back((flags & 0x20u) != 0u ? byte_at(cursor++) : 255u);
			}
		}
		append_png_chunk(png, "IDAT", make_zlib_stored(scanlines));
		append_png_chunk(png, "IEND", {});
		return png;
	}

	struct ZipFuzzEntry
	{
		std::string name;
		std::vector<std::uint8_t> bytes;
		std::uint16_t method = 0u;
		bool use_raw_payload = false;
		std::vector<std::uint8_t> raw_payload{};
		bool override_uncomp_size = false;
		std::uint32_t uncomp_size_override = 0u;
	};

	std::vector<std::uint8_t> build_fuzz_zip_archive(const std::vector<ZipFuzzEntry>& entries)
	{
		struct EntryMeta
		{
			std::uint32_t local_offset = 0u;
			std::uint32_t crc = 0u;
			std::uint32_t comp_size = 0u;
			std::uint32_t uncomp_size = 0u;
		};

		std::vector<std::uint8_t> zip;
		std::vector<EntryMeta> metas;
		metas.reserve(entries.size());

		for (const ZipFuzzEntry& entry : entries)
		{
			const std::vector<std::uint8_t> encoded = entry.use_raw_payload
				? entry.raw_payload
				: ((entry.method == 8u) ? deflate_fixed_huffman(entry.bytes) : entry.bytes);
			EntryMeta meta;
			meta.local_offset = static_cast<std::uint32_t>(zip.size());
			meta.crc = entry.bytes.empty() ? 0u : crc32_bytes(entry.bytes);
			meta.comp_size = static_cast<std::uint32_t>(encoded.size());
			meta.uncomp_size = entry.override_uncomp_size
				? entry.uncomp_size_override
				: static_cast<std::uint32_t>(entry.bytes.size());
			metas.push_back(meta);

			append_u32_le(zip, 0x04034b50u);
			append_u16_le(zip, 20u);
			append_u16_le(zip, 0u);
			append_u16_le(zip, entry.method);
			append_u16_le(zip, 0u);
			append_u16_le(zip, 0u);
			append_u32_le(zip, meta.crc);
			append_u32_le(zip, meta.comp_size);
			append_u32_le(zip, meta.uncomp_size);
			append_u16_le(zip, static_cast<std::uint16_t>(entry.name.size()));
			append_u16_le(zip, 0u);
			zip.insert(zip.end(), entry.name.begin(), entry.name.end());
			zip.insert(zip.end(), encoded.begin(), encoded.end());
		}

		const std::uint32_t cd_offset = static_cast<std::uint32_t>(zip.size());
		for (std::size_t idx = 0u; idx < entries.size(); ++idx)
		{
			const ZipFuzzEntry& entry = entries[idx];
			const EntryMeta& meta = metas[idx];
			append_u32_le(zip, 0x02014b50u);
			append_u16_le(zip, 0x0314u);
			append_u16_le(zip, 20u);
			append_u16_le(zip, 0u);
			append_u16_le(zip, entry.method);
			append_u16_le(zip, 0u);
			append_u16_le(zip, 0u);
			append_u32_le(zip, meta.crc);
			append_u32_le(zip, meta.comp_size);
			append_u32_le(zip, meta.uncomp_size);
			append_u16_le(zip, static_cast<std::uint16_t>(entry.name.size()));
			append_u16_le(zip, 0u);
			append_u16_le(zip, 0u);
			append_u16_le(zip, 0u);
			append_u16_le(zip, 0u);
			append_u32_le(zip, 0x8000u << 16u);
			append_u32_le(zip, meta.local_offset);
			zip.insert(zip.end(), entry.name.begin(), entry.name.end());
		}

		const std::uint32_t cd_size = static_cast<std::uint32_t>(zip.size()) - cd_offset;
		const auto entry_count = static_cast<std::uint16_t>(entries.size());
		append_u32_le(zip, 0x06054b50u);
		append_u16_le(zip, 0u);
		append_u16_le(zip, 0u);
		append_u16_le(zip, entry_count);
		append_u16_le(zip, entry_count);
		append_u32_le(zip, cd_size);
		append_u32_le(zip, cd_offset);
		append_u16_le(zip, 0u);
		return zip;
	}

	std::vector<ZipFuzzEntry> make_minimal_zip_pack_entries(
		std::string_view pack_id,
		std::string_view display_name,
		std::string_view prefix,
		bool deflate_some)
	{
		const std::string pack_json =
			"{\n"
			"  \"schema_version\": 1,\n"
			"  \"id\": \"" + std::string(pack_id) + "\",\n"
			"  \"display_name\": \"" + std::string(display_name) + "\",\n"
			"  \"currency_name\": \"Coins\",\n"
			"  \"min_deck_size\": 12,\n"
			"  \"max_copies_per_card\": 4,\n"
			"  \"starter_decks\": [\"starter_adv\"]\n"
			"}";
		constexpr std::string_view k_palette_json = R"({
  "name": "Adv Slate 256",
  "max_colors": 256,
  "bg_hex": "141824",
  "panel_hex": "22293b",
  "border_hex": "687a9c",
  "accent_hex": "f2c14e",
  "text_hex": "f4f1ea"
})";
		constexpr std::string_view k_cards_json = R"({
  "cards": [
    {
      "id": "adv_land",
      "name": "Adv Ridge",
      "cost": "",
      "type": "land",
      "rarity": "common",
      "subtypes": ["Basic", "Mountain"],
      "produces": "R",
      "rules_text": "Tap: Add R."
    },
    {
      "id": "adv_scout",
      "name": "Adv Runner",
      "cost": "1R",
      "type": "creature",
      "rarity": "common",
      "subtypes": ["Scout"],
      "power": 2,
      "toughness": 1,
      "keywords": ["haste"],
      "rules_text": "Haste."
    },
    {
      "id": "adv_spark",
      "name": "Adv Bolt",
      "cost": "R",
      "type": "instant",
      "rarity": "uncommon",
      "effect": { "kind": "deal_damage", "amount": 2, "target": "any" },
      "rules_text": "Deal 2 damage to any target."
    },
    {
      "id": "adv_drake",
      "name": "Adv Drake",
      "cost": "3R",
      "type": "creature",
      "rarity": "rare",
      "subtypes": ["Drake"],
      "power": 4,
      "toughness": 3,
      "keywords": ["flying"],
      "rules_text": "Flying."
    }
  ]
})";
		constexpr std::string_view k_decks_json = R"({
  "decks": [
    {
      "id": "starter_adv",
      "name": "Adv Starter",
      "archetype_tag": "Aggro",
      "difficulty_tag": "Easy",
      "summary": "Fast attackers backed by direct burn.",
      "cards": [
        { "card_id": "adv_land", "count": 5 },
        { "card_id": "adv_scout", "count": 4 },
        { "card_id": "adv_spark", "count": 2 },
        { "card_id": "adv_drake", "count": 1 }
      ]
    }
  ]
})";
		constexpr std::string_view k_clubs_json = R"({
  "clubs": [
    {
      "id": "adv_club",
      "name": "Adv Hall",
      "badge_name": "Adv Badge",
      "required_badges": 0,
      "is_champion": true,
      "npcs": [
        {
          "id": "adv_lead",
          "name": "Rowan",
          "title": "Club Captain",
          "role": "champion",
          "deck_id": "starter_adv",
          "greeting": "Ready for a quick match?",
          "victory_line": "Sharp play!",
          "defeat_line": "Rematch anytime.",
          "reward_currency": 50
        }
      ]
    }
  ]
})";

		const std::uint16_t alt_method = deflate_some ? 8u : 0u;
		const std::string pfx(prefix);
		return {
			ZipFuzzEntry{ pfx + "pack.json", to_zip_bytes(pack_json), alt_method },
			ZipFuzzEntry{ pfx + "palette.json", to_zip_bytes(k_palette_json), 0u },
			ZipFuzzEntry{ pfx + "cards.json", to_zip_bytes(k_cards_json), alt_method },
			ZipFuzzEntry{ pfx + "decks.json", to_zip_bytes(k_decks_json), 0u },
			ZipFuzzEntry{ pfx + "clubs.json", to_zip_bytes(k_clubs_json), alt_method },
		};
	}

	bool is_safe_cleanup_pack_id(std::string_view pack_id) noexcept
	{
		if (pack_id.empty() || pack_id == "." || pack_id == "..")
		{
			return false;
		}
		for (const char ch : pack_id)
		{
			const bool lower = (ch >= 'a' && ch <= 'z');
			const bool digit = (ch >= '0' && ch <= '9');
			if (!lower && !digit && ch != '_' && ch != '-')
			{
				return false;
			}
		}
		return true;
	}

	void try_import_pack_zip(
		const std::vector<std::uint8_t>& zip_bytes,
		const std::filesystem::path& packs_root)
	{
		try
		{
			static const std::vector<std::string> k_builtin_ids = { "demo" };
			const game::ZipImportResult res =
				game::import_pack_zip_bytes(zip_bytes, packs_root.string(), k_builtin_ids);
			if (res.ok)
			{
				if (res.pack_id == "demo" || res.pack_id == "sentinel_pack" ||
					!is_safe_cleanup_pack_id(res.pack_id))
				{
					std::abort();
				}
				std::error_code ec;
				std::filesystem::remove_all(packs_root / res.pack_id, ec);
			}
		}
		catch (const std::bad_alloc&)
		{
			std::abort();
		}
		catch (const std::exception&)
		{
			std::abort();
		}
	}

	void check_zip_relative_path(std::string_view raw_path)
	{
		try
		{
			std::string normalized;
			const bool safe = game::is_safe_pack_relative_path(raw_path, &normalized);
			(void)game::is_allowed_pack_extension(safe ? std::string_view(normalized) : raw_path);
			if (safe)
			{
				if (normalized.empty() ||
					normalized.find('\0') != std::string::npos ||
					normalized.find('\\') != std::string::npos ||
					normalized.find(':') != std::string::npos ||
					normalized.front() == '/' ||
					normalized.back() == '/')
				{
					std::abort();
				}
				std::string normalized_again;
				if (!game::is_safe_pack_relative_path(normalized, &normalized_again) ||
					normalized_again != normalized)
				{
					std::abort();
				}
			}
		}
		catch (const std::bad_alloc&)
		{
			std::abort();
		}
		catch (const std::exception&)
		{
			std::abort();
		}
	}

	void fuzz_zip_import(std::string_view payload, const std::filesystem::path& packs_root)
	{
		if (payload.empty() || payload.size() > 65536u)
		{
			return;
		}
		const auto ctrl = static_cast<std::uint8_t>(static_cast<unsigned char>(payload[0]));
		const std::uint8_t mode = ctrl & 0x03u;
		const std::string_view body = payload.substr(1u);

		if (mode == 0u)
		{
			try_import_pack_zip(to_zip_bytes(body), packs_root);
			return;
		}
		if (mode == 1u)
		{
			check_zip_relative_path(body);
			std::vector<ZipFuzzEntry> entries =
				make_minimal_zip_pack_entries("adv_zip_pack", "Adv Zip", "", (ctrl & 0x04u) != 0u);
			const std::size_t name_len = std::min<std::size_t>(body.size(), 260u);
			entries.push_back(ZipFuzzEntry{
				(name_len > 0u) ? std::string(body.data(), name_len) : std::string{},
				to_zip_bytes("fuzz"),
				static_cast<std::uint16_t>((ctrl & 0x08u) != 0u ? 8u : 0u) });
			try_import_pack_zip(build_fuzz_zip_archive(entries), packs_root);
			return;
		}
		if (mode == 2u)
		{
			const std::string_view prefix = ((ctrl & 0x04u) != 0u) ? "wrap/" : "";
			std::vector<ZipFuzzEntry> entries =
				make_minimal_zip_pack_entries("adv_zip_pack", "Adv Zip", prefix, true);
			const std::vector<std::uint8_t> body_bytes = to_zip_bytes(body);
			if ((ctrl & 0x08u) != 0u)
			{
				ZipFuzzEntry raw_deflate;
				raw_deflate.name = std::string(prefix) + "art/fuzz.png";
				raw_deflate.bytes = { 137u, 80u, 78u, 71u };
				raw_deflate.method = 8u;
				raw_deflate.use_raw_payload = true;
				raw_deflate.raw_payload = body_bytes;
				raw_deflate.override_uncomp_size = (ctrl & 0x10u) != 0u;
				raw_deflate.uncomp_size_override =
					static_cast<std::uint32_t>(std::min<std::size_t>(body_bytes.size() * 4u, 65536u));
				entries.push_back(std::move(raw_deflate));
			}
			else if ((ctrl & 0x10u) != 0u)
			{
				entries[2].bytes = body_bytes;
			}
			else
			{
				entries.push_back(ZipFuzzEntry{
					std::string(prefix) + "art/fuzz.png",
					body_bytes,
					8u });
			}
			try_import_pack_zip(build_fuzz_zip_archive(entries), packs_root);
			return;
		}

		// mode == 3: structure-aware PNG embedded inside a DEFLATE ZIP archive.
		std::vector<ZipFuzzEntry> entries =
			make_minimal_zip_pack_entries("adv_zip_pack", "Adv Zip", "", true);
		entries.push_back(ZipFuzzEntry{ "art/fuzz.png", make_fuzz_png(body), 8u });
		try_import_pack_zip(build_fuzz_zip_archive(entries), packs_root);
	}
#endif
}

#if defined(MANACLUB_LIBFUZZER_HARNESS)

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
	if (data == nullptr || size < 2u)
	{
		return 0;
	}

	static const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	static const rules::CardCatalog catalog(pack.cards);
	static const world::CampaignSave default_save = world::make_default_save(pack);
	static const TempPackDir fuzz_pack_dir("libfuzzer");
	static constexpr std::array<std::string_view, 12> k_pack_files = {
		"pack.json",
		"cards.json",
		"decks.json",
		"clubs.json",
		"palette.json",
		"boosters.json",
		"puzzles.json",
		"achievements.json",
		"bounties.json",
		"quests.json",
		"rivals.json",
		"tutorial.json",
	};

#if defined(MANACLUB_FUZZ_ZIP_IMPORT)
	static const TempPackDir fuzz_zip_dir("libfuzzer_zip");
	const std::uint8_t selector = data[0] % 6u;
#else
	const std::uint8_t selector = data[0] % 5u;
#endif
	const char* payload_ptr = reinterpret_cast<const char*>(data + 1u);
	const std::size_t payload_size = size - 1u;
	const std::string_view payload(payload_ptr, payload_size);

	switch (selector)
	{
	case 0u:
		check_deck_code_no_throw(payload, default_save, pack);
		break;
	case 1u:
		(void)try_parse_and_sanitize_save(payload, pack);
		break;
	case 2u:
		(void)try_parse_and_validate_resume(payload, pack);
		break;
	case 3u:
	{
		if (payload_size > 16384u)
		{
			return 0;
		}
		write_minimal_valid_pack(fuzz_pack_dir, "adv_pack");
		const std::size_t file_idx =
			(payload_size >= 1u) ? (static_cast<std::size_t>(data[1]) % k_pack_files.size()) : 0u;
		const std::string_view file_payload =
			(payload_size >= 1u) ? payload.substr(1u) : std::string_view{};
		if (fuzz_pack_dir.write_file(k_pack_files[file_idx], file_payload))
		{
			(void)try_load_pack(fuzz_pack_dir.path().string());
		}
		break;
	}
	case 4u:
#if !defined(MANACLUB_FUZZ_ZIP_IMPORT)
	default:
#endif
		fuzz_match_command_replay(payload, pack, catalog);
		break;
#if defined(MANACLUB_FUZZ_ZIP_IMPORT)
	case 5u:
	default:
		fuzz_zip_import(payload, fuzz_zip_dir.path() / "packs");
		break;
#endif
	}

	return 0;
}

#else

TEST_CASE("Adversarial deck codes reject corrupted, truncated, NUL, traversal, and INT_MAX payloads safely")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	world::CampaignSave save = world::make_new_game_save(pack, pack.starter_deck_ids.front());

	// Deliberately extreme collection counts for clamped import path.
	if (!pack.cards.empty())
	{
		save.collection[pack.cards.front().id] = std::numeric_limits<int>::max();
	}
	if (pack.cards.size() > 1u)
	{
		save.collection[pack.cards[1].id] = -5;
	}

	const std::vector<std::string> bad_codes = {
		"",
		"   \t\r\n  ",
		":",
		":::",
		"MC1",
		"MC2",
		"MC1:demo",
		"MC1:demo::00000000",
		"MC3:demo:AA:00000000",
		"MC1:../demo:AA:00000000",
		"MC1:demo/../../etc:AA:00000000",
		"MC1:wrong_pack:AA:00000000",
		"MC1:demo:++++:00000000",
		"MC1:demo:////:00000000",
		"MC1:demo:====:00000000",
		"MC1:demo:A:00000000",
		"MC1:demo:AB:00000000",
		"MC1:demo:AA:DEADBEEF",
		"MC1:demo:AA:deadbee",
		"MC1:demo:AA:deadbeef0",
		"MC1:demo:AA:nothex00",
		std::string("MC1:demo\0:AA:00000000", 21u),
		std::string("MC1:demo:A\0A:00000000", 21u),
		std::string("\0MC1:demo:AA:00000000", 21u),
	};

	for (const std::string& code : bad_codes)
	{
		const world::DeckCodeDecodeResult dec = world::decode_deck_code(code, pack);
		CHECK(!dec.ok);
		const world::DeckCodeImportSummary imp = world::import_deck_code_clamped(code, save, pack);
		CHECK(!imp.ok);
	}

	// Pick a non-token card index so count/sideboard checks are not masked by token rejection.
	std::size_t non_token_index = pack.cards.size();
	for (std::size_t i = 0u; i < pack.cards.size(); ++i)
	{
		if (!pack.cards[i].is_token)
		{
			non_token_index = i;
			break;
		}
	}
	REQUIRE(non_token_index < pack.cards.size());

	// Valid-CRC32 adversarial inner payloads that reach varint/flags/index/count parsing.
	std::vector<std::uint8_t> truncated_varint{ 0x80u, 0x80u, 0x80u };
	std::vector<std::uint8_t> overflow_varint(13u, 0xFFu);
	overflow_varint.back() = 0x01u;

	std::vector<std::uint8_t> oob_index;
	append_varint(oob_index, 999999999ULL);
	append_varint(oob_index, 1ULL);

	std::vector<std::uint8_t> int_max_index;
	append_varint(int_max_index, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
	append_varint(int_max_index, 1ULL);

	std::vector<std::uint8_t> uint64_max_index;
	append_varint(uint64_max_index, std::numeric_limits<std::uint64_t>::max());
	append_varint(uint64_max_index, 1ULL);

	std::vector<std::uint8_t> zero_count;
	append_varint(zero_count, static_cast<std::uint64_t>(non_token_index));
	append_varint(zero_count, 0ULL);

	std::vector<std::uint8_t> int_max_dup_count;
	append_varint(int_max_dup_count, static_cast<std::uint64_t>(non_token_index));
	append_varint(int_max_dup_count, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
	append_varint(int_max_dup_count, static_cast<std::uint64_t>(non_token_index));
	append_varint(int_max_dup_count, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));

	// MC2 wire order: main_pairs, main entries, sb_pairs, sb entries, flags, [name_len + name].
	std::vector<std::uint8_t> mc2_unknown_flags;
	append_varint(mc2_unknown_flags, 0ULL); // main_pairs
	append_varint(mc2_unknown_flags, 0ULL); // sb_pairs
	append_varint(mc2_unknown_flags, 0xFFULL);

	std::vector<std::uint8_t> mc2_oversized_name;
	append_varint(mc2_oversized_name, 0ULL); // main_pairs
	append_varint(mc2_oversized_name, 0ULL); // sb_pairs
	append_varint(mc2_oversized_name, 1ULL); // flag_name
	append_varint(mc2_oversized_name, world::max_deck_code_name_bytes + 10u);
	mc2_oversized_name.resize(mc2_oversized_name.size() + world::max_deck_code_name_bytes + 10u, 'A');

	std::vector<std::uint8_t> mc2_truncated_name;
	append_varint(mc2_truncated_name, 0ULL); // main_pairs
	append_varint(mc2_truncated_name, 0ULL); // sb_pairs
	append_varint(mc2_truncated_name, 1ULL); // flag_name
	append_varint(mc2_truncated_name, 10ULL); // within max_deck_code_name_bytes, truncated body
	mc2_truncated_name.push_back('X');

	std::vector<std::uint8_t> mc2_int_max_name_len;
	append_varint(mc2_int_max_name_len, 0ULL); // main_pairs
	append_varint(mc2_int_max_name_len, 0ULL); // sb_pairs
	append_varint(mc2_int_max_name_len, 1ULL); // flag_name
	append_varint(mc2_int_max_name_len, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
	mc2_int_max_name_len.push_back('X');

	std::vector<std::uint8_t> mc2_nul_name;
	append_varint(mc2_nul_name, 0ULL); // main_pairs
	append_varint(mc2_nul_name, 0ULL); // sb_pairs
	append_varint(mc2_nul_name, 1ULL); // flag_name
	append_varint(mc2_nul_name, 4ULL);
	mc2_nul_name.insert(mc2_nul_name.end(), { 'A', 0x00u, 'B', 'C' });

	std::vector<std::uint8_t> mc2_huge_sideboard;
	append_varint(mc2_huge_sideboard, 1ULL); // main_pairs
	append_varint(mc2_huge_sideboard, static_cast<std::uint64_t>(non_token_index));
	append_varint(mc2_huge_sideboard, 1ULL);
	append_varint(mc2_huge_sideboard, 1ULL); // sb_pairs
	append_varint(mc2_huge_sideboard, static_cast<std::uint64_t>(non_token_index));
	append_varint(mc2_huge_sideboard, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
	append_varint(mc2_huge_sideboard, 0ULL); // flags

	std::vector<std::uint8_t> mc2_trailing_bytes;
	append_varint(mc2_trailing_bytes, 0ULL); // main_pairs
	append_varint(mc2_trailing_bytes, 0ULL); // sb_pairs
	append_varint(mc2_trailing_bytes, 0ULL); // flags
	mc2_trailing_bytes.push_back(0x00u);

	struct SignedBadCode
	{
		std::string code;
		std::string_view expected_error;
	};
	const std::vector<SignedBadCode> signed_bad_codes = {
		{ build_signed_deck_code("MC1", pack.id, truncated_varint),
			"Truncated or invalid varint in deck code payload" },
		{ build_signed_deck_code("MC1", pack.id, overflow_varint),
			"Truncated or invalid varint in deck code payload" },
		{ build_signed_deck_code("MC1", pack.id, oob_index),
			"Deck code references out-of-range card index" },
		{ build_signed_deck_code("MC1", pack.id, int_max_index),
			"Deck code references out-of-range card index" },
		{ build_signed_deck_code("MC1", pack.id, uint64_max_index),
			"Deck code references out-of-range card index" },
		{ build_signed_deck_code("MC1", pack.id, zero_count),
			"Deck code contains invalid count for card" },
		{ build_signed_deck_code("MC2", pack.id, mc2_unknown_flags),
			"Unsupported MC2 metadata flags" },
		{ build_signed_deck_code("MC2", pack.id, mc2_oversized_name),
			"Invalid MC2 deck name length" },
		{ build_signed_deck_code("MC2", pack.id, mc2_truncated_name),
			"Invalid MC2 deck name length" },
		{ build_signed_deck_code("MC2", pack.id, mc2_int_max_name_len),
			"Invalid MC2 deck name length" },
		{ build_signed_deck_code("MC2", pack.id, mc2_nul_name),
			"Invalid control character in MC2 deck name" },
		{ build_signed_deck_code("MC2", pack.id, mc2_huge_sideboard),
			"Deck code contains invalid count for card" },
		{ build_signed_deck_code("MC2", pack.id, mc2_trailing_bytes),
			"Unexpected trailing bytes in MC2 payload" },
		{ build_signed_deck_code("MC1", pack.id, std::vector<std::uint8_t>(65536u, 0x80u)),
			"Deck code exceeds maximum length" },
	};

	for (const SignedBadCode& tc : signed_bad_codes)
	{
		const world::DeckCodeDecodeResult dec = world::decode_deck_code(tc.code, pack);
		INFO("Expected error substring: ", tc.expected_error, "; got: ", dec.error);
		CHECK(!dec.ok);
		CHECK(dec.error.find(tc.expected_error) != std::string::npos);
		const world::DeckCodeImportSummary imp = world::import_deck_code_clamped(tc.code, save, pack);
		CHECK(!imp.ok);
		CHECK(imp.error.find(tc.expected_error) != std::string::npos);
	}

	// Duplicate INT_MAX count must either fail cleanly or clamp without overflow/crash.
	const std::string dup_int_max_code = build_signed_deck_code("MC1", pack.id, int_max_dup_count);
	check_deck_code_no_throw(dup_int_max_code, save, pack);

	// Exhaustive prefix truncation and single-byte corruption of a valid MC1 & MC2 code.
	const world::DeckDef* starter = world::find_deck(pack, pack.starter_deck_ids.front());
	REQUIRE(starter != nullptr);
	const std::string valid_v1 = world::encode_deck_code(pack, starter->entries);
	const world::CustomDeck custom{ "Adv Deck", starter->entries, {} };
	const std::string valid_v2 = world::encode_deck_code(pack, custom);
	for (const std::string& valid_code : { valid_v1, valid_v2 })
	{
		for (std::size_t len = 0; len < valid_code.size(); ++len)
		{
			const std::string_view prefix(valid_code.data(), len);
			CHECK(!world::decode_deck_code(prefix, pack).ok);
		}
		for (std::size_t pos = 0; pos < valid_code.size(); ++pos)
		{
			std::string flipped = valid_code;
			flipped[pos] = (flipped[pos] == 'A') ? 'B' : 'A';
			check_deck_code_no_throw(flipped, save, pack);
		}
	}
}

TEST_CASE("Adversarial campaign saves fail cleanly or sanitize to valid invariants")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const world::CampaignSave base_save =
		world::make_new_game_save(pack, pack.starter_deck_ids.front());
	const std::string valid_json = game::serialize_campaign_save(base_save);

	const std::string deep_obj = std::string(64u, '{') + std::string(64u, '}');
	const std::string deep_arr = std::string(64u, '[') + std::string(64u, ']');
	const std::string oversized_save =
		"{\"schema_version\":9,\"pack_id\":\"" +
		std::string(game::max_save_json_bytes + 32u, 'a') + "\"}";

	const std::vector<std::string> bad_saves = {
		"",
		"{",
		"[]",
		"null",
		std::string("{\"schema_version\":9\0}", 21u),
		std::string("\0{\"schema_version\":9}", 21u),
		deep_obj,
		deep_arr,
		oversized_save,
		R"({"schema_version":0,"pack_id":"demo"})",
		R"({"schema_version":-1,"pack_id":"demo"})",
		R"({"schema_version":2147483647,"pack_id":"demo"})",
		R"({"schema_version":-2147483648,"pack_id":"demo"})",
		R"({"schema_version":10,"pack_id":"demo"})",
		R"({"schema_version":"9","pack_id":"demo"})",
		R"({"schema_version":8,"pack_id":"demo","master_league_tier":1})",
		R"({"schema_version":9,"pack_id":"../demo","unknown_key":1})",
		R"({"schema_version":9,"pack_id":"demo","currency":9999999999999999999999})",
	};

	for (const std::string& json : bad_saves)
	{
		CHECK(!try_parse_and_sanitize_save(json, pack));
	}

	// Sample truncations across a real serialized v9 save.
	for (std::size_t len = 0; len < valid_json.size(); len += 7u)
	{
		CHECK(!try_parse_and_sanitize_save(std::string_view(valid_json.data(), len), pack));
	}

	// Direct sanitize_save stress with extreme numeric values, traversal IDs, oversized slots, and all v9 fields.
	REQUIRE(!pack.clubs.empty());
	REQUIRE(!pack.clubs.front().npcs.empty());
	REQUIRE(!world::all_lessons().empty());
	const std::string valid_club_id = pack.clubs.front().id;
	const std::string valid_npc_id = pack.clubs.front().npcs.front().id;
	const std::string valid_lesson_id = world::all_lessons().front().id;
	constexpr std::uint64_t k_daily_seed = 0x123456789ABCDEF0ULL;
	constexpr std::uint64_t k_weekly_seed = 0xFEDCBA9876543210ULL;
	constexpr std::uint64_t k_trader_seed = 0x0F1E2D3C4B5A6978ULL;

	world::CampaignSave extreme = base_save;
	extreme.schema_version = std::numeric_limits<int>::max();
	extreme.pack_id = "../../evil";
	extreme.currency = std::numeric_limits<int>::min();
	extreme.wins = std::numeric_limits<int>::min();
	extreme.losses = std::numeric_limits<int>::max();
	extreme.draws = std::numeric_limits<int>::min();
	extreme.active_deck_slot = -999;
	extreme.sfx_volume = std::numeric_limits<float>::quiet_NaN();
	extreme.music_volume = std::numeric_limits<float>::infinity();
	extreme.crafting_shards = std::numeric_limits<int>::min();
	extreme.pity_uncommon = std::numeric_limits<int>::min();
	extreme.pity_rare = std::numeric_limits<int>::max();
	extreme.defeated_npc_ids = { "../../npc", "", std::string("a\0b", 3u) };
	extreme.collection["../../card"] = std::numeric_limits<int>::max();
	if (!pack.cards.empty())
	{
		extreme.collection[pack.cards.front().id] = std::numeric_limits<int>::min();
	}
	extreme.custom_decks.resize(world::max_custom_deck_slots + 8u);
	for (std::size_t i = 0; i < extreme.custom_decks.size(); ++i)
	{
		extreme.custom_decks[i].name = std::string(100u, 'X');
		extreme.custom_decks[i].entries.push_back({ "../../bogus", std::numeric_limits<int>::max() });
		extreme.custom_decks[i].sideboard.push_back({ "../../bogus", -1 });
	}
	// v9 fields: negative extremes, traversal/NUL/duplicate IDs, and 64-bit seeds.
	extreme.master_league_tier = std::numeric_limits<int>::min();
	extreme.title_defenses = std::numeric_limits<int>::min();
	extreme.ng_plus_badge_club_ids = {
		"../../club", "", std::string("a\0b", 3u), valid_club_id, valid_club_id
	};
	extreme.completed_lesson_ids = {
		"../../lesson", "", std::string("l\0x", 3u), valid_lesson_id, valid_lesson_id
	};
	extreme.completed_daily_seed = k_daily_seed;
	extreme.completed_weekly_seed = k_weekly_seed;
	extreme.daily_cup_best_score = std::numeric_limits<int>::min();
	extreme.swiss_leagues_won = std::numeric_limits<int>::min();
	extreme.unlocked_secret_npc_ids = {
		"../../npc", "", std::string("n\0x", 3u), valid_npc_id, valid_npc_id
	};
	extreme.trader_last_swap_seed = k_trader_seed;
	world::sanitize_save(extreme, pack);

	CHECK(extreme.schema_version == world::current_save_schema_version);
	CHECK(extreme.currency >= 0);
	CHECK(extreme.crafting_shards >= 0);
	CHECK(extreme.pity_uncommon >= 0);
	CHECK(extreme.pity_rare >= 0);
	CHECK(std::isfinite(extreme.sfx_volume));
	CHECK(std::isfinite(extreme.music_volume));
	CHECK(extreme.sfx_volume >= 0.0f);
	CHECK(extreme.sfx_volume <= 1.0f);
	CHECK(extreme.music_volume >= 0.0f);
	CHECK(extreme.music_volume <= 1.0f);
	CHECK(extreme.custom_decks.size() <= world::max_custom_deck_slots);
	CHECK(extreme.active_deck_slot >= 0);
	CHECK(extreme.master_league_tier == 0);
	CHECK(extreme.title_defenses == 0);
	CHECK(extreme.daily_cup_best_score == 0);
	CHECK(extreme.swiss_leagues_won == 0);
	CHECK(extreme.ng_plus_badge_club_ids == std::vector<std::string>{ valid_club_id });
	CHECK(extreme.completed_lesson_ids == std::vector<std::string>{ valid_lesson_id });
	CHECK(extreme.unlocked_secret_npc_ids == std::vector<std::string>{ valid_npc_id });
	CHECK(extreme.completed_daily_seed == k_daily_seed);
	CHECK(extreme.completed_weekly_seed == k_weekly_seed);
	CHECK(extreme.trader_last_swap_seed == k_trader_seed);

	// Upper-bound clamping for v9 counters and full v9 JSON round-trip.
	world::CampaignSave extreme_high = extreme;
	extreme_high.master_league_tier = std::numeric_limits<int>::max();
	extreme_high.title_defenses = std::numeric_limits<int>::max();
	extreme_high.daily_cup_best_score = std::numeric_limits<int>::max();
	extreme_high.swiss_leagues_won = std::numeric_limits<int>::max();
	world::sanitize_save(extreme_high, pack);
	CHECK(extreme_high.master_league_tier == 999);
	CHECK(extreme_high.title_defenses == std::numeric_limits<int>::max() / 2);
	CHECK(extreme_high.daily_cup_best_score == std::numeric_limits<int>::max() / 2);
	CHECK(extreme_high.swiss_leagues_won == std::numeric_limits<int>::max() / 2);

	const std::string roundtrip_json = game::serialize_campaign_save(extreme_high);
	world::CampaignSave roundtrip_save;
	REQUIRE(try_parse_and_sanitize_save(roundtrip_json, pack, &roundtrip_save));
	CHECK(roundtrip_save.schema_version == world::current_save_schema_version);
	CHECK(roundtrip_save.master_league_tier == 999);
	CHECK(roundtrip_save.title_defenses == std::numeric_limits<int>::max() / 2);
	CHECK(roundtrip_save.daily_cup_best_score == std::numeric_limits<int>::max() / 2);
	CHECK(roundtrip_save.swiss_leagues_won == std::numeric_limits<int>::max() / 2);
	CHECK(roundtrip_save.ng_plus_badge_club_ids == std::vector<std::string>{ valid_club_id });
	CHECK(roundtrip_save.completed_lesson_ids == std::vector<std::string>{ valid_lesson_id });
	CHECK(roundtrip_save.unlocked_secret_npc_ids == std::vector<std::string>{ valid_npc_id });
	CHECK(roundtrip_save.completed_daily_seed == k_daily_seed);
	CHECK(roundtrip_save.completed_weekly_seed == k_weekly_seed);
	CHECK(roundtrip_save.trader_last_swap_seed == k_trader_seed);
}

TEST_CASE("Adversarial resume snapshots reject corrupted, legacy, deep, oversized, and invalid-invariant inputs")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const game::ResumeSnapshot valid_snap = make_valid_resume_snapshot(pack);
	const std::string valid_json = game::serialize_resume_snapshot(valid_snap);

	const std::string deep_obj = std::string(64u, '{') + std::string(64u, '}');
	const std::string deep_arr = std::string(64u, '[') + std::string(64u, ']');
	const std::string oversized_resume =
		"{\"schema_version\":4,\"pack_id\":\"" +
		std::string(game::max_resume_json_bytes + 32u, 'b') + "\"}";

	const std::vector<std::string> bad_resumes = {
		"",
		"{",
		"[]",
		"null",
		std::string("{\"schema_version\":4\0}", 21u),
		std::string("\0{\"schema_version\":4}", 21u),
		deep_obj,
		deep_arr,
		oversized_resume,
		R"({"schema_version":0,"pack_id":"demo"})",
		R"({"schema_version":1,"pack_id":"demo"})",
		R"({"schema_version":5,"pack_id":"demo"})",
		R"({"schema_version":2147483647,"pack_id":"demo"})",
		R"({"schema_version":-1,"pack_id":"demo"})",
		R"({"schema_version":4,"pack_id":"../demo"})",
		R"({"schema_version":4,"pack_id":"other_pack"})",
		R"({"schema_version":4,"pack_id":"demo","cup_modifier":"not_a_modifier"})",
		R"({"schema_version":4,"pack_id":"demo","cup_modifiers":["not_a_modifier"]})",
		R"({"schema_version":4,"pack_id":"demo","cup_modifiers":"pauper"})",
		R"({"schema_version":4,"pack_id":"demo","cup_modifiers":["pauper","peasant"]})",
		R"({"schema_version":4,"pack_id":"demo","cup_modifier":"pauper","cup_modifiers":["peasant"]})",
		R"({"schema_version":4,"pack_id":"demo","pending_attackers":[2147483647]})",
		R"({"schema_version":3,"pack_id":"demo","cup_modifiers":["pauper"]})",
		R"({"schema_version":2,"pack_id":"demo","pending_attackers":[]})",
		R"({"schema_version":4,"pack_id":"demo","unknown_field":true})",
	};

	for (const std::string& json : bad_resumes)
	{
		CHECK(!try_parse_and_validate_resume(json, pack));
	}

	// Explicit legacy v2/v3 snapshots migrate cleanly to v4, and valid v4 cup_modifiers passes.
	const std::string legacy_v2 = R"({"schema_version":2,"pack_id":")" + pack.id + R"("})";
	const std::string legacy_v3 = R"({"schema_version":3,"pack_id":")" + pack.id + R"("})";
	const std::string valid_v4_mods =
		R"({"schema_version":4,"pack_id":")" + pack.id + R"(","cup_modifiers":["pauper","turbo_mana"]})";
	CHECK(game::parse_resume_snapshot(legacy_v2, "legacy_v2.json").schema_version ==
		game::current_resume_schema_version);
	CHECK(try_parse_and_validate_resume(legacy_v2, pack));
	CHECK(game::parse_resume_snapshot(legacy_v3, "legacy_v3.json").schema_version ==
		game::current_resume_schema_version);
	CHECK(try_parse_and_validate_resume(legacy_v3, pack));
	CHECK(try_parse_and_validate_resume(valid_v4_mods, pack));

	// Sample truncations across a real serialized v4 resume snapshot.
	for (std::size_t len = 0; len < valid_json.size(); len += 19u)
	{
		CHECK(!try_parse_and_validate_resume(std::string_view(valid_json.data(), len), pack));
	}

	// Semantic invariant rejections on structurally valid ResumeSnapshot objects.
	game::ResumeSnapshot bad_pack = valid_snap;
	bad_pack.pack_id = "../escape";
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad_pack, pack), std::runtime_error);

	game::ResumeSnapshot bad_attacker = valid_snap;
	bad_attacker.pending_attackers = { std::numeric_limits<int>::max(), -1 };
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad_attacker, pack), std::runtime_error);

	game::ResumeSnapshot bad_block = valid_snap;
	bad_block.pending_blocks = { rules::BlockAssignment{ -1, std::numeric_limits<int>::max() } };
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad_block, pack), std::runtime_error);

	game::ResumeSnapshot bad_player = valid_snap;
	bad_player.match_state->active_player = 99;
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad_player, pack), std::runtime_error);

	game::ResumeSnapshot bad_card = valid_snap;
	bad_card.duel_context->player_deck_cards.push_back("../../nonexistent_card");
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad_card, pack), std::runtime_error);

	game::ResumeSnapshot bad_mod_conflict = valid_snap;
	bad_mod_conflict.cup_modifiers.add(rules::ModifierFlag::pauper);
	bad_mod_conflict.cup_modifiers.add(rules::ModifierFlag::peasant);
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad_mod_conflict, pack), std::runtime_error);

	game::ResumeSnapshot bad_mod_cross_conflict = valid_snap;
	bad_mod_cross_conflict.cup_modifier = rules::DuelModifier::pauper;
	bad_mod_cross_conflict.cup_modifiers.add(rules::ModifierFlag::peasant);
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad_mod_cross_conflict, pack), std::runtime_error);

	game::ResumeSnapshot bad_mod_bits = valid_snap;
	bad_mod_bits.cup_modifiers.bits = (std::uint32_t{ 1 } << 20);
	CHECK_THROWS_AS(game::validate_resume_snapshot(bad_mod_bits, pack), std::runtime_error);
}

TEST_CASE("Adversarial pack directories reject traversal, NUL, malformed, nested, oversized, and directory entries")
{
	// Non-existent and traversal paths.
	CHECK(!try_load_pack(""));
	CHECK(!try_load_pack("../../../../nonexistent_manaclub_pack_dir"));
	CHECK(!try_load_pack("..\\..\\..\\nonexistent_manaclub_pack_dir"));
	CHECK(!try_load_pack(std::string("pack\0traversal", 14u)));

	TempPackDir dir("pack_files");
	const std::string deep_json = std::string(64u, '{') + std::string(64u, '}');
	const std::vector<std::string> bad_pack_jsons = {
		"",
		"{",
		std::string("{\"schema_version\":1\0}", 21u),
		deep_json,
		R"({"schema_version":2147483647,"id":"adv_pack"})",
		R"({"schema_version":-1,"id":"adv_pack"})",
		R"({"schema_version":1,"id":"../escape","display_name":"X","currency_name":"C","min_deck_size":4,"max_copies_per_card":4,"starter_decks":["s"]})",
		R"({"schema_version":1,"id":"adv_pack","display_name":"X","currency_name":"C","min_deck_size":2147483647,"max_copies_per_card":2147483647,"starter_decks":["starter_one"],"icon":"../../secret.png"})",
	};

	for (const std::string& content : bad_pack_jsons)
	{
		write_minimal_valid_pack(dir, "adv_pack");
		REQUIRE(dir.write_file("pack.json", content));
		CHECK(!try_load_pack(dir.path().string()));
	}

	// Oversized pack.json (> max_pack_json_bytes).
	write_minimal_valid_pack(dir, "adv_pack");
	const std::string oversized_pack =
		"{\"schema_version\":1,\"id\":\"adv_pack\",\"display_name\":\"" +
		std::string(game::max_pack_json_bytes + 32u, 'z') + "\"}";
	REQUIRE(dir.write_file("pack.json", oversized_pack));
	CHECK(!try_load_pack(dir.path().string()));

	// Corrupted sibling JSON files.
	for (const std::string_view file : { "palette.json", "cards.json", "decks.json", "clubs.json",
		"boosters.json", "puzzles.json", "achievements.json", "bounties.json", "quests.json",
		"rivals.json", "tutorial.json" })
	{
		write_minimal_valid_pack(dir, "adv_pack");
		REQUIRE(dir.write_file(file, deep_json));
		CHECK(!try_load_pack(dir.path().string()));

		write_minimal_valid_pack(dir, "adv_pack");
		REQUIRE(dir.write_file(file, std::string("{\0\0}", 4u)));
		CHECK(!try_load_pack(dir.path().string()));
	}

	// pack.json replaced with a directory instead of a regular file.
	TempPackDir dir_as_file("pack_json_dir");
	std::error_code ec;
	std::filesystem::create_directories(dir_as_file.path() / "pack.json", ec);
	CHECK(!try_load_pack(dir_as_file.path().string()));

	// Symlinked pack.json rejection (skipped cleanly if OS denies unprivileged symlinks).
	TempPackDir sym_root("symlink_test");
	write_minimal_valid_pack(sym_root, "adv_pack");
	const std::filesystem::path target_json = sym_root.path() / "real_pack.json";
	REQUIRE(sym_root.write_file("real_pack.json", R"({"schema_version":1,"id":"adv_pack"})"));
	sym_root.remove_entry("pack.json");
	ec.clear();
	std::filesystem::create_symlink(target_json, sym_root.path() / "pack.json", ec);
	if (!ec)
	{
		CHECK(!try_load_pack(sym_root.path().string()));
	}

	// discover_staged_packs quarantines malformed/traversal/symlinked packs instead of throwing.
	TempPackDir content_root("discover_root");
	REQUIRE(content_root.write_file("packs/bad_pack/pack.json", deep_json));
	REQUIRE(content_root.write_file(
		"packs/trav_pack/pack.json",
		R"({"schema_version":1,"id":"../escape","display_name":"Escape"})"));
	REQUIRE(content_root.write_file(
		"sym_target/pack.json",
		R"({"schema_version":1,"id":"sym_target","display_name":"Sym Target"})"));
	std::error_code sym_dir_ec;
	std::filesystem::create_directory_symlink(
		content_root.path() / "sym_target",
		content_root.path() / "packs" / "sym_pack",
		sym_dir_ec);
	const std::vector<game::StagedPackInfo> staged =
		game::discover_staged_packs(content_root.path().string(), "", false);
	bool saw_bad_pack = false;
	bool saw_trav_pack = false;
	bool saw_sym_pack = false;
	for (const game::StagedPackInfo& info : staged)
	{
		CHECK(info.id != "escape");
		CHECK(info.id != "../escape");
		if (info.id == "bad_pack")
		{
			saw_bad_pack = true;
			CHECK(!info.valid);
		}
		else if (info.id == "trav_pack")
		{
			saw_trav_pack = true;
			CHECK(!info.valid);
		}
		else if (info.id == "sym_pack")
		{
			saw_sym_pack = true;
			CHECK(!info.valid);
		}
	}
	CHECK(saw_bad_pack);
	CHECK(saw_trav_pack);
	if (!sym_dir_ec)
	{
		CHECK(saw_sym_pack);
	}
}

TEST_CASE("Deterministic mutated parser corpus completes without crashes, OOMs, or unhandled exceptions")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const world::CampaignSave base_save =
		world::make_new_game_save(pack, pack.starter_deck_ids.front());
	const world::DeckDef* starter = world::find_deck(pack, pack.starter_deck_ids.front());
	REQUIRE(starter != nullptr);

	const std::string valid_deck_code = world::encode_deck_code(pack, starter->entries);
	const std::string valid_save_json = game::serialize_campaign_save(base_save);
	const std::string valid_resume_json =
		game::serialize_resume_snapshot(make_valid_resume_snapshot(pack));

	DeterministicRng rng;
	for (int iter = 0; iter < 512; ++iter)
	{
		check_deck_code_no_throw(mutate_string(valid_deck_code, rng), base_save, pack);
		(void)try_parse_and_sanitize_save(mutate_string(valid_save_json, rng), pack);
		(void)try_parse_and_validate_resume(mutate_string(valid_resume_json, rng), pack);
	}

	TempPackDir mut_dir("mut_pack");
	const std::string valid_pack_json = R"({
  "schema_version": 1,
  "id": "adv_pack",
  "display_name": "Mutated Pack",
  "currency_name": "Coins",
  "min_deck_size": 4,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_one"]
})";
	for (int iter = 0; iter < 64; ++iter)
	{
		write_minimal_valid_pack(mut_dir, "adv_pack");
		if (mut_dir.write_file("pack.json", mutate_string(valid_pack_json, rng)))
		{
			(void)try_load_pack(mut_dir.path().string());
		}
	}

	// Mutate all 7 remaining optional pack JSON files individually.
	struct PackFileSeed
	{
		std::string_view filename;
		std::string_view seed_json;
	};
	constexpr std::array<PackFileSeed, 7> k_optional_file_seeds = {{
		{
			"boosters.json",
			R"({"boosters":[{"id":"b1","name":"B1","price":50,"slots":[{"rarity":"common","count":1}]}]})"
		},
		{
			"puzzles.json",
			R"({"puzzles":[{"id":"p1","title":"P1","difficulty":"easy","player":{"life":10},"opponent":{"life":10}}]})"
		},
		{
			"achievements.json",
			R"({"achievements":[{"id":"a1","name":"A1","reward_currency":10,"predicate":{"metric":"wins","min_value":1}}]})"
		},
		{
			"bounties.json",
			R"({"bounties":[{"id":"bt1","kind":"win_duels","label":"Win","target_value":1,"reward_currency":20,"predicate":{"metric":"wins","min_value":1}}]})"
		},
		{
			"quests.json",
			R"({"quests":[{"id":"q1","title":"Q1","club_id":"hall_one","objective":{"metric":"win_duel","min_value":1,"club_id":"hall_one"}}]})"
		},
		{
			"rivals.json",
			R"({"rivals":[{"id":"r1","name":"R1","title":"T1","stages":[{"id":"r1_s0","club_id":"hall_one","deck_id":"starter_one","greeting":"Go!"}]}]})"
		},
		{
			"tutorial.json",
			R"({"seed":1,"tutor_npc":{"id":"tutor_one","name":"Tutor"},"player":{"life":20,"hand":["land_w"],"battlefield":[{"card_id":"unit_w"}]},"opponent":{"life":10},"hints":[{"phase":"main_1","has_playable_land":true,"text":"Play a land."}]})"
		},
	}};
	for (const PackFileSeed& seed : k_optional_file_seeds)
	{
		const std::string base_json(seed.seed_json);
		for (int iter = 0; iter < 32; ++iter)
		{
			write_minimal_valid_pack(mut_dir, "adv_pack");
			if (mut_dir.write_file(seed.filename, mutate_string(base_json, rng)))
			{
				(void)try_load_pack(mut_dir.path().string());
			}
		}
	}

	// Verify multi-file parse error collection reports all malformed JSON files together.
	write_minimal_valid_pack(mut_dir, "adv_pack");
	REQUIRE(mut_dir.write_file("palette.json", "{bad_palette"));
	REQUIRE(mut_dir.write_file("cards.json", "{bad_cards"));
	bool saw_both = false;
	try
	{
		(void)game::load_pack_from_directory_unvalidated(mut_dir.path().string());
	}
	catch (const std::exception& err)
	{
		const std::string msg(err.what());
		saw_both = msg.find("palette.json") != std::string::npos &&
			msg.find("cards.json") != std::string::npos;
	}
	CHECK(saw_both);

	// Verify match invariants hold across deterministic command execution.
	const rules::CardCatalog catalog(pack.cards);
	const std::vector<std::string> d0 = expand_pack_deck(pack, pack.starter_deck_ids.front());
	const std::vector<std::string> d1 = expand_pack_deck(pack, pack.starter_deck_ids.back());
	REQUIRE(!d0.empty());
	REQUIRE(!d1.empty());
	rules::MatchState match = rules::create_match(
		d0, d1, 0xA51A51u, pack.max_creature_slots, pack.max_support_slots);
	std::string inv_err;
	CHECK(rules::check_match_invariants(match, catalog, &inv_err));
	for (int step = 0; step < 32 && !rules::match_over(match); ++step)
	{
		const int actor = rules::needs_blocker_declaration(match)
			? (1 - match.active_player)
			: (rules::needs_attacker_declaration(match) || rules::needs_cleanup_discard(match)
				? match.active_player
				: match.priority_player);
		const rules::AiDecision dec = rules::choose_ai_action(
			match, catalog, actor, rules::AiDifficulty::rookie);
		(void)rules::apply_ai_decision(match, catalog, actor, dec);
		CHECK(rules::check_match_invariants(match, catalog, &inv_err));
	}
}

TEST_CASE("Adversarial MatchCommand replay preserves structural invariants across valid, truncated, and mutated streams")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const rules::CardCatalog catalog(pack.cards);
	const std::vector<std::string> d0 = expand_pack_deck(pack, pack.starter_deck_ids.front());
	const std::vector<std::string> d1 = expand_pack_deck(pack, pack.starter_deck_ids.back());
	REQUIRE(!d0.empty());
	REQUIRE(!d1.empty());

	const rules::MatchState initial = rules::create_match(
		d0, d1, 0xBEEFCAFEu, pack.max_creature_slots, pack.max_support_slots);
	rules::MatchState live = initial;
	for (int step = 0; step < 120 && !rules::match_over(live); ++step)
	{
		const int actor = rules::needs_blocker_declaration(live)
			? (1 - live.active_player)
			: (rules::needs_attacker_declaration(live) || rules::needs_cleanup_discard(live)
				? live.active_player
				: live.priority_player);
		const rules::AiDecision dec = rules::choose_ai_action(
			live, catalog, actor, rules::AiDifficulty::rookie);
		(void)rules::apply_ai_decision(live, catalog, actor, dec);
	}
	REQUIRE(!live.command_log.empty());

	// Full replay matches live state and passes invariants.
	rules::MatchState full_replayed;
	const rules::ReplayResult full_res = rules::replay_commands(
		initial, catalog, live.command_log, full_replayed, true);
	CHECK(full_res.ok);
	CHECK(full_res.applied_count == live.command_log.size());
	CHECK(full_replayed.turn_number == live.turn_number);
	CHECK(full_replayed.phase == live.phase);
	CHECK(full_replayed.players[0].life == live.players[0].life);
	CHECK(full_replayed.players[1].life == live.players[1].life);
	CHECK(full_replayed.battlefield.size() == live.battlefield.size());
	CHECK(full_replayed.winner == live.winner);
	CHECK(full_replayed.is_draw == live.is_draw);
	std::string inv_err;
	CHECK(rules::check_match_invariants(full_replayed, catalog, &inv_err));

	// Sampled prefix truncations replay cleanly and preserve invariants.
	for (std::size_t len = 0; len <= live.command_log.size(); len += 5u)
	{
		rules::MatchState prefix_replayed;
		const rules::ReplayResult prefix_res = rules::replay_commands(
			initial,
			catalog,
			std::span<const rules::MatchCommand>(live.command_log.data(), len),
			prefix_replayed,
			true);
		CHECK(prefix_res.ok);
		CHECK(prefix_res.applied_count == len);
		CHECK(rules::check_match_invariants(prefix_replayed, catalog, &inv_err));
	}

	// Deterministic mutated command_log streams and raw byte-driven streams.
	DeterministicRng rng;
	for (int iter = 0; iter < 128; ++iter)
	{
		std::string payload(80u, '\0');
		for (char& ch : payload)
		{
			ch = static_cast<char>(rng.next() & 0xFFu);
		}
		fuzz_match_command_replay(payload, pack, catalog);

		std::vector<rules::MatchCommand> mutated_log = live.command_log;
		const std::size_t idx = rng.index(mutated_log.size());
		rules::MatchCommand& target_cmd = mutated_log[idx];
		switch (rng.index(8u))
		{
		case 0u:
			target_cmd.player = static_cast<int>(rng.index(4u)) - 1;
			break;
		case 1u:
			target_cmd.command_seq = (rng.index(2u) == 0u)
				? 0u
				: std::numeric_limits<std::uint64_t>::max();
			break;
		case 2u:
			target_cmd.turn_number = static_cast<int>(rng.index(5u)) - 1;
			target_cmd.phase = static_cast<rules::Phase>(rng.index(12u));
			break;
		case 3u:
			target_cmd.kind = static_cast<rules::CommandKind>(rng.index(25u));
			break;
		case 4u:
			target_cmd.zone_index = (rng.index(2u) == 0u)
				? std::numeric_limits<std::size_t>::max()
				: rng.index(16u);
			target_cmd.permanent_id = (rng.index(2u) == 0u)
				? std::numeric_limits<int>::max()
				: (static_cast<int>(rng.index(16u)) - 4);
			target_cmd.ability_index = rng.index(8u);
			break;
		case 5u:
			target_cmd.attacker_ids = { -1, std::numeric_limits<int>::max(), target_cmd.permanent_id };
			target_cmd.blocks = { rules::BlockAssignment{ -1, std::numeric_limits<int>::max() } };
			target_cmd.ordered_blocker_ids = { target_cmd.permanent_id, -1 };
			break;
		case 6u:
			mutated_log.erase(mutated_log.begin() + static_cast<std::ptrdiff_t>(idx));
			break;
		default:
		{
			const rules::MatchCommand dup_cmd = target_cmd;
			mutated_log.insert(mutated_log.begin() + static_cast<std::ptrdiff_t>(idx), dup_cmd);
			break;
		}
		}
		rules::MatchState mutated_replayed;
		const rules::ReplayResult mut_res = rules::replay_commands(
			initial, catalog, mutated_log, mutated_replayed, true);
		CHECK(mut_res.error.find("Invariant violation") == std::string::npos);
		CHECK(mut_res.error.find("invariant violation") == std::string::npos);
		CHECK(rules::check_match_invariants(mutated_replayed, catalog, &inv_err));
	}

	// Boundary/extreme single-command inputs must be rejected without corrupting invariants.
	rules::MatchState sandbox = initial;
	const std::vector<rules::MatchCommand> extreme_cmds = {
		rules::MatchCommand{ 1u, 1, rules::Phase::main_1, rules::CommandKind::cast_spell, -1, 0, 0, 0, 0, {}, {}, {}, {}, {}, std::nullopt, false, rules::Phase::main_1, true, rules::AutoPassMode::smart_auto },
		rules::MatchCommand{ 2u, 1, rules::Phase::main_1, rules::CommandKind::cast_spell, 2, std::numeric_limits<std::size_t>::max(), -1, -1, std::numeric_limits<std::size_t>::max(), {}, {}, {}, {}, {}, std::nullopt, false, rules::Phase::main_1, true, rules::AutoPassMode::smart_auto },
		rules::MatchCommand{ 3u, 1, rules::Phase::main_1, rules::CommandKind::play_land, 0, std::numeric_limits<std::size_t>::max(), std::numeric_limits<int>::max(), -1, 0, {}, {}, {}, {}, {}, std::nullopt, false, rules::Phase::main_1, true, rules::AutoPassMode::smart_auto },
		rules::MatchCommand{ 4u, 1, rules::Phase::combat_attackers, rules::CommandKind::declare_attackers, 0, 0, 0, 0, 0, {}, {}, { -1, std::numeric_limits<int>::max() }, {}, {}, std::nullopt, false, rules::Phase::main_1, true, rules::AutoPassMode::smart_auto },
		rules::MatchCommand{ 5u, 1, rules::Phase::combat_blockers, rules::CommandKind::declare_blockers, 1, 0, 0, 0, 0, {}, {}, {}, { rules::BlockAssignment{ -1, -1 }, rules::BlockAssignment{ 99, 99 } }, {}, std::nullopt, false, rules::Phase::main_1, true, rules::AutoPassMode::smart_auto },
	};
	for (const rules::MatchCommand& cmd : extreme_cmds)
	{
		CHECK(!rules::apply_command(sandbox, catalog, cmd));
		CHECK(rules::check_match_invariants(sandbox, catalog, &inv_err));
	}
	CHECK(sandbox.command_log.empty());

	// Resume snapshot round-trip preserves command_log and replays identically.
	game::ResumeSnapshot snap = make_valid_resume_snapshot(pack);
	snap.match_state = live;
	const std::string snap_json = game::serialize_resume_snapshot(snap);
	const game::ResumeSnapshot parsed_snap =
		game::parse_resume_snapshot(snap_json, "replay_resume.json");
	REQUIRE_NOTHROW(game::validate_resume_snapshot(parsed_snap, pack));
	REQUIRE(parsed_snap.match_state.has_value());
	CHECK(parsed_snap.match_state->command_log.size() == live.command_log.size());
	rules::MatchState json_replayed;
	const rules::ReplayResult json_res = rules::replay_commands(
		initial, catalog, parsed_snap.match_state->command_log, json_replayed, true);
	CHECK(json_res.ok);
	CHECK(rules::check_match_invariants(json_replayed, catalog, &inv_err));
}

#if defined(MANACLUB_FUZZ_ZIP_IMPORT)
TEST_CASE("Adversarial ZIP/DEFLATE/PNG fuzz corpus preserves safety, cleanup, and pack invariants")
{
	TempPackDir zip_tmp("zip_fuzz_corpus");
	const std::filesystem::path packs_root = zip_tmp.path() / "packs";

	const std::vector<ZipFuzzEntry> sentinel_entries =
		make_minimal_zip_pack_entries("sentinel_pack", "Sentinel Pack", "", true);
	const game::ZipImportResult sentinel_res =
		game::import_pack_zip_bytes(
			build_fuzz_zip_archive(sentinel_entries),
			packs_root.string(),
			{ "demo" });
	INFO(sentinel_res.error);
	REQUIRE(sentinel_res.ok);

	DeterministicRng rng;
	for (int iter = 0; iter < 128; ++iter)
	{
		const std::size_t body_len = static_cast<std::size_t>(rng.index(512u));
		std::string payload;
		payload.reserve(1u + body_len);
		const std::uint8_t mode = static_cast<std::uint8_t>(iter & 0x03);
		const std::uint8_t flags = static_cast<std::uint8_t>((rng.next() & 0xFCu) | mode);
		payload.push_back(static_cast<char>(flags));
		for (std::size_t k = 0u; k < body_len; ++k)
		{
			payload.push_back(static_cast<char>(rng.next() & 0xFFu));
		}
		fuzz_zip_import(payload, packs_root);
	}

	const std::array<std::string_view, 12> bad_paths = {{
		"",
		"/",
		"../pack.json",
		"art/../../secret.png",
		"C:/pack.json",
		"CON.json",
		"pack.JSON",
		"art/img.bmp",
		"dir\\..\\pack.json",
		"\xC0\xAF.json",
		"\xED\xA0\x80.json",
		"a/b/c/d/e/f/g/h/i/j/k/l/m/n/o/p/q.json",
	}};
	for (const std::string_view bad_rel : bad_paths)
	{
		check_zip_relative_path(bad_rel);
	}
	check_zip_relative_path(std::string_view("pack\0.json", 10u));

	CHECK_FALSE(std::filesystem::exists(packs_root / "demo"));
	std::error_code ec;
	for (const auto& entry : std::filesystem::directory_iterator(packs_root, ec))
	{
		const std::string name = entry.path().filename().string();
		CHECK_FALSE(name.rfind(".staging_", 0u) == 0u);
		CHECK_FALSE(name.rfind(".old_", 0u) == 0u);
		CHECK_FALSE(name.rfind(".incoming_", 0u) == 0u);
	}
	const world::PackData reloaded =
		game::load_pack_from_directory((packs_root / "sentinel_pack").string());
	CHECK(reloaded.id == "sentinel_pack");
}
#endif

#endif
