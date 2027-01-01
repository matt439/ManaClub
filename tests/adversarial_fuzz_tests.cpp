#include "game/pack_loader.h"
#include "game/resume_io.h"
#include "game/save_io.h"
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

	inline constexpr std::string_view k_b64url_alphabet =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
	inline constexpr std::string_view k_hex_digits = "0123456789abcdef";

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

	void write_minimal_valid_pack(const TempPackDir& dir, std::string_view pack_id = "adv_pack")
	{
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
}

#if defined(MANACLUB_LIBFUZZER_HARNESS)

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
	if (data == nullptr || size < 2u)
	{
		return 0;
	}

	static const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	static const world::CampaignSave default_save = world::make_default_save(pack);
	static const TempPackDir fuzz_pack_dir("libfuzzer");
	static constexpr std::array<std::string_view, 5> k_pack_files = {
		"pack.json",
		"cards.json",
		"decks.json",
		"clubs.json",
		"palette.json",
	};

	const std::uint8_t selector = data[0] % 4u;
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
	default:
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

	// Valid-CRC32 adversarial inner payloads that reach varint/flags/index/count parsing.
	std::vector<std::uint8_t> truncated_varint{ 0x80u, 0x80u, 0x80u };
	std::vector<std::uint8_t> overflow_varint(12u, 0xFFu);
	overflow_varint.push_back(0x01u);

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
	append_varint(zero_count, 0ULL);
	append_varint(zero_count, 0ULL);

	std::vector<std::uint8_t> int_max_dup_count;
	append_varint(int_max_dup_count, 0ULL);
	append_varint(int_max_dup_count, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
	append_varint(int_max_dup_count, 0ULL);
	append_varint(int_max_dup_count, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));

	std::vector<std::uint8_t> mc2_unknown_flags;
	append_varint(mc2_unknown_flags, 0xFFULL);

	std::vector<std::uint8_t> mc2_oversized_name;
	append_varint(mc2_oversized_name, 1ULL); // flag_name
	append_varint(mc2_oversized_name, world::max_deck_code_name_bytes + 10u);
	mc2_oversized_name.resize(mc2_oversized_name.size() + world::max_deck_code_name_bytes + 10u, 'A');

	std::vector<std::uint8_t> mc2_truncated_name;
	append_varint(mc2_truncated_name, 1ULL);
	append_varint(mc2_truncated_name, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
	mc2_truncated_name.push_back('X');

	std::vector<std::uint8_t> mc2_nul_name;
	append_varint(mc2_nul_name, 1ULL);
	append_varint(mc2_nul_name, 4ULL);
	mc2_nul_name.insert(mc2_nul_name.end(), { 'A', 0x00u, 'B', 'C' });
	append_varint(mc2_nul_name, 0ULL);
	append_varint(mc2_nul_name, 0ULL);

	std::vector<std::uint8_t> mc2_huge_sideboard;
	append_varint(mc2_huge_sideboard, 0ULL); // flags
	append_varint(mc2_huge_sideboard, 1ULL); // main count = 1
	append_varint(mc2_huge_sideboard, 0ULL);
	append_varint(mc2_huge_sideboard, 1ULL);
	append_varint(mc2_huge_sideboard, 1ULL); // sideboard count = 1
	append_varint(mc2_huge_sideboard, 0ULL);
	append_varint(mc2_huge_sideboard, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));

	const std::vector<std::string> signed_bad_codes = {
		build_signed_deck_code("MC1", pack.id, truncated_varint),
		build_signed_deck_code("MC1", pack.id, overflow_varint),
		build_signed_deck_code("MC1", pack.id, oob_index),
		build_signed_deck_code("MC1", pack.id, int_max_index),
		build_signed_deck_code("MC1", pack.id, uint64_max_index),
		build_signed_deck_code("MC1", pack.id, zero_count),
		build_signed_deck_code("MC2", pack.id, mc2_unknown_flags),
		build_signed_deck_code("MC2", pack.id, mc2_oversized_name),
		build_signed_deck_code("MC2", pack.id, mc2_truncated_name),
		build_signed_deck_code("MC2", pack.id, mc2_nul_name),
		build_signed_deck_code("MC2", pack.id, mc2_huge_sideboard),
		build_signed_deck_code("MC1", pack.id, std::vector<std::uint8_t>(65536u, 0x80u)),
	};

	for (const std::string& code : signed_bad_codes)
	{
		const world::DeckCodeDecodeResult dec = world::decode_deck_code(code, pack);
		CHECK(!dec.ok);
		const world::DeckCodeImportSummary imp = world::import_deck_code_clamped(code, save, pack);
		CHECK(!imp.ok);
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
		"{\"schema_version\":8,\"pack_id\":\"" +
		std::string(game::max_save_json_bytes + 32u, 'a') + "\"}";

	const std::vector<std::string> bad_saves = {
		"",
		"{",
		"[]",
		"null",
		std::string("{\"schema_version\":8\0}", 21u),
		std::string("\0{\"schema_version\":8}", 21u),
		deep_obj,
		deep_arr,
		oversized_save,
		R"({"schema_version":0,"pack_id":"demo"})",
		R"({"schema_version":-1,"pack_id":"demo"})",
		R"({"schema_version":2147483647,"pack_id":"demo"})",
		R"({"schema_version":-2147483648,"pack_id":"demo"})",
		R"({"schema_version":9,"pack_id":"demo"})",
		R"({"schema_version":"8","pack_id":"demo"})",
		R"({"schema_version":8,"pack_id":"../demo","unknown_key":1})",
		R"({"schema_version":8,"pack_id":"demo","currency":9999999999999999999999})",
	};

	for (const std::string& json : bad_saves)
	{
		CHECK(!try_parse_and_sanitize_save(json, pack));
	}

	// Sample truncations across a real serialized save.
	for (std::size_t len = 0; len < valid_json.size(); len += 7u)
	{
		CHECK(!try_parse_and_sanitize_save(std::string_view(valid_json.data(), len), pack));
	}

	// Direct sanitize_save stress with extreme numeric values, traversal IDs, and oversized slots.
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
}

TEST_CASE("Adversarial resume snapshots reject corrupted, legacy, deep, oversized, and invalid-invariant inputs")
{
	const world::PackData pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const game::ResumeSnapshot valid_snap = make_valid_resume_snapshot(pack);
	const std::string valid_json = game::serialize_resume_snapshot(valid_snap);

	const std::string deep_obj = std::string(64u, '{') + std::string(64u, '}');
	const std::string deep_arr = std::string(64u, '[') + std::string(64u, ']');
	const std::string oversized_resume =
		"{\"schema_version\":3,\"pack_id\":\"" +
		std::string(game::max_resume_json_bytes + 32u, 'b') + "\"}";

	const std::vector<std::string> bad_resumes = {
		"",
		"{",
		"[]",
		"null",
		std::string("{\"schema_version\":3\0}", 21u),
		std::string("\0{\"schema_version\":3}", 21u),
		deep_obj,
		deep_arr,
		oversized_resume,
		R"({"schema_version":0,"pack_id":"demo"})",
		R"({"schema_version":1,"pack_id":"demo"})",
		R"({"schema_version":4,"pack_id":"demo"})",
		R"({"schema_version":2147483647,"pack_id":"demo"})",
		R"({"schema_version":-1,"pack_id":"demo"})",
		R"({"schema_version":3,"pack_id":"../demo"})",
		R"({"schema_version":3,"pack_id":"other_pack"})",
		R"({"schema_version":3,"pack_id":"demo","cup_modifier":"not_a_modifier"})",
		R"({"schema_version":3,"pack_id":"demo","pending_attackers":[2147483647]})",
		R"({"schema_version":2,"pack_id":"demo","pending_attackers":[]})",
		R"({"schema_version":3,"pack_id":"demo","unknown_field":true})",
	};

	for (const std::string& json : bad_resumes)
	{
		CHECK(!try_parse_and_validate_resume(json, pack));
	}

	// Sample truncations across a real serialized v3 resume snapshot.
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
		"boosters.json", "puzzles.json", "achievements.json", "bounties.json", "quests.json", "rivals.json" })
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

	// discover_staged_packs quarantines malformed/traversal packs instead of throwing.
	TempPackDir content_root("discover_root");
	REQUIRE(content_root.write_file("packs/../escape/pack.json", "{}"));
	REQUIRE(content_root.write_file("packs/bad_pack/pack.json", deep_json));
	const std::vector<game::StagedPackInfo> staged =
		game::discover_staged_packs(content_root.path().string(), "", false);
	for (const game::StagedPackInfo& info : staged)
	{
		if (info.id == "bad_pack")
		{
			CHECK(!info.valid);
		}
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
	const world::DeckDef* opp = world::find_deck(pack, pack.starter_deck_ids.back());
	REQUIRE(opp != nullptr);
	std::vector<std::string> d0;
	std::vector<std::string> d1;
	for (const world::DeckEntry& e : starter->entries)
	{
		d0.insert(d0.end(), static_cast<std::size_t>(std::max(0, e.count)), e.card_id);
	}
	for (const world::DeckEntry& e : opp->entries)
	{
		d1.insert(d1.end(), static_cast<std::size_t>(std::max(0, e.count)), e.card_id);
	}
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

#endif
