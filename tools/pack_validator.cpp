#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/json_codec.h"
#include "game/pack_loader.h"
#include "world/pack.h"

#include <lodepng.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace
{
constexpr std::size_t k_read_chunk_size = 64u * 1024u;
constexpr std::size_t k_max_png_file_bytes = 64u * 1024u * 1024u;
constexpr std::size_t k_max_png_icc_bytes = 262144u;
constexpr std::size_t k_max_vorbis_header_bytes = 4u * 1024u * 1024u;
constexpr std::uint32_t k_max_vorbis_comment_string_bytes = 1024u * 1024u;
constexpr std::uint32_t k_max_vorbis_comment_count = 65536u;
constexpr unsigned k_max_png_dimension = 16384u;

struct PngInspectionResult
{
	manaclub::world::PackPngInfo info;
	unsigned width = 0;
	unsigned height = 0;
};

// Strips trailing separators and "." components without collapsing "..",
// preventing lstat()/symlink_status() from dereferencing a symlink path
// ending in "/" or "/.".
std::filesystem::path normalize_for_symlink_check(const std::filesystem::path& path)
{
	if (path.empty())
	{
		return path;
	}
	const auto is_sep = [](std::filesystem::path::value_type ch) noexcept
	{
#if defined(_WIN32)
		return ch == L'/' || ch == L'\\';
#else
		return ch == '/';
#endif
	};
	std::filesystem::path::string_type text = path.native();
	const std::filesystem::path root = path.root_path();
	const std::size_t min_len = root.empty() ? 0u : root.native().size();
	for (;;)
	{
		while (text.size() > min_len && is_sep(text.back()))
		{
			text.pop_back();
		}
		if (text.size() >= min_len + 2u &&
			text.back() == static_cast<std::filesystem::path::value_type>('.') &&
			is_sep(text[text.size() - 2u]))
		{
			text.pop_back();
			continue;
		}
		if (!root.empty() && text.size() == min_len + 1u &&
			text.back() == static_cast<std::filesystem::path::value_type>('.') && min_len > 0u &&
			is_sep(text[min_len - 1u]))
		{
			text.pop_back();
			continue;
		}
		break;
	}
	if (text.empty())
	{
		return path;
	}
	return std::filesystem::path(std::move(text));
}

enum class EntryKind
{
	not_found,
	regular,
	directory,
	link_or_reparse,
	other,
	error,
};

struct EntryStatus
{
	EntryKind kind = EntryKind::error;
	std::string error_message;
};

EntryStatus inspect_entry_nofollow(const std::filesystem::path& raw_path)
{
	const std::filesystem::path path = normalize_for_symlink_check(raw_path);
	if (path.empty())
	{
		return {EntryKind::not_found, {}};
	}
#if defined(_WIN32)
	const DWORD attrs = GetFileAttributesW(path.c_str());
	if (attrs == INVALID_FILE_ATTRIBUTES)
	{
		const DWORD win_err = GetLastError();
		if (win_err == ERROR_FILE_NOT_FOUND || win_err == ERROR_PATH_NOT_FOUND)
		{
			return {EntryKind::not_found, {}};
		}
		return {EntryKind::error, std::system_category().message(static_cast<int>(win_err))};
	}
	if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0u)
	{
		return {EntryKind::link_or_reparse, {}};
	}
	if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u)
	{
		return {EntryKind::directory, {}};
	}
	if ((attrs & FILE_ATTRIBUTE_DEVICE) != 0u)
	{
		return {EntryKind::other, {}};
	}
	return {EntryKind::regular, {}};
#else
	std::error_code status_ec;
	const std::filesystem::file_status status = std::filesystem::symlink_status(path, status_ec);
	if (status_ec)
	{
		if (status_ec == std::errc::no_such_file_or_directory)
		{
			return {EntryKind::not_found, {}};
		}
		return {EntryKind::error, status_ec.message()};
	}
	switch (status.type())
	{
	case std::filesystem::file_type::not_found:
		return {EntryKind::not_found, {}};
	case std::filesystem::file_type::regular:
		return {EntryKind::regular, {}};
	case std::filesystem::file_type::directory:
		return {EntryKind::directory, {}};
	case std::filesystem::file_type::symlink:
		return {EntryKind::link_or_reparse, {}};
	default:
		return {EntryKind::other, {}};
	}
#endif
}

bool is_windows_reserved_name(std::string_view segment)
{
	const std::size_t dot_pos = segment.find('.');
	std::string_view stem_view = segment.substr(0u, dot_pos);
	while (!stem_view.empty() && stem_view.back() == ' ')
	{
		stem_view.remove_suffix(1u);
	}
	std::string stem;
	stem.reserve(stem_view.size());
	for (const char ch : stem_view)
	{
		stem.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
	}
	if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" ||
		stem == "CONOUT$")
	{
		return true;
	}
	return stem.size() == 4u && (stem.rfind("COM", 0u) == 0u || stem.rfind("LPT", 0u) == 0u) &&
		   stem[3] >= '1' && stem[3] <= '9';
}

std::uint32_t read_u32_le(const std::uint8_t* bytes) noexcept
{
	return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8u) |
		   (static_cast<std::uint32_t>(bytes[2]) << 16u) |
		   (static_cast<std::uint32_t>(bytes[3]) << 24u);
}

std::filesystem::path resolve_canonical_like(const std::filesystem::path& path) noexcept
{
	std::error_code ec;
	std::filesystem::path canon = std::filesystem::canonical(path, ec);
	if (!ec && !canon.empty())
	{
		return canon;
	}
	ec.clear();
	std::filesystem::path weak = std::filesystem::weakly_canonical(path, ec);
	if (!ec && !weak.empty())
	{
		return weak;
	}
	ec.clear();
	std::filesystem::path abs = std::filesystem::absolute(path, ec);
	if (!ec && !abs.empty())
	{
		return abs.lexically_normal();
	}
	return path.lexically_normal();
}

bool is_path_contained(const std::filesystem::path& root, const std::filesystem::path& candidate)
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
	while (c_it != cand_norm.end() && c_it->empty())
	{
		++c_it;
	}
	return c_it != cand_norm.end();
}

void check_json_depth_and_size(std::string_view text, std::string_view source_name,
							   std::size_t max_bytes, std::size_t max_depth)
{
	if (text.size() > max_bytes)
	{
		throw std::runtime_error("'" + std::string(source_name) + "': JSON size " +
								 std::to_string(text.size()) + " bytes exceeds limit of " +
								 std::to_string(max_bytes) + " bytes.");
	}
	std::size_t depth = 0;
	bool in_string = false;
	bool escaped = false;
	for (const char ch : text)
	{
		if (in_string)
		{
			if (escaped)
			{
				escaped = false;
			}
			else if (ch == '\\')
			{
				escaped = true;
			}
			else if (ch == '"')
			{
				in_string = false;
			}
			continue;
		}
		if (ch == '"')
		{
			in_string = true;
		}
		else if (ch == '{' || ch == '[')
		{
			++depth;
			if (depth > max_depth)
			{
				throw std::runtime_error("'" + std::string(source_name) +
										 "': JSON nesting depth exceeds limit of " +
										 std::to_string(max_depth) + ".");
			}
		}
		else if (ch == '}' || ch == ']')
		{
			if (depth > 0)
			{
				--depth;
			}
		}
	}
}

void validate_ogg_vorbis_file(const std::filesystem::path& ogg_path)
{
	std::error_code size_ec;
	const std::uintmax_t file_size = std::filesystem::file_size(ogg_path, size_ec);
	if (size_ec)
	{
		throw std::runtime_error("cannot stat '" + labrador::path_to_utf8(ogg_path) +
								 "': " + size_ec.message());
	}
	if (file_size == 0u)
	{
		throw std::runtime_error("Ogg Vorbis audio file is empty.");
	}

	std::ifstream file(ogg_path, std::ios::binary);
	if (!file)
	{
		throw std::runtime_error("cannot open '" + labrador::path_to_utf8(ogg_path) + "'");
	}

	std::uintmax_t total_read = 0u;
	std::uint32_t stream_serial = 0u;
	bool have_serial = false;
	bool in_packet = false;
	std::vector<std::vector<std::uint8_t>> packets;
	packets.reserve(3u);
	std::vector<std::uint8_t> current_packet;

	auto read_exact = [&](void* dest, std::size_t count) -> bool
	{
		if (count > k_max_vorbis_header_bytes || total_read > file_size ||
			count > file_size - total_read || total_read > k_max_vorbis_header_bytes - count)
		{
			return false;
		}
		if (count == 0u)
		{
			return true;
		}
		file.read(static_cast<char*>(dest), static_cast<std::streamsize>(count));
		if (file.bad() || file.gcount() != static_cast<std::streamsize>(count))
		{
			return false;
		}
		total_read += count;
		return true;
	};

	while (packets.size() < 3u)
	{
		std::array<std::uint8_t, 27> header{};
		if (!read_exact(header.data(), header.size()))
		{
			throw std::runtime_error("Truncated or oversized Ogg page header.");
		}
		if (std::memcmp(header.data(), "OggS", 4u) != 0)
		{
			throw std::runtime_error("Audio file is missing OggS container header.");
		}
		if (header[4] != 0u)
		{
			throw std::runtime_error("Unsupported Ogg stream version " + std::to_string(header[4]) +
									 ".");
		}
		const std::uint8_t header_type = header[5];
		const bool is_continuation = (header_type & 0x01u) != 0u;
		const bool is_bos = (header_type & 0x02u) != 0u;
		const std::uint32_t serial = read_u32_le(header.data() + 14);
		if (!have_serial)
		{
			if (!is_bos || is_continuation)
			{
				throw std::runtime_error("First Ogg page must be BOS and non-continuation.");
			}
			stream_serial = serial;
			have_serial = true;
		}
		else
		{
			if (serial != stream_serial)
			{
				throw std::runtime_error(
					"Unexpected logical bitstream serial in Ogg Vorbis header.");
			}
			if (is_continuation != in_packet)
			{
				throw std::runtime_error("Ogg continuation flag does not match packet boundary.");
			}
		}

		const std::size_t segment_count = header[26];
		if (segment_count == 0u)
		{
			throw std::runtime_error("Ogg Vorbis header page has empty segment table.");
		}
		std::vector<std::uint8_t> lacing(segment_count);
		if (!read_exact(lacing.data(), segment_count))
		{
			throw std::runtime_error("Truncated Ogg segment table.");
		}

		for (const std::uint8_t seg : lacing)
		{
			if (packets.size() >= 3u)
			{
				break;
			}
			const std::size_t old_size = current_packet.size();
			if (old_size > k_max_vorbis_header_bytes - seg)
			{
				throw std::runtime_error("Vorbis header packet exceeds size limit.");
			}
			current_packet.resize(old_size + seg);
			if (!read_exact(current_packet.data() + old_size, seg))
			{
				throw std::runtime_error("Truncated Ogg page body.");
			}
			in_packet = (seg == 255u);
			if (!in_packet)
			{
				packets.push_back(std::move(current_packet));
				current_packet.clear();
			}
		}
	}

	// Packet 0: identification header (30 bytes).
	const std::vector<std::uint8_t>& id_packet = packets[0];
	constexpr std::array<std::uint8_t, 7> id_magic = {0x01u, 'v', 'o', 'r', 'b', 'i', 's'};
	if (id_packet.size() != 30u ||
		std::memcmp(id_packet.data(), id_magic.data(), id_magic.size()) != 0)
	{
		throw std::runtime_error("Malformed Vorbis identification header.");
	}
	if (read_u32_le(id_packet.data() + 7) != 0u)
	{
		throw std::runtime_error("Unsupported Vorbis version.");
	}
	const int channels = static_cast<int>(id_packet[11]);
	if (channels < 1 || channels > 2)
	{
		throw std::runtime_error("Only mono (1) and stereo (2) Vorbis channels are supported.");
	}
	const std::uint32_t sample_rate = read_u32_le(id_packet.data() + 12);
	if (sample_rate < 8000u || sample_rate > 96000u)
	{
		throw std::runtime_error("Vorbis sample rate outside supported range 8000..96000 Hz.");
	}
	const std::uint8_t bs0 = id_packet[28] & 0x0Fu;
	const std::uint8_t bs1 = (id_packet[28] >> 4u) & 0x0Fu;
	if (bs0 < 6u || bs0 > 13u || bs1 < 6u || bs1 > 13u || bs0 > bs1 ||
		(id_packet[29] & 0x01u) == 0u)
	{
		throw std::runtime_error("Invalid Vorbis blocksize or framing bit.");
	}

	// Packet 1: comment header.
	const std::vector<std::uint8_t>& comment = packets[1];
	constexpr std::array<std::uint8_t, 7> comment_magic = {0x03u, 'v', 'o', 'r', 'b', 'i', 's'};
	if (comment.size() < 16u ||
		std::memcmp(comment.data(), comment_magic.data(), comment_magic.size()) != 0)
	{
		throw std::runtime_error("Malformed Vorbis comment header.");
	}
	std::size_t pos = 7u;
	const std::uint32_t vendor_len = read_u32_le(comment.data() + pos);
	pos += 4u;
	if (vendor_len > k_max_vorbis_comment_string_bytes || vendor_len > comment.size() - pos)
	{
		throw std::runtime_error("Vorbis vendor string length exceeds packet bounds or limit.");
	}
	pos += vendor_len;
	if (comment.size() - pos < 4u)
	{
		throw std::runtime_error("Truncated Vorbis comment count.");
	}
	const std::uint32_t comment_count = read_u32_le(comment.data() + pos);
	pos += 4u;
	if (comment_count > k_max_vorbis_comment_count ||
		static_cast<std::uint64_t>(comment_count) * 4u >
			static_cast<std::uint64_t>(comment.size() - pos))
	{
		throw std::runtime_error("Vorbis comment list length exceeds packet bounds or limit.");
	}
	std::uint64_t total_alloc = static_cast<std::uint64_t>(vendor_len) + 1u +
								static_cast<std::uint64_t>(comment_count) * 8u;
	for (std::uint32_t i = 0; i < comment_count; ++i)
	{
		if (comment.size() - pos < 4u)
		{
			throw std::runtime_error("Truncated Vorbis comment length.");
		}
		const std::uint32_t len = read_u32_le(comment.data() + pos);
		pos += 4u;
		if (len > k_max_vorbis_comment_string_bytes || len > comment.size() - pos)
		{
			throw std::runtime_error(
				"Vorbis comment string length exceeds packet bounds or limit.");
		}
		pos += len;
		total_alloc += static_cast<std::uint64_t>(len) + 1u;
		if (total_alloc > k_max_vorbis_header_bytes)
		{
			throw std::runtime_error("Vorbis comment header exceeds memory safety limit.");
		}
	}
	if (pos >= comment.size() || (comment[pos] & 0x01u) == 0u)
	{
		throw std::runtime_error("Missing Vorbis comment framing bit.");
	}

	// Packet 2: setup header.
	const std::vector<std::uint8_t>& setup = packets[2];
	constexpr std::array<std::uint8_t, 7> setup_magic = {0x05u, 'v', 'o', 'r', 'b', 'i', 's'};
	if (setup.size() < 7u || std::memcmp(setup.data(), setup_magic.data(), setup_magic.size()) != 0)
	{
		throw std::runtime_error("Malformed Vorbis setup header.");
	}
}

struct CliOptions
{
	std::string pack_dir;
	std::string all_in_dir;
	std::string init_dir;
	std::string init_id;
	std::string init_name;
	bool strict = false;
	bool json_output = false;
	bool watch = false;
	int interval_ms = 500;
};

volatile std::sig_atomic_t g_stop_watch = 0;

void handle_watch_signal(int) noexcept
{
	g_stop_watch = 1;
}

struct PackValidationResult
{
	std::string dir;
	std::string id;
	std::vector<manaclub::world::PackDiagnostic> diagnostics;
	int error_count = 0;
	int warning_count = 0;
	bool has_parsed_id = false;
	bool valid = true;
};

struct LodePngBufferDeleter
{
	void operator()(unsigned char* buffer) const noexcept
	{
		std::free(buffer);
	}
};

void print_usage(const char* argv0)
{
	std::cerr << "Usage:\n"
			  << "  " << argv0
			  << " (--pack <dir> | --all-in <dir>) [--strict] [--json] [--watch [--interval-ms "
				 "<N>]]\n"
			  << "  " << argv0 << " --init <dir> [--id <slug>] [--name <display_name>] [--json]\n";
}

int parse_strict_int(std::string_view text, const char* flag, int min_val, int max_val)
{
	if (text.empty())
	{
		throw std::runtime_error(std::string("Empty integer argument for ") + flag);
	}
	std::int64_t val = 0;
	for (const char ch : text)
	{
		if (ch < '0' || ch > '9')
		{
			throw std::runtime_error(std::string("Invalid integer argument for ") + flag + ": '" +
									 std::string(text) + "'");
		}
		val = val * 10 + (ch - '0');
		if (val > static_cast<std::int64_t>(max_val))
		{
			throw std::runtime_error(std::string("Argument for ") + flag + " must be in [" +
									 std::to_string(min_val) + ", " + std::to_string(max_val) +
									 "].");
		}
	}
	if (val < static_cast<std::int64_t>(min_val))
	{
		throw std::runtime_error(std::string("Argument for ") + flag + " must be in [" +
								 std::to_string(min_val) + ", " + std::to_string(max_val) + "].");
	}
	return static_cast<int>(val);
}

CliOptions parse_args(int argc, char** argv)
{
	CliOptions opts;
	for (int i = 1; i < argc; ++i)
	{
		const std::string_view arg(argv[i]);
		auto require_next = [&](const char* flag) -> std::string_view
		{
			if (i + 1 >= argc)
			{
				throw std::runtime_error(std::string("Missing argument after ") + flag);
			}
			return std::string_view(argv[++i]);
		};

		if (arg == "--pack")
		{
			opts.pack_dir = std::string(require_next("--pack"));
		}
		else if (arg == "--all-in")
		{
			opts.all_in_dir = std::string(require_next("--all-in"));
		}
		else if (arg == "--init")
		{
			opts.init_dir = std::string(require_next("--init"));
		}
		else if (arg == "--id")
		{
			opts.init_id = std::string(require_next("--id"));
		}
		else if (arg == "--name")
		{
			opts.init_name = std::string(require_next("--name"));
		}
		else if (arg == "--strict")
		{
			opts.strict = true;
		}
		else if (arg == "--json")
		{
			opts.json_output = true;
		}
		else if (arg == "--watch")
		{
			opts.watch = true;
		}
		else if (arg == "--interval-ms")
		{
			opts.interval_ms =
				parse_strict_int(require_next("--interval-ms"), "--interval-ms", 50, 60000);
		}
		else if (arg == "--help" || arg == "-h")
		{
			print_usage(argv[0]);
			std::exit(0);
		}
		else
		{
			throw std::runtime_error("Unknown option: " + std::string(arg));
		}
	}

	if (!opts.init_dir.empty())
	{
		if (!opts.pack_dir.empty() || !opts.all_in_dir.empty() || opts.watch)
		{
			throw std::runtime_error(
				"--init cannot be combined with --pack, --all-in, or --watch.");
		}
		return opts;
	}
	if (!opts.init_id.empty() || !opts.init_name.empty())
	{
		throw std::runtime_error("--id and --name can only be used with --init.");
	}
	if (opts.pack_dir.empty() && opts.all_in_dir.empty())
	{
		throw std::runtime_error(
			"Required option --pack <dir>, --all-in <dir>, or --init <dir> was not provided.");
	}
	return opts;
}

std::string to_lower_ascii(std::string_view text)
{
	std::string out;
	out.reserve(text.size());
	for (const char ch : text)
	{
		out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
	}
	return out;
}

void add_diag(std::vector<manaclub::world::PackDiagnostic>& out,
			  manaclub::world::PackDiagnosticSeverity severity, std::string file,
			  std::string entity_id, std::string field, std::string message)
{
	out.push_back(manaclub::world::PackDiagnostic{
		severity,
		std::move(file),
		std::move(entity_id),
		std::move(field),
		std::move(message),
		{},
	});
}

std::vector<unsigned char> read_file_bytes_bounded(const std::filesystem::path& path,
												   std::size_t max_bytes)
{
	std::ifstream file(path, std::ios::binary);
	if (!file)
	{
		throw std::runtime_error("cannot open '" + labrador::path_to_utf8(path) + "'");
	}
	std::vector<unsigned char> bytes;
	std::array<char, k_read_chunk_size> chunk{};
	while (file.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) || file.gcount() > 0)
	{
		const std::size_t got = static_cast<std::size_t>(file.gcount());
		if (got > max_bytes || bytes.size() > max_bytes - got)
		{
			throw std::runtime_error("'" + labrador::path_to_utf8(path) +
									 "' exceeds size limit of " + std::to_string(max_bytes) +
									 " bytes.");
		}
		const auto* begin = reinterpret_cast<const unsigned char*>(chunk.data());
		bytes.insert(bytes.end(), begin, begin + got);
	}
	if (file.bad() || !file.eof())
	{
		throw std::runtime_error("read error in '" + labrador::path_to_utf8(path) + "'");
	}
	return bytes;
}

std::size_t max_png_inflated_size(unsigned width, unsigned height, const LodePNGColorMode& color,
								  unsigned interlace_method)
{
	const unsigned bpp = lodepng_get_bpp(&color);
	const std::uint64_t bits_per_pixel = bpp > 0u ? static_cast<std::uint64_t>(bpp) : 64u;
	std::uint64_t total = 0;

	if (interlace_method == 1u)
	{
		constexpr unsigned start_x[7] = {0, 4, 0, 2, 0, 1, 0};
		constexpr unsigned start_y[7] = {0, 0, 4, 0, 2, 0, 1};
		constexpr unsigned step_x[7] = {8, 8, 4, 4, 2, 2, 1};
		constexpr unsigned step_y[7] = {8, 8, 8, 4, 4, 2, 2};
		for (int pass = 0; pass < 7; ++pass)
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

PngInspectionResult inspect_png_colors(const std::filesystem::path& png_path,
									   const std::string& stem)
{
	const std::vector<unsigned char> bytes =
		read_file_bytes_bounded(png_path, k_max_png_file_bytes);

	unsigned width = 0;
	unsigned height = 0;
	lodepng::State inspect_state;
	inspect_state.decoder.read_text_chunks = 0;
	inspect_state.decoder.remember_unknown_chunks = 0;
	inspect_state.decoder.max_icc_size = k_max_png_icc_bytes;

	const unsigned inspect_err =
		lodepng_inspect(&width, &height, &inspect_state, bytes.data(), bytes.size());
	if (inspect_err != 0)
	{
		throw std::runtime_error("Invalid PNG: " + std::string(lodepng_error_text(inspect_err)));
	}
	if (width == 0 || height == 0 || width > k_max_png_dimension || height > k_max_png_dimension)
	{
		throw std::runtime_error("PNG dimensions " + std::to_string(width) + "x" +
								 std::to_string(height) + " out of range [1, " +
								 std::to_string(k_max_png_dimension) + "].");
	}

	lodepng::State decode_state;
	decode_state.decoder.read_text_chunks = 0;
	decode_state.decoder.remember_unknown_chunks = 0;
	decode_state.decoder.max_icc_size = k_max_png_icc_bytes;
	decode_state.info_raw.colortype = LCT_RGBA;
	decode_state.info_raw.bitdepth = 8;
	decode_state.decoder.zlibsettings.max_output_size = max_png_inflated_size(
		width, height, inspect_state.info_png.color, inspect_state.info_png.interlace_method);

	unsigned char* raw_pixels = nullptr;
	unsigned decoded_w = 0;
	unsigned decoded_h = 0;
	const unsigned decode_err = lodepng_decode(&raw_pixels, &decoded_w, &decoded_h, &decode_state,
											   bytes.data(), bytes.size());
	const std::unique_ptr<unsigned char, LodePngBufferDeleter> owned_pixels(raw_pixels);
	if (decode_err != 0)
	{
		throw std::runtime_error("Failed to decode PNG: " +
								 std::string(lodepng_error_text(decode_err)));
	}
	if (decoded_w != width || decoded_h != height)
	{
		throw std::runtime_error("Decoded PNG dimensions do not match header.");
	}

	const std::size_t pixel_count =
		static_cast<std::size_t>(decoded_w) * static_cast<std::size_t>(decoded_h);
	std::unordered_set<std::uint32_t> unique_colors;
	unique_colors.reserve(258u);

	bool exceeds = false;
	for (std::size_t i = 0; i < pixel_count; ++i)
	{
		const std::size_t offset = i * 4u;
		const std::uint32_t rgba = (static_cast<std::uint32_t>(raw_pixels[offset]) << 24u) |
								   (static_cast<std::uint32_t>(raw_pixels[offset + 1u]) << 16u) |
								   (static_cast<std::uint32_t>(raw_pixels[offset + 2u]) << 8u) |
								   static_cast<std::uint32_t>(raw_pixels[offset + 3u]);
		unique_colors.insert(rgba);
		if (unique_colors.size() > 256u)
		{
			exceeds = true;
			break;
		}
	}

	PngInspectionResult res;
	res.info.stem = stem;
	res.info.exceeds_256_colors = exceeds;
	res.info.color_count = exceeds ? 0 : static_cast<int>(unique_colors.size());
	res.width = width;
	res.height = height;
	return res;
}

std::set<std::string> read_sprite_sheet_frames(const std::filesystem::path& json_path,
											   bool has_png_dims, unsigned png_width,
											   unsigned png_height, const std::string& rel_file,
											   const std::string& stem,
											   std::vector<manaclub::world::PackDiagnostic>& diags)
{
	const std::string path_str = labrador::path_to_utf8(json_path);
	const std::vector<unsigned char> bytes =
		read_file_bytes_bounded(json_path, manaclub::game::max_pack_json_bytes);
	const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	check_json_depth_and_size(text, path_str, manaclub::game::max_pack_json_bytes,
							  manaclub::game::max_json_nesting_depth);
	const labrador::JsonDocument doc = labrador::parse_json(text, path_str);
	const labrador::JsonValue root = doc.root();
	constexpr std::array<std::string_view, 2> root_allowed = {
		"sprite_frames",
		"animation_strips",
	};
	manaclub::game::codec::reject_unknown_keys_suggest(root, root_allowed);

	constexpr std::array<std::string_view, 5> frame_allowed = {"name", "position", "size", "origin",
															   "rotated"};
	constexpr std::array<std::string_view, 2> xy_allowed = {"x", "y"};
	constexpr std::array<std::string_view, 2> wh_allowed = {"w", "h"};
	constexpr std::array<std::string_view, 5> strip_allowed = {"name", "first_frame", "frame_count",
															   "frame_time", "looping"};
	constexpr std::array<std::string_view, 4> rect_allowed = {"x", "y", "w", "h"};

	auto check_rect_in_bounds = [&](std::int64_t x, std::int64_t y, std::int64_t w, std::int64_t h,
									const std::string& entity, const char* field)
	{
		if (w <= 0 || h <= 0)
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, entity, field,
					 "Sprite rectangle '" + entity + "' has non-positive size (" +
						 std::to_string(w) + "x" + std::to_string(h) + ").");
			return;
		}
		if (x < 0 || y < 0 ||
			(has_png_dims && (x + w > static_cast<std::int64_t>(png_width) ||
							  y + h > static_cast<std::int64_t>(png_height))))
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, entity, field,
					 "Sprite rectangle '" + entity + "' (" + std::to_string(x) + "," +
						 std::to_string(y) + "," + std::to_string(w) + "x" + std::to_string(h) +
						 ") exceeds atlas bounds (" + std::to_string(png_width) + "x" +
						 std::to_string(png_height) + ").");
		}
	};

	std::set<std::string> frames;
	const labrador::JsonValue frames_arr = root.array("sprite_frames");
	for (std::size_t i = 0; i < frames_arr.size(); ++i)
	{
		const labrador::JsonValue frame = frames_arr.at(i);
		manaclub::game::codec::reject_unknown_keys_suggest(frame, frame_allowed);
		const std::string name = frame.identifier("name");
		if (name.empty())
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
					 "sprite_frames",
					 "Sprite frame at index " + std::to_string(i) + " has empty name.");
			continue;
		}
		if (!frames.insert(name).second)
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, name,
					 "sprite_frames",
					 "Duplicate sprite frame '" + name + "' in '" + rel_file + "'.");
		}
		const labrador::JsonValue pos = frame.object("position");
		manaclub::game::codec::reject_unknown_keys_suggest(pos, xy_allowed);
		const labrador::JsonValue sz = frame.object("size");
		manaclub::game::codec::reject_unknown_keys_suggest(sz, wh_allowed);
		if (frame.has("origin"))
		{
			const labrador::JsonValue orig = frame.object("origin");
			manaclub::game::codec::reject_unknown_keys_suggest(orig, xy_allowed);
			(void)orig.number("x");
			(void)orig.number("y");
		}
		if (frame.has("rotated") && frame.boolean("rotated"))
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, name,
					 "rotated",
					 "Sprite frame '" + name + "' sets 'rotated: true', which is unsupported.");
		}
		check_rect_in_bounds(pos.integer("x"), pos.integer("y"), sz.integer("w"), sz.integer("h"),
							 name, "sprite_frames");
	}

	std::set<std::string> strip_names;
	const labrador::JsonValue strips_arr = root.array("animation_strips");
	for (std::size_t i = 0; i < strips_arr.size(); ++i)
	{
		const labrador::JsonValue strip = strips_arr.at(i);
		manaclub::game::codec::reject_unknown_keys_suggest(strip, strip_allowed);
		const std::string name = strip.identifier("name");
		if (name.empty())
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
					 "animation_strips",
					 "Animation strip at index " + std::to_string(i) + " has empty name.");
			continue;
		}
		if (!strip_names.insert(name).second)
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, name,
					 "animation_strips",
					 "Duplicate animation strip '" + name + "' in '" + rel_file + "'.");
		}
		const labrador::JsonValue first = strip.object("first_frame");
		manaclub::game::codec::reject_unknown_keys_suggest(first, rect_allowed);
		const std::int64_t x = first.integer("x");
		const std::int64_t y = first.integer("y");
		const std::int64_t w = first.integer("w");
		const std::int64_t h = first.integer("h");
		const int frame_count = strip.integer("frame_count");
		const float frame_time = strip.number("frame_time");
		(void)strip.boolean("looping");
		if (frame_count < 0 || frame_count > static_cast<int>(k_max_png_dimension))
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, name,
					 "frame_count",
					 "Animation strip '" + name + "' frame_count " + std::to_string(frame_count) +
						 " is out of valid range.");
		}
		else if (frame_count > 0)
		{
			check_rect_in_bounds(x, y, w, h, name, "animation_strips");
			const std::int64_t last_x = x + static_cast<std::int64_t>(frame_count - 1) * w;
			check_rect_in_bounds(last_x, y, w, h, name, "animation_strips");
		}
		if (!(frame_time > 0.0f))
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, name,
					 "frame_time", "Animation strip '" + name + "' has non-positive frame_time.");
		}
	}
	return frames;
}

std::vector<std::filesystem::path>
collect_subdir_regular_files(const std::filesystem::path& pack_dir,
							 const std::filesystem::path& subdir, std::string_view subdir_name,
							 std::vector<manaclub::world::PackDiagnostic>& diags)
{
	std::vector<std::filesystem::path> entries;
	const std::string dir_label(subdir_name);
	const EntryStatus dir_status = inspect_entry_nofollow(subdir);
	if (dir_status.kind == EntryKind::not_found)
	{
		return entries;
	}
	if (dir_status.kind == EntryKind::link_or_reparse)
	{
		add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, dir_label, dir_label,
				 "path", "Symlinked " + dir_label + " directory is not permitted.");
		return entries;
	}
	if (dir_status.kind == EntryKind::error)
	{
		add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, dir_label, dir_label,
				 "path",
				 "Unable to inspect " + dir_label + " directory: " + dir_status.error_message);
		return entries;
	}
	if (dir_status.kind != EntryKind::directory)
	{
		add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, dir_label, dir_label,
				 "path", "Pack '" + dir_label + "' path must be a directory.");
		return entries;
	}
	if (!is_path_contained(pack_dir, subdir))
	{
		add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, dir_label, dir_label,
				 "path", "Pack '" + dir_label + "' directory escapes pack root.");
		return entries;
	}

	std::error_code dir_ec;
	std::filesystem::directory_iterator it(subdir, dir_ec);
	if (dir_ec)
	{
		add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, dir_label, dir_label,
				 "path", "Failed to read " + dir_label + " directory: " + dir_ec.message());
		return entries;
	}
	const std::filesystem::directory_iterator end;
	for (; !dir_ec && it != end; it.increment(dir_ec))
	{
		const std::filesystem::path entry_path = normalize_for_symlink_check(it->path());
		const std::string rel_file =
			dir_label + "/" + labrador::path_to_utf8(entry_path.filename());
		const std::string stem = labrador::path_to_utf8(entry_path.stem());
		const EntryStatus entry_status = inspect_entry_nofollow(entry_path);
		if (entry_status.kind == EntryKind::link_or_reparse ||
			!is_path_contained(subdir, entry_path))
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem, "path",
					 "Symlinked or escaping " + dir_label + " entry is not permitted.");
			continue;
		}
		if (entry_status.kind == EntryKind::error)
		{
			add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem, "path",
					 "Unable to inspect " + dir_label + " entry: " + entry_status.error_message);
			continue;
		}
		if (entry_status.kind == EntryKind::regular)
		{
			entries.push_back(entry_path);
		}
	}
	if (dir_ec)
	{
		add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, dir_label, dir_label,
				 "path", "Failed while iterating " + dir_label + " directory: " + dir_ec.message());
	}

	std::sort(entries.begin(), entries.end());
	return entries;
}

manaclub::world::PackAssetInventory
scan_pack_assets(const std::filesystem::path& pack_dir,
				 std::vector<manaclub::world::PackDiagnostic>& diags)
{
	manaclub::world::PackAssetInventory inventory;
	inventory.populated = true;

	const std::filesystem::path art_dir = pack_dir / "art";
	const std::vector<std::filesystem::path> art_entries =
		collect_subdir_regular_files(pack_dir, art_dir, "art", diags);
	if (!art_entries.empty())
	{
		std::map<std::string, std::pair<unsigned, unsigned>> png_dims;
		std::set<std::string> png_stems;
		std::set<std::string> png_stems_ci;
		std::set<std::string> json_stems;
		std::set<std::string> json_stems_ci;
		std::vector<std::pair<std::string, std::string>> bad_case_pngs;
		std::vector<std::pair<std::string, std::string>> bad_case_jsons;
		std::vector<std::pair<std::string, std::filesystem::path>> json_paths;

		for (const std::filesystem::path& path : art_entries)
		{
			const std::string ext = labrador::path_to_utf8(path.extension());
			const std::string ext_lower = to_lower_ascii(ext);
			const std::string filename = labrador::path_to_utf8(path.filename());
			const std::string stem = labrador::path_to_utf8(path.stem());
			const std::string stem_lower = to_lower_ascii(stem);
			const std::string rel_file = "art/" + filename;

			if (ext_lower == ".png")
			{
				if (is_windows_reserved_name(filename))
				{
					add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
							 "path",
							 "Art file '" + rel_file + "' uses a Windows reserved device name.");
				}
				if (ext != ".png")
				{
					add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
							 "png",
							 "Art file '" + rel_file +
								 "' must use lowercase extension '.png' (case-sensitive runtime "
								 "lookup).");
					bad_case_pngs.emplace_back(rel_file, stem);
					continue;
				}
				if (!png_stems.insert(stem).second)
				{
					add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
							 "png", "Duplicate PNG stem '" + stem + "' in art/.");
					continue;
				}
				if (!png_stems_ci.insert(stem_lower).second)
				{
					add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
							 "png", "Duplicate or case-colliding PNG stem '" + stem + "' in art/.");
				}
				try
				{
					PngInspectionResult inspected = inspect_png_colors(path, stem);
					png_dims[stem] = {inspected.width, inspected.height};
					inventory.png_files.push_back(std::move(inspected.info));
				}
				catch (const std::exception& err)
				{
					add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
							 "png", err.what());
				}
			}
			else if (ext_lower == ".json")
			{
				if (is_windows_reserved_name(filename))
				{
					add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
							 "path",
							 "Art metadata file '" + rel_file +
								 "' uses a Windows reserved device name.");
				}
				if (ext != ".json")
				{
					add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
							 "sprite_sheet",
							 "Sprite sheet metadata '" + rel_file +
								 "' must use lowercase extension '.json' (case-sensitive runtime "
								 "lookup).");
					bad_case_jsons.emplace_back(rel_file, stem);
					continue;
				}
				if (!json_stems.insert(stem).second)
				{
					add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
							 "sprite_sheet", "Duplicate sprite sheet stem '" + stem + "' in art/.");
					continue;
				}
				if (!json_stems_ci.insert(stem_lower).second)
				{
					add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
							 "sprite_sheet",
							 "Duplicate or case-colliding sprite sheet stem '" + stem +
								 "' in art/.");
				}
				json_paths.emplace_back(stem, path);
			}
		}

		for (const auto& [rel_file, stem] : bad_case_pngs)
		{
			if (!png_stems_ci.insert(to_lower_ascii(stem)).second)
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
						 "png", "Duplicate or case-colliding PNG stem '" + stem + "' in art/.");
			}
		}

		for (const auto& [rel_file, stem] : bad_case_jsons)
		{
			if (!json_stems_ci.insert(to_lower_ascii(stem)).second)
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
						 "sprite_sheet",
						 "Duplicate or case-colliding sprite sheet stem '" + stem + "' in art/.");
			}
		}

		for (const auto& [stem, path] : json_paths)
		{
			const std::string rel_file = "art/" + labrador::path_to_utf8(path.filename());
			const auto dim_it = png_dims.find(stem);
			const bool has_dims = (dim_it != png_dims.end());
			const unsigned pw = has_dims ? dim_it->second.first : 0u;
			const unsigned ph = has_dims ? dim_it->second.second : 0u;
			try
			{
				inventory.sprite_frames[stem] =
					read_sprite_sheet_frames(path, has_dims, pw, ph, rel_file, stem, diags);
			}
			catch (const std::exception& err)
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
						 "sprite_frames", err.what());
			}
		}

		for (const std::string& stem : json_stems)
		{
			if (!png_stems.contains(stem))
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::error,
						 "art/" + stem + ".png", stem, "sprite_sheet",
						 "Sprite sheet metadata 'art/" + stem +
							 ".json' is missing matching PNG 'art/" + stem + ".png'.");
			}
		}

		for (const std::string& stem : png_stems)
		{
			if (!json_stems.contains(stem))
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::warning,
						 "art/" + stem + ".png", stem, "orphan_png",
						 "Orphan PNG 'art/" + stem +
							 ".png' has no matching sprite sheet metadata 'art/" + stem +
							 ".json'.");
			}
		}
	}

	const std::filesystem::path audio_dir = pack_dir / "audio";
	const std::vector<std::filesystem::path> audio_entries =
		collect_subdir_regular_files(pack_dir, audio_dir, "audio", diags);
	if (!audio_entries.empty())
	{
		std::set<std::string> audio_stems_ci;
		std::vector<std::pair<std::string, std::string>> bad_case_audios;
		for (const std::filesystem::path& path : audio_entries)
		{
			const std::string ext = labrador::path_to_utf8(path.extension());
			const std::string ext_lower = to_lower_ascii(ext);
			if (ext_lower != ".ogg")
			{
				continue;
			}
			const std::string filename = labrador::path_to_utf8(path.filename());
			const std::string stem = labrador::path_to_utf8(path.stem());
			const std::string stem_lower = to_lower_ascii(stem);
			const std::string rel_file = "audio/" + filename;

			if (is_windows_reserved_name(filename))
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
						 "path",
						 "Audio file '" + rel_file + "' uses a Windows reserved device name.");
			}
			if (ext != ".ogg")
			{
				add_diag(
					diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem, "audio",
					"Audio file '" + rel_file +
						"' must use lowercase extension '.ogg' (case-sensitive runtime lookup).");
				bad_case_audios.emplace_back(rel_file, stem);
				continue;
			}
			if (!inventory.audio_stems.insert(stem).second)
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
						 "audio", "Duplicate audio stem '" + stem + "' in audio/.");
				continue;
			}
			if (!audio_stems_ci.insert(stem_lower).second)
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
						 "audio",
						 "Duplicate or case-colliding audio stem '" + stem + "' in audio/.");
			}
			try
			{
				validate_ogg_vorbis_file(path);
			}
			catch (const std::exception& err)
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
						 "audio", err.what());
			}
		}

		for (const auto& [rel_file, stem] : bad_case_audios)
		{
			if (!audio_stems_ci.insert(to_lower_ascii(stem)).second)
			{
				add_diag(diags, manaclub::world::PackDiagnosticSeverity::error, rel_file, stem,
						 "audio",
						 "Duplicate or case-colliding audio stem '" + stem + "' in audio/.");
			}
		}
	}

	return inventory;
}

struct OggVorbisMetrics
{
	bool valid = false;
	std::uint32_t sample_rate = 0u;
	int channels = 0;
	std::int64_t eos_granule = -1;
	std::string error;
};

OggVorbisMetrics read_ogg_vorbis_metrics(const std::filesystem::path& ogg_path)
{
	OggVorbisMetrics out;
	constexpr std::uintmax_t k_max_metrics_file_bytes = 64u * 1024u * 1024u;
	std::error_code size_ec;
	const std::uintmax_t file_size = std::filesystem::file_size(ogg_path, size_ec);
	if (size_ec)
	{
		out.error = "cannot stat '" + labrador::path_to_utf8(ogg_path) + "': " + size_ec.message();
		return out;
	}
	if (file_size == 0u || file_size > k_max_metrics_file_bytes)
	{
		out.error = "Ogg Vorbis file size out of range for phase-lock check.";
		return out;
	}

	std::ifstream file(ogg_path, std::ios::binary);
	if (!file)
	{
		out.error = "cannot open '" + labrador::path_to_utf8(ogg_path) + "'";
		return out;
	}
	std::vector<std::uint8_t> data(static_cast<std::size_t>(file_size));
	file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
	if (!file || static_cast<std::size_t>(file.gcount()) != data.size())
	{
		out.error = "failed to read '" + labrador::path_to_utf8(ogg_path) + "'";
		return out;
	}

	std::size_t offset = 0u;
	bool first_page = true;
	std::uint32_t stream_serial = 0u;
	while (offset < data.size())
	{
		if (offset + 27u > data.size() || std::memcmp(data.data() + offset, "OggS", 4u) != 0)
		{
			out.error = "malformed Ogg page at offset " + std::to_string(offset) + ".";
			return out;
		}
		const std::uint8_t header_type = data[offset + 5u];
		std::uint64_t granule_u64 = 0u;
		for (int b = 0; b < 8; ++b)
		{
			granule_u64 |= static_cast<std::uint64_t>(data[offset + 6u + static_cast<std::size_t>(b)])
						   << (b * 8);
		}
		const std::int64_t granule = static_cast<std::int64_t>(granule_u64);
		const std::uint32_t serial = read_u32_le(data.data() + offset + 14u);
		const std::size_t seg_count = data[offset + 26u];
		const std::size_t table_end = offset + 27u + seg_count;
		if (table_end > data.size())
		{
			out.error = "truncated Ogg segment table at offset " + std::to_string(offset) + ".";
			return out;
		}
		std::size_t payload_size = 0u;
		for (std::size_t i = 0u; i < seg_count; ++i)
		{
			payload_size += data[offset + 27u + i];
		}
		if (payload_size > data.size() - table_end)
		{
			out.error = "truncated Ogg payload at offset " + std::to_string(offset) + ".";
			return out;
		}
		const std::size_t payload_end = table_end + payload_size;
		if (first_page)
		{
			first_page = false;
			stream_serial = serial;
			constexpr std::array<std::uint8_t, 7> id_magic = {0x01u, 'v', 'o', 'r', 'b', 'i', 's'};
			if (payload_size < 30u ||
				std::memcmp(data.data() + table_end, id_magic.data(), id_magic.size()) != 0)
			{
				out.error = "missing Vorbis identification packet.";
				return out;
			}
			out.channels = static_cast<int>(data[table_end + 11u]);
			out.sample_rate = read_u32_le(data.data() + table_end + 12u);
		}
		else if (serial != stream_serial)
		{
			out.error = "unexpected chained logical stream serial.";
			return out;
		}
		if ((header_type & 0x04u) != 0u)
		{
			out.eos_granule = granule;
		}
		offset = payload_end;
	}
	if (out.eos_granule < 0)
	{
		out.error = "missing Ogg EOS page / granule position.";
		return out;
	}
	out.valid = true;
	return out;
}

PackValidationResult validate_single_pack(const std::filesystem::path& raw_pack_dir, bool strict)
{
	const std::filesystem::path pack_dir = normalize_for_symlink_check(raw_pack_dir);
	const std::string folder_name = labrador::path_to_utf8(pack_dir.filename());
	PackValidationResult result;
	result.dir = labrador::path_to_utf8(pack_dir);
	result.id = folder_name;

	const EntryStatus dir_status = inspect_entry_nofollow(pack_dir);
	if (dir_status.kind == EntryKind::link_or_reparse)
	{
		add_diag(result.diagnostics, manaclub::world::PackDiagnosticSeverity::error, "pack.json",
				 result.id, "dir",
				 "Symlinked pack directory '" + result.dir + "' is not permitted.");
	}
	else if (dir_status.kind == EntryKind::error)
	{
		add_diag(result.diagnostics, manaclub::world::PackDiagnosticSeverity::error, "pack.json",
				 result.id, "dir",
				 "Unable to inspect pack directory '" + result.dir +
					 "': " + dir_status.error_message);
	}
	else if (dir_status.kind != EntryKind::directory)
	{
		add_diag(result.diagnostics, manaclub::world::PackDiagnosticSeverity::error, "pack.json",
				 result.id, "dir",
				 "Pack directory '" + result.dir + "' does not exist or is not a directory.");
	}
	else
	{
		if (!manaclub::world::is_valid_slug(folder_name))
		{
			add_diag(result.diagnostics, manaclub::world::PackDiagnosticSeverity::error,
					 "pack.json", result.id, "directory",
					 "Pack directory name '" + folder_name + "' must be a valid lowercase slug.");
		}
		if (!folder_name.empty() && is_windows_reserved_name(folder_name))
		{
			add_diag(result.diagnostics, manaclub::world::PackDiagnosticSeverity::error,
					 "pack.json", result.id, "directory",
					 "Pack directory name '" + folder_name +
						 "' is a Windows reserved device name.");
		}

		const manaclub::world::PackAssetInventory inventory =
			scan_pack_assets(pack_dir, result.diagnostics);

		try
		{
			const manaclub::game::PackLoadResult load_res =
				manaclub::game::load_pack_from_directory_diagnosed(result.dir);
			result.diagnostics.insert(result.diagnostics.end(), load_res.diagnostics.begin(),
									  load_res.diagnostics.end());
			if (!load_res.pack.id.empty())
			{
				result.id = load_res.pack.id;
				result.has_parsed_id = true;
				if (is_windows_reserved_name(load_res.pack.id))
				{
					add_diag(result.diagnostics, manaclub::world::PackDiagnosticSeverity::error,
							 "pack.json", load_res.pack.id, "id",
							 "Pack id '" + load_res.pack.id +
								 "' is a Windows reserved device name.");
				}
				if (load_res.pack.id != folder_name)
				{
					add_diag(result.diagnostics, manaclub::world::PackDiagnosticSeverity::error,
							 "pack.json", load_res.pack.id, "id",
							 "Pack id '" + load_res.pack.id + "' does not match folder name '" +
								 folder_name + "'.");
				}
				std::vector<manaclub::world::PackDiagnostic> lint_diags =
					manaclub::world::lint_pack(load_res.pack, inventory);
				result.diagnostics.insert(result.diagnostics.end(), lint_diags.begin(),
										  lint_diags.end());

				// Verify adaptive audio stems match base track sample rate, channels, and EOS
				// granule position so phase-locked stem crossfades stay in sync.
				const std::filesystem::path audio_dir = pack_dir / "audio";
				for (const auto& [base_stem, layer] : load_res.pack.audio.adaptive_layers)
				{
					if (base_stem.empty() || !inventory.audio_stems.contains(base_stem))
					{
						continue;
					}
					const std::filesystem::path base_path = audio_dir / (base_stem + ".ogg");
					const OggVorbisMetrics base_metrics = read_ogg_vorbis_metrics(base_path);
					if (!base_metrics.valid)
					{
						add_diag(result.diagnostics, manaclub::world::PackDiagnosticSeverity::error,
								 "audio/" + base_stem + ".ogg", base_stem, "audio.adaptive_layers",
								 base_metrics.error);
						continue;
					}
					const std::array<std::pair<const char*, std::string_view>, 2> stems = {{
						{"tension_stem", layer.tension_stem},
						{"low_life_stem", layer.low_life_stem},
					}};
					for (const auto& [role, stem_name] : stems)
					{
						if (stem_name.empty())
						{
							continue;
						}
						const std::string stem_str(stem_name);
						if (!inventory.audio_stems.contains(stem_str))
						{
							continue;
						}
						const std::filesystem::path stem_path = audio_dir / (stem_str + ".ogg");
						const OggVorbisMetrics stem_metrics = read_ogg_vorbis_metrics(stem_path);
						if (!stem_metrics.valid)
						{
							add_diag(result.diagnostics,
									 manaclub::world::PackDiagnosticSeverity::error,
									 "audio/" + stem_str + ".ogg", stem_str,
									 "audio.adaptive_layers." + base_stem + "." + role,
									 stem_metrics.error);
							continue;
						}
						if (stem_metrics.sample_rate != base_metrics.sample_rate ||
							stem_metrics.channels != base_metrics.channels ||
							stem_metrics.eos_granule != base_metrics.eos_granule)
						{
							add_diag(
								result.diagnostics, manaclub::world::PackDiagnosticSeverity::error,
								"audio/" + stem_str + ".ogg", stem_str,
								"audio.adaptive_layers." + base_stem + "." + role,
								"Phase-lock mismatch vs 'audio/" + base_stem + ".ogg': expected " +
									std::to_string(base_metrics.sample_rate) + " Hz, ch=" +
									std::to_string(base_metrics.channels) + ", samples=" +
									std::to_string(base_metrics.eos_granule) + "; got " +
									std::to_string(stem_metrics.sample_rate) + " Hz, ch=" +
									std::to_string(stem_metrics.channels) + ", samples=" +
									std::to_string(stem_metrics.eos_granule) + ".");
						}
					}
				}
			}
		}
		catch (const std::exception& err)
		{
			add_diag(result.diagnostics, manaclub::world::PackDiagnosticSeverity::error,
					 "pack.json", result.id, "", err.what());
		}
	}

	for (const manaclub::world::PackDiagnostic& diag : result.diagnostics)
	{
		if (diag.severity == manaclub::world::PackDiagnosticSeverity::error)
		{
			++result.error_count;
		}
		else
		{
			++result.warning_count;
		}
	}
	result.valid = (result.error_count == 0) && (!strict || result.warning_count == 0);
	return result;
}

std::vector<std::filesystem::path> collect_target_dirs(const CliOptions& opts)
{
	std::vector<std::filesystem::path> dirs;
	if (!opts.pack_dir.empty())
	{
		dirs.push_back(labrador::path_from_utf8(opts.pack_dir));
	}
	if (!opts.all_in_dir.empty())
	{
		const std::filesystem::path parent = labrador::path_from_utf8(opts.all_in_dir);
		std::error_code ec;
		if (!std::filesystem::exists(parent, ec) || ec ||
			!std::filesystem::is_directory(parent, ec) || ec)
		{
			throw std::runtime_error("--all-in directory '" + opts.all_in_dir +
									 "' does not exist or is not a directory.");
		}

		std::vector<std::filesystem::path> found;
		for (const std::filesystem::directory_entry& entry :
			 std::filesystem::directory_iterator(parent))
		{
			std::error_code entry_ec;
			if (!entry.is_directory(entry_ec) || entry_ec)
			{
				continue;
			}
			const std::string name = labrador::path_to_utf8(entry.path().filename());
			if (!name.empty() && name[0] == '.')
			{
				continue;
			}
			std::error_code manifest_ec;
			if (std::filesystem::exists(entry.path() / "pack.json", manifest_ec) && !manifest_ec)
			{
				found.push_back(entry.path());
			}
		}
		std::sort(found.begin(), found.end());
		if (found.empty())
		{
			throw std::runtime_error("No pack directories containing pack.json found in '" +
									 opts.all_in_dir + "'.");
		}
		dirs.insert(dirs.end(), found.begin(), found.end());
	}
	return dirs;
}

void write_json_report(const std::vector<PackValidationResult>& results, bool strict,
					   int total_errors, int total_warnings, bool ok, bool pretty = true)
{
	labrador::JsonWriter w(pretty);
	w.begin_object();
	w.key("strict");
	w.boolean(strict);
	w.key("packs");
	w.begin_array();
	for (const PackValidationResult& r : results)
	{
		w.begin_object();
		w.key("dir");
		w.string(r.dir);
		w.key("id");
		w.string(r.id);
		w.key("valid");
		w.boolean(r.valid);
		w.key("error_count");
		w.integer(static_cast<std::int64_t>(r.error_count));
		w.key("warning_count");
		w.integer(static_cast<std::int64_t>(r.warning_count));
		w.key("diagnostics");
		w.begin_array();
		for (const manaclub::world::PackDiagnostic& d : r.diagnostics)
		{
			w.begin_object();
			w.key("severity");
			w.string(manaclub::world::to_string(d.severity));
			w.key("file");
			w.string(d.file);
			w.key("entity_id");
			w.string(d.entity_id);
			w.key("field");
			w.string(d.field);
			w.key("message");
			w.string(d.message);
			if (!d.suggestion.empty())
			{
				w.key("suggestion");
				w.string(d.suggestion);
			}
			w.end_object();
		}
		w.end_array();
		w.end_object();
	}
	w.end_array();
	w.key("total_errors");
	w.integer(static_cast<std::int64_t>(total_errors));
	w.key("total_warnings");
	w.integer(static_cast<std::int64_t>(total_warnings));
	w.key("ok");
	w.boolean(ok);
	w.end_object();
	std::cout << w.finish() << '\n' << std::flush;
}

void write_text_report(const std::vector<PackValidationResult>& results, bool strict,
					   int total_errors, int total_warnings, bool ok)
{
	for (const PackValidationResult& r : results)
	{
		std::cout << "[" << (r.valid ? "PASS" : "FAIL") << "] " << r.id << " (" << r.dir
				  << "): " << r.error_count << " error(s), " << r.warning_count << " warning(s)\n";
		for (const manaclub::world::PackDiagnostic& d : r.diagnostics)
		{
			std::cout << "  " << manaclub::world::to_string(d.severity) << " [" << d.file;
			if (!d.entity_id.empty())
			{
				std::cout << " " << d.entity_id;
			}
			if (!d.field.empty())
			{
				std::cout << "." << d.field;
			}
			std::cout << "]: " << d.message;
			if (!d.suggestion.empty())
			{
				std::cout << " (did you mean '" << d.suggestion << "'?)";
			}
			std::cout << "\n";
		}
	}
	std::cout << "Summary: " << results.size() << " pack(s), " << total_errors << " error(s), "
			  << total_warnings << " warning(s)" << (strict ? " [strict]" : "") << " -> "
			  << (ok ? "OK" : "FAILED") << "\n"
			  << std::flush;
}

// -------------------------------------------------------------------------
// --init starter pack scaffolding
// -------------------------------------------------------------------------

std::string title_case_slug(std::string_view slug)
{
	std::string out;
	out.reserve(slug.size());
	bool cap_next = true;
	for (const char ch : slug)
	{
		if (ch == '_' || ch == '-')
		{
			if (!out.empty() && out.back() != ' ')
			{
				out.push_back(' ');
			}
			cap_next = true;
			continue;
		}
		if (cap_next)
		{
			out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
			cap_next = false;
		}
		else
		{
			out.push_back(ch);
		}
	}
	while (!out.empty() && out.back() == ' ')
	{
		out.pop_back();
	}
	return out.empty() ? std::string("Starter Pack") : out;
}

void write_binary_file(const std::filesystem::path& path, const void* data, std::size_t size)
{
	const EntryStatus existing = inspect_entry_nofollow(path);
	if (existing.kind == EntryKind::link_or_reparse)
	{
		throw std::runtime_error("Refusing to write through symlink '" +
								 labrador::path_to_utf8(path) + "'.");
	}
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	if (!out)
	{
		throw std::runtime_error("Failed to create file '" + labrador::path_to_utf8(path) + "'.");
	}
	if (size > 0u)
	{
		out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
	}
	out.flush();
	if (!out)
	{
		throw std::runtime_error("Failed to write file '" + labrador::path_to_utf8(path) + "'.");
	}
}

void write_text_file(const std::filesystem::path& path, std::string_view text)
{
	write_binary_file(path, text.data(), text.size());
}

void write_paletted_png(const std::filesystem::path& path, unsigned width, unsigned height,
						const std::vector<std::array<unsigned char, 4>>& palette,
						const std::vector<unsigned char>& indices)
{
	if (palette.empty() || palette.size() > 256u)
	{
		throw std::runtime_error("Starter PNG palette must contain 1..256 colors.");
	}
	if (indices.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height))
	{
		throw std::runtime_error("Starter PNG pixel buffer size mismatch.");
	}
	lodepng::State state;
	state.info_raw.colortype = LCT_PALETTE;
	state.info_raw.bitdepth = 8;
	state.info_png.color.colortype = LCT_PALETTE;
	state.info_png.color.bitdepth = 8;
	for (const auto& color : palette)
	{
		const unsigned err1 =
			lodepng_palette_add(&state.info_raw, color[0], color[1], color[2], color[3]);
		const unsigned err2 =
			lodepng_palette_add(&state.info_png.color, color[0], color[1], color[2], color[3]);
		if (err1 != 0u || err2 != 0u)
		{
			throw std::runtime_error("Failed to populate starter PNG palette.");
		}
	}
	state.encoder.auto_convert = 0;

	std::vector<unsigned char> png_bytes;
	const unsigned err = lodepng::encode(png_bytes, indices, width, height, state);
	if (err != 0u)
	{
		throw std::runtime_error("Failed to encode starter PNG '" + labrador::path_to_utf8(path) +
								 "': " + std::string(lodepng_error_text(err)));
	}
	write_binary_file(path, png_bytes.data(), png_bytes.size());
}

void fill_atlas_tile(std::vector<unsigned char>& atlas, unsigned atlas_w, unsigned tile_x,
					 unsigned tile_y, unsigned tile_w, unsigned tile_h, unsigned char bg_idx,
					 unsigned char border_idx, unsigned char accent_idx)
{
	for (unsigned py = 0u; py < tile_h; ++py)
	{
		for (unsigned px = 0u; px < tile_w; ++px)
		{
			const bool is_border = (px == 0u || py == 0u || px + 1u == tile_w || py + 1u == tile_h);
			const unsigned cx = tile_w / 2u;
			const unsigned cy = tile_h / 2u;
			const unsigned dx = (px > cx) ? (px - cx) : (cx - px);
			const unsigned dy = (py > cy) ? (py - cy) : (cy - py);
			const bool is_accent = (dx + dy <= std::min(tile_w, tile_h) / 4u);
			const unsigned char idx = is_border ? border_idx : (is_accent ? accent_idx : bg_idx);
			atlas[(static_cast<std::size_t>(tile_y + py) * atlas_w) + (tile_x + px)] = idx;
		}
	}
}

void write_sprite_sheet_json(
	const std::filesystem::path& path,
	const std::vector<std::tuple<std::string_view, int, int, int, int>>& frames)
{
	labrador::JsonWriter w(true);
	w.begin_object();
	w.key("sprite_frames");
	w.begin_array();
	for (const auto& [name, x, y, fw, fh] : frames)
	{
		w.begin_object();
		w.key("name");
		w.string(name);
		w.key("position");
		w.begin_object();
		w.key("x");
		w.integer(x);
		w.key("y");
		w.integer(y);
		w.end_object();
		w.key("size");
		w.begin_object();
		w.key("w");
		w.integer(fw);
		w.key("h");
		w.integer(fh);
		w.end_object();
		w.end_object();
	}
	w.end_array();
	w.key("animation_strips");
	w.begin_array();
	w.end_array();
	w.end_object();
	write_text_file(path, w.finish() + "\n");
}

int init_starter_pack(const CliOptions& opts)
{
	const std::filesystem::path out_dir =
		normalize_for_symlink_check(labrador::path_from_utf8(opts.init_dir));
	if (out_dir.empty())
	{
		throw std::runtime_error("--init target directory must not be empty.");
	}

	const std::string folder_name = labrador::path_to_utf8(out_dir.filename());
	if (folder_name.empty())
	{
		throw std::runtime_error("--init target path must end with a pack directory name.");
	}
	if (is_windows_reserved_name(folder_name))
	{
		throw std::runtime_error("Target directory name '" + folder_name +
								 "' is a Windows reserved device name.");
	}

	const std::string pack_id = opts.init_id.empty() ? folder_name : opts.init_id;
	if (!manaclub::world::is_valid_slug(pack_id))
	{
		throw std::runtime_error("Pack id '" + pack_id +
								 "' must be a valid lowercase ASCII slug ([a-z0-9_-]+, 1..64 "
								 "chars).");
	}
	if (is_windows_reserved_name(pack_id))
	{
		throw std::runtime_error("Pack id '" + pack_id + "' is a Windows reserved device name.");
	}
	if (pack_id != folder_name)
	{
		throw std::runtime_error("Pack id '" + pack_id + "' must match target directory name '" +
								 folder_name + "'.");
	}

	const EntryStatus status = inspect_entry_nofollow(out_dir);
	if (status.kind == EntryKind::link_or_reparse)
	{
		throw std::runtime_error("Refusing to initialize symlinked directory '" + opts.init_dir +
								 "'.");
	}
	if (status.kind == EntryKind::error)
	{
		throw std::runtime_error("Unable to inspect target directory '" + opts.init_dir +
								 "': " + status.error_message);
	}
	if (status.kind == EntryKind::regular || status.kind == EntryKind::other)
	{
		throw std::runtime_error("Target path '" + opts.init_dir +
								 "' already exists and is not a directory.");
	}
	if (status.kind == EntryKind::directory)
	{
		const EntryStatus manifest_status = inspect_entry_nofollow(out_dir / "pack.json");
		if (manifest_status.kind != EntryKind::not_found)
		{
			throw std::runtime_error("Refusing to overwrite existing pack.json in '" +
									 opts.init_dir + "'.");
		}
		std::error_code dir_ec;
		const std::filesystem::directory_iterator it(out_dir, dir_ec);
		if (dir_ec)
		{
			throw std::runtime_error("Failed to read target directory '" + opts.init_dir +
									 "': " + dir_ec.message());
		}
		if (it != std::filesystem::directory_iterator{})
		{
			throw std::runtime_error("Refusing to initialize non-empty directory '" +
									 opts.init_dir + "'.");
		}
	}
	else
	{
		std::error_code mkdir_ec;
		std::filesystem::create_directories(out_dir, mkdir_ec);
		if (mkdir_ec)
		{
			throw std::runtime_error("Failed to create target directory '" + opts.init_dir +
									 "': " + mkdir_ec.message());
		}
	}

	const std::filesystem::path art_dir = out_dir / "art";
	std::error_code art_ec;
	std::filesystem::create_directories(art_dir, art_ec);
	if (art_ec)
	{
		throw std::runtime_error("Failed to create art directory: " + art_ec.message());
	}

	const std::string display_name =
		opts.init_name.empty() ? title_case_slug(pack_id) : opts.init_name;

	// 1. pack.json
	{
		labrador::JsonWriter w(true);
		w.begin_object();
		w.key("schema_version");
		w.integer(1);
		w.key("id");
		w.string(pack_id);
		w.key("display_name");
		w.string(display_name);
		w.key("author");
		w.string("Pack Author");
		w.key("version");
		w.string("0.1.0");
		w.key("description");
		w.string("Original minimal starter pack generated by ManaClubPackValidator --init.");
		w.key("icon");
		w.string("badge_hearth");
		w.key("currency_name");
		w.string("Coins");
		w.key("min_deck_size");
		w.integer(40);
		w.key("max_copies_per_card");
		w.integer(4);
		w.key("max_creature_slots");
		w.integer(4);
		w.key("max_support_slots");
		w.integer(4);
		w.key("starter_decks");
		w.begin_array();
		w.string("starter_deck");
		w.end_array();
		w.key("art_sheets");
		w.begin_object();
		w.key("card_art");
		w.string("card_art");
		w.key("portraits");
		w.string("portraits");
		w.key("badges");
		w.string("badges");
		w.key("overworld");
		w.string("overworld");
		w.end_object();
		w.end_object();
		write_text_file(out_dir / "pack.json", w.finish() + "\n");
	}

	// 2. palette.json
	{
		labrador::JsonWriter w(true);
		w.begin_object();
		w.key("name");
		w.string("Starter Dusk 256");
		w.key("max_colors");
		w.integer(256);
		w.key("bg_hex");
		w.string("141824");
		w.key("panel_hex");
		w.string("22293b");
		w.key("border_hex");
		w.string("687a9c");
		w.key("accent_hex");
		w.string("f2c14e");
		w.key("text_hex");
		w.string("f4f1ea");
		w.end_object();
		write_text_file(out_dir / "palette.json", w.finish() + "\n");
	}

	// 3. cards.json (2 basic lands + 6 vanilla creatures)
	struct StarterCard
	{
		const char* id;
		const char* name;
		const char* cost;
		const char* type;
		const char* rarity;
		std::array<const char*, 2> subtypes;
		const char* produces;
		int power;
		int toughness;
		const char* rules_text;
		const char* flavor_text;
		unsigned char color_idx;
	};
	constexpr StarterCard k_cards[] = {
		{"starter_plains",
		 "Sunfield",
		 "",
		 "land",
		 "common",
		 {"Basic", "Plains"},
		 "W",
		 0,
		 0,
		 "Tap: Add W.",
		 "Quiet golden grass beneath a bright sky.",
		 2},
		{"starter_mountain",
		 "Cinderpeak",
		 "",
		 "land",
		 "common",
		 {"Basic", "Mountain"},
		 "R",
		 0,
		 0,
		 "Tap: Add R.",
		 "Warm embers curl above the red ridge.",
		 3},
		{"starter_lantern_scout",
		 "Lantern Scout",
		 "1W",
		 "creature",
		 "common",
		 {"Soldier", nullptr},
		 "",
		 2,
		 1,
		 "",
		 "First at the doorway when dusk settles.",
		 2},
		{"starter_hearth_guard",
		 "Hearth Guard",
		 "1W",
		 "creature",
		 "common",
		 {"Guard", nullptr},
		 "",
		 1,
		 3,
		 "",
		 "Steady shield beside the club table.",
		 2},
		{"starter_cinder_runner",
		 "Cinder Runner",
		 "R",
		 "creature",
		 "common",
		 {"Scout", nullptr},
		 "",
		 1,
		 1,
		 "",
		 "Quick footsteps across warm stone.",
		 3},
		{"starter_banner_bearer",
		 "Banner Bearer",
		 "2W",
		 "creature",
		 "uncommon",
		 {"Knight", nullptr},
		 "",
		 2,
		 3,
		 "",
		 "Raises the crest before the first draw.",
		 4},
		{"starter_forge_adept",
		 "Forge Adept",
		 "1R",
		 "creature",
		 "uncommon",
		 {"Smith", nullptr},
		 "",
		 2,
		 2,
		 "",
		 "Tempers simple steel into lasting craft.",
		 3},
		{"starter_dawn_captain",
		 "Dawn Captain",
		 "2WR",
		 "creature",
		 "rare",
		 {"Captain", nullptr},
		 "",
		 4,
		 4,
		 "",
		 "Leads every table match with calm resolve.",
		 5},
	};
	{
		labrador::JsonWriter w(true);
		w.begin_object();
		w.key("cards");
		w.begin_array();
		for (const StarterCard& c : k_cards)
		{
			w.begin_object();
			w.key("id");
			w.string(c.id);
			w.key("name");
			w.string(c.name);
			w.key("cost");
			w.string(c.cost);
			w.key("type");
			w.string(c.type);
			w.key("rarity");
			w.string(c.rarity);
			w.key("subtypes");
			w.begin_array();
			for (const char* st : c.subtypes)
			{
				if (st != nullptr)
				{
					w.string(st);
				}
			}
			w.end_array();
			if (c.produces[0] != '\0')
			{
				w.key("produces");
				w.string(c.produces);
			}
			else
			{
				w.key("power");
				w.integer(c.power);
				w.key("toughness");
				w.integer(c.toughness);
			}
			if (c.rules_text[0] != '\0')
			{
				w.key("rules_text");
				w.string(c.rules_text);
			}
			w.key("flavor_text");
			w.string(c.flavor_text);
			w.key("art");
			w.string(c.id);
			w.end_object();
		}
		w.end_array();
		w.end_object();
		write_text_file(out_dir / "cards.json", w.finish() + "\n");
	}

	// 4. decks.json (40-card starter deck)
	{
		constexpr std::pair<const char*, int> k_deck_entries[] = {
			{"starter_plains", 8},		 {"starter_mountain", 8},	   {"starter_lantern_scout", 4},
			{"starter_hearth_guard", 4}, {"starter_cinder_runner", 4}, {"starter_banner_bearer", 4},
			{"starter_forge_adept", 4},	 {"starter_dawn_captain", 4},
		};
		labrador::JsonWriter w(true);
		w.begin_object();
		w.key("decks");
		w.begin_array();
		w.begin_object();
		w.key("id");
		w.string("starter_deck");
		w.key("name");
		w.string("Starter Vanguard");
		w.key("archetype_tag");
		w.string("WR Starter");
		w.key("difficulty_tag");
		w.string("Beginner");
		w.key("summary");
		w.string("Balanced starter deck of steady defenders and brisk attackers.");
		w.key("cards");
		w.begin_array();
		for (const auto& [cid, count] : k_deck_entries)
		{
			w.begin_object();
			w.key("card_id");
			w.string(cid);
			w.key("count");
			w.integer(count);
			w.end_object();
		}
		w.end_array();
		w.end_object();
		w.end_array();
		w.end_object();
		write_text_file(out_dir / "decks.json", w.finish() + "\n");
	}

	// 5. boosters.json
	{
		labrador::JsonWriter w(true);
		w.begin_object();
		w.key("boosters");
		w.begin_array();
		w.begin_object();
		w.key("id");
		w.string("core_booster");
		w.key("name");
		w.string("Core Starter Pack");
		w.key("price");
		w.integer(100);
		w.key("required_badges");
		w.integer(0);
		w.key("slots");
		w.begin_array();
		const std::pair<const char*, int> k_slots[] = {{"common", 3}, {"uncommon", 1}, {"rare", 1}};
		for (const auto& [rarity, count] : k_slots)
		{
			w.begin_object();
			w.key("rarity");
			w.string(rarity);
			w.key("count");
			w.integer(count);
			w.key("colors");
			w.begin_array();
			w.string("W");
			w.string("R");
			w.end_array();
			w.key("allow_colorless");
			w.boolean(false);
			w.key("allow_dual_lands");
			w.boolean(false);
			w.end_object();
		}
		w.end_array();
		w.end_object();
		w.end_array();
		w.end_object();
		write_text_file(out_dir / "boosters.json", w.finish() + "\n");
	}

	// 6. clubs.json
	{
		labrador::JsonWriter w(true);
		w.begin_object();
		w.key("clubs");
		w.begin_array();
		w.begin_object();
		w.key("id");
		w.string("hearth_hall");
		w.key("name");
		w.string("Hearth Hall");
		w.key("badge_name");
		w.string("Hearth Crest");
		w.key("required_badges");
		w.integer(0);
		w.key("is_champion");
		w.boolean(false);
		w.key("badge_art");
		w.string("badge_hearth");
		w.key("npcs");
		w.begin_array();
		w.begin_object();
		w.key("id");
		w.string("host_arin");
		w.key("name");
		w.string("Arin");
		w.key("title");
		w.string("Hall Lead");
		w.key("role");
		w.string("leader");
		w.key("ai_tier");
		w.string("rookie");
		w.key("portrait");
		w.string("npc_arin");
		w.key("deck_id");
		w.string("starter_deck");
		w.key("greeting");
		w.string("Welcome! Take a seat for a friendly opening duel.");
		w.key("victory_line");
		w.string("Well played! Take the Hearth Crest.");
		w.key("defeat_line");
		w.string("Good match. Come back anytime for another round.");
		w.key("reward_currency");
		w.integer(50);
		w.key("reward_booster_id");
		w.string("core_booster");
		w.end_object();
		w.end_array();
		w.end_object();
		w.end_array();
		w.end_object();
		write_text_file(out_dir / "clubs.json", w.finish() + "\n");
	}

	// 7. Paletted PNG atlases & matching art/*.json sprite sheets (<= 8 colors each)
	const std::vector<std::array<unsigned char, 4>> palette = {
		{0u, 0u, 0u, 0u},		  // 0: transparent
		{20u, 24u, 36u, 255u},	  // 1: dark border/bg
		{186u, 154u, 96u, 255u},  // 2: warm sandstone
		{178u, 72u, 52u, 255u},	  // 3: ember terracotta
		{58u, 114u, 168u, 255u},  // 4: slate cerulean
		{242u, 193u, 78u, 255u},  // 5: brass accent
		{72u, 128u, 82u, 255u},	  // 6: moss green
		{244u, 241u, 234u, 255u}, // 7: cream highlight
	};

	// card_art (4x2 grid of 48x32 tiles)
	{
		constexpr unsigned tw = 48u;
		constexpr unsigned th = 32u;
		constexpr unsigned cols = 4u;
		constexpr unsigned rows = 2u;
		constexpr unsigned aw = tw * cols;
		constexpr unsigned ah = th * rows;
		std::vector<unsigned char> pixels(static_cast<std::size_t>(aw) * ah, 1u);
		std::vector<std::tuple<std::string_view, int, int, int, int>> frames;
		for (std::size_t i = 0; i < 8u; ++i)
		{
			const unsigned tx = static_cast<unsigned>(i % cols) * tw;
			const unsigned ty = static_cast<unsigned>(i / cols) * th;
			fill_atlas_tile(pixels, aw, tx, ty, tw, th, k_cards[i].color_idx, 1u, 5u);
			frames.emplace_back(k_cards[i].id, static_cast<int>(tx), static_cast<int>(ty),
								static_cast<int>(tw), static_cast<int>(th));
		}
		write_paletted_png(art_dir / "card_art.png", aw, ah, palette, pixels);
		write_sprite_sheet_json(art_dir / "card_art.json", frames);
	}

	// portraits (1 tile of 32x32)
	{
		constexpr unsigned w = 32u;
		constexpr unsigned h = 32u;
		std::vector<unsigned char> pixels(static_cast<std::size_t>(w) * h, 1u);
		fill_atlas_tile(pixels, w, 0u, 0u, w, h, 4u, 1u, 7u);
		write_paletted_png(art_dir / "portraits.png", w, h, palette, pixels);
		write_sprite_sheet_json(art_dir / "portraits.json", {{"npc_arin", 0, 0, 32, 32}});
	}

	// badges (1 tile of 24x24)
	{
		constexpr unsigned w = 24u;
		constexpr unsigned h = 24u;
		std::vector<unsigned char> pixels(static_cast<std::size_t>(w) * h, 0u);
		fill_atlas_tile(pixels, w, 0u, 0u, w, h, 5u, 1u, 7u);
		write_paletted_png(art_dir / "badges.png", w, h, palette, pixels);
		write_sprite_sheet_json(art_dir / "badges.json", {{"badge_hearth", 0, 0, 24, 24}});
	}

	// overworld (8x6 grid of 16x16 tiles covering all 42 required frames)
	{
		constexpr unsigned tw = 16u;
		constexpr unsigned th = 16u;
		constexpr unsigned cols = 8u;
		constexpr unsigned rows = 6u;
		constexpr unsigned aw = tw * cols;
		constexpr unsigned ah = th * rows;
		std::vector<unsigned char> pixels(static_cast<std::size_t>(aw) * ah, 0u);
		std::vector<std::string> frame_names;
		frame_names.reserve(42u);
		constexpr const char* archetypes[] = {"player", "npc_member", "npc_leader", "npc_champion"};
		constexpr const char* dirs[] = {"down", "up", "left", "right"};
		for (const char* arch : archetypes)
		{
			for (const char* dir : dirs)
			{
				for (int step = 0; step < 2; ++step)
				{
					frame_names.push_back(std::string(arch) + "_" + dir + "_" +
										  std::to_string(step));
				}
			}
		}
		constexpr const char* stations[] = {
			"station_shop",	   "station_deck",		"station_tournament",
			"station_trophy",  "station_directory", "station_limited",
			"station_puzzles", "station_bounties",	"station_skirmish",
			"station_spire"};
		for (const char* st : stations)
		{
			frame_names.emplace_back(st);
		}
		std::vector<std::tuple<std::string_view, int, int, int, int>> frames;
		frames.reserve(frame_names.size());
		for (std::size_t i = 0; i < frame_names.size(); ++i)
		{
			const unsigned tx = static_cast<unsigned>(i % cols) * tw;
			const unsigned ty = static_cast<unsigned>(i / cols) * th;
			const unsigned char bg = static_cast<unsigned char>(2u + (i % 5u));
			fill_atlas_tile(pixels, aw, tx, ty, tw, th, bg, 1u, 7u);
			frames.emplace_back(frame_names[i], static_cast<int>(tx), static_cast<int>(ty),
								static_cast<int>(tw), static_cast<int>(th));
		}
		write_paletted_png(art_dir / "overworld.png", aw, ah, palette, pixels);
		write_sprite_sheet_json(art_dir / "overworld.json", frames);
	}

	// Self-verify generated starter pack strictly (must pass with 0 errors and 0 warnings).
	PackValidationResult check = validate_single_pack(out_dir, /*strict=*/true);
	const bool ok = (check.error_count == 0) && (check.warning_count == 0);
	std::vector<PackValidationResult> results;
	results.push_back(std::move(check));
	const int errs = results[0].error_count;
	const int warns = results[0].warning_count;
	if (opts.json_output)
	{
		write_json_report(results, /*strict=*/true, errs, warns, ok, /*pretty=*/true);
	}
	else
	{
		write_text_report(results, /*strict=*/true, errs, warns, ok);
	}
	return ok ? 0 : 1;
}

// -------------------------------------------------------------------------
// --watch deterministic nofollow fingerprint scanner
// -------------------------------------------------------------------------

struct WatchFileStamp
{
	std::string rel_path;
	std::uintmax_t size = 0;
	std::int64_t mtime_ticks = 0;

	bool operator==(const WatchFileStamp& other) const noexcept = default;
};

void append_watch_stamp(std::vector<WatchFileStamp>& stamps, const std::filesystem::path& path,
						const std::string& rel_path)
{
	std::error_code ec;
	const std::uintmax_t sz = std::filesystem::file_size(path, ec);
	const std::uintmax_t size = ec ? 0u : sz;
	ec.clear();
	const auto mtime = std::filesystem::last_write_time(path, ec);
	const std::int64_t ticks = ec ? 0 : static_cast<std::int64_t>(mtime.time_since_epoch().count());
	stamps.push_back(WatchFileStamp{rel_path, size, ticks});
}

std::vector<WatchFileStamp>
compute_watch_fingerprint(const std::vector<std::filesystem::path>& dirs)
{
	std::vector<WatchFileStamp> stamps;
	for (const std::filesystem::path& raw_dir : dirs)
	{
		const std::filesystem::path pack_dir = normalize_for_symlink_check(raw_dir);
		const std::string prefix = labrador::path_to_utf8(pack_dir) + "/";
		const EntryStatus dir_status = inspect_entry_nofollow(pack_dir);
		if (dir_status.kind != EntryKind::directory)
		{
			stamps.push_back(WatchFileStamp{prefix + "<dir-missing>", 0u,
											static_cast<std::int64_t>(dir_status.kind)});
			continue;
		}

		// Top-level *.json
		std::error_code ec;
		std::filesystem::directory_iterator it(pack_dir, ec);
		const std::filesystem::directory_iterator end;
		for (; !ec && it != end; it.increment(ec))
		{
			const std::filesystem::path p = normalize_for_symlink_check(it->path());
			const std::string ext_lower = to_lower_ascii(labrador::path_to_utf8(p.extension()));
			if (ext_lower != ".json")
			{
				continue;
			}
			const EntryStatus st = inspect_entry_nofollow(p);
			if (st.kind == EntryKind::regular)
			{
				append_watch_stamp(stamps, p, prefix + labrador::path_to_utf8(p.filename()));
			}
		}

		// art/*, audio/*, and locales/*
		for (const char* sub_name : {"art", "audio", "locales"})
		{
			const std::filesystem::path sub_dir = pack_dir / sub_name;
			const EntryStatus sub_status = inspect_entry_nofollow(sub_dir);
			if (sub_status.kind != EntryKind::directory)
			{
				continue;
			}
			std::error_code sub_ec;
			std::filesystem::directory_iterator sub_it(sub_dir, sub_ec);
			for (; !sub_ec && sub_it != end; sub_it.increment(sub_ec))
			{
				const std::filesystem::path p = normalize_for_symlink_check(sub_it->path());
				const EntryStatus st = inspect_entry_nofollow(p);
				if (st.kind == EntryKind::regular)
				{
					append_watch_stamp(
						stamps, p, prefix + sub_name + "/" + labrador::path_to_utf8(p.filename()));
				}
			}
		}
	}
	std::sort(stamps.begin(), stamps.end(), [](const WatchFileStamp& a, const WatchFileStamp& b)
			  { return a.rel_path < b.rel_path; });
	return stamps;
}

bool run_validation_pass(const std::vector<std::filesystem::path>& dirs, const CliOptions& opts,
						 bool json_pretty)
{
	std::vector<PackValidationResult> results;
	results.reserve(dirs.size());
	std::map<std::string, std::string> seen_pack_ids;
	int total_errors = 0;
	int total_warnings = 0;
	for (const std::filesystem::path& dir : dirs)
	{
		PackValidationResult r = validate_single_pack(dir, opts.strict);
		if (r.has_parsed_id && !r.id.empty())
		{
			const auto [seen_it, inserted] = seen_pack_ids.emplace(r.id, r.dir);
			if (!inserted)
			{
				add_diag(r.diagnostics, manaclub::world::PackDiagnosticSeverity::error, "pack.json",
						 r.id, "id",
						 "Duplicate pack id '" + r.id + "' (already seen at '" + seen_it->second +
							 "').");
				++r.error_count;
				r.valid = false;
			}
		}
		total_errors += r.error_count;
		total_warnings += r.warning_count;
		results.push_back(std::move(r));
	}

	const bool ok = (total_errors == 0) && (!opts.strict || total_warnings == 0);
	if (opts.json_output)
	{
		write_json_report(results, opts.strict, total_errors, total_warnings, ok, json_pretty);
	}
	else
	{
		write_text_report(results, opts.strict, total_errors, total_warnings, ok);
	}
	return ok;
}

void sleep_interruptible_ms(int interval_ms)
{
	int remaining = interval_ms;
	while (remaining > 0 && g_stop_watch == 0)
	{
		const int step = std::min(remaining, 50);
		std::this_thread::sleep_for(std::chrono::milliseconds(step));
		remaining -= step;
	}
}

int run_watch_mode(const CliOptions& opts, const std::vector<std::filesystem::path>& dirs)
{
	g_stop_watch = 0;
	std::signal(SIGINT, handle_watch_signal);
	std::signal(SIGTERM, handle_watch_signal);

	std::size_t iteration = 1u;
	if (!opts.json_output)
	{
		std::cout << "--- [watch #" << iteration << "] initial validation (interval "
				  << opts.interval_ms << "ms) ---\n"
				  << std::flush;
	}
	std::vector<WatchFileStamp> last_fp = compute_watch_fingerprint(dirs);
	(void)run_validation_pass(dirs, opts, /*json_pretty=*/false);

	bool has_pending = false;
	std::vector<WatchFileStamp> pending_fp;
	while (g_stop_watch == 0)
	{
		sleep_interruptible_ms(opts.interval_ms);
		if (g_stop_watch != 0)
		{
			break;
		}
		std::vector<WatchFileStamp> current_fp = compute_watch_fingerprint(dirs);
		if (current_fp == last_fp)
		{
			has_pending = false;
			pending_fp.clear();
			continue;
		}
		if (!has_pending || current_fp != pending_fp)
		{
			has_pending = true;
			pending_fp = std::move(current_fp);
			continue;
		}
		// Debounced for 1 tick: changes have settled.
		last_fp = std::move(current_fp);
		has_pending = false;
		pending_fp.clear();
		++iteration;
		if (!opts.json_output)
		{
			std::cout << "\n--- [watch #" << iteration << "] change detected ---\n" << std::flush;
		}
		(void)run_validation_pass(dirs, opts, /*json_pretty=*/false);
	}

	if (!opts.json_output)
	{
		std::cout << "--- [watch] stopped ---\n" << std::flush;
	}
	return 0;
}
} // namespace

int main(int argc, char** argv)
{
	try
	{
		const CliOptions opts = parse_args(argc, argv);
		if (!opts.init_dir.empty())
		{
			return init_starter_pack(opts);
		}
		const std::vector<std::filesystem::path> dirs = collect_target_dirs(opts);
		if (opts.watch)
		{
			return run_watch_mode(opts, dirs);
		}
		const bool ok = run_validation_pass(dirs, opts, /*json_pretty=*/true);
		return ok ? 0 : 1;
	}
	catch (const std::exception& err)
	{
		std::cerr << "ManaClubPackValidator error: " << err.what() << "\n";
		return 1;
	}
}
