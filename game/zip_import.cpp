#include "game/zip_import.h"

#include "engine/core/file_path.h"
#include "game/json_codec.h"
#include "game/pack_loader.h"
#include "world/pack.h"

#include <lodepng.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t k_eocd_min_size = 22u;
		constexpr std::size_t k_eocd_max_comment = 65535u;
		constexpr std::size_t k_cd_header_size = 46u;
		constexpr std::size_t k_local_header_size = 30u;
		constexpr std::size_t k_read_chunk_size = 64u * 1024u;
		constexpr std::size_t k_max_relative_path_bytes = 240u;
		constexpr std::size_t k_max_path_segments = 16u;
		constexpr std::size_t k_max_png_icc_bytes = 262144u;
		constexpr unsigned k_max_png_dimension = 4096u;
		constexpr std::uint64_t k_max_png_pixels = 4u * 1024u * 1024u;
		constexpr std::uint64_t k_max_total_png_pixels = 32u * 1024u * 1024u;
		constexpr std::uint64_t k_max_zip_compression_ratio = 200u;
		constexpr std::uint64_t k_ratio_check_min_uncompressed_bytes = 64u * 1024u;

		constexpr std::uint32_t k_sig_local_header = 0x04034b50u;
		constexpr std::uint32_t k_sig_central_dir = 0x02014b50u;
		constexpr std::uint32_t k_sig_eocd = 0x06054b50u;
		constexpr std::uint32_t k_sig_zip64_locator = 0x07064b50u;

		constexpr std::uint16_t k_flag_encrypted = 0x0001u;
		constexpr std::uint16_t k_flag_strong_encrypted = 0x0040u;
		constexpr std::uint16_t k_method_store = 0u;
		constexpr std::uint16_t k_method_deflate = 8u;
		constexpr std::uint16_t k_extra_zip64 = 0x0001u;

		constexpr std::uint32_t k_unix_type_mask = 0xF000u;
		constexpr std::uint32_t k_unix_s_ifdir = 0x4000u;
		constexpr std::uint32_t k_unix_s_ifreg = 0x8000u;
		constexpr std::uint32_t k_unix_s_iflnk = 0xA000u;

		struct FreeDeleter
		{
			void operator()(unsigned char* ptr) const noexcept
			{
				std::free(ptr);
			}
		};

		struct LodePngStateGuard
		{
			LodePNGState state{};

			LodePngStateGuard() noexcept
			{
				lodepng_state_init(&this->state);
			}

			~LodePngStateGuard() noexcept
			{
				lodepng_state_cleanup(&this->state);
			}

			LodePngStateGuard(const LodePngStateGuard&) = delete;
			LodePngStateGuard& operator=(const LodePngStateGuard&) = delete;
		};

		// Bounded O(1) unique RGBA color tracker (<=256 entries, zero heap allocation).
		struct UniqueColorSet256
		{
			std::array<std::uint32_t, 512u> keys{};
			std::array<std::uint8_t, 512u> used{};
			std::size_t count = 0u;

			bool insert(std::uint32_t rgba) noexcept
			{
				std::uint32_t h = rgba;
				h ^= h >> 16u;
				h *= 0x7feb352du;
				h ^= h >> 15u;
				h *= 0x846ca68bu;
				h ^= h >> 16u;
				std::size_t idx = static_cast<std::size_t>(h & 511u);
				while (this->used[idx] != 0u)
				{
					if (this->keys[idx] == rgba)
					{
						return true;
					}
					idx = (idx + 1u) & 511u;
				}
				if (this->count >= 256u)
				{
					return false;
				}
				this->used[idx] = 1u;
				this->keys[idx] = rgba;
				++this->count;
				return true;
			}
		};

		struct DirCleanupGuard
		{
			std::filesystem::path dir;
			bool active = false;

			~DirCleanupGuard()
			{
				if (this->active && !this->dir.empty())
				{
					std::error_code ec;
					std::filesystem::remove_all(this->dir, ec);
				}
			}

			void dismiss() noexcept
			{
				this->active = false;
			}
		};

		struct ZipEntry
		{
			std::string normalized_path;
			std::string stripped_path;
			std::uint16_t flags = 0;
			std::uint16_t method = 0;
			std::uint32_t crc32 = 0;
			std::uint32_t comp_size = 0;
			std::uint32_t uncomp_size = 0;
			std::uint32_t local_header_offset = 0;
			std::size_t data_offset = 0;
			std::size_t local_end = 0;
		};

		std::uint16_t read_u16_le(const std::uint8_t* ptr) noexcept
		{
			return static_cast<std::uint16_t>(
				static_cast<std::uint16_t>(ptr[0]) |
				(static_cast<std::uint16_t>(ptr[1]) << 8u));
		}

		std::uint32_t read_u32_le(const std::uint8_t* ptr) noexcept
		{
			return static_cast<std::uint32_t>(ptr[0]) |
				(static_cast<std::uint32_t>(ptr[1]) << 8u) |
				(static_cast<std::uint32_t>(ptr[2]) << 16u) |
				(static_cast<std::uint32_t>(ptr[3]) << 24u);
		}

		std::string to_lower_ascii(std::string_view text)
		{
			std::string out;
			out.reserve(text.size());
			for (const char ch : text)
			{
				out.push_back(static_cast<char>(
					std::tolower(static_cast<unsigned char>(ch))));
			}
			return out;
		}

		std::string to_hex_u32(std::uint32_t value)
		{
			static constexpr char digits[] = "0123456789abcdef";
			std::string out(8u, '0');
			for (int i = 7; i >= 0; --i)
			{
				out[static_cast<std::size_t>(i)] = digits[value & 0xFu];
				value >>= 4u;
			}
			return out;
		}

		std::string make_nonce()
		{
			static std::atomic<std::uint64_t> counter{ 0u };
			const auto stamp = static_cast<std::uint64_t>(
				std::chrono::steady_clock::now().time_since_epoch().count());
			const std::uint64_t seq = ++counter;
			return std::to_string(stamp) + "_" + std::to_string(seq);
		}

		std::string path_to_utf8_safe(const std::filesystem::path& path)
		{
			try
			{
				return labrador::path_to_utf8(path);
			}
			catch (const std::exception&)
			{
				return path.string();
			}
		}

		bool is_not_found_error(
			const std::error_code& ec,
			const std::filesystem::file_status& st) noexcept
		{
			if (!ec)
			{
				return st.type() == std::filesystem::file_type::not_found;
			}
			return ec == std::errc::no_such_file_or_directory;
		}

		bool is_symlink_or_junction_type(std::filesystem::file_type type) noexcept
		{
			if (type == std::filesystem::file_type::symlink)
			{
				return true;
			}
#if defined(_WIN32) && defined(_MSVC_STL_VERSION)
			if (type == std::filesystem::file_type::junction)
			{
				return true;
			}
#endif
			return false;
		}

		bool is_windows_reparse_link(const std::filesystem::path& raw_path) noexcept
		{
#if defined(_WIN32)
			try
			{
				const std::filesystem::path path =
					codec::normalize_path_for_symlink_check(raw_path);
				const DWORD attrs = GetFileAttributesW(path.c_str());
				if (attrs == INVALID_FILE_ATTRIBUTES)
				{
					const DWORD win_err = GetLastError();
					if (win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND)
					{
						return false;
					}
					return true;
				}
				return (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0u;
			}
			catch (...)
			{
				return true;
			}
#else
			(void)raw_path;
			return false;
#endif
		}

		bool is_symlink_or_junction(
			const std::filesystem::path& path,
			const std::filesystem::file_status& st) noexcept
		{
			return is_symlink_or_junction_type(st.type()) ||
				is_windows_reparse_link(path);
		}

		std::filesystem::path resolve_canonical_like(
			const std::filesystem::path& path) noexcept
		{
			std::error_code ec;
			const std::filesystem::path canon = std::filesystem::canonical(path, ec);
			if (!ec && !canon.empty())
			{
				return canon;
			}
			ec.clear();
			const std::filesystem::path weak = std::filesystem::weakly_canonical(path, ec);
			if (!ec && !weak.empty())
			{
				return weak;
			}
			ec.clear();
			const std::filesystem::path abs = std::filesystem::absolute(path, ec);
			if (!ec && !abs.empty())
			{
				return abs.lexically_normal();
			}
			return path.lexically_normal();
		}

		bool has_dot_or_dotdot_component(const std::filesystem::path& path)
		{
			for (const std::filesystem::path& part : path)
			{
				if (part == "." || part == "..")
				{
					return true;
				}
			}
			return false;
		}

		bool has_symlink_diverging_component(
			const std::filesystem::path& reference_dir,
			const std::filesystem::path& candidate_dir)
		{
			std::error_code ec;
			const std::filesystem::path ref_abs = std::filesystem::absolute(reference_dir, ec);
			if (ec)
			{
				return true;
			}
			const std::filesystem::path cand_abs = std::filesystem::absolute(candidate_dir, ec);
			if (ec)
			{
				return true;
			}

			auto r_it = ref_abs.begin();
			auto c_it = cand_abs.begin();
			std::filesystem::path current;
			while (r_it != ref_abs.end() && c_it != cand_abs.end() && *r_it == *c_it)
			{
				current /= *c_it;
				++r_it;
				++c_it;
			}

			const std::filesystem::path cand_root_name = cand_abs.root_name();
			for (; c_it != cand_abs.end(); ++c_it)
			{
				if (c_it->empty())
				{
					continue;
				}
				current /= *c_it;
				if (!cand_root_name.empty() && current == cand_root_name)
				{
					continue;
				}
				const std::filesystem::path check_path =
					codec::normalize_path_for_symlink_check(current);
				std::error_code st_ec;
				const std::filesystem::file_status st =
					std::filesystem::symlink_status(check_path, st_ec);
				if (st_ec || is_symlink_or_junction(check_path, st))
				{
					return true;
				}
			}
			return false;
		}

		bool is_path_contained_in(
			const std::filesystem::path& root,
			const std::filesystem::path& candidate,
			bool require_direct_child)
		{
			const std::filesystem::path root_norm = resolve_canonical_like(root);
			const std::filesystem::path cand_norm = resolve_canonical_like(candidate);
			auto r_it = root_norm.begin();
			auto c_it = cand_norm.begin();
			for (; r_it != root_norm.end(); ++r_it)
			{
				if (r_it->empty())
				{
					continue;
				}
				if (c_it == cand_norm.end() || *c_it != *r_it)
				{
					return false;
				}
				++c_it;
			}
			std::size_t extra = 0u;
			for (; c_it != cand_norm.end(); ++c_it)
			{
				if (!c_it->empty())
				{
					++extra;
				}
			}
			return require_direct_child ? (extra == 1u) : (extra >= 1u);
		}

		bool is_windows_reserved_name(std::string_view segment)
		{
			const std::size_t dot_pos = segment.find('.');
			std::string_view stem_view = segment.substr(0u, dot_pos);
			while (!stem_view.empty() && stem_view.back() == ' ')
			{
				stem_view.remove_suffix(1u);
			}
			std::string stem(stem_view);
			std::transform(stem.begin(), stem.end(), stem.begin(), [](unsigned char ch) {
				return static_cast<char>(std::toupper(ch));
			});
			if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
				stem == "CONIN$" || stem == "CONOUT$")
			{
				return true;
			}
			return stem.size() == 4u &&
				(stem.rfind("COM", 0u) == 0u || stem.rfind("LPT", 0u) == 0u) &&
				stem[3] >= '1' && stem[3] <= '9';
		}

		bool is_valid_utf8(std::string_view text) noexcept
		{
			std::size_t i = 0u;
			while (i < text.size())
			{
				const unsigned char c0 = static_cast<unsigned char>(text[i]);
				if (c0 < 0x80u)
				{
					++i;
					continue;
				}
				if ((c0 & 0xE0u) == 0xC0u)
				{
					if (i + 1u >= text.size() || c0 < 0xC2u)
					{
						return false;
					}
					const unsigned char c1 = static_cast<unsigned char>(text[i + 1u]);
					if ((c1 & 0xC0u) != 0x80u)
					{
						return false;
					}
					i += 2u;
					continue;
				}
				if ((c0 & 0xF0u) == 0xE0u)
				{
					if (i + 2u >= text.size())
					{
						return false;
					}
					const unsigned char c1 = static_cast<unsigned char>(text[i + 1u]);
					const unsigned char c2 = static_cast<unsigned char>(text[i + 2u]);
					if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u)
					{
						return false;
					}
					if (c0 == 0xE0u && c1 < 0xA0u)
					{
						return false;
					}
					if (c0 == 0xEDu && c1 >= 0xA0u)
					{
						return false;
					}
					i += 3u;
					continue;
				}
				if ((c0 & 0xF8u) == 0xF0u)
				{
					if (i + 3u >= text.size() || c0 > 0xF4u)
					{
						return false;
					}
					const unsigned char c1 = static_cast<unsigned char>(text[i + 1u]);
					const unsigned char c2 = static_cast<unsigned char>(text[i + 2u]);
					const unsigned char c3 = static_cast<unsigned char>(text[i + 3u]);
					if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u ||
						(c3 & 0xC0u) != 0x80u)
					{
						return false;
					}
					if (c0 == 0xF0u && c1 < 0x90u)
					{
						return false;
					}
					if (c0 == 0xF4u && c1 >= 0x90u)
					{
						return false;
					}
					i += 4u;
					continue;
				}
				return false;
			}
			return true;
		}

		std::string_view basename_of(std::string_view rel_path) noexcept
		{
			const std::size_t slash = rel_path.rfind('/');
			return (slash == std::string_view::npos) ? rel_path : rel_path.substr(slash + 1u);
		}

		bool has_noncanonical_asset_dir(
			std::string_view rel_path,
			std::string& out_error)
		{
			const std::size_t slash = rel_path.find('/');
			const std::string_view top =
				(slash == std::string_view::npos) ? rel_path : rel_path.substr(0u, slash);
			const std::string top_lower = to_lower_ascii(top);
			if ((top_lower == "art" && top != "art") ||
				(top_lower == "audio" && top != "audio"))
			{
				out_error = "Asset directory '" + std::string(top) + "' in '" +
					std::string(rel_path) + "' must be exact lowercase '" +
					top_lower + "/'.";
				return true;
			}
			return false;
		}

		std::string trim_trailing_separators(std::string_view raw)
		{
			return codec::trim_trailing_separators(raw);
		}

		ZipImportResult fail_result(std::string message)
		{
			ZipImportResult result;
			result.ok = false;
			result.error = std::move(message);
			return result;
		}

		bool is_reserved_or_builtin_id(
			std::string_view pack_id,
			const std::vector<std::string>& builtin_pack_ids)
		{
			if (pack_id == "demo")
			{
				return true;
			}
			for (const std::string& builtin : builtin_pack_ids)
			{
				if (pack_id == builtin)
				{
					return true;
				}
			}
			return false;
		}

		bool has_zip64_extra_field(
			const std::uint8_t* extra,
			std::size_t extra_len) noexcept
		{
			std::size_t pos = 0u;
			while (pos + 4u <= extra_len)
			{
				const std::uint16_t header_id = read_u16_le(extra + pos);
				const std::uint16_t data_size = read_u16_le(extra + pos + 2u);
				if (header_id == k_extra_zip64)
				{
					return true;
				}
				if (data_size > extra_len - (pos + 4u))
				{
					return false;
				}
				pos += 4u + static_cast<std::size_t>(data_size);
			}
			return false;
		}

		bool read_file_bytes_bounded(
			const std::filesystem::path& path,
			std::size_t max_bytes,
			std::vector<std::uint8_t>& out_bytes,
			std::string& out_error,
			std::string_view label)
		{
			std::error_code ec;
			const std::filesystem::file_status st =
				std::filesystem::symlink_status(path, ec);
			if (ec && ec != std::errc::no_such_file_or_directory)
			{
				out_error = "Failed to inspect " + std::string(label) + " '" +
					path_to_utf8_safe(path) + "': " + ec.message();
				return false;
			}
			if (is_not_found_error(ec, st))
			{
				out_error = std::string(label) + " not found: " + path_to_utf8_safe(path);
				return false;
			}
			if (is_symlink_or_junction(path, st))
			{
				out_error = std::string(label) + " must not be a symlink or junction: " +
					path_to_utf8_safe(path);
				return false;
			}
			if (st.type() != std::filesystem::file_type::regular)
			{
				out_error = std::string(label) + " is not a regular file: " + path_to_utf8_safe(path);
				return false;
			}

			std::ifstream in(path, std::ios::binary);
			if (!in.is_open())
			{
				out_error = "Could not open " + std::string(label) + ": " + path_to_utf8_safe(path);
				return false;
			}

			out_bytes.clear();
			std::vector<char> chunk(k_read_chunk_size);
			while (in.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) ||
				in.gcount() > 0)
			{
				const std::size_t got = static_cast<std::size_t>(in.gcount());
				if (got > max_bytes || out_bytes.size() > max_bytes - got)
				{
					out_error = std::string(label) + " exceeds maximum size of " +
						std::to_string(max_bytes) + " bytes.";
					out_bytes.clear();
					return false;
				}
				const auto* begin = reinterpret_cast<const std::uint8_t*>(chunk.data());
				out_bytes.insert(out_bytes.end(), begin, begin + got);
			}
			if (in.bad() || !in.eof())
			{
				out_error = "Failed to read " + std::string(label) + ": " + path_to_utf8_safe(path);
				out_bytes.clear();
				return false;
			}
			return true;
		}

		bool is_allowed_png_color_format(const LodePNGColorMode& color) noexcept
		{
			const unsigned bd = color.bitdepth;
			if (bd == 0u || bd > 8u)
			{
				return false;
			}
			switch (color.colortype)
			{
			case LCT_GREY:
			case LCT_PALETTE:
				return bd == 1u || bd == 2u || bd == 4u || bd == 8u;
			case LCT_RGB:
			case LCT_GREY_ALPHA:
			case LCT_RGBA:
				return bd == 8u;
			default:
				return false;
			}
		}

		std::size_t max_png_inflated_size(
			unsigned width,
			unsigned height,
			const LodePNGColorMode& color,
			unsigned interlace_method) noexcept
		{
			const unsigned bpp = lodepng_get_bpp(&color);
			const std::uint64_t bits_per_pixel =
				bpp > 0u ? static_cast<std::uint64_t>(bpp) : 64u;
			std::uint64_t total = 0u;
			if (interlace_method == 1u)
			{
				static constexpr unsigned start_x[7] = { 0u, 4u, 0u, 2u, 0u, 1u, 0u };
				static constexpr unsigned start_y[7] = { 0u, 0u, 4u, 0u, 2u, 0u, 1u };
				static constexpr unsigned step_x[7] = { 8u, 8u, 4u, 4u, 2u, 2u, 1u };
				static constexpr unsigned step_y[7] = { 8u, 8u, 8u, 4u, 4u, 2u, 2u };
				for (std::size_t pass = 0u; pass < 7u; ++pass)
				{
					if (width <= start_x[pass] || height <= start_y[pass])
					{
						continue;
					}
					const std::uint64_t pass_w =
						(static_cast<std::uint64_t>(width) - start_x[pass] + step_x[pass] - 1u) /
						step_x[pass];
					const std::uint64_t pass_h =
						(static_cast<std::uint64_t>(height) - start_y[pass] + step_y[pass] - 1u) /
						step_y[pass];
					const std::uint64_t row_bytes = (pass_w * bits_per_pixel + 7u) / 8u;
					total += pass_h * (row_bytes + 1u);
				}
			}
			else
			{
				const std::uint64_t row_bytes =
					(static_cast<std::uint64_t>(width) * bits_per_pixel + 7u) / 8u;
				total = static_cast<std::uint64_t>(height) * (row_bytes + 1u);
			}
			return total > (std::numeric_limits<std::size_t>::max)()
				? (std::numeric_limits<std::size_t>::max)()
				: static_cast<std::size_t>(total);
		}

		bool verify_png_file(
			const std::filesystem::path& png_path,
			std::string_view rel_path,
			std::uint64_t& cumulative_pixels,
			std::string& out_error)
		{
			std::vector<std::uint8_t> bytes;
			if (!read_file_bytes_bounded(
				png_path, max_zip_entry_uncompressed_bytes, bytes, out_error, "PNG"))
			{
				out_error = "PNG '" + std::string(rel_path) + "': " + out_error;
				return false;
			}
			if (bytes.empty())
			{
				out_error = "PNG '" + std::string(rel_path) + "' is empty.";
				return false;
			}

			unsigned width = 0u;
			unsigned height = 0u;
			std::size_t max_inflated = 0u;
			{
				LodePngStateGuard inspect_guard;
				inspect_guard.state.decoder.read_text_chunks = 0u;
				inspect_guard.state.decoder.remember_unknown_chunks = 0u;
				inspect_guard.state.decoder.max_icc_size = k_max_png_icc_bytes;
				const unsigned inspect_err = lodepng_inspect(
					&width, &height, &inspect_guard.state, bytes.data(), bytes.size());
				if (inspect_err != 0u)
				{
					out_error = "PNG '" + std::string(rel_path) + "' is invalid: " +
						lodepng_error_text(inspect_err);
					return false;
				}
				if (width == 0u || height == 0u ||
					width > k_max_png_dimension || height > k_max_png_dimension)
				{
					out_error = "PNG '" + std::string(rel_path) + "' dimensions " +
						std::to_string(width) + "x" + std::to_string(height) +
						" are out of range (max " + std::to_string(k_max_png_dimension) + ").";
					return false;
				}
				if (!is_allowed_png_color_format(inspect_guard.state.info_png.color))
				{
					out_error = "PNG '" + std::string(rel_path) +
						"' uses unsupported color format (bit depth " +
						std::to_string(inspect_guard.state.info_png.color.bitdepth) +
						", color type " +
						std::to_string(static_cast<unsigned>(
							inspect_guard.state.info_png.color.colortype)) +
						"; maximum 8 bits per channel).";
					return false;
				}
				const std::uint64_t pixel_count_u64 =
					static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
				if (pixel_count_u64 > k_max_png_pixels)
				{
					out_error = "PNG '" + std::string(rel_path) +
						"' exceeds maximum decoded pixel count (4 MP).";
					return false;
				}
				if (pixel_count_u64 > k_max_total_png_pixels - cumulative_pixels)
				{
					out_error = "Staged pack exceeds cumulative decoded PNG pixel budget (32 MP).";
					return false;
				}
				cumulative_pixels += pixel_count_u64;
				max_inflated = max_png_inflated_size(
					width,
					height,
					inspect_guard.state.info_png.color,
					inspect_guard.state.info_png.interlace_method);
			}

			LodePngStateGuard decode_guard;
			decode_guard.state.decoder.read_text_chunks = 0u;
			decode_guard.state.decoder.remember_unknown_chunks = 0u;
			decode_guard.state.decoder.max_icc_size = k_max_png_icc_bytes;
			decode_guard.state.decoder.zlibsettings.max_output_size = max_inflated;
			decode_guard.state.info_raw.colortype = LCT_RGBA;
			decode_guard.state.info_raw.bitdepth = 8u;

			unsigned char* raw_rgba = nullptr;
			unsigned decoded_w = 0u;
			unsigned decoded_h = 0u;
			const unsigned decode_err = lodepng_decode(
				&raw_rgba, &decoded_w, &decoded_h, &decode_guard.state,
				bytes.data(), bytes.size());
			const std::unique_ptr<unsigned char, FreeDeleter> owned_rgba(raw_rgba);
			bytes.clear();
			bytes.shrink_to_fit();
			if (decode_err != 0u)
			{
				out_error = "PNG '" + std::string(rel_path) + "' failed to decode: " +
					lodepng_error_text(decode_err);
				return false;
			}
			if (decoded_w != width || decoded_h != height)
			{
				out_error = "PNG '" + std::string(rel_path) +
					"' decoded dimensions do not match header.";
				return false;
			}

			const std::size_t pixel_count =
				static_cast<std::size_t>(decoded_w) * static_cast<std::size_t>(decoded_h);
			UniqueColorSet256 unique_colors;
			std::uint32_t last_rgba = 0u;
			bool has_last = false;
			for (std::size_t i = 0u; i < pixel_count; ++i)
			{
				const std::size_t offset = i * 4u;
				const std::uint32_t rgba =
					(static_cast<std::uint32_t>(raw_rgba[offset]) << 24u) |
					(static_cast<std::uint32_t>(raw_rgba[offset + 1u]) << 16u) |
					(static_cast<std::uint32_t>(raw_rgba[offset + 2u]) << 8u) |
					static_cast<std::uint32_t>(raw_rgba[offset + 3u]);
				if (has_last && rgba == last_rgba)
				{
					continue;
				}
				has_last = true;
				last_rgba = rgba;
				if (!unique_colors.insert(rgba))
				{
					out_error = "PNG '" + std::string(rel_path) +
						"' exceeds the 256-color palette limit (>256 unique RGBA colors).";
					return false;
				}
			}
			return true;
		}

		bool ensure_no_symlink_ancestors_within(
			const std::filesystem::path& root,
			const std::filesystem::path& rel_path)
		{
			std::filesystem::path current = root;
			for (const std::filesystem::path& part : rel_path)
			{
				current /= part;
				std::error_code ec;
				const std::filesystem::file_status st =
					std::filesystem::symlink_status(current, ec);
				if (ec && ec != std::errc::no_such_file_or_directory)
				{
					return false;
				}
				if (!is_not_found_error(ec, st) && is_symlink_or_junction(current, st))
				{
					return false;
				}
			}
			return true;
		}

		bool extract_zip_entry(
			const std::vector<std::uint8_t>& zip_bytes,
			const ZipEntry& entry,
			std::size_t& total_actual_uncomp,
			std::vector<std::uint8_t>& out_data,
			std::string& out_error)
		{
			out_data.clear();
			if (entry.comp_size > zip_bytes.size() ||
				entry.data_offset > zip_bytes.size() - entry.comp_size)
			{
				out_error = "ZIP entry '" + entry.stripped_path +
					"' compressed payload is out of bounds.";
				return false;
			}
			const std::uint8_t* comp_ptr = zip_bytes.data() + entry.data_offset;

			if (entry.method == k_method_store)
			{
				if (entry.comp_size != entry.uncomp_size)
				{
					out_error = "ZIP STORE entry '" + entry.stripped_path +
						"' has mismatched compressed (" + std::to_string(entry.comp_size) +
						") and uncompressed (" + std::to_string(entry.uncomp_size) + ") sizes.";
					return false;
				}
				if (entry.uncomp_size > max_zip_entry_uncompressed_bytes)
				{
					out_error = "ZIP entry '" + entry.stripped_path +
						"' exceeds 8 MiB per-file limit.";
					return false;
				}
				if (entry.uncomp_size > max_zip_total_uncompressed_bytes - total_actual_uncomp)
				{
					out_error = "ZIP archive exceeds 32 MiB total uncompressed limit.";
					return false;
				}
				if (entry.comp_size > 0u)
				{
					out_data.assign(comp_ptr, comp_ptr + entry.comp_size);
				}
			}
			else if (entry.method == k_method_deflate)
			{
				const std::size_t expected_size = static_cast<std::size_t>(entry.uncomp_size);
				if (expected_size > max_zip_entry_uncompressed_bytes)
				{
					out_error = "ZIP entry '" + entry.stripped_path +
						"' exceeds 8 MiB per-file limit.";
					return false;
				}
				const std::size_t remaining_budget =
					max_zip_total_uncompressed_bytes - total_actual_uncomp;
				if (expected_size > remaining_budget)
				{
					out_error = "ZIP archive exceeds 32 MiB total uncompressed limit.";
					return false;
				}
				if (static_cast<std::uint64_t>(entry.uncomp_size) >
					k_ratio_check_min_uncompressed_bytes)
				{
					if (entry.comp_size == 0u ||
						static_cast<std::uint64_t>(entry.uncomp_size) >
							static_cast<std::uint64_t>(entry.comp_size) *
								k_max_zip_compression_ratio)
					{
						out_error = "ZIP entry '" + entry.stripped_path +
							"' exceeds maximum allowed compression ratio (" +
							std::to_string(k_max_zip_compression_ratio) + ":1).";
						return false;
					}
				}
				LodePNGDecompressSettings settings = lodepng_default_decompress_settings;
				// LodePNG treats max_output_size == 0 as unlimited, so use 1 for empty entries.
				settings.max_output_size = expected_size == 0u
					? 1u
					: std::min<std::size_t>(expected_size, remaining_budget);
				unsigned char* inflated = nullptr;
				std::size_t inflated_size = 0u;
				const unsigned err = lodepng_inflate(
					&inflated,
					&inflated_size,
					comp_ptr,
					entry.comp_size,
					&settings);
				const std::unique_ptr<unsigned char, FreeDeleter> owned(inflated);
				if (err != 0u)
				{
					out_error = "Failed to inflate ZIP entry '" + entry.stripped_path +
						"': " + lodepng_error_text(err);
					return false;
				}
				if (inflated_size > max_zip_entry_uncompressed_bytes)
				{
					out_error = "ZIP entry '" + entry.stripped_path +
						"' exceeds 8 MiB per-file limit.";
					return false;
				}
				if (inflated_size != expected_size)
				{
					out_error = "ZIP entry '" + entry.stripped_path +
						"' inflated size (" + std::to_string(inflated_size) +
						") does not match header (" + std::to_string(entry.uncomp_size) + ").";
					return false;
				}
				if (inflated_size > remaining_budget)
				{
					out_error = "ZIP archive exceeds 32 MiB total uncompressed limit.";
					return false;
				}
				if (inflated_size > 0u)
				{
					out_data.assign(inflated, inflated + inflated_size);
				}
			}
			else
			{
				out_error = "ZIP entry '" + entry.stripped_path +
					"' uses unsupported compression method " +
					std::to_string(entry.method) + ".";
				return false;
			}

			const std::uint32_t actual_crc = out_data.empty()
				? 0u
				: static_cast<std::uint32_t>(lodepng_crc32(out_data.data(), out_data.size()));
			if (actual_crc != entry.crc32)
			{
				out_error = "CRC-32 mismatch for ZIP entry '" + entry.stripped_path +
					"' (expected 0x" + to_hex_u32(entry.crc32) +
					", got 0x" + to_hex_u32(actual_crc) + ").";
				out_data.clear();
				return false;
			}

			total_actual_uncomp += out_data.size();
			return true;
		}
	}

	bool is_safe_pack_relative_path(
		std::string_view raw_path,
		std::string* out_normalized)
	{
		if (out_normalized != nullptr)
		{
			out_normalized->clear();
		}
		if (raw_path.empty() || raw_path.size() > k_max_relative_path_bytes)
		{
			return false;
		}
		if (raw_path.front() == '/' || raw_path.front() == '\\')
		{
			return false;
		}
		if (!is_valid_utf8(raw_path))
		{
			return false;
		}

		// Reject Windows drive letters (e.g. "C:foo") and colons (NTFS ADS).
		std::string normalized;
		normalized.reserve(raw_path.size());
		for (const char ch : raw_path)
		{
			const unsigned char uch = static_cast<unsigned char>(ch);
			if (uch < 0x20u || uch == 0x7Fu)
			{
				return false;
			}
			if (ch == ':' || ch == '<' || ch == '>' || ch == '"' ||
				ch == '|' || ch == '?' || ch == '*')
			{
				return false;
			}
			normalized.push_back(ch == '\\' ? '/' : ch);
		}
		if (normalized.back() == '/')
		{
			return false;
		}

		std::size_t segment_count = 0u;
		std::size_t start = 0u;
		while (start <= normalized.size())
		{
			const std::size_t slash = normalized.find('/', start);
			const std::size_t end = (slash == std::string::npos) ? normalized.size() : slash;
			const std::string_view seg = std::string_view(normalized).substr(start, end - start);
			if (seg.empty() || seg == "." || seg == "..")
			{
				return false;
			}
			if (seg.back() == ' ' || seg.back() == '.')
			{
				return false;
			}
			if (is_windows_reserved_name(seg))
			{
				return false;
			}
			++segment_count;
			if (segment_count > k_max_path_segments)
			{
				return false;
			}
			if (slash == std::string::npos)
			{
				break;
			}
			start = slash + 1u;
		}

		if (out_normalized != nullptr)
		{
			*out_normalized = std::move(normalized);
		}
		return true;
	}

	bool is_allowed_pack_extension(std::string_view rel_path)
	{
		const std::string_view base = basename_of(rel_path);
		if (base.empty())
		{
			return false;
		}
		const std::size_t dot_pos = base.rfind('.');
		if (dot_pos == std::string_view::npos || dot_pos == 0u)
		{
			return false;
		}
		const std::string_view ext = base.substr(dot_pos);
		return ext == ".json" || ext == ".png" || ext == ".ogg";
	}

	namespace
	{
		ZipImportResult validate_and_commit_staged_pack_impl(
			const std::string& staging_dir,
			const std::string& packs_root,
			const std::vector<std::string>& builtin_pack_ids,
			bool* out_took_ownership)
		{
			if (out_took_ownership != nullptr)
			{
				*out_took_ownership = false;
			}
			if (packs_root.empty() || staging_dir.empty())
			{
				return fail_result("Staging directory and packs root must not be empty.");
			}

			std::filesystem::path root_path;
			std::filesystem::path stage_path;
			try
			{
				root_path = codec::normalize_path_for_symlink_check(
					labrador::path_from_utf8(trim_trailing_separators(packs_root)));
				stage_path = codec::normalize_path_for_symlink_check(
					labrador::path_from_utf8(trim_trailing_separators(staging_dir)));
			}
			catch (const std::exception& err)
			{
				return fail_result(std::string("Invalid pack import path: ") + err.what());
			}

			std::error_code ec;
			const std::filesystem::file_status root_st =
				std::filesystem::symlink_status(root_path, ec);
			if (ec && ec != std::errc::no_such_file_or_directory)
			{
				return fail_result(
					"Failed to inspect packs root directory '" + packs_root +
					"': " + ec.message());
			}
			if (is_not_found_error(ec, root_st))
			{
				return fail_result("Packs root directory does not exist: " + packs_root);
			}
			if (is_symlink_or_junction(root_path, root_st))
			{
				return fail_result("Packs root directory must not be a symlink or junction.");
			}
			if (root_st.type() != std::filesystem::file_type::directory)
			{
				return fail_result("Packs root path is not a directory: " + packs_root);
			}

			if (has_dot_or_dotdot_component(stage_path))
			{
				return fail_result(
					"Staged pack directory must be a dot-prefixed direct child of packs root.");
			}
			const std::filesystem::path stage_leaf = stage_path.filename();
			const std::string stage_name = path_to_utf8_safe(stage_leaf);
			if (stage_name.empty() || stage_name == "." || stage_name == ".." ||
				stage_name.front() != '.')
			{
				return fail_result(
					"Staged pack directory must be a dot-prefixed direct child of packs root.");
			}

			const std::filesystem::path stage_parent = stage_path.parent_path();
			const std::filesystem::path stage_parent_check = stage_parent.empty()
				? std::filesystem::path(".")
				: codec::normalize_path_for_symlink_check(stage_parent);
			ec.clear();
			const std::filesystem::file_status stage_parent_st =
				std::filesystem::symlink_status(stage_parent_check, ec);
			if (ec && ec != std::errc::no_such_file_or_directory)
			{
				return fail_result(
					"Failed to inspect staged pack parent directory '" + staging_dir +
					"': " + ec.message());
			}
			if (is_not_found_error(ec, stage_parent_st) ||
				stage_parent_st.type() != std::filesystem::file_type::directory)
			{
				return fail_result(
					"Staged pack directory must be a dot-prefixed direct child of packs root.");
			}
			if (is_symlink_or_junction(stage_parent_check, stage_parent_st) ||
				has_symlink_diverging_component(root_path, stage_parent_check))
			{
				return fail_result(
					"Staged pack directory parent must not be or traverse a symlink or junction.");
			}
			const std::filesystem::path canon_root = resolve_canonical_like(root_path);
			const std::filesystem::path canon_parent = resolve_canonical_like(stage_parent_check);
			if (canon_parent != canon_root)
			{
				return fail_result(
					"Staged pack directory must be a dot-prefixed direct child of packs root.");
			}

			const std::filesystem::path direct_stage_path = root_path / stage_leaf;
			ec.clear();
			const std::filesystem::file_status stage_st =
				std::filesystem::symlink_status(direct_stage_path, ec);
			if (ec && ec != std::errc::no_such_file_or_directory)
			{
				return fail_result(
					"Failed to inspect staged pack directory '" + staging_dir +
					"': " + ec.message());
			}
			if (is_not_found_error(ec, stage_st))
			{
				return fail_result("Staged pack directory not found: " + staging_dir);
			}
			if (is_symlink_or_junction(direct_stage_path, stage_st))
			{
				return fail_result("Staged pack directory must not be a symlink or junction.");
			}
			if (stage_st.type() != std::filesystem::file_type::directory)
			{
				return fail_result("Staged pack path is not a directory: " + staging_dir);
			}
			const std::filesystem::path canon_stage = resolve_canonical_like(direct_stage_path);
			const std::string canon_stage_name = path_to_utf8_safe(canon_stage.filename());
			if (canon_stage_name.empty() || canon_stage_name == "." ||
				canon_stage_name == ".." || canon_stage_name.front() != '.' ||
				!is_path_contained_in(root_path, direct_stage_path, true))
			{
				return fail_result(
					"Staged pack directory must be a dot-prefixed direct child of packs root.");
			}

			DirCleanupGuard stage_guard{ direct_stage_path, true };
			if (out_took_ownership != nullptr)
			{
				*out_took_ownership = true;
			}

			std::size_t file_count = 0u;
			std::size_t total_bytes = 0u;
			std::size_t root_pack_json_count = 0u;
			std::vector<std::pair<std::filesystem::path, std::string>> png_files;

			ec.clear();
			std::filesystem::recursive_directory_iterator it(
				direct_stage_path, std::filesystem::directory_options::none, ec);
			std::filesystem::recursive_directory_iterator end;
			if (ec)
			{
				return fail_result("Failed to scan staged pack directory: " + ec.message());
			}
			for (; !ec && it != end; it.increment(ec))
			{
				const std::filesystem::path entry_path = it->path();
				std::error_code st_ec;
				const std::filesystem::file_status st =
					std::filesystem::symlink_status(entry_path, st_ec);
				if (st_ec)
				{
					return fail_result(
						"Failed to inspect staged entry '" + path_to_utf8_safe(entry_path) +
						"': " + st_ec.message());
				}
				if (is_symlink_or_junction(entry_path, st))
				{
					return fail_result(
						"Symlinks and junctions are not permitted inside imported pack: " +
						path_to_utf8_safe(entry_path));
				}

				std::error_code rel_ec;
				const std::filesystem::path rel_fs =
					std::filesystem::relative(entry_path, direct_stage_path, rel_ec);
				if (rel_ec || rel_fs.empty())
				{
					return fail_result("Failed to resolve relative path in staged pack.");
				}
				const std::string rel_raw = path_to_utf8_safe(rel_fs);
				std::string rel_norm;
				if (!is_safe_pack_relative_path(rel_raw, &rel_norm))
				{
					return fail_result("Unsafe relative path in staged pack: '" + rel_raw + "'.");
				}
				std::string dir_error;
				if (has_noncanonical_asset_dir(rel_norm, dir_error))
				{
					return fail_result(std::move(dir_error));
				}

				if (st.type() == std::filesystem::file_type::directory)
				{
					continue;
				}
				if (st.type() != std::filesystem::file_type::regular)
				{
					return fail_result(
						"Unsupported non-regular file in staged pack: '" + rel_norm + "'.");
				}
				if (!is_allowed_pack_extension(rel_norm))
				{
					return fail_result(
						"Disallowed file extension in pack archive: '" + rel_norm +
						"' (allowed: lowercase .json, .png, .ogg).");
				}

				++file_count;
				if (file_count > max_zip_entries)
				{
					return fail_result("Staged pack exceeds maximum entry limit (1024).");
				}

				std::error_code sz_ec;
				const std::uintmax_t file_size_u = std::filesystem::file_size(entry_path, sz_ec);
				if (sz_ec)
				{
					return fail_result(
						"Failed to read file size for '" + rel_norm + "': " + sz_ec.message());
				}
				if (file_size_u > max_zip_entry_uncompressed_bytes)
				{
					return fail_result(
						"File '" + rel_norm + "' exceeds 8 MiB per-file limit.");
				}
				const std::size_t file_size = static_cast<std::size_t>(file_size_u);
				if (file_size > max_zip_total_uncompressed_bytes - total_bytes)
				{
					return fail_result("Imported pack exceeds 32 MiB total uncompressed limit.");
				}
				total_bytes += file_size;

				const std::string_view base = basename_of(rel_norm);
				if (to_lower_ascii(base) == "pack.json")
				{
					if (base != "pack.json")
					{
						return fail_result(
							"Pack manifest must be exact lowercase 'pack.json' (found '" +
							rel_norm + "').");
					}
					if (rel_norm != "pack.json")
					{
						return fail_result(
							"Found nested 'pack.json' at '" + rel_norm +
							"'; pack.json must appear once at the pack root.");
					}
					++root_pack_json_count;
				}

				const std::size_t dot_pos = base.rfind('.');
				if (dot_pos != std::string_view::npos && base.substr(dot_pos) == ".png")
				{
					png_files.emplace_back(entry_path, rel_norm);
				}
			}
			if (ec)
			{
				return fail_result("Error walking staged pack directory: " + ec.message());
			}

			if (root_pack_json_count != 1u)
			{
				return fail_result(
					root_pack_json_count == 0u
						? "Pack archive is missing pack.json."
						: "Pack archive contains multiple pack.json files.");
			}

			std::uint64_t cumulative_png_pixels = 0u;
			for (const auto& [png_path, rel_norm] : png_files)
			{
				std::string png_error;
				if (!verify_png_file(png_path, rel_norm, cumulative_png_pixels, png_error))
				{
					return fail_result(std::move(png_error));
				}
			}

			world::PackData pack;
			try
			{
				pack = load_pack_from_directory(path_to_utf8_safe(direct_stage_path));
				world::validate_pack(pack);
			}
			catch (const std::exception& err)
			{
				return fail_result(err.what());
			}

			const std::vector<world::PackDiagnostic> diags = world::lint_pack(pack);
			std::vector<std::string> warnings;
			std::vector<std::string> errors;
			for (const world::PackDiagnostic& diag : diags)
			{
				if (diag.severity == world::PackDiagnosticSeverity::error)
				{
					errors.push_back(diag.message);
				}
				else
				{
					warnings.push_back(diag.message);
				}
			}
			if (!errors.empty())
			{
				std::ostringstream oss;
				if (errors.size() == 1u)
				{
					oss << errors.front();
				}
				else
				{
					oss << "Pack '" << pack.id << "' has " << errors.size()
						<< " validation errors:";
					for (const std::string& msg : errors)
					{
						oss << "\n- " << msg;
					}
				}
				return fail_result(oss.str());
			}

			if (!world::is_valid_slug(pack.id))
			{
				return fail_result(
					"Invalid pack ID '" + pack.id +
					"': must match [a-z0-9_-]+ (1.." +
					std::to_string(world::max_slug_length) + " chars).");
			}
			if (is_windows_reserved_name(pack.id))
			{
				return fail_result(
					"Pack ID '" + pack.id +
					"' is a Windows reserved device name and cannot be imported.");
			}
			if (is_reserved_or_builtin_id(pack.id, builtin_pack_ids))
			{
				return fail_result(
					"Pack ID '" + pack.id +
					"' collides with a reserved or built-in pack and cannot be imported.");
			}

			const std::filesystem::path target_dir = root_path / pack.id;
			std::filesystem::path backup_dir;
			bool moved_existing = false;
			ec.clear();
			const std::filesystem::file_status target_st =
				std::filesystem::symlink_status(target_dir, ec);
			if (ec && ec != std::errc::no_such_file_or_directory)
			{
				return fail_result(
					"Failed to inspect target pack directory '" +
					path_to_utf8_safe(target_dir) + "': " + ec.message());
			}
			const bool target_exists = !is_not_found_error(ec, target_st);
			if (target_exists)
			{
				if (is_symlink_or_junction(target_dir, target_st))
				{
					return fail_result(
						"Refusing to replace symlinked or junctioned target pack directory: " +
						path_to_utf8_safe(target_dir));
				}
				if (target_st.type() != std::filesystem::file_type::directory)
				{
					return fail_result(
						"Existing target path is not a directory: " +
						path_to_utf8_safe(target_dir));
				}
			}
			if (!is_path_contained_in(root_path, target_dir, true))
			{
				return fail_result("Target pack directory escapes packs root.");
			}
			if (target_exists)
			{
				backup_dir = root_path / (".old_" + make_nonce());
				ec.clear();
				std::filesystem::rename(target_dir, backup_dir, ec);
				if (ec)
				{
					return fail_result(
						"Failed to back up existing pack '" + pack.id + "': " + ec.message());
				}
				moved_existing = true;
			}

			ec.clear();
			std::filesystem::rename(direct_stage_path, target_dir, ec);
			if (ec)
			{
				const std::string rename_err = ec.message();
				if (moved_existing)
				{
					std::error_code rollback_ec;
					std::filesystem::rename(backup_dir, target_dir, rollback_ec);
					if (rollback_ec)
					{
						return fail_result(
							"Failed to commit pack '" + pack.id + "': " + rename_err +
							" (rollback failed: " + rollback_ec.message() + ")");
					}
				}
				return fail_result(
					"Failed to commit pack '" + pack.id + "': " + rename_err);
			}

			stage_guard.dismiss();

			if (moved_existing)
			{
				std::error_code rm_ec;
				std::filesystem::remove_all(backup_dir, rm_ec);
				if (rm_ec)
				{
					warnings.push_back(
						"Could not remove previous pack backup '" +
						path_to_utf8_safe(backup_dir.filename()) + "': " + rm_ec.message());
				}
			}

			ZipImportResult ok_result;
			ok_result.ok = true;
			ok_result.pack_id = pack.id;
			ok_result.warnings = std::move(warnings);
			ok_result.file_count = file_count;
			return ok_result;
		}
	}

	ZipImportResult validate_and_commit_staged_pack(
		const std::string& staging_dir,
		const std::string& packs_root,
		const std::vector<std::string>& builtin_pack_ids)
	{
		return validate_and_commit_staged_pack_impl(
			staging_dir, packs_root, builtin_pack_ids, nullptr);
	}

	ZipImportResult import_pack_zip_bytes(
		const std::vector<std::uint8_t>& zip_bytes,
		const std::string& packs_root,
		const std::vector<std::string>& builtin_pack_ids)
	{
		if (zip_bytes.size() < k_eocd_min_size)
		{
			return fail_result("ZIP archive is too small or truncated.");
		}
		if (zip_bytes.size() > max_zip_archive_bytes)
		{
			return fail_result("ZIP archive exceeds maximum size of 24 MiB.");
		}
		if (packs_root.empty())
		{
			return fail_result("Packs root directory must not be empty.");
		}

		// Locate End of Central Directory (EOCD) matching exact archive tail.
		const std::size_t size = zip_bytes.size();
		const std::size_t max_scan = std::min(size - k_eocd_min_size, k_eocd_max_comment);
		const std::size_t min_pos = (size - k_eocd_min_size) - max_scan;
		std::size_t eocd_pos = size;
		for (std::size_t pos = size - k_eocd_min_size; ; --pos)
		{
			if (read_u32_le(zip_bytes.data() + pos) == k_sig_eocd)
			{
				const std::uint16_t comment_len = read_u16_le(zip_bytes.data() + pos + 20u);
				if (static_cast<std::size_t>(comment_len) == size - (pos + k_eocd_min_size))
				{
					eocd_pos = pos;
					break;
				}
			}
			if (pos == min_pos)
			{
				break;
			}
		}
		if (eocd_pos == size)
		{
			return fail_result("ZIP archive is missing a valid End of Central Directory record.");
		}

		if (eocd_pos >= 20u &&
			read_u32_le(zip_bytes.data() + (eocd_pos - 20u)) == k_sig_zip64_locator)
		{
			return fail_result("ZIP64 archives are not supported.");
		}

		const std::uint8_t* eocd = zip_bytes.data() + eocd_pos;
		const std::uint16_t disk_num = read_u16_le(eocd + 4u);
		const std::uint16_t cd_disk = read_u16_le(eocd + 6u);
		const std::uint16_t entries_on_disk = read_u16_le(eocd + 8u);
		const std::uint16_t total_entries = read_u16_le(eocd + 10u);
		const std::uint32_t cd_size = read_u32_le(eocd + 12u);
		const std::uint32_t cd_offset = read_u32_le(eocd + 16u);

		if (disk_num != 0u || cd_disk != 0u || entries_on_disk != total_entries)
		{
			return fail_result("Multi-disk ZIP archives are not supported.");
		}
		if (total_entries == 0xFFFFu || cd_size == 0xFFFFFFFFu || cd_offset == 0xFFFFFFFFu)
		{
			return fail_result("ZIP64 archives are not supported.");
		}
		if (total_entries > max_zip_entries)
		{
			return fail_result(
				"ZIP archive contains " + std::to_string(total_entries) +
				" entries (maximum is 1024).");
		}
		if (static_cast<std::size_t>(cd_offset) > eocd_pos ||
			static_cast<std::size_t>(cd_size) > eocd_pos - static_cast<std::size_t>(cd_offset))
		{
			return fail_result("ZIP central directory bounds are invalid.");
		}

		const std::size_t cd_start = static_cast<std::size_t>(cd_offset);
		const std::size_t cd_end = cd_start + static_cast<std::size_t>(cd_size);
		std::size_t cd_pos = cd_start;
		std::size_t header_total_uncomp = 0u;
		std::vector<ZipEntry> file_entries;
		file_entries.reserve(total_entries);

		for (std::uint16_t idx = 0u; idx < total_entries; ++idx)
		{
			if (cd_pos > cd_end || cd_end - cd_pos < k_cd_header_size)
			{
				return fail_result("ZIP central directory entry is truncated.");
			}
			const std::uint8_t* cd = zip_bytes.data() + cd_pos;
			if (read_u32_le(cd) != k_sig_central_dir)
			{
				return fail_result("ZIP central directory entry has an invalid signature.");
			}

			const std::uint16_t version_made_by = read_u16_le(cd + 4u);
			const std::uint16_t flags = read_u16_le(cd + 8u);
			const std::uint16_t method = read_u16_le(cd + 10u);
			const std::uint32_t crc32 = read_u32_le(cd + 16u);
			const std::uint32_t comp_size = read_u32_le(cd + 20u);
			const std::uint32_t uncomp_size = read_u32_le(cd + 24u);
			const std::uint16_t name_len = read_u16_le(cd + 28u);
			const std::uint16_t extra_len = read_u16_le(cd + 30u);
			const std::uint16_t comment_len = read_u16_le(cd + 32u);
			const std::uint16_t disk_start = read_u16_le(cd + 34u);
			const std::uint32_t external_attr = read_u32_le(cd + 38u);
			const std::uint32_t local_offset = read_u32_le(cd + 42u);

			const std::size_t var_len =
				static_cast<std::size_t>(name_len) +
				static_cast<std::size_t>(extra_len) +
				static_cast<std::size_t>(comment_len);
			if (var_len > cd_end - (cd_pos + k_cd_header_size))
			{
				return fail_result("ZIP central directory variable fields are truncated.");
			}

			const std::uint8_t* name_ptr = cd + k_cd_header_size;
			const std::uint8_t* extra_ptr = name_ptr + name_len;
			const std::string_view raw_name(
				reinterpret_cast<const char*>(name_ptr), name_len);

			if (disk_start != 0u)
			{
				return fail_result("Multi-disk ZIP entries are not supported.");
			}
			if (comp_size == 0xFFFFFFFFu || uncomp_size == 0xFFFFFFFFu ||
				local_offset == 0xFFFFFFFFu ||
				has_zip64_extra_field(extra_ptr, extra_len))
			{
				return fail_result("ZIP64 entries are not supported.");
			}
			if ((flags & (k_flag_encrypted | k_flag_strong_encrypted)) != 0u)
			{
				return fail_result(
					"Encrypted ZIP entries are not supported: '" +
					std::string(raw_name) + "'.");
			}

			const std::uint32_t unix_type = (external_attr >> 16u) & k_unix_type_mask;
			if (unix_type == k_unix_s_iflnk)
			{
				return fail_result(
					"Symlink entries are not permitted in pack ZIP: '" +
					std::string(raw_name) + "'.");
			}
			const std::uint8_t made_by_os = static_cast<std::uint8_t>(version_made_by >> 8u);
			if ((made_by_os == 3u || made_by_os == 19u) && unix_type != 0u &&
				unix_type != k_unix_s_ifreg && unix_type != k_unix_s_ifdir)
			{
				return fail_result(
					"Special filesystem entries are not permitted in pack ZIP: '" +
					std::string(raw_name) + "'.");
			}

			if (raw_name.empty())
			{
				return fail_result("ZIP archive contains an entry with an empty filename.");
			}

			const bool is_dir_entry =
				raw_name.back() == '/' || raw_name.back() == '\\' ||
				unix_type == k_unix_s_ifdir;
			if (is_dir_entry)
			{
				std::string_view dir_view = raw_name;
				while (!dir_view.empty() && (dir_view.back() == '/' || dir_view.back() == '\\'))
				{
					dir_view.remove_suffix(1u);
				}
				std::string dir_norm;
				if (!is_safe_pack_relative_path(dir_view, &dir_norm))
				{
					return fail_result(
						"Unsafe directory path in ZIP archive: '" +
						std::string(raw_name) + "'.");
				}
				if (uncomp_size != 0u || method != k_method_store)
				{
					return fail_result(
						"Malformed directory entry in ZIP archive: '" + dir_norm + "'.");
				}
				cd_pos += k_cd_header_size + var_len;
				continue;
			}

			std::string normalized;
			if (!is_safe_pack_relative_path(raw_name, &normalized))
			{
				return fail_result(
					"Unsafe path in ZIP archive: '" + std::string(raw_name) + "'.");
			}
			if (!is_allowed_pack_extension(normalized))
			{
				return fail_result(
					"Disallowed file extension in ZIP archive: '" + normalized +
					"' (allowed: lowercase .json, .png, .ogg).");
			}
			if (method != k_method_store && method != k_method_deflate)
			{
				return fail_result(
					"Unsupported compression method " + std::to_string(method) +
					" for entry '" + normalized + "' (supported: STORE, DEFLATE).");
			}
			if (uncomp_size > max_zip_entry_uncompressed_bytes)
			{
				return fail_result(
					"ZIP entry '" + normalized + "' exceeds 8 MiB per-file limit.");
			}
			if (static_cast<std::size_t>(uncomp_size) >
				max_zip_total_uncompressed_bytes - header_total_uncomp)
			{
				return fail_result("ZIP archive exceeds 32 MiB total uncompressed limit.");
			}
			header_total_uncomp += static_cast<std::size_t>(uncomp_size);

			const std::size_t lh_off = static_cast<std::size_t>(local_offset);
			if (lh_off > cd_start || cd_start - lh_off < k_local_header_size)
			{
				return fail_result(
					"ZIP local file header offset is out of bounds for '" + normalized + "'.");
			}
			const std::uint8_t* lh = zip_bytes.data() + lh_off;
			if (read_u32_le(lh) != k_sig_local_header)
			{
				return fail_result(
					"ZIP local file header signature is invalid for '" + normalized + "'.");
			}
			const std::uint16_t lh_flags = read_u16_le(lh + 6u);
			const std::uint16_t lh_method = read_u16_le(lh + 8u);
			const std::uint16_t lh_name_len = read_u16_le(lh + 26u);
			const std::uint16_t lh_extra_len = read_u16_le(lh + 28u);
			if ((lh_flags & (k_flag_encrypted | k_flag_strong_encrypted)) != 0u)
			{
				return fail_result(
					"Encrypted ZIP local header is not supported: '" + normalized + "'.");
			}
			if (lh_method != method)
			{
				return fail_result(
					"ZIP compression method mismatch for '" + normalized + "'.");
			}
			const std::size_t lh_var =
				static_cast<std::size_t>(lh_name_len) +
				static_cast<std::size_t>(lh_extra_len);
			if (lh_var > cd_start - (lh_off + k_local_header_size))
			{
				return fail_result(
					"ZIP local file header fields are truncated for '" + normalized + "'.");
			}
			const std::size_t data_off = lh_off + k_local_header_size + lh_var;
			if (static_cast<std::size_t>(comp_size) > cd_start - data_off)
			{
				return fail_result(
					"ZIP entry data exceeds archive bounds for '" + normalized + "'.");
			}

			ZipEntry entry;
			entry.normalized_path = std::move(normalized);
			entry.flags = flags;
			entry.method = method;
			entry.crc32 = crc32;
			entry.comp_size = comp_size;
			entry.uncomp_size = uncomp_size;
			entry.local_header_offset = local_offset;
			entry.data_offset = data_off;
			entry.local_end = data_off + static_cast<std::size_t>(comp_size);
			file_entries.push_back(std::move(entry));

			cd_pos += k_cd_header_size + var_len;
		}

		// Verify local header/payload intervals do not overlap (zip-bomb defense).
		std::vector<std::pair<std::size_t, std::size_t>> intervals;
		intervals.reserve(file_entries.size());
		for (const ZipEntry& entry : file_entries)
		{
			intervals.emplace_back(
				static_cast<std::size_t>(entry.local_header_offset),
				entry.local_end);
		}
		std::sort(intervals.begin(), intervals.end());
		for (std::size_t i = 1u; i < intervals.size(); ++i)
		{
			if (intervals[i].first < intervals[i - 1u].second)
			{
				return fail_result("ZIP archive contains overlapping entry ranges.");
			}
		}

		// Require exactly one pack.json at root or inside a single top-level wrapper dir.
		std::vector<std::size_t> manifest_indices;
		for (std::size_t i = 0u; i < file_entries.size(); ++i)
		{
			if (to_lower_ascii(basename_of(file_entries[i].normalized_path)) == "pack.json")
			{
				manifest_indices.push_back(i);
			}
		}
		if (manifest_indices.empty())
		{
			return fail_result("ZIP archive is missing pack.json.");
		}
		if (manifest_indices.size() > 1u)
		{
			return fail_result("ZIP archive contains multiple pack.json files.");
		}

		const std::string& manifest_path = file_entries[manifest_indices.front()].normalized_path;
		if (basename_of(manifest_path) != "pack.json")
		{
			return fail_result(
				"Pack manifest must be exact lowercase 'pack.json' (found '" +
				manifest_path + "').");
		}
		std::string wrapper_prefix;
		const std::size_t first_slash = manifest_path.find('/');
		if (first_slash != std::string::npos)
		{
			if (manifest_path.find('/', first_slash + 1u) != std::string::npos)
			{
				return fail_result(
					"pack.json must be at archive root or inside a single top-level directory (found '" +
					manifest_path + "').");
			}
			wrapper_prefix = manifest_path.substr(0u, first_slash + 1u);
		}

		std::set<std::string> seen_paths_lower;
		for (ZipEntry& entry : file_entries)
		{
			if (!wrapper_prefix.empty())
			{
				if (entry.normalized_path.rfind(wrapper_prefix, 0u) != 0u)
				{
					return fail_result(
						"ZIP archive mixes files outside wrapper directory '" +
						wrapper_prefix + "': '" + entry.normalized_path + "'.");
				}
				entry.stripped_path = entry.normalized_path.substr(wrapper_prefix.size());
			}
			else
			{
				entry.stripped_path = entry.normalized_path;
			}

			if (!is_safe_pack_relative_path(entry.stripped_path))
			{
				return fail_result(
					"Unsafe stripped entry path in ZIP archive: '" +
					entry.stripped_path + "'.");
			}
			std::string dir_error;
			if (has_noncanonical_asset_dir(entry.stripped_path, dir_error))
			{
				return fail_result(std::move(dir_error));
			}
			const std::string lower_path = to_lower_ascii(entry.stripped_path);
			if (!seen_paths_lower.insert(lower_path).second)
			{
				return fail_result(
					"ZIP archive contains duplicate entry path: '" +
					entry.stripped_path + "'.");
			}
		}

		intervals.clear();
		intervals.shrink_to_fit();
		manifest_indices.clear();
		manifest_indices.shrink_to_fit();
		seen_paths_lower.clear();

		// Create staging directory under packs_root.
		const std::string trimmed_packs_root = trim_trailing_separators(packs_root);
		std::filesystem::path root_path;
		try
		{
			root_path = codec::normalize_path_for_symlink_check(
				labrador::path_from_utf8(trimmed_packs_root));
		}
		catch (const std::exception& err)
		{
			return fail_result(std::string("Invalid packs root path: ") + err.what());
		}
		std::error_code ec;
		const std::filesystem::file_status root_st =
			std::filesystem::symlink_status(root_path, ec);
		if (ec && ec != std::errc::no_such_file_or_directory)
		{
			return fail_result(
				"Failed to inspect packs root directory '" + packs_root +
				"': " + ec.message());
		}
		if (!is_not_found_error(ec, root_st))
		{
			if (is_symlink_or_junction(root_path, root_st))
			{
				return fail_result("Packs root directory must not be a symlink or junction.");
			}
			if (root_st.type() != std::filesystem::file_type::directory)
			{
				return fail_result("Packs root path is not a directory: " + packs_root);
			}
		}
		ec.clear();
		std::filesystem::create_directories(root_path, ec);
		if (ec)
		{
			return fail_result(
				"Failed to create packs root directory '" + packs_root + "': " +
				ec.message());
		}
		ec.clear();
		const std::filesystem::file_status root_post_st =
			std::filesystem::symlink_status(root_path, ec);
		if (ec || is_symlink_or_junction(root_path, root_post_st) ||
			root_post_st.type() != std::filesystem::file_type::directory)
		{
			return fail_result(
				"Failed to verify packs root directory '" + packs_root + "': " +
				(ec ? ec.message() : "symlink, junction, or non-directory rejected"));
		}

		const std::filesystem::path staging_path = root_path / (".staging_" + make_nonce());
		ec.clear();
		const std::filesystem::file_status stage_st =
			std::filesystem::symlink_status(staging_path, ec);
		if (ec && ec != std::errc::no_such_file_or_directory)
		{
			return fail_result(
				"Failed to inspect staging directory path: " + ec.message());
		}
		if (!is_not_found_error(ec, stage_st) &&
			is_symlink_or_junction(staging_path, stage_st))
		{
			return fail_result(
				"Staging directory path unexpectedly refers to a symlink or junction.");
		}
		ec.clear();
		if (!std::filesystem::create_directory(staging_path, ec) || ec)
		{
			return fail_result(
				"Failed to create staging directory: " + ec.message());
		}
		DirCleanupGuard stage_guard{ staging_path, true };

		std::size_t total_actual_uncomp = 0u;
		std::vector<std::uint8_t> extracted;
		for (const ZipEntry& entry : file_entries)
		{
			std::string extract_error;
			if (!extract_zip_entry(
				zip_bytes, entry, total_actual_uncomp, extracted, extract_error))
			{
				return fail_result(std::move(extract_error));
			}

			std::filesystem::path rel_fs;
			try
			{
				rel_fs = labrador::path_from_utf8(entry.stripped_path);
			}
			catch (const std::exception& err)
			{
				return fail_result(
					"Invalid entry path '" + entry.stripped_path + "': " + err.what());
			}
			if (!ensure_no_symlink_ancestors_within(staging_path, rel_fs))
			{
				return fail_result(
					"Symlink or junction detected while staging entry '" +
					entry.stripped_path + "'.");
			}

			const std::filesystem::path dst_path = staging_path / rel_fs;
			const std::filesystem::path parent_dir = dst_path.parent_path();
			if (parent_dir != staging_path)
			{
				ec.clear();
				std::filesystem::create_directories(parent_dir, ec);
				if (ec)
				{
					return fail_result(
						"Failed to create directory for '" + entry.stripped_path +
						"': " + ec.message());
				}
			}
			ec.clear();
			const std::filesystem::file_status parent_st =
				std::filesystem::symlink_status(parent_dir, ec);
			if (ec || is_symlink_or_junction(parent_dir, parent_st) ||
				parent_st.type() != std::filesystem::file_type::directory)
			{
				return fail_result(
					"Invalid parent directory while writing entry '" +
					entry.stripped_path + "'.");
			}
			ec.clear();
			const std::filesystem::file_status dst_st =
				std::filesystem::symlink_status(dst_path, ec);
			if (ec && ec != std::errc::no_such_file_or_directory)
			{
				return fail_result(
					"Failed to inspect destination entry '" + entry.stripped_path +
					"': " + ec.message());
			}
			if (!is_not_found_error(ec, dst_st) &&
				(is_symlink_or_junction(dst_path, dst_st) ||
					dst_st.type() != std::filesystem::file_type::regular))
			{
				return fail_result(
					"Symlink, junction, or non-regular file detected while writing entry '" +
					entry.stripped_path + "'.");
			}
			if (!is_path_contained_in(staging_path, dst_path, false))
			{
				return fail_result(
					"Staged entry escapes staging directory: '" + entry.stripped_path + "'.");
			}

			std::ofstream out(dst_path, std::ios::binary | std::ios::trunc);
			if (!out.is_open())
			{
				return fail_result(
					"Failed to open staged file for writing: '" + entry.stripped_path + "'.");
			}
			if (!extracted.empty())
			{
				out.write(
					reinterpret_cast<const char*>(extracted.data()),
					static_cast<std::streamsize>(extracted.size()));
			}
			out.flush();
			out.close();
			if (!out.good())
			{
				return fail_result(
					"Failed to write staged file: '" + entry.stripped_path + "'.");
			}
		}

		// Release temporary staging buffers before PNG decode and pack validation.
		extracted.clear();
		extracted.shrink_to_fit();
		file_entries.clear();
		file_entries.shrink_to_fit();

		// Keep stage_guard active until validate_and_commit_staged_pack_impl()
		// explicitly takes ownership or reports success.
		bool took_ownership = false;
		ZipImportResult result = validate_and_commit_staged_pack_impl(
			path_to_utf8_safe(staging_path),
			trimmed_packs_root,
			builtin_pack_ids,
			&took_ownership);
		if (took_ownership || result.ok)
		{
			stage_guard.dismiss();
		}
		return result;
	}

	ZipImportResult import_pack_zip_file(
		const std::string& zip_path,
		const std::string& packs_root,
		const std::vector<std::string>& builtin_pack_ids)
	{
		if (zip_path.empty())
		{
			return fail_result("ZIP file path must not be empty.");
		}
		std::filesystem::path path;
		try
		{
			path = codec::normalize_path_for_symlink_check(
				labrador::path_from_utf8(trim_trailing_separators(zip_path)));
		}
		catch (const std::exception& err)
		{
			return fail_result(std::string("Invalid ZIP file path: ") + err.what());
		}

		std::vector<std::uint8_t> bytes;
		std::string read_error;
		if (!read_file_bytes_bounded(
			path, max_zip_archive_bytes, bytes, read_error, "ZIP archive"))
		{
			return fail_result(std::move(read_error));
		}

		return import_pack_zip_bytes(bytes, packs_root, builtin_pack_ids);
	}
}
