#include "tests/fuzz_common.h"

#if defined(MANACLUB_FUZZ_ZIP_IMPORT)
#include "game/zip_import.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace manaclub::fuzz
{
namespace
{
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

#if defined(MANACLUB_FUZZ_ZIP_IMPORT)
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
		return std::vector<std::uint8_t>(reinterpret_cast<const std::uint8_t*>(text.data()),
										 reinterpret_cast<const std::uint8_t*>(text.data()) +
											 text.size());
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
			out.insert(out.end(), input.begin() + static_cast<std::ptrdiff_t>(offset),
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

	void append_png_chunk(std::vector<std::uint8_t>& out, const char type[4],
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
#endif
} // namespace

TempPackDir::TempPackDir(std::string_view label)
{
	static std::atomic<std::uint64_t> counter{0};
	const std::uint64_t id = counter.fetch_add(1, std::memory_order_relaxed);
	path_ = std::filesystem::temp_directory_path() /
			("manaclub_adv_fuzz_" + std::string(label) + "_" + std::to_string(id));
	std::error_code ec;
	std::filesystem::remove_all(path_, ec);
	ec.clear();
	std::filesystem::create_directories(path_, ec);
}

TempPackDir::~TempPackDir()
{
	std::error_code ec;
	std::filesystem::remove_all(path_, ec);
}

bool TempPackDir::write_file(std::string_view rel_path, std::string_view content) const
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

void TempPackDir::remove_entry(std::string_view rel_path) const noexcept
{
	std::error_code ec;
	std::filesystem::remove_all(path_ / rel_path, ec);
}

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

std::uint32_t crc32_bytes(const std::vector<std::uint8_t>& bytes) noexcept
{
	std::uint32_t crc = 0xFFFFFFFFu;
	for (const std::uint8_t byte : bytes)
	{
		crc = (crc >> 8u) ^ k_crc32_table[(crc ^ byte) & 0xFFu];
	}
	return crc ^ 0xFFFFFFFFu;
}

void write_minimal_valid_pack(const TempPackDir& dir, std::string_view pack_id)
{
	for (const std::string_view optional_file :
		 {"boosters.json", "puzzles.json", "achievements.json", "bounties.json", "quests.json",
		  "rivals.json", "tutorial.json"})
	{
		dir.remove_entry(optional_file);
	}
	dir.write_file("pack.json", std::string("{\n"
											"  \"schema_version\": 1,\n"
											"  \"id\": \"") +
									std::string(pack_id) +
									"\",\n"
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

bool try_parse_and_sanitize_save(std::string_view input, const world::PackData& pack,
								 world::CampaignSave* out_save)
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

void check_deck_code_no_throw(std::string_view code, const world::CampaignSave& save,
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

std::vector<std::string> expand_pack_deck(const world::PackData& pack, std::string_view deck_id)
{
	std::vector<std::string> out;
	const world::DeckDef* def = world::find_deck(pack, deck_id);
	if (def == nullptr)
	{
		return out;
	}
	for (const world::DeckEntry& entry : def->entries)
	{
		out.insert(out.end(), static_cast<std::size_t>(std::max(0, entry.count)), entry.card_id);
	}
	return out;
}

void fuzz_pack_loader(std::string_view payload, const TempPackDir& fuzz_pack_dir)
{
	if (payload.empty() || payload.size() > 16384u)
	{
		return;
	}
	write_minimal_valid_pack(fuzz_pack_dir, "adv_pack");
	const std::size_t file_idx =
		static_cast<std::size_t>(static_cast<unsigned char>(payload[0])) % k_pack_files.size();
	const std::string_view file_payload = payload.substr(1u);
	if (fuzz_pack_dir.write_file(k_pack_files[file_idx], file_payload))
	{
		(void)try_load_pack(fuzz_pack_dir.path().string());
	}
}

void fuzz_match_command_replay(std::string_view payload, const world::PackData& pack,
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

	rules::MatchState initial =
		rules::create_match(d0, d1, seed, pack.max_creature_slots, pack.max_support_slots);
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
	{ return static_cast<std::uint8_t>(static_cast<unsigned char>(payload[idx])); };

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
			cmd.attacker_ids = {cmd.permanent_id, cmd.secondary_permanent_id};
		}
		else if (cmd.kind == rules::CommandKind::declare_blockers &&
				 (byte_at(base + 5u) & 0x03u) != 0u)
		{
			cmd.blocks = {rules::BlockAssignment{cmd.permanent_id, cmd.secondary_permanent_id}};
		}
		else if (cmd.kind == rules::CommandKind::order_blockers &&
				 (byte_at(base + 5u) & 0x03u) != 0u)
		{
			cmd.ordered_blocker_ids = {cmd.permanent_id, cmd.secondary_permanent_id};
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
std::vector<std::uint8_t> make_fuzz_png(std::string_view body)
{
	if (body.empty())
	{
		std::vector<std::uint8_t> png = {137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u};
		const std::vector<std::uint8_t> ihdr = {0u, 0u, 0u, 1u, 0u, 0u, 0u, 1u, 8u, 3u, 0u, 0u, 0u};
		append_png_chunk(png, "IHDR", ihdr);
		append_png_chunk(png, "PLTE", {16u, 24u, 32u});
		append_png_chunk(png, "IDAT", make_zlib_stored({0u, 0u}));
		append_png_chunk(png, "IEND", {});
		return png;
	}

	const auto byte_at = [&](std::size_t idx) noexcept -> std::uint8_t
	{ return static_cast<std::uint8_t>(static_cast<unsigned char>(body[idx % body.size()])); };
	const std::uint8_t flags = byte_at(0u);
	const std::uint8_t png_mode = flags & 0x03u;
	if (png_mode == 0u)
	{
		return to_zip_bytes(body);
	}

	std::vector<std::uint8_t> png = {137u, 80u, 78u, 71u, 13u, 10u, 26u, 10u};
	if (png_mode == 1u)
	{
		static constexpr std::array<std::uint8_t, 5> k_bit_depths = {1u, 2u, 4u, 8u, 16u};
		static constexpr std::array<std::uint8_t, 5> k_color_types = {0u, 2u, 3u, 4u, 6u};
		const std::uint32_t width =
			((flags & 0x10u) != 0u) ? 4097u : (static_cast<std::uint32_t>(byte_at(1u) % 16u) + 1u);
		const std::uint32_t height = static_cast<std::uint32_t>(byte_at(2u) % 16u) + 1u;
		const std::uint8_t bit_depth =
			((flags & 0x04u) != 0u) ? byte_at(3u) : k_bit_depths[byte_at(3u) % k_bit_depths.size()];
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
		const std::vector<std::uint8_t> idat =
			((flags & 0x40u) != 0u) ? idat_raw : make_zlib_stored(idat_raw);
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
		scanlines.reserve(static_cast<std::size_t>(height) *
						  (static_cast<std::size_t>(width) + 1u));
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
	scanlines.reserve(static_cast<std::size_t>(height) *
					  (static_cast<std::size_t>(width) * 4u + 1u));
	std::size_t cursor = 3u;
	for (std::uint32_t y = 0u; y < height; ++y)
	{
		scanlines.push_back(0u);
		for (std::uint32_t x = 0u; x < width; ++x)
		{
			scanlines.push_back(
				static_cast<std::uint8_t>(byte_at(cursor++) ^ static_cast<std::uint8_t>(x * 13u)));
			scanlines.push_back(
				static_cast<std::uint8_t>(byte_at(cursor++) ^ static_cast<std::uint8_t>(y * 17u)));
			scanlines.push_back(byte_at(cursor++));
			scanlines.push_back((flags & 0x20u) != 0u ? byte_at(cursor++) : 255u);
		}
	}
	append_png_chunk(png, "IDAT", make_zlib_stored(scanlines));
	append_png_chunk(png, "IEND", {});
	return png;
}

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
		const std::vector<std::uint8_t> encoded =
			entry.use_raw_payload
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

std::vector<ZipFuzzEntry> make_minimal_zip_pack_entries(std::string_view pack_id,
														std::string_view display_name,
														std::string_view prefix, bool deflate_some)
{
	const std::string pack_json = "{\n"
								  "  \"schema_version\": 1,\n"
								  "  \"id\": \"" +
								  std::string(pack_id) +
								  "\",\n"
								  "  \"display_name\": \"" +
								  std::string(display_name) +
								  "\",\n"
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
		ZipFuzzEntry{pfx + "pack.json", to_zip_bytes(pack_json), alt_method},
		ZipFuzzEntry{pfx + "palette.json", to_zip_bytes(k_palette_json), 0u},
		ZipFuzzEntry{pfx + "cards.json", to_zip_bytes(k_cards_json), alt_method},
		ZipFuzzEntry{pfx + "decks.json", to_zip_bytes(k_decks_json), 0u},
		ZipFuzzEntry{pfx + "clubs.json", to_zip_bytes(k_clubs_json), alt_method},
	};
}

void try_import_pack_zip(const std::vector<std::uint8_t>& zip_bytes,
						 const std::filesystem::path& packs_root)
{
	try
	{
		static const std::vector<std::string> k_builtin_ids = {"demo"};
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
			if (normalized.empty() || normalized.find('\0') != std::string::npos ||
				normalized.find('\\') != std::string::npos ||
				normalized.find(':') != std::string::npos || normalized.front() == '/' ||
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
			to_zip_bytes("fuzz"), static_cast<std::uint16_t>((ctrl & 0x08u) != 0u ? 8u : 0u)});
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
			raw_deflate.bytes = {137u, 80u, 78u, 71u};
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
			entries.push_back(ZipFuzzEntry{std::string(prefix) + "art/fuzz.png", body_bytes, 8u});
		}
		try_import_pack_zip(build_fuzz_zip_archive(entries), packs_root);
		return;
	}

	// mode == 3: structure-aware PNG embedded inside a DEFLATE ZIP archive.
	std::vector<ZipFuzzEntry> entries =
		make_minimal_zip_pack_entries("adv_zip_pack", "Adv Zip", "", true);
	entries.push_back(ZipFuzzEntry{"art/fuzz.png", make_fuzz_png(body), 8u});
	try_import_pack_zip(build_fuzz_zip_archive(entries), packs_root);
}
#endif
} // namespace manaclub::fuzz
