#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/pack_loader.h"
#include "world/pack.h"

#include <lodepng.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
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
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
	constexpr std::size_t k_read_chunk_size = 64u * 1024u;
	constexpr std::size_t k_max_png_file_bytes = 64u * 1024u * 1024u;
	constexpr std::size_t k_max_png_icc_bytes = 262144u;
	constexpr std::size_t k_max_ogg_header_read_bytes = 4096u;
	constexpr unsigned k_max_png_dimension = 16384u;

	struct PngInspectionResult
	{
		manaclub::world::PackPngInfo info;
		unsigned width = 0;
		unsigned height = 0;
	};

	bool is_symlink_path(const std::filesystem::path& path) noexcept
	{
		std::error_code ec;
		const std::filesystem::file_status st = std::filesystem::symlink_status(path, ec);
		return !ec && st.type() == std::filesystem::file_type::symlink;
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

	bool is_path_contained(
		const std::filesystem::path& root,
		const std::filesystem::path& candidate)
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

	void check_json_depth_and_size(
		std::string_view text,
		std::string_view source_name,
		std::size_t max_bytes,
		std::size_t max_depth)
	{
		if (text.size() > max_bytes)
		{
			throw std::runtime_error(
				"'" + std::string(source_name) + "': JSON size " +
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
					throw std::runtime_error(
						"'" + std::string(source_name) +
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
		const std::vector<unsigned char> bytes =
			[&]()
			{
				std::ifstream file(ogg_path, std::ios::binary);
				if (!file)
				{
					throw std::runtime_error(
						"cannot open '" + labrador::path_to_utf8(ogg_path) + "'");
				}
				std::vector<unsigned char> buf;
				buf.resize(k_max_ogg_header_read_bytes);
				file.read(reinterpret_cast<char*>(buf.data()),
					static_cast<std::streamsize>(buf.size()));
				const std::streamsize got = file.gcount();
				if (file.bad())
				{
					throw std::runtime_error(
						"read error in '" + labrador::path_to_utf8(ogg_path) + "'");
				}
				buf.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, got)));
				return buf;
			}();

		if (bytes.empty())
		{
			throw std::runtime_error("Ogg Vorbis audio file is empty.");
		}
		if (bytes.size() < 35u ||
			bytes[0] != 'O' || bytes[1] != 'g' || bytes[2] != 'g' || bytes[3] != 'S')
		{
			throw std::runtime_error("Audio file is missing OggS container header.");
		}
		if (bytes[4] != 0u)
		{
			throw std::runtime_error(
				"Unsupported Ogg stream version " + std::to_string(bytes[4]) + ".");
		}
		const std::size_t seg_count = bytes[26];
		const std::size_t payload_offset = 27u + seg_count;
		if (bytes.size() < payload_offset + 7u)
		{
			throw std::runtime_error("Ogg page header is truncated.");
		}
		if (bytes[payload_offset] != 0x01u ||
			bytes[payload_offset + 1u] != 'v' ||
			bytes[payload_offset + 2u] != 'o' ||
			bytes[payload_offset + 3u] != 'r' ||
			bytes[payload_offset + 4u] != 'b' ||
			bytes[payload_offset + 5u] != 'i' ||
			bytes[payload_offset + 6u] != 's')
		{
			throw std::runtime_error("Ogg file does not start with a Vorbis identification header.");
		}
	}

	struct CliOptions
	{
		std::string pack_dir;
		std::string all_in_dir;
		bool strict = false;
		bool json_output = false;
	};

	struct PackValidationResult
	{
		std::string dir;
		std::string id;
		std::vector<manaclub::world::PackDiagnostic> diagnostics;
		int error_count = 0;
		int warning_count = 0;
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
		std::cerr
			<< "Usage: " << argv0
			<< " (--pack <dir> | --all-in <dir>) [--strict] [--json]\n";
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
			else if (arg == "--strict")
			{
				opts.strict = true;
			}
			else if (arg == "--json")
			{
				opts.json_output = true;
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

		if (opts.pack_dir.empty() && opts.all_in_dir.empty())
		{
			throw std::runtime_error(
				"Required option --pack <dir> or --all-in <dir> was not provided.");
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

	void add_diag(
		std::vector<manaclub::world::PackDiagnostic>& out,
		manaclub::world::PackDiagnosticSeverity severity,
		std::string file,
		std::string entity_id,
		std::string field,
		std::string message)
	{
		out.push_back(manaclub::world::PackDiagnostic{
			severity,
			std::move(file),
			std::move(entity_id),
			std::move(field),
			std::move(message),
		});
	}

	std::vector<unsigned char> read_file_bytes_bounded(
		const std::filesystem::path& path,
		std::size_t max_bytes)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file)
		{
			throw std::runtime_error("cannot open '" + labrador::path_to_utf8(path) + "'");
		}
		std::vector<unsigned char> bytes;
		std::array<char, k_read_chunk_size> chunk{};
		while (file.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) ||
			file.gcount() > 0)
		{
			const std::size_t got = static_cast<std::size_t>(file.gcount());
			if (got > max_bytes || bytes.size() > max_bytes - got)
			{
				throw std::runtime_error(
					"'" + labrador::path_to_utf8(path) + "' exceeds size limit of " +
					std::to_string(max_bytes) + " bytes.");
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

	std::size_t max_png_inflated_size(
		unsigned width,
		unsigned height,
		const LodePNGColorMode& color,
		unsigned interlace_method)
	{
		const unsigned bpp = lodepng_get_bpp(&color);
		const std::uint64_t bits_per_pixel = bpp > 0u ? static_cast<std::uint64_t>(bpp) : 64u;
		std::uint64_t total = 0;

		if (interlace_method == 1u)
		{
			constexpr unsigned start_x[7] = { 0, 4, 0, 2, 0, 1, 0 };
			constexpr unsigned start_y[7] = { 0, 0, 4, 0, 2, 0, 1 };
			constexpr unsigned step_x[7] = { 8, 8, 4, 4, 2, 2, 1 };
			constexpr unsigned step_y[7] = { 8, 8, 8, 4, 4, 2, 2 };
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

	PngInspectionResult inspect_png_colors(
		const std::filesystem::path& png_path,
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

		const unsigned inspect_err = lodepng_inspect(
			&width, &height, &inspect_state, bytes.data(), bytes.size());
		if (inspect_err != 0)
		{
			throw std::runtime_error(
				"Invalid PNG: " + std::string(lodepng_error_text(inspect_err)));
		}
		if (width == 0 || height == 0 ||
			width > k_max_png_dimension || height > k_max_png_dimension)
		{
			throw std::runtime_error(
				"PNG dimensions " + std::to_string(width) + "x" +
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
			width, height, inspect_state.info_png.color,
			inspect_state.info_png.interlace_method);

		unsigned char* raw_pixels = nullptr;
		unsigned decoded_w = 0;
		unsigned decoded_h = 0;
		const unsigned decode_err = lodepng_decode(
			&raw_pixels, &decoded_w, &decoded_h, &decode_state, bytes.data(), bytes.size());
		const std::unique_ptr<unsigned char, LodePngBufferDeleter> owned_pixels(raw_pixels);
		if (decode_err != 0)
		{
			throw std::runtime_error(
				"Failed to decode PNG: " + std::string(lodepng_error_text(decode_err)));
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
			const std::uint32_t rgba =
				(static_cast<std::uint32_t>(raw_pixels[offset]) << 24u) |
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

	std::set<std::string> read_sprite_sheet_frames(
		const std::filesystem::path& json_path,
		bool has_png_dims,
		unsigned png_width,
		unsigned png_height,
		const std::string& rel_file,
		const std::string& stem,
		std::vector<manaclub::world::PackDiagnostic>& diags)
	{
		const std::string path_str = labrador::path_to_utf8(json_path);
		const std::vector<unsigned char> bytes =
			read_file_bytes_bounded(json_path, manaclub::game::max_pack_json_bytes);
		const std::string_view text(
			reinterpret_cast<const char*>(bytes.data()), bytes.size());
		check_json_depth_and_size(
			text, path_str, manaclub::game::max_pack_json_bytes,
			manaclub::game::max_json_nesting_depth);
		const labrador::JsonDocument doc = labrador::parse_json(text, path_str);
		const labrador::JsonValue root = doc.root();
		constexpr std::array<std::string_view, 2> root_allowed = {
			"sprite_frames",
			"animation_strips",
		};
		root.reject_unknown_keys(root_allowed);

		constexpr std::array<std::string_view, 5> frame_allowed = {
			"name", "position", "size", "origin", "rotated"
		};
		constexpr std::array<std::string_view, 2> xy_allowed = { "x", "y" };
		constexpr std::array<std::string_view, 2> wh_allowed = { "w", "h" };
		constexpr std::array<std::string_view, 5> strip_allowed = {
			"name", "first_frame", "frame_count", "frame_time", "looping"
		};
		constexpr std::array<std::string_view, 4> rect_allowed = { "x", "y", "w", "h" };

		auto check_rect_in_bounds = [&](std::int64_t x, std::int64_t y, std::int64_t w, std::int64_t h,
			const std::string& entity, const char* field)
		{
			if (w <= 0 || h <= 0)
			{
				add_diag(
					diags,
					manaclub::world::PackDiagnosticSeverity::error,
					rel_file,
					entity,
					field,
					"Sprite rectangle '" + entity + "' has non-positive size (" +
						std::to_string(w) + "x" + std::to_string(h) + ").");
				return;
			}
			if (x < 0 || y < 0 ||
				(has_png_dims && (x + w > static_cast<std::int64_t>(png_width) ||
					y + h > static_cast<std::int64_t>(png_height))))
			{
				add_diag(
					diags,
					manaclub::world::PackDiagnosticSeverity::error,
					rel_file,
					entity,
					field,
					"Sprite rectangle '" + entity + "' (" + std::to_string(x) + "," +
						std::to_string(y) + "," + std::to_string(w) + "x" +
						std::to_string(h) + ") exceeds atlas bounds (" +
						std::to_string(png_width) + "x" + std::to_string(png_height) + ").");
			}
		};

		std::set<std::string> frames;
		if (root.has("sprite_frames"))
		{
			const labrador::JsonValue frames_arr = root.array("sprite_frames");
			for (std::size_t i = 0; i < frames_arr.size(); ++i)
			{
				const labrador::JsonValue frame = frames_arr.at(i);
				frame.reject_unknown_keys(frame_allowed);
				const std::string name = frame.identifier("name");
				if (name.empty())
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						stem,
						"sprite_frames",
						"Sprite frame at index " + std::to_string(i) + " has empty name.");
					continue;
				}
				if (!frames.insert(name).second)
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						name,
						"sprite_frames",
						"Duplicate sprite frame '" + name + "' in '" + rel_file + "'.");
				}
				const labrador::JsonValue pos = frame.object("position");
				pos.reject_unknown_keys(xy_allowed);
				const labrador::JsonValue sz = frame.object("size");
				sz.reject_unknown_keys(wh_allowed);
				if (frame.has("origin"))
				{
					const labrador::JsonValue orig = frame.object("origin");
					orig.reject_unknown_keys(xy_allowed);
					(void)orig.number("x");
					(void)orig.number("y");
				}
				if (frame.has("rotated") && frame.boolean("rotated"))
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						name,
						"rotated",
						"Sprite frame '" + name + "' sets 'rotated: true', which is unsupported.");
				}
				check_rect_in_bounds(
					pos.integer("x"), pos.integer("y"),
					sz.integer("w"), sz.integer("h"),
					name, "sprite_frames");
			}
		}

		if (root.has("animation_strips"))
		{
			std::set<std::string> strip_names;
			const labrador::JsonValue strips_arr = root.array("animation_strips");
			for (std::size_t i = 0; i < strips_arr.size(); ++i)
			{
				const labrador::JsonValue strip = strips_arr.at(i);
				strip.reject_unknown_keys(strip_allowed);
				const std::string name = strip.identifier("name");
				if (name.empty())
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						stem,
						"animation_strips",
						"Animation strip at index " + std::to_string(i) + " has empty name.");
					continue;
				}
				if (!strip_names.insert(name).second)
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						name,
						"animation_strips",
						"Duplicate animation strip '" + name + "' in '" + rel_file + "'.");
				}
				const labrador::JsonValue first = strip.object("first_frame");
				first.reject_unknown_keys(rect_allowed);
				const std::int64_t x = first.integer("x");
				const std::int64_t y = first.integer("y");
				const std::int64_t w = first.integer("w");
				const std::int64_t h = first.integer("h");
				const int frame_count = strip.integer("frame_count");
				const float frame_time = strip.number("frame_time");
				(void)strip.boolean("looping");
				if (frame_count < 0 || frame_count > static_cast<int>(k_max_png_dimension))
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						name,
						"frame_count",
						"Animation strip '" + name + "' frame_count " +
							std::to_string(frame_count) + " is out of valid range.");
				}
				else if (frame_count > 0)
				{
					check_rect_in_bounds(x, y, w, h, name, "animation_strips");
					const std::int64_t last_x =
						x + static_cast<std::int64_t>(frame_count - 1) * w;
					check_rect_in_bounds(last_x, y, w, h, name, "animation_strips");
				}
				if (!(frame_time > 0.0f))
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						name,
						"frame_time",
						"Animation strip '" + name + "' has non-positive frame_time.");
				}
			}
		}
		return frames;
	}

	manaclub::world::PackAssetInventory scan_pack_assets(
		const std::filesystem::path& pack_dir,
		std::vector<manaclub::world::PackDiagnostic>& diags)
	{
		manaclub::world::PackAssetInventory inventory;
		inventory.populated = true;

		const std::filesystem::path art_dir = pack_dir / "art";
		std::error_code ec;
		if (std::filesystem::exists(art_dir, ec) && !ec &&
			!is_symlink_path(art_dir) &&
			is_path_contained(pack_dir, art_dir) &&
			std::filesystem::is_directory(art_dir, ec) && !ec)
		{
			std::vector<std::filesystem::path> entries;
			for (const std::filesystem::directory_entry& entry :
				std::filesystem::directory_iterator(art_dir, ec))
			{
				const std::string rel_file = "art/" + labrador::path_to_utf8(entry.path().filename());
				if (is_symlink_path(entry.path()) || !is_path_contained(art_dir, entry.path()))
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						labrador::path_to_utf8(entry.path().stem()),
						"path",
						"Symlinked or escaping art entry is not permitted.");
					continue;
				}
				std::error_code file_ec;
				const std::filesystem::file_status st =
					std::filesystem::symlink_status(entry.path(), file_ec);
				if (!file_ec && st.type() == std::filesystem::file_type::regular)
				{
					entries.push_back(entry.path());
				}
			}
			std::sort(entries.begin(), entries.end());

			std::map<std::string, std::pair<unsigned, unsigned>> png_dims;
			std::set<std::string> png_stems;
			std::set<std::string> json_stems;
			std::vector<std::pair<std::string, std::filesystem::path>> json_paths;

			for (const std::filesystem::path& path : entries)
			{
				const std::string ext = to_lower_ascii(labrador::path_to_utf8(path.extension()));
				const std::string stem = labrador::path_to_utf8(path.stem());
				const std::string rel_file = "art/" + labrador::path_to_utf8(path.filename());

				if (ext == ".png")
				{
					png_stems.insert(stem);
					try
					{
						PngInspectionResult inspected = inspect_png_colors(path, stem);
						png_dims[stem] = { inspected.width, inspected.height };
						inventory.png_files.push_back(std::move(inspected.info));
					}
					catch (const std::exception& err)
					{
						add_diag(
							diags,
							manaclub::world::PackDiagnosticSeverity::error,
							rel_file,
							stem,
							"png",
							err.what());
					}
				}
				else if (ext == ".json")
				{
					json_stems.insert(stem);
					json_paths.emplace_back(stem, path);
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
					inventory.sprite_frames[stem] = read_sprite_sheet_frames(
						path, has_dims, pw, ph, rel_file, stem, diags);
				}
				catch (const std::exception& err)
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						stem,
						"sprite_frames",
						err.what());
				}
			}

			for (const std::string& stem : json_stems)
			{
				if (!png_stems.contains(stem))
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						"art/" + stem + ".png",
						stem,
						"sprite_sheet",
						"Sprite sheet metadata 'art/" + stem +
							".json' is missing matching PNG 'art/" + stem + ".png'.");
				}
			}

			for (const std::string& stem : png_stems)
			{
				if (!json_stems.contains(stem))
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::warning,
						"art/" + stem + ".png",
						stem,
						"orphan_png",
						"Orphan PNG 'art/" + stem +
							".png' has no matching sprite sheet metadata 'art/" + stem + ".json'.");
				}
			}
		}

		const std::filesystem::path audio_dir = pack_dir / "audio";
		ec.clear();
		if (std::filesystem::exists(audio_dir, ec) && !ec &&
			!is_symlink_path(audio_dir) &&
			is_path_contained(pack_dir, audio_dir) &&
			std::filesystem::is_directory(audio_dir, ec) && !ec)
		{
			for (const std::filesystem::directory_entry& entry :
				std::filesystem::directory_iterator(audio_dir, ec))
			{
				const std::string rel_file = "audio/" + labrador::path_to_utf8(entry.path().filename());
				if (is_symlink_path(entry.path()) || !is_path_contained(audio_dir, entry.path()))
				{
					add_diag(
						diags,
						manaclub::world::PackDiagnosticSeverity::error,
						rel_file,
						labrador::path_to_utf8(entry.path().stem()),
						"path",
						"Symlinked or escaping audio entry is not permitted.");
					continue;
				}
				std::error_code file_ec;
				const std::filesystem::file_status st =
					std::filesystem::symlink_status(entry.path(), file_ec);
				if (file_ec || st.type() != std::filesystem::file_type::regular)
				{
					continue;
				}
				const std::string ext =
					to_lower_ascii(labrador::path_to_utf8(entry.path().extension()));
				if (ext == ".ogg")
				{
					const std::string stem = labrador::path_to_utf8(entry.path().stem());
					inventory.audio_stems.insert(stem);
					try
					{
						validate_ogg_vorbis_file(entry.path());
					}
					catch (const std::exception& err)
					{
						add_diag(
							diags,
							manaclub::world::PackDiagnosticSeverity::error,
							rel_file,
							stem,
							"audio",
							err.what());
					}
				}
			}
		}

		return inventory;
	}

	PackValidationResult validate_single_pack(
		const std::filesystem::path& pack_dir,
		bool strict)
	{
		PackValidationResult result;
		result.dir = labrador::path_to_utf8(pack_dir);
		result.id = labrador::path_to_utf8(pack_dir.filename());

		std::error_code ec;
		if (is_symlink_path(pack_dir))
		{
			add_diag(
				result.diagnostics,
				manaclub::world::PackDiagnosticSeverity::error,
				"pack.json",
				result.id,
				"dir",
				"Symlinked pack directory '" + result.dir + "' is not permitted.");
		}
		else if (!std::filesystem::exists(pack_dir, ec) || ec ||
			!std::filesystem::is_directory(pack_dir, ec) || ec)
		{
			add_diag(
				result.diagnostics,
				manaclub::world::PackDiagnosticSeverity::error,
				"pack.json",
				result.id,
				"dir",
				"Pack directory '" + result.dir + "' does not exist or is not a directory.");
		}
		else
		{
			const manaclub::world::PackAssetInventory inventory =
				scan_pack_assets(pack_dir, result.diagnostics);

			try
			{
				const manaclub::world::PackData pack =
					manaclub::game::load_pack_from_directory_unvalidated(result.dir);
				result.id = pack.id;
				std::vector<manaclub::world::PackDiagnostic> lint_diags =
					manaclub::world::lint_pack(pack, inventory);
				result.diagnostics.insert(
					result.diagnostics.end(),
					lint_diags.begin(),
					lint_diags.end());
			}
			catch (const std::exception& err)
			{
				add_diag(
					result.diagnostics,
					manaclub::world::PackDiagnosticSeverity::error,
					"pack.json",
					result.id,
					"",
					err.what());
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
				throw std::runtime_error(
					"--all-in directory '" + opts.all_in_dir +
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
				if (std::filesystem::exists(entry.path() / "pack.json", manifest_ec) &&
					!manifest_ec)
				{
					found.push_back(entry.path());
				}
			}
			std::sort(found.begin(), found.end());
			if (found.empty())
			{
				throw std::runtime_error(
					"No pack directories containing pack.json found in '" +
					opts.all_in_dir + "'.");
			}
			dirs.insert(dirs.end(), found.begin(), found.end());
		}
		return dirs;
	}

	void write_json_report(
		const std::vector<PackValidationResult>& results,
		bool strict,
		int total_errors,
		int total_warnings,
		bool ok)
	{
		labrador::JsonWriter w(true);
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
		std::cout << w.finish() << '\n';
	}

	void write_text_report(
		const std::vector<PackValidationResult>& results,
		bool strict,
		int total_errors,
		int total_warnings,
		bool ok)
	{
		for (const PackValidationResult& r : results)
		{
			std::cout << "[" << (r.valid ? "PASS" : "FAIL") << "] "
				<< r.id << " (" << r.dir << "): "
				<< r.error_count << " error(s), "
				<< r.warning_count << " warning(s)\n";
			for (const manaclub::world::PackDiagnostic& d : r.diagnostics)
			{
				std::cout << "  " << manaclub::world::to_string(d.severity)
					<< " [" << d.file;
				if (!d.entity_id.empty())
				{
					std::cout << " " << d.entity_id;
				}
				if (!d.field.empty())
				{
					std::cout << "." << d.field;
				}
				std::cout << "]: " << d.message << "\n";
			}
		}
		std::cout << "Summary: " << results.size() << " pack(s), "
			<< total_errors << " error(s), "
			<< total_warnings << " warning(s)"
			<< (strict ? " [strict]" : "")
			<< " -> " << (ok ? "OK" : "FAILED") << "\n";
	}
}

int main(int argc, char** argv)
{
	try
	{
		const CliOptions opts = parse_args(argc, argv);
		const std::vector<std::filesystem::path> dirs = collect_target_dirs(opts);

		std::vector<PackValidationResult> results;
		results.reserve(dirs.size());
		int total_errors = 0;
		int total_warnings = 0;
		for (const std::filesystem::path& dir : dirs)
		{
			PackValidationResult r = validate_single_pack(dir, opts.strict);
			total_errors += r.error_count;
			total_warnings += r.warning_count;
			results.push_back(std::move(r));
		}

		const bool ok = (total_errors == 0) && (!opts.strict || total_warnings == 0);
		if (opts.json_output)
		{
			write_json_report(results, opts.strict, total_errors, total_warnings, ok);
		}
		else
		{
			write_text_report(results, opts.strict, total_errors, total_warnings, ok);
		}
		return ok ? 0 : 1;
	}
	catch (const std::exception& err)
	{
		std::cerr << "ManaClubPackValidator error: " << err.what() << "\n";
		return 1;
	}
}
