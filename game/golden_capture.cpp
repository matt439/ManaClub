#include "game/golden_capture.h"

#include <stdexcept>

#if !defined(__EMSCRIPTEN__)

#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "engine/render/renderer.h"
#include "engine/render/resolution_manager.h"
#include "game/game_session.h"
#include "game/json_codec.h"
#include "game/resume_io.h"
#include "game/states/card_gallery_state.h"
#include "game/states/club_overworld_state.h"
#include "game/states/deck_builder_state.h"
#include "game/states/duel_state.h"
#include "game/states/puzzle_state.h"
#include "game/states/settings_state.h"
#include "game/states/shop_state.h"
#include "game/states/skirmish_state.h"
#include "game/states/starter_picker_state.h"
#include "game/states/title_state.h"
#include "rules/card.h"
#include "rules/mana.h"
#include "rules/match.h"
#include "world/campaign.h"
#include "world/club.h"
#include "world/pack.h"

#include <lodepng.h>

#if defined(_WIN32)
#include <Windows.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace manaclub::game
{
namespace
{
	constexpr std::uint32_t min_unique_colors = 4u;
	constexpr int max_resize_wait_ticks = 20;
	constexpr int duel_warmup_ticks = 120; // Clears 1.8s toast + 0.15s fade-in deterministically.
	constexpr float fixed_dt = 1.0f / 60.0f;
	constexpr int manifest_schema_version = 1;
	constexpr std::string_view golden_pack_id = "demo";
	constexpr std::size_t max_golden_png_bytes = 16u * 1024u * 1024u;
	constexpr std::uint64_t golden_shop_rotation_seed = 0x7A3D19C54B2E8F01ULL;
	constexpr std::uint64_t golden_bounty_rotation_seed = 0x51A7BEEF12345678ULL;
	constexpr double min_variant_diff_pixel_ratio = 0.001;
	constexpr double min_variant_mean_abs_error = 0.05;

	enum class GoldenSceneKind : std::uint8_t
	{
		title,
		duel,
		starter_picker,
		club_overworld,
		deck_builder,
		card_gallery,
		shop,
		settings,
		puzzle,
		skirmish,
	};

	struct GoldenFrameSpec
	{
		std::string_view name;
		std::string_view file;
		GoldenSceneKind scene;
		int width;
		int height;
		bool colorblind;
		world::DisplayFilter filter;
		bool compare_against_duel_base;
		bool uses_seeded_campaign_save;
	};

	constexpr std::array<GoldenFrameSpec, 15> golden_frames = {{
		// Existing 7 frames (keep order and settings intact for byte-identical output).
		{"title_288x512", "title_288x512.png", GoldenSceneKind::title, 288, 512, false,
		 world::DisplayFilter::off, false, false},
		{"duel_288x512", "duel_288x512.png", GoldenSceneKind::duel, 288, 512, false,
		 world::DisplayFilter::off, false, false},
		{"duel_288x640", "duel_288x640.png", GoldenSceneKind::duel, 288, 640, false,
		 world::DisplayFilter::off, false, false},
		{"duel_colorblind_288x512", "duel_colorblind_288x512.png", GoldenSceneKind::duel, 288, 512,
		 true, world::DisplayFilter::off, true, false},
		{"duel_lcd_288x512", "duel_lcd_288x512.png", GoldenSceneKind::duel, 288, 512, false,
		 world::DisplayFilter::lcd, true, false},
		{"duel_lcd_576x1024", "duel_lcd_576x1024.png", GoldenSceneKind::duel, 576, 1024, false,
		 world::DisplayFilter::lcd, false, false},
		{"duel_crt_288x512", "duel_crt_288x512.png", GoldenSceneKind::duel, 288, 512, false,
		 world::DisplayFilter::crt, true, false},
		// Additional 8 portrait 288x512 captures (10/18 state coverage).
		{"starter_picker_288x512", "starter_picker_288x512.png", GoldenSceneKind::starter_picker,
		 288, 512, false, world::DisplayFilter::off, false, false},
		{"club_overworld_288x512", "club_overworld_288x512.png", GoldenSceneKind::club_overworld,
		 288, 512, false, world::DisplayFilter::off, false, true},
		{"deck_builder_288x512", "deck_builder_288x512.png", GoldenSceneKind::deck_builder, 288,
		 512, false, world::DisplayFilter::off, false, true},
		{"card_gallery_288x512", "card_gallery_288x512.png", GoldenSceneKind::card_gallery, 288,
		 512, false, world::DisplayFilter::off, false, true},
		{"shop_288x512", "shop_288x512.png", GoldenSceneKind::shop, 288, 512, false,
		 world::DisplayFilter::off, false, true},
		{"settings_288x512", "settings_288x512.png", GoldenSceneKind::settings, 288, 512, false,
		 world::DisplayFilter::off, false, false},
		{"puzzle_288x512", "puzzle_288x512.png", GoldenSceneKind::puzzle, 288, 512, false,
		 world::DisplayFilter::off, false, true},
		{"skirmish_288x512", "skirmish_288x512.png", GoldenSceneKind::skirmish, 288, 512, false,
		 world::DisplayFilter::off, false, true},
	}};

	struct FrameImage
	{
		int width = 0;
		int height = 0;
		std::vector<unsigned char> rgba;
	};

	struct FrameMetrics
	{
		std::uint32_t unique_colors = 0;
		int max_channel_diff = 0;
		std::size_t diff_pixels = 0;
		double diff_pixel_ratio = 0.0;
		double mean_abs_error = 0.0;
	};

	struct FrameReportEntry
	{
		std::string name;
		std::string file;
		int width = 0;
		int height = 0;
		std::string sha256;
		std::uint32_t unique_colors = 0;
		bool passed = true;
		std::string detail;
	};

	struct PendingGoldenWrite
	{
		std::filesystem::path path;
		std::vector<unsigned char> bytes;
	};

	struct ValidatedManifest
	{
		int max_channel_diff = 0;
		double max_diff_pixel_ratio = 0.0;
		double max_mean_abs_error = 0.0;
		std::array<std::optional<FrameImage>, golden_frames.size()> reference_frames{};
	};

	struct StartupExtraPacksDirGuard
	{
		std::string previous;

		StartupExtraPacksDirGuard() : previous(startup_extra_packs_dir())
		{
			set_startup_extra_packs_dir({});
		}

		~StartupExtraPacksDirGuard() noexcept
		{
			try
			{
				set_startup_extra_packs_dir(std::move(this->previous));
			}
			catch (...)
			{
			}
		}

		StartupExtraPacksDirGuard(const StartupExtraPacksDirGuard&) = delete;
		StartupExtraPacksDirGuard& operator=(const StartupExtraPacksDirGuard&) = delete;
	};

	bool is_lowercase_sha256_hex(std::string_view text) noexcept
	{
		if (text.size() != 64u)
		{
			return false;
		}
		for (const char ch : text)
		{
			const bool is_digit = (ch >= '0' && ch <= '9');
			const bool is_lower_hex = (ch >= 'a' && ch <= 'f');
			if (!is_digit && !is_lower_hex)
			{
				return false;
			}
		}
		return true;
	}

	// Minimal FIPS 180-4 SHA-256 helper so manifest checksums require zero extra deps.
	constexpr std::uint32_t rotr32(std::uint32_t x, unsigned n) noexcept
	{
		return (x >> n) | (x << (32u - n));
	}

	std::string sha256_hex(const std::vector<unsigned char>& bytes)
	{
		static constexpr std::array<std::uint32_t, 64> k = {{
			0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
			0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
			0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
			0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
			0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
			0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
			0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
			0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
			0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
			0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
			0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
		}};

		std::array<std::uint32_t, 8> h = {{
			0x6a09e667u,
			0xbb67ae85u,
			0x3c6ef372u,
			0xa54ff53au,
			0x510e527fu,
			0x9b05688cu,
			0x1f83d9abu,
			0x5be0cd19u,
		}};

		std::vector<unsigned char> padded = bytes;
		const std::uint64_t bit_len = static_cast<std::uint64_t>(bytes.size()) * 8u;
		padded.push_back(0x80u);
		while ((padded.size() % 64u) != 56u)
		{
			padded.push_back(0x00u);
		}
		for (int shift = 56; shift >= 0; shift -= 8)
		{
			padded.push_back(static_cast<unsigned char>((bit_len >> shift) & 0xFFu));
		}

		for (std::size_t chunk = 0; chunk < padded.size(); chunk += 64u)
		{
			std::array<std::uint32_t, 64> w{};
			for (std::size_t i = 0; i < 16u; ++i)
			{
				const std::size_t off = chunk + i * 4u;
				w[i] = (static_cast<std::uint32_t>(padded[off]) << 24u) |
					   (static_cast<std::uint32_t>(padded[off + 1u]) << 16u) |
					   (static_cast<std::uint32_t>(padded[off + 2u]) << 8u) |
					   static_cast<std::uint32_t>(padded[off + 3u]);
			}
			for (std::size_t i = 16u; i < 64u; ++i)
			{
				const std::uint32_t s0 =
					rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
				const std::uint32_t s1 =
					rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
				w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
			}

			std::uint32_t a = h[0];
			std::uint32_t b = h[1];
			std::uint32_t c = h[2];
			std::uint32_t d = h[3];
			std::uint32_t e = h[4];
			std::uint32_t f = h[5];
			std::uint32_t g = h[6];
			std::uint32_t hh = h[7];

			for (std::size_t i = 0; i < 64u; ++i)
			{
				const std::uint32_t s1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
				const std::uint32_t ch = (e & f) ^ ((~e) & g);
				const std::uint32_t temp1 = hh + s1 + ch + k[i] + w[i];
				const std::uint32_t s0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
				const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
				const std::uint32_t temp2 = s0 + maj;

				hh = g;
				g = f;
				f = e;
				e = d + temp1;
				d = c;
				c = b;
				b = a;
				a = temp1 + temp2;
			}

			h[0] += a;
			h[1] += b;
			h[2] += c;
			h[3] += d;
			h[4] += e;
			h[5] += f;
			h[6] += g;
			h[7] += hh;
		}

		static constexpr char hex[] = "0123456789abcdef";
		std::string out;
		out.reserve(64u);
		for (const std::uint32_t word : h)
		{
			for (int shift = 28; shift >= 0; shift -= 4)
			{
				out.push_back(hex[(word >> shift) & 0xFu]);
			}
		}
		return out;
	}

	void ensure_stderr_attached() noexcept
	{
#if defined(_WIN32)
		const HANDLE err_handle = GetStdHandle(STD_ERROR_HANDLE);
		if (err_handle != nullptr && err_handle != INVALID_HANDLE_VALUE &&
			GetFileType(err_handle) != FILE_TYPE_UNKNOWN)
		{
			return;
		}
		if (AttachConsole(ATTACH_PARENT_PROCESS) != 0)
		{
			FILE* stream = nullptr;
			(void)freopen_s(&stream, "CONOUT$", "w", stdout);
			(void)freopen_s(&stream, "CONOUT$", "w", stderr);
		}
#endif
	}

	void emit_stderr_line(std::string_view line) noexcept
	{
		try
		{
			std::fwrite(line.data(), 1u, line.size(), stderr);
			std::fputc('\n', stderr);
			std::fflush(stderr);
		}
		catch (...)
		{
		}
	}

	std::uint32_t count_unique_colors(const FrameImage& img)
	{
		std::unordered_set<std::uint32_t> unique;
		unique.reserve(256u);
		const std::size_t pixel_count =
			static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.height);
		for (std::size_t i = 0; i < pixel_count; ++i)
		{
			const std::size_t off = i * 4u;
			const std::uint32_t packed = (static_cast<std::uint32_t>(img.rgba[off]) << 24u) |
										 (static_cast<std::uint32_t>(img.rgba[off + 1u]) << 16u) |
										 (static_cast<std::uint32_t>(img.rgba[off + 2u]) << 8u) |
										 static_cast<std::uint32_t>(img.rgba[off + 3u]);
			unique.insert(packed);
		}
		return static_cast<std::uint32_t>(unique.size());
	}

	FrameMetrics compare_images(const FrameImage& actual, const FrameImage& ref,
								int per_channel_tolerance, FrameImage* out_diff = nullptr)
	{
		FrameMetrics metrics;
		if (actual.width != ref.width || actual.height != ref.height)
		{
			metrics.max_channel_diff = 255;
			metrics.diff_pixel_ratio = 1.0;
			metrics.mean_abs_error = 255.0;
			return metrics;
		}
		const std::size_t pixel_count =
			static_cast<std::size_t>(actual.width) * static_cast<std::size_t>(actual.height);
		if (out_diff != nullptr)
		{
			out_diff->width = actual.width;
			out_diff->height = actual.height;
			out_diff->rgba.assign(pixel_count * 4u, 255u);
		}
		double abs_sum = 0.0;
		for (std::size_t i = 0; i < pixel_count; ++i)
		{
			const std::size_t off = i * 4u;
			int pixel_max = 0;
			for (std::size_t c = 0; c < 4u; ++c)
			{
				const int d = std::abs(static_cast<int>(actual.rgba[off + c]) -
									   static_cast<int>(ref.rgba[off + c]));
				abs_sum += static_cast<double>(d);
				if (d > pixel_max)
				{
					pixel_max = d;
				}
				if (out_diff != nullptr && c < 3u)
				{
					out_diff->rgba[off + c] = static_cast<unsigned char>(std::min(255, d * 8));
				}
			}
			if (out_diff != nullptr)
			{
				out_diff->rgba[off + 3u] = 255u;
			}
			if (pixel_max > metrics.max_channel_diff)
			{
				metrics.max_channel_diff = pixel_max;
			}
			if (pixel_max > per_channel_tolerance)
			{
				++metrics.diff_pixels;
			}
		}
		if (pixel_count > 0u)
		{
			metrics.diff_pixel_ratio =
				static_cast<double>(metrics.diff_pixels) / static_cast<double>(pixel_count);
			metrics.mean_abs_error = abs_sum / static_cast<double>(pixel_count * 4u);
		}
		return metrics;
	}

	std::vector<unsigned char> encode_png_rgba(const FrameImage& img)
	{
		std::vector<unsigned char> png;
		const unsigned err = lodepng::encode(png, img.rgba, static_cast<unsigned>(img.width),
											 static_cast<unsigned>(img.height));
		if (err != 0u)
		{
			throw std::runtime_error("Failed to encode PNG: " +
									 std::string(lodepng_error_text(err)));
		}
		return png;
	}

	void write_binary_file(const std::filesystem::path& path,
						   const std::vector<unsigned char>& bytes)
	{
		if (path.has_parent_path())
		{
			std::filesystem::create_directories(path.parent_path());
		}
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		if (!out.is_open())
		{
			throw std::runtime_error("Failed to open file for writing: " + path.string());
		}
		out.write(reinterpret_cast<const char*>(bytes.data()),
				  static_cast<std::streamsize>(bytes.size()));
		if (!out.good())
		{
			throw std::runtime_error("Failed to write file: " + path.string());
		}
	}

	void write_text_file(const std::filesystem::path& path, std::string_view text)
	{
		if (path.has_parent_path())
		{
			std::filesystem::create_directories(path.parent_path());
		}
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		if (!out.is_open())
		{
			throw std::runtime_error("Failed to open file for writing: " + path.string());
		}
		out.write(text.data(), static_cast<std::streamsize>(text.size()));
		if (!out.good())
		{
			throw std::runtime_error("Failed to write file: " + path.string());
		}
	}

	std::vector<unsigned char>
	read_binary_file_checked(const std::filesystem::path& path,
							 std::size_t max_bytes = max_golden_png_bytes)
	{
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
		const std::string utf8 = labrador::path_to_utf8(path);
		if (ec)
		{
			throw std::runtime_error("Failed to inspect golden PNG '" + utf8 +
									 "': " + ec.message());
		}
		if (st.type() == std::filesystem::file_type::not_found)
		{
			throw std::runtime_error("Golden PNG '" + utf8 + "' is missing.");
		}
		if (st.type() == std::filesystem::file_type::symlink)
		{
			throw std::runtime_error("Golden PNG '" + utf8 + "' must not be a symlink.");
		}
		if (st.type() != std::filesystem::file_type::regular)
		{
			throw std::runtime_error("Golden PNG '" + utf8 + "' is not a regular file.");
		}

		std::ifstream in(path, std::ios::binary);
		if (!in.is_open())
		{
			throw std::runtime_error("Failed to read golden PNG '" + utf8 + "'.");
		}

		std::vector<unsigned char> file_bytes;
		std::vector<char> chunk(64u * 1024u);
		while (in.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) || in.gcount() > 0)
		{
			const std::size_t got = static_cast<std::size_t>(in.gcount());
			if (got > max_bytes || file_bytes.size() > max_bytes - got)
			{
				throw std::runtime_error("Golden PNG '" + utf8 + "' exceeds maximum size of " +
										 std::to_string(max_bytes) + " bytes.");
			}
			const unsigned char* raw = reinterpret_cast<const unsigned char*>(chunk.data());
			file_bytes.insert(file_bytes.end(), raw, raw + got);
		}
		if (in.bad() || !in.eof())
		{
			throw std::runtime_error("Failed to read bytes from golden PNG '" + utf8 + "'.");
		}
		if (file_bytes.empty())
		{
			throw std::runtime_error("Golden PNG '" + utf8 + "' is empty or unreadable.");
		}
		return file_bytes;
	}

	FrameImage decode_png_rgba(const std::vector<unsigned char>& file_bytes,
							   const std::filesystem::path& path)
	{
		FrameImage img;
		unsigned w = 0u;
		unsigned h = 0u;
		const unsigned decode_err = lodepng::decode(img.rgba, w, h, file_bytes);
		if (decode_err != 0u)
		{
			throw std::runtime_error("Failed to decode golden PNG '" +
									 labrador::path_to_utf8(path) +
									 "': " + lodepng_error_text(decode_err));
		}
		if (w == 0u || h == 0u || w > static_cast<unsigned>(std::numeric_limits<int>::max()) ||
			h > static_cast<unsigned>(std::numeric_limits<int>::max()))
		{
			throw std::runtime_error("Golden PNG '" + labrador::path_to_utf8(path) +
									 "' has invalid dimensions.");
		}
		const std::size_t max_pixels = std::numeric_limits<std::size_t>::max() / 4u;
		const std::size_t w_sz = static_cast<std::size_t>(w);
		const std::size_t h_sz = static_cast<std::size_t>(h);
		if (w_sz > max_pixels / h_sz || img.rgba.size() != w_sz * h_sz * 4u)
		{
			throw std::runtime_error("Golden PNG '" + labrador::path_to_utf8(path) +
									 "' decoded to an unexpected RGBA buffer size.");
		}
		img.width = static_cast<int>(w);
		img.height = static_cast<int>(h);
		return img;
	}

	std::filesystem::path resolve_diff_dir(const std::filesystem::path& golden_dir)
	{
		const std::filesystem::path normalized = golden_dir.lexically_normal();
		if (normalized.filename() == "golden" && normalized.parent_path().filename() == "tests")
		{
			const std::filesystem::path repo_root = normalized.parent_path().parent_path();
			if (!repo_root.empty())
			{
				return repo_root / "out" / "golden_diffs";
			}
		}
		return std::filesystem::current_path() / "out" / "golden_diffs";
	}

	ValidatedManifest validate_manifest_json(const std::filesystem::path& manifest_path,
											 const std::filesystem::path& golden_dir,
											 std::string_view expected_pack_id,
											 const GoldenCaptureConfig& default_config)
	{
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(manifest_path, ec);
		const std::string manifest_utf8 = labrador::path_to_utf8(manifest_path);
		if (ec)
		{
			throw std::runtime_error("manifest.json: failed to inspect '" + manifest_utf8 +
									 "': " + ec.message());
		}
		if (st.type() == std::filesystem::file_type::not_found)
		{
			throw std::runtime_error("manifest.json is missing at '" + manifest_utf8 + "'.");
		}
		if (st.type() == std::filesystem::file_type::symlink)
		{
			throw std::runtime_error("manifest.json must not be a symlink: '" + manifest_utf8 +
									 "'.");
		}
		if (st.type() != std::filesystem::file_type::regular)
		{
			throw std::runtime_error("manifest.json is not a regular file: '" + manifest_utf8 +
									 "'.");
		}

		const labrador::JsonDocument doc =
			codec::read_json_file_bounded(manifest_utf8, 256u * 1024u, 12u, true);
		const labrador::JsonValue root = doc.root();
		static constexpr std::array<std::string_view, 4> root_keys = {"schema_version", "pack_id",
																	  "tolerance", "frames"};
		root.reject_unknown_keys(root_keys);
		if (root.integer("schema_version") != manifest_schema_version)
		{
			throw std::runtime_error("manifest.json: field 'schema_version' must equal " +
									 std::to_string(manifest_schema_version) + ".");
		}

		const std::string manifest_pack_id = root.identifier("pack_id");
		if (manifest_pack_id != expected_pack_id)
		{
			throw std::runtime_error("manifest.json: field 'pack_id' ('" + manifest_pack_id +
									 "') does not match active pack '" +
									 std::string(expected_pack_id) + "'.");
		}

		ValidatedManifest result;
		result.max_channel_diff = default_config.max_channel_diff;
		result.max_diff_pixel_ratio = default_config.max_diff_pixel_ratio;
		result.max_mean_abs_error = default_config.max_mean_abs_error;

		if (root.has("tolerance"))
		{
			const labrador::JsonValue tol = root.object("tolerance");
			static constexpr std::array<std::string_view, 3> tol_keys = {
				"max_channel_diff", "diff_pixel_ratio", "mean_abs_error"};
			tol.reject_unknown_keys(tol_keys);

			result.max_channel_diff = tol.integer("max_channel_diff");
			result.max_diff_pixel_ratio = tol.number_double("diff_pixel_ratio");
			result.max_mean_abs_error = tol.number_double("mean_abs_error");
			if (result.max_channel_diff < 0 || result.max_channel_diff > 255)
			{
				throw std::runtime_error(
					"manifest.json: 'tolerance.max_channel_diff' must be in [0, 255].");
			}
			if (!std::isfinite(result.max_diff_pixel_ratio) || result.max_diff_pixel_ratio < 0.0 ||
				result.max_diff_pixel_ratio > 1.0)
			{
				throw std::runtime_error(
					"manifest.json: 'tolerance.diff_pixel_ratio' must be finite and in [0, 1].");
			}
			if (!std::isfinite(result.max_mean_abs_error) || result.max_mean_abs_error < 0.0 ||
				result.max_mean_abs_error > 255.0)
			{
				throw std::runtime_error(
					"manifest.json: 'tolerance.mean_abs_error' must be finite and in [0, 255].");
			}
		}

		const labrador::JsonValue frames = root.array("frames");
		if (frames.size() != golden_frames.size())
		{
			throw std::runtime_error("manifest.json: 'frames' count (" +
									 std::to_string(frames.size()) +
									 ") does not match expected frame count (" +
									 std::to_string(golden_frames.size()) + ").");
		}

		static constexpr std::array<std::string_view, 6> frame_keys = {
			"name", "file", "width", "height", "sha256", "unique_colors"};
		std::unordered_set<std::string> seen_names;
		std::unordered_set<std::string> seen_files;
		std::array<bool, golden_frames.size()> matched{};

		for (std::size_t i = 0; i < frames.size(); ++i)
		{
			const labrador::JsonValue frame_node = frames.at(i);
			frame_node.reject_unknown_keys(frame_keys);

			const std::string frame_name = frame_node.identifier("name");
			if (!seen_names.insert(frame_name).second)
			{
				throw std::runtime_error("manifest.json: duplicate frame name '" + frame_name +
										 "'.");
			}

			std::size_t spec_idx = golden_frames.size();
			for (std::size_t j = 0; j < golden_frames.size(); ++j)
			{
				if (golden_frames[j].name == frame_name)
				{
					spec_idx = j;
					break;
				}
			}
			if (spec_idx == golden_frames.size())
			{
				throw std::runtime_error("manifest.json: unknown frame name '" + frame_name + "'.");
			}

			const GoldenFrameSpec& expected = golden_frames[spec_idx];
			const std::string frame_file = frame_node.identifier("file");
			if (!seen_files.insert(frame_file).second)
			{
				throw std::runtime_error("manifest.json: duplicate frame file '" + frame_file +
										 "'.");
			}
			if (frame_file != expected.file)
			{
				throw std::runtime_error(
					"manifest.json: frame '" + frame_name + "' field 'file' ('" + frame_file +
					"') does not match expected '" + std::string(expected.file) + "'.");
			}

			const int frame_w = frame_node.integer("width");
			const int frame_h = frame_node.integer("height");
			if (frame_w != expected.width || frame_h != expected.height)
			{
				throw std::runtime_error("manifest.json: frame '" + frame_name + "' dimensions (" +
										 std::to_string(frame_w) + "x" + std::to_string(frame_h) +
										 ") do not match expected (" +
										 std::to_string(expected.width) + "x" +
										 std::to_string(expected.height) + ").");
			}

			const std::string expected_sha256 = frame_node.identifier("sha256");
			if (!is_lowercase_sha256_hex(expected_sha256))
			{
				throw std::runtime_error("manifest.json: frame '" + frame_name +
										 "' field 'sha256' must be 64 lowercase hex characters.");
			}

			const std::uint64_t colors_u64 = frame_node.uinteger64("unique_colors");
			if (colors_u64 < min_unique_colors ||
				colors_u64 > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()))
			{
				throw std::runtime_error("manifest.json: frame '" + frame_name +
										 "' field 'unique_colors' is out of range.");
			}
			const std::uint32_t expected_colors = static_cast<std::uint32_t>(colors_u64);

			const std::filesystem::path ref_path = golden_dir / frame_file;
			const std::vector<unsigned char> ref_bytes = read_binary_file_checked(ref_path);
			const std::string actual_sha256 = sha256_hex(ref_bytes);
			if (actual_sha256 != expected_sha256)
			{
				throw std::runtime_error("manifest.json: frame '" + frame_name + "' ('" +
										 frame_file + "') sha256 mismatch (manifest=" +
										 expected_sha256 + ", file=" + actual_sha256 + ").");
			}

			FrameImage ref_img = decode_png_rgba(ref_bytes, ref_path);
			if (ref_img.width != frame_w || ref_img.height != frame_h)
			{
				throw std::runtime_error(
					"manifest.json: frame '" + frame_name + "' ('" + frame_file +
					"') PNG dimensions (" + std::to_string(ref_img.width) + "x" +
					std::to_string(ref_img.height) + ") do not match manifest (" +
					std::to_string(frame_w) + "x" + std::to_string(frame_h) + ").");
			}

			const std::uint32_t actual_colors = count_unique_colors(ref_img);
			if (actual_colors != expected_colors)
			{
				throw std::runtime_error(
					"manifest.json: frame '" + frame_name + "' ('" + frame_file +
					"') unique_colors mismatch (manifest=" + std::to_string(expected_colors) +
					", file=" + std::to_string(actual_colors) + ").");
			}

			matched[spec_idx] = true;
			result.reference_frames[spec_idx] = std::move(ref_img);
		}

		for (std::size_t j = 0; j < golden_frames.size(); ++j)
		{
			if (!matched[j])
			{
				throw std::runtime_error("manifest.json: missing expected frame '" +
										 std::string(golden_frames[j].name) + "'.");
			}
		}

		return result;
	}

	std::string serialize_manifest(const std::string& pack_id, const GoldenCaptureConfig& config,
								   const std::vector<FrameReportEntry>& entries)
	{
		labrador::JsonWriter writer(true);
		writer.begin_object();
		writer.key("schema_version");
		writer.integer(manifest_schema_version);
		writer.key("pack_id");
		writer.string(pack_id);
		writer.key("tolerance");
		writer.begin_object();
		writer.key("max_channel_diff");
		writer.integer(config.max_channel_diff);
		writer.key("diff_pixel_ratio");
		writer.number(config.max_diff_pixel_ratio);
		writer.key("mean_abs_error");
		writer.number(config.max_mean_abs_error);
		writer.end_object();
		writer.key("frames");
		writer.begin_array();
		for (const FrameReportEntry& entry : entries)
		{
			writer.begin_object();
			writer.key("name");
			writer.string(entry.name);
			writer.key("file");
			writer.string(entry.file);
			writer.key("width");
			writer.integer(entry.width);
			writer.key("height");
			writer.integer(entry.height);
			writer.key("sha256");
			writer.string(entry.sha256);
			writer.key("unique_colors");
			writer.uinteger(entry.unique_colors);
			writer.end_object();
		}
		writer.end_array();
		writer.end_object();
		return writer.finish();
	}

	std::string format_report(bool update_mode, const GoldenCaptureConfig& config,
							  const std::vector<FrameReportEntry>& entries, bool all_passed)
	{
		std::ostringstream out;
		out << (update_mode ? "Golden update" : "Golden check") << " ("
			<< (all_passed ? "PASS" : "FAIL") << ")"
			<< " dir=" << config.golden_dir << " tol(ch<=" << config.max_channel_diff
			<< ", ratio<=" << std::fixed << std::setprecision(4) << config.max_diff_pixel_ratio
			<< ", mae<=" << std::setprecision(3) << config.max_mean_abs_error << ")\n";
		for (const FrameReportEntry& entry : entries)
		{
			out << "  [" << (entry.passed ? "PASS" : "FAIL") << "] " << entry.name << " ("
				<< entry.width << "x" << entry.height << "): " << entry.detail << "\n";
		}
		return out.str();
	}

	bool card_produces_exact_color(const rules::CardDef& card, rules::ManaColor color) noexcept
	{
		if (card.type != rules::CardType::land || card.is_token)
		{
			return false;
		}
		const auto colors = rules::card_mana_colors(card);
		return colors.size() == 1u && colors.front() == color;
	}

	bool card_has_any_color(const rules::CardDef& card, rules::ManaColor color) noexcept
	{
		if (card.is_token || card.type == rules::CardType::land)
		{
			return false;
		}
		if (card.cost.colored[rules::color_index(color)] > 0)
		{
			return true;
		}
		return card.color.has_value() && *card.color == color;
	}

	// Builds a deterministic, pack-agnostic mid-game board (zero hardcoded card IDs)
	// exercising all 5 mana colors, creature keywords, counters, tapped lands,
	// ward/support equipment, and multi-color hand cards.
	ResumeSnapshot build_deterministic_duel_snapshot(const world::PackData& pack)
	{
		std::vector<const rules::CardDef*> sorted_cards;
		sorted_cards.reserve(pack.cards.size());
		for (const rules::CardDef& card : pack.cards)
		{
			if (!card.is_token)
			{
				sorted_cards.push_back(&card);
			}
		}
		std::sort(sorted_cards.begin(), sorted_cards.end(),
				  [](const rules::CardDef* a, const rules::CardDef* b) { return a->id < b->id; });

		auto find_basic_land = [&](rules::ManaColor color) -> const rules::CardDef*
		{
			for (const rules::CardDef* card : sorted_cards)
			{
				if (card_produces_exact_color(*card, color))
				{
					return card;
				}
			}
			for (const rules::CardDef* card : sorted_cards)
			{
				if (card->type == rules::CardType::land && rules::card_produces_color(*card, color))
				{
					return card;
				}
			}
			for (const rules::CardDef* card : sorted_cards)
			{
				if (card->type == rules::CardType::land)
				{
					return card;
				}
			}
			return nullptr;
		};

		std::array<const rules::CardDef*, rules::mana_color_count> lands{};
		for (std::size_t i = 0; i < rules::mana_color_count; ++i)
		{
			lands[i] = find_basic_land(static_cast<rules::ManaColor>(i));
		}

		std::unordered_set<std::string> used_creatures;
		auto pick_creature = [&](auto&& predicate) -> const rules::CardDef*
		{
			for (const rules::CardDef* card : sorted_cards)
			{
				if (card->type == rules::CardType::creature &&
					used_creatures.find(card->id) == used_creatures.end() && predicate(*card))
				{
					used_creatures.insert(card->id);
					return card;
				}
			}
			return nullptr;
		};

		const rules::CardDef* p_c0 =
			pick_creature([](const rules::CardDef& c)
						  { return c.keywords.has(rules::Keyword::flying) && c.ward_cost > 0; });
		if (p_c0 == nullptr)
		{
			p_c0 = pick_creature([](const rules::CardDef& c) { return c.ward_cost > 0; });
		}
		if (p_c0 == nullptr)
		{
			p_c0 = pick_creature([](const rules::CardDef& c)
								 { return c.keywords.has(rules::Keyword::flying); });
		}
		const rules::CardDef* p_c1 = pick_creature(
			[](const rules::CardDef& c)
			{
				return c.keywords.has(rules::Keyword::double_strike) ||
					   c.keywords.has(rules::Keyword::first_strike);
			});
		const rules::CardDef* p_c2 = pick_creature(
			[](const rules::CardDef& c)
			{
				return c.keywords.has(rules::Keyword::deathtouch) ||
					   c.keywords.has(rules::Keyword::trample) ||
					   c.keywords.has(rules::Keyword::lifelink) ||
					   c.keywords.has(rules::Keyword::vigilance);
			});
		const rules::CardDef* o_c0 = pick_creature(
			[](const rules::CardDef& c)
			{
				return c.keywords.has(rules::Keyword::reach) ||
					   c.keywords.has(rules::Keyword::defender) ||
					   c.keywords.has(rules::Keyword::vigilance);
			});
		const rules::CardDef* o_c1 = pick_creature(
			[](const rules::CardDef& c)
			{
				return c.keywords.has(rules::Keyword::flying) ||
					   c.keywords.has(rules::Keyword::menace) ||
					   c.keywords.has(rules::Keyword::trample);
			});
		const rules::CardDef* o_c2 =
			pick_creature([](const rules::CardDef& c) { return c.power >= 2 && c.toughness >= 3; });

		auto ensure_creature = [&](const rules::CardDef*& slot)
		{
			if (slot == nullptr)
			{
				slot = pick_creature([](const rules::CardDef&) { return true; });
			}
		};
		ensure_creature(p_c0);
		ensure_creature(p_c1);
		ensure_creature(p_c2);
		ensure_creature(o_c0);
		ensure_creature(o_c1);
		ensure_creature(o_c2);

		const rules::CardDef* equipment = nullptr;
		for (const rules::CardDef* card : sorted_cards)
		{
			if (card->type == rules::CardType::artifact && card->is_equipment)
			{
				equipment = card;
				break;
			}
		}

		std::vector<const rules::CardDef*> hand_cards;
		std::unordered_set<std::string> used_hand;
		for (std::size_t i = 0; i < rules::mana_color_count; ++i)
		{
			const auto mc = static_cast<rules::ManaColor>(i);
			const rules::CardDef* picked = nullptr;
			for (const rules::CardDef* card : sorted_cards)
			{
				if (!card_has_any_color(*card, mc) || used_hand.find(card->id) != used_hand.end())
				{
					continue;
				}
				if (card->cost.total() <= 4 && (card->type == rules::CardType::instant ||
												card->type == rules::CardType::sorcery ||
												card->type == rules::CardType::creature))
				{
					picked = card;
					break;
				}
			}
			if (picked != nullptr)
			{
				used_hand.insert(picked->id);
				hand_cards.push_back(picked);
			}
		}
		if (hand_cards.empty())
		{
			for (const rules::CardDef* card : sorted_cards)
			{
				if (card->type != rules::CardType::land)
				{
					hand_cards.push_back(card);
					if (hand_cards.size() >= 4u)
					{
						break;
					}
				}
			}
		}

		rules::PuzzleSpec spec;
		spec.seed = 4201u;
		spec.turn_number = 3;
		spec.starting_phase = rules::Phase::main_1;
		spec.active_player = 0;
		spec.max_creature_slots = pack.max_creature_slots;
		spec.max_support_slots = pack.max_support_slots;
		spec.player.life = 18;
		spec.opponent.life = 14;

		for (std::size_t i = 0; i < lands.size(); ++i)
		{
			if (lands[i] != nullptr)
			{
				rules::PuzzlePermanentSpec land_spec;
				land_spec.card_id = lands[i]->id;
				land_spec.tapped = (i == 2u);
				spec.player.battlefield.push_back(std::move(land_spec));
			}
		}
		for (std::size_t i = 0; i < 4u && i < lands.size(); ++i)
		{
			if (lands[i] != nullptr)
			{
				rules::PuzzlePermanentSpec land_spec;
				land_spec.card_id = lands[i]->id;
				land_spec.tapped = (i == 1u);
				spec.opponent.battlefield.push_back(std::move(land_spec));
			}
		}

		if (p_c0 != nullptr)
		{
			rules::PuzzlePermanentSpec ps;
			ps.card_id = p_c0->id;
			ps.plus_one_counters = 1;
			spec.player.battlefield.push_back(std::move(ps));
		}
		if (p_c1 != nullptr)
		{
			rules::PuzzlePermanentSpec ps;
			ps.card_id = p_c1->id;
			if (equipment != nullptr)
			{
				ps.attached_card_ids.push_back(equipment->id);
			}
			spec.player.battlefield.push_back(std::move(ps));
		}
		if (p_c2 != nullptr)
		{
			rules::PuzzlePermanentSpec ps;
			ps.card_id = p_c2->id;
			ps.tapped = true;
			spec.player.battlefield.push_back(std::move(ps));
		}

		if (o_c0 != nullptr)
		{
			rules::PuzzlePermanentSpec os;
			os.card_id = o_c0->id;
			os.damage = (o_c0->toughness >= 2) ? 1 : 0;
			spec.opponent.battlefield.push_back(std::move(os));
		}
		if (o_c1 != nullptr)
		{
			rules::PuzzlePermanentSpec os;
			os.card_id = o_c1->id;
			spec.opponent.battlefield.push_back(std::move(os));
		}
		if (o_c2 != nullptr)
		{
			rules::PuzzlePermanentSpec os;
			os.card_id = o_c2->id;
			os.plus_one_counters = 1;
			spec.opponent.battlefield.push_back(std::move(os));
		}

		for (const rules::CardDef* card : hand_cards)
		{
			spec.player.hand.push_back(card->id);
		}
		for (std::size_t i = 0; i < 3u && i < hand_cards.size(); ++i)
		{
			spec.opponent.hand.push_back(hand_cards[i]->id);
		}
		if (!hand_cards.empty())
		{
			spec.player.graveyard.push_back(hand_cards.front()->id);
		}
		for (std::size_t i = 0; i < 6u && i < sorted_cards.size(); ++i)
		{
			spec.player.library.push_back(sorted_cards[i]->id);
			spec.opponent.library.push_back(sorted_cards[i]->id);
		}

		rules::CardCatalog catalog(pack.cards);
		rules::MatchState match = rules::create_puzzle_match(spec, catalog);
		match.active_player = 0;
		match.priority_player = 0;
		match.phase = rules::Phase::main_1;
		match.turn_number = 3;

		world::NpcDef npc;
		if (!pack.clubs.empty() && !pack.clubs.front().npcs.empty())
		{
			npc = pack.clubs.front().npcs.front();
		}
		else
		{
			npc.id = "golden_opponent";
			npc.name = "Club Rival";
			npc.title = "Challenger";
		}

		DuelResumeContext ctx;
		ctx.kind = DuelResumeKind::campaign;
		if (!pack.clubs.empty())
		{
			ctx.club_id = pack.clubs.front().id;
		}
		ctx.npc = std::move(npc);
		ctx.seed = spec.seed;
		ctx.ai_tier = rules::AiDifficulty::veteran;
		ctx.boss_bgm = false;
		ctx.rematch_mode = false;
		ctx.player_deck_name = "Golden Deck";
		ctx.player_deck_cards = spec.player.library;
		ctx.opp_deck_cards = spec.opponent.library;

		ResumeSnapshot snapshot;
		snapshot.schema_version = current_resume_schema_version;
		snapshot.pack_id = pack.id;
		snapshot.duel_context = std::move(ctx);
		snapshot.match_state = std::move(match);
		return snapshot;
	}

	world::CampaignSave build_deterministic_campaign_save(const world::PackData& pack)
	{
		const std::string_view starter_id =
			!pack.starter_deck_ids.empty()
				? std::string_view(pack.starter_deck_ids.front())
				: (!pack.decks.empty() ? std::string_view(pack.decks.front().id)
									   : std::string_view{});
		world::CampaignSave save = world::make_new_game_save(pack, starter_id);
		save.active_deck_slot = 0;
		save.shop_rotation_seed = golden_shop_rotation_seed;
		save.bounty_rotation_seed = golden_bounty_rotation_seed;
		save.reduce_motion = true;
		save.colorblind_mode = false;
		save.high_contrast = false;
		save.large_text = false;
		save.display_filter = world::DisplayFilter::off;
		save.sfx_muted = true;
		save.music_muted = true;
		save.muted = true;
		world::sanitize_save(save, pack);
		return save;
	}

	class GoldenCaptureState final : public labrador::State
	{
	public:
		GoldenCaptureState(labrador::Application& app, GoldenCaptureConfig config,
						   int* out_exit_code)
			: app_(&app), config_(std::move(config)), out_exit_code_(out_exit_code)
		{
			if (this->config_.golden_dir.empty())
			{
				this->config_.golden_dir = "tests/golden";
			}
			if (this->out_exit_code_ != nullptr)
			{
				*this->out_exit_code_ = 1;
			}
		}

		void init() override
		{
			ensure_stderr_attached();
			try
			{
				this->session_ = std::make_shared<GameSession>();
				this->session_->model.include_default_pack_roots = false;
				this->session_->model.extra_packs_dir.clear();
				{
					const StartupExtraPacksDirGuard guard;
					this->session_->init(this->app_, false);
				}
				this->isolate_demo_pack();
				this->force_deterministic_session(false, world::DisplayFilter::off);
				this->base_save_ = this->session_->save;
				this->base_has_existing_save_ = this->session_->has_existing_save;
				this->seeded_save_ = build_deterministic_campaign_save(this->session_->pack);

				if (!this->config_.update)
				{
					const std::filesystem::path golden_dir =
						labrador::path_from_utf8(this->config_.golden_dir);
					const std::filesystem::path manifest_path = golden_dir / "manifest.json";
					ValidatedManifest manifest = validate_manifest_json(
						manifest_path, golden_dir, this->session_->pack.id, this->config_);
					this->config_.max_channel_diff = manifest.max_channel_diff;
					this->config_.max_diff_pixel_ratio = manifest.max_diff_pixel_ratio;
					this->config_.max_mean_abs_error = manifest.max_mean_abs_error;
					this->reference_frames_ = std::move(manifest.reference_frames);
				}

				this->prepare_current_shot();
			}
			catch (const std::exception& err)
			{
				this->abort_with_error(err.what());
			}
		}

		void update(float /*dt*/) override
		{
			if (this->finished_)
			{
				return;
			}
			try
			{
				if (this->step_index_ >= golden_frames.size())
				{
					this->finalize_and_quit();
					return;
				}
				if (this->needs_prepare_)
				{
					if (this->app_->frame_timings().frame <= this->last_capture_frame_)
					{
						return;
					}
					this->prepare_current_shot();
					this->needs_prepare_ = false;
				}

				const GoldenFrameSpec& spec = golden_frames[this->step_index_];
				labrador::Renderer* renderer = this->app_->renderer();
				if (renderer == nullptr)
				{
					throw std::runtime_error("Golden capture requires a non-null Renderer.");
				}

				const labrador::Vector2F bb = renderer->back_buffer_size();
				int bb_w = static_cast<int>(std::lround(bb.x));
				int bb_h = static_cast<int>(std::lround(bb.y));
				if (bb_w != spec.width || bb_h != spec.height)
				{
					if (++this->resize_wait_ticks_ > max_resize_wait_ticks)
					{
						throw std::runtime_error(
							"Timed out waiting for back buffer resize to " +
							std::to_string(spec.width) + "x" + std::to_string(spec.height) +
							" for frame '" + std::string(spec.name) + "' (actual " +
							std::to_string(bb_w) + "x" + std::to_string(bb_h) + ").");
					}
					if (this->resize_wait_ticks_ < 4)
					{
						this->app_->set_resolution(labrador::Vector2I(spec.width, spec.height));
						return;
					}
					// When the OS display clamps a windowed client rect (e.g. 1024x768 CI runner),
					// resize the swap-chain back buffer directly without invoking SetWindowPos.
					renderer->window_size_changed(spec.width, spec.height);
					if (this->app_->resolution_manager() != nullptr)
					{
						this->app_->resolution_manager()->set_resolution_exactly(
							labrador::Vector2I(spec.width, spec.height));
					}
					const labrador::Vector2F resized_bb = renderer->back_buffer_size();
					bb_w = static_cast<int>(std::lround(resized_bb.x));
					bb_h = static_cast<int>(std::lround(resized_bb.y));
					if (bb_w != spec.width || bb_h != spec.height)
					{
						return;
					}
				}

				this->force_deterministic_session(spec.colorblind, spec.filter);
				this->active_state_->on_window_size_changed(spec.width, spec.height);
				this->active_state_->update(0.0f);
				this->session_->sync_post_fx();

				// Exact Labrador Renderer::read_back_buffer() capture contract:
				// begin_frame() -> app.draw(*renderer) -> submit() -> read_back_buffer(),
				// strictly inside update() and NEVER calling end_frame().
				FrameImage captured;
				captured.width = bb_w;
				captured.height = bb_h;
				renderer->begin_frame();
				this->app_->draw(*renderer);
				renderer->submit();
				renderer->read_back_buffer(captured.rgba);

				const std::size_t expected_bytes = static_cast<std::size_t>(captured.width) *
												   static_cast<std::size_t>(captured.height) * 4u;
				if (captured.rgba.size() != expected_bytes)
				{
					throw std::runtime_error(
						"read_back_buffer returned unexpected byte count for '" +
						std::string(spec.name) + "': got " + std::to_string(captured.rgba.size()) +
						", expected " + std::to_string(expected_bytes) + ".");
				}

				this->process_captured_frame(spec, captured);

				++this->step_index_;
				if (this->step_index_ >= golden_frames.size())
				{
					this->finalize_and_quit();
				}
				else
				{
					// Wait until Application::render() publishes a completed frame
					// (end_frame() resets frame_begun == false) before calling
					// set_post_effects()/set_post_material() for the next shot.
					this->last_capture_frame_ = this->app_->frame_timings().frame;
					this->needs_prepare_ = true;
				}
			}
			catch (const std::exception& err)
			{
				this->abort_with_error(err.what());
			}
		}

		void draw(labrador::Renderer& renderer) const override
		{
			if (this->active_state_ != nullptr)
			{
				this->active_state_->draw(renderer);
			}
		}

		void on_window_size_changed(int width, int height) override
		{
			if (this->finished_ || this->needs_prepare_)
			{
				return;
			}
			if (this->session_ != nullptr)
			{
				this->session_->on_window_size_changed(width, height);
			}
			if (this->active_state_ != nullptr)
			{
				this->active_state_->on_window_size_changed(width, height);
			}
		}

	private:
		void isolate_demo_pack()
		{
			if (this->session_->pack.id != golden_pack_id)
			{
				const auto demo_it = std::find_if(
					this->session_->model.available_packs.begin(),
					this->session_->model.available_packs.end(), [](const StagedPackInfo& info)
					{ return info.id == golden_pack_id && info.valid; });
				if (demo_it == this->session_->model.available_packs.end())
				{
					throw std::runtime_error(
						"Golden capture requires valid bundled pack 'demo', but loaded '" +
						this->session_->pack.id + "' and no valid 'demo' pack was found.");
				}
				this->session_->switch_pack(std::string(golden_pack_id));
			}

			if (this->session_->pack.id != golden_pack_id ||
				this->session_->active_pack_id != golden_pack_id)
			{
				throw std::runtime_error("Golden capture must run with pack 'demo', got '" +
										 this->session_->pack.id + "'.");
			}

			std::erase_if(this->session_->model.available_packs,
						  [this](const StagedPackInfo& info)
						  {
							  return info.id != golden_pack_id || !info.valid ||
									 info.dir != this->session_->pack_dir;
						  });
			if (this->session_->model.available_packs.size() != 1u)
			{
				throw std::runtime_error(
					"Golden capture expected exactly 1 staged 'demo' pack entry, found " +
					std::to_string(this->session_->model.available_packs.size()) + ".");
			}

			this->session_->clear_warning();
			this->session_->clear_status_banner();
		}

		void force_deterministic_session(bool colorblind, world::DisplayFilter filter)
		{
			this->session_->save.reduce_motion = true;
			this->session_->save.colorblind_mode = colorblind;
			this->session_->save.high_contrast = false;
			this->session_->save.large_text = false;
			this->session_->save.display_filter = filter;
			this->session_->save.sfx_muted = true;
			this->session_->save.music_muted = true;
			this->session_->save.muted = true;
			this->session_->apply_accessibility_settings();
			this->session_->apply_audio_settings();
			this->session_->sync_post_fx();
		}

		std::unique_ptr<labrador::State> create_scene_state(GoldenSceneKind kind)
		{
			switch (kind)
			{
			case GoldenSceneKind::title:
				return std::make_unique<TitleState>(this->session_);
			case GoldenSceneKind::duel:
			{
				ResumeSnapshot snap = build_deterministic_duel_snapshot(this->session_->pack);
				return DuelState::create_resumed(this->session_, std::move(snap), {}, false);
			}
			case GoldenSceneKind::starter_picker:
				return std::make_unique<StarterPickerState>(this->session_, true);
			case GoldenSceneKind::club_overworld:
				return std::make_unique<ClubOverworldState>(this->session_, false);
			case GoldenSceneKind::deck_builder:
				return std::make_unique<DeckBuilderState>(this->session_);
			case GoldenSceneKind::card_gallery:
				return std::make_unique<CardGalleryState>(this->session_);
			case GoldenSceneKind::shop:
				return std::make_unique<ShopState>(this->session_);
			case GoldenSceneKind::settings:
				return std::make_unique<SettingsState>(this->session_, false);
			case GoldenSceneKind::puzzle:
				return std::make_unique<PuzzleState>(this->session_);
			case GoldenSceneKind::skirmish:
				return std::make_unique<SkirmishState>(this->session_);
			}
			throw std::logic_error("Unknown GoldenSceneKind.");
		}

		void prepare_current_shot()
		{
			const GoldenFrameSpec& spec = golden_frames[this->step_index_];
			this->resize_wait_ticks_ = 0;

			this->app_->set_resolution(labrador::Vector2I(spec.width, spec.height));
			const bool scene_changed = !this->active_state_ ||
									   !this->active_scene_kind_.has_value() ||
									   *this->active_scene_kind_ != spec.scene;
			if (scene_changed)
			{
				this->active_state_.reset();
				this->active_scene_kind_.reset();
				this->session_->save =
					spec.uses_seeded_campaign_save ? this->seeded_save_ : this->base_save_;
				this->session_->has_existing_save =
					spec.uses_seeded_campaign_save ? true : this->base_has_existing_save_;
				if (spec.scene == GoldenSceneKind::club_overworld)
				{
					// Capture the walkable Hub room instead of the auto-triggered welcome beat.
					this->session_->save.seen_beat_ids.push_back("beat_hub_welcome");
				}
				this->force_deterministic_session(spec.colorblind, spec.filter);

				this->active_state_ = this->create_scene_state(spec.scene);
				this->active_state_->init();
				if (spec.scene == GoldenSceneKind::duel)
				{
					for (int i = 0; i < duel_warmup_ticks; ++i)
					{
						this->active_state_->update(fixed_dt);
					}
				}
				this->active_scene_kind_ = spec.scene;
			}
			else
			{
				this->force_deterministic_session(spec.colorblind, spec.filter);
			}
		}

		void process_captured_frame(const GoldenFrameSpec& spec, const FrameImage& captured)
		{
			const std::uint32_t unique_colors = count_unique_colors(captured);
			if (spec.name == "duel_288x512")
			{
				this->duel_base_frame_ = captured;
			}

			FrameReportEntry entry;
			entry.name = std::string(spec.name);
			entry.file = std::string(spec.file);
			entry.width = captured.width;
			entry.height = captured.height;
			entry.unique_colors = unique_colors;

			std::vector<std::string> problems;
			if (unique_colors < min_unique_colors)
			{
				problems.push_back(
					"blank/solid frame (unique_colors=" + std::to_string(unique_colors) + " < " +
					std::to_string(min_unique_colors) + ")");
			}

			if (spec.compare_against_duel_base && this->duel_base_frame_.has_value())
			{
				const FrameMetrics delta = compare_images(captured, *this->duel_base_frame_, 0);
				if (delta.diff_pixel_ratio < min_variant_diff_pixel_ratio &&
					delta.mean_abs_error < min_variant_mean_abs_error)
				{
					std::ostringstream oss;
					oss << std::fixed << std::setprecision(4)
						<< "variant did not differ measurably from duel_288x512 "
						<< "(diff_ratio=" << delta.diff_pixel_ratio
						<< ", mae=" << delta.mean_abs_error << ")";
					problems.push_back(oss.str());
				}
			}

			std::vector<unsigned char> png_bytes = encode_png_rgba(captured);
			entry.sha256 = sha256_hex(png_bytes);

			const std::filesystem::path golden_dir =
				labrador::path_from_utf8(this->config_.golden_dir);
			const std::filesystem::path ref_path = golden_dir / entry.file;

			if (this->config_.update)
			{
				if (problems.empty())
				{
					const std::size_t png_size = png_bytes.size();
					this->pending_writes_.push_back(
						PendingGoldenWrite{ref_path, std::move(png_bytes)});
					std::ostringstream oss;
					oss << png_size << "B, unique_colors=" << unique_colors
						<< ", sha256=" << entry.sha256.substr(0, 12);
					entry.detail = oss.str();
				}
				else
				{
					entry.passed = false;
					entry.detail = join_problems(problems);
					this->all_passed_ = false;
				}
			}
			else
			{
				const std::optional<FrameImage>& cached_ref =
					this->reference_frames_[this->step_index_];
				if (!cached_ref.has_value())
				{
					throw std::runtime_error("Missing validated golden reference frame for '" +
											 entry.name + "'.");
				}
				const FrameImage& ref = *cached_ref;
				FrameImage diff_img;
				const FrameMetrics cmp =
					compare_images(captured, ref, this->config_.max_channel_diff, &diff_img);
				if (captured.width != ref.width || captured.height != ref.height)
				{
					problems.push_back(
						"dimension mismatch (actual=" + std::to_string(captured.width) + "x" +
						std::to_string(captured.height) + ", expected=" +
						std::to_string(ref.width) + "x" + std::to_string(ref.height) + ")");
				}
				else
				{
					if (cmp.diff_pixel_ratio > this->config_.max_diff_pixel_ratio)
					{
						std::ostringstream oss;
						oss << std::fixed << std::setprecision(4)
							<< "diff_pixel_ratio=" << cmp.diff_pixel_ratio << " > "
							<< this->config_.max_diff_pixel_ratio;
						problems.push_back(oss.str());
					}
					if (cmp.mean_abs_error > this->config_.max_mean_abs_error)
					{
						std::ostringstream oss;
						oss << std::fixed << std::setprecision(3)
							<< "mean_abs_error=" << cmp.mean_abs_error << " > "
							<< this->config_.max_mean_abs_error;
						problems.push_back(oss.str());
					}
				}

				if (problems.empty())
				{
					std::ostringstream oss;
					oss << std::fixed << std::setprecision(4) << "unique=" << unique_colors
						<< ", max_ch=" << cmp.max_channel_diff
						<< ", diff_ratio=" << cmp.diff_pixel_ratio
						<< ", mae=" << std::setprecision(3) << cmp.mean_abs_error;
					entry.detail = oss.str();
				}
				else
				{
					entry.passed = false;
					this->all_passed_ = false;
					const std::filesystem::path diff_dir = resolve_diff_dir(golden_dir);
					const std::filesystem::path actual_path =
						diff_dir / (entry.name + ".actual.png");
					write_binary_file(actual_path, png_bytes);
					if (diff_img.width > 0 && diff_img.height > 0)
					{
						const std::filesystem::path diff_path =
							diff_dir / (entry.name + ".diff.png");
						write_binary_file(diff_path, encode_png_rgba(diff_img));
					}
					std::ostringstream oss;
					oss << join_problems(problems) << " (max_ch=" << cmp.max_channel_diff
						<< ", diff_ratio=" << std::fixed << std::setprecision(4)
						<< cmp.diff_pixel_ratio << ", mae=" << std::setprecision(3)
						<< cmp.mean_abs_error << ", artifacts=" << diff_dir.string() << ")";
					entry.detail = oss.str();
				}
			}

			this->entries_.push_back(std::move(entry));
		}

		static std::string join_problems(const std::vector<std::string>& problems)
		{
			std::string out;
			for (std::size_t i = 0; i < problems.size(); ++i)
			{
				if (i > 0u)
				{
					out += "; ";
				}
				out += problems[i];
			}
			return out;
		}

		void finalize_and_quit()
		{
			this->finished_ = true;
			if (this->config_.update)
			{
				if (this->all_passed_)
				{
					if (this->pending_writes_.size() != golden_frames.size())
					{
						throw std::runtime_error("Golden update buffered " +
												 std::to_string(this->pending_writes_.size()) +
												 " PNG(s), expected " +
												 std::to_string(golden_frames.size()) + ".");
					}
					const std::filesystem::path manifest_path =
						labrador::path_from_utf8(this->config_.golden_dir) / "manifest.json";
					const std::string manifest_text =
						serialize_manifest(this->session_->pack.id, this->config_, this->entries_);
					for (const PendingGoldenWrite& pending : this->pending_writes_)
					{
						write_binary_file(pending.path, pending.bytes);
					}
					write_text_file(manifest_path, manifest_text);
					for (FrameReportEntry& entry : this->entries_)
					{
						entry.detail = "wrote " + entry.detail;
					}
				}
				else
				{
					for (FrameReportEntry& entry : this->entries_)
					{
						if (entry.passed)
						{
							entry.detail = "skipped (batch failed), " + entry.detail;
						}
					}
				}
				this->pending_writes_.clear();
			}

			const std::string report = format_report(this->config_.update, this->config_,
													 this->entries_, this->all_passed_);
			if (!this->config_.report_path.empty())
			{
				write_text_file(labrador::path_from_utf8(this->config_.report_path), report);
			}
			emit_stderr_line(report);

			if (this->out_exit_code_ != nullptr)
			{
				*this->out_exit_code_ = this->all_passed_ ? 0 : 1;
			}
			this->app_->quit();
		}

		void abort_with_error(std::string_view message)
		{
			this->finished_ = true;
			const std::string full = "Golden capture failed: " + std::string(message);
			if (!this->config_.report_path.empty())
			{
				try
				{
					write_text_file(labrador::path_from_utf8(this->config_.report_path),
									full + "\n");
				}
				catch (...)
				{
				}
			}
			emit_stderr_line(full);
			if (this->out_exit_code_ != nullptr)
			{
				*this->out_exit_code_ = 1;
			}
			this->app_->quit();
		}

		labrador::Application* app_ = nullptr;
		GoldenCaptureConfig config_;
		int* out_exit_code_ = nullptr;
		std::shared_ptr<GameSession> session_;
		world::CampaignSave base_save_;
		bool base_has_existing_save_ = false;
		world::CampaignSave seeded_save_;
		std::unique_ptr<labrador::State> active_state_;
		std::optional<GoldenSceneKind> active_scene_kind_;
		std::optional<FrameImage> duel_base_frame_;
		std::size_t step_index_ = 0;
		int resize_wait_ticks_ = 0;
		bool all_passed_ = true;
		bool finished_ = false;
		bool needs_prepare_ = false;
		std::uint64_t last_capture_frame_ = 0;
		std::vector<FrameReportEntry> entries_;
		std::vector<PendingGoldenWrite> pending_writes_;
		std::array<std::optional<FrameImage>, golden_frames.size()> reference_frames_{};
	};
} // namespace

std::unique_ptr<labrador::State> create_golden_capture_state(labrador::Application& app,
															 GoldenCaptureConfig config,
															 int* out_exit_code)
{
	return std::make_unique<GoldenCaptureState>(app, std::move(config), out_exit_code);
}
} // namespace manaclub::game

#else

namespace manaclub::game
{
std::unique_ptr<labrador::State>
create_golden_capture_state(labrador::Application&, GoldenCaptureConfig, int* out_exit_code)
{
	if (out_exit_code != nullptr)
	{
		*out_exit_code = 1;
	}
	throw std::logic_error("Golden capture is only supported on native builds.");
}
} // namespace manaclub::game

#endif
