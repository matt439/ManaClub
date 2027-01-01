#include "game/desktop_prefs.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/json_codec.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		constexpr std::array<std::string_view, 5> k_desktop_prefs_allowed = {
			"client_width",
			"client_height",
			"fullscreen",
			"vsync",
			"scaling_mode",
		};

		bool is_cmd_whitespace(wchar_t ch) noexcept
		{
			return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
		}

		void append_utf8_code_point(std::string& out, char32_t cp)
		{
			if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu))
			{
				cp = 0xFFFDu;
			}
			if (cp <= 0x7Fu)
			{
				out.push_back(static_cast<char>(cp));
			}
			else if (cp <= 0x7FFu)
			{
				out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
				out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
			}
			else if (cp <= 0xFFFFu)
			{
				out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
				out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
				out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
			}
			else
			{
				out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
				out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
				out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
				out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
			}
		}

		std::string wide_to_utf8(std::wstring_view wide)
		{
			std::string out;
			out.reserve(wide.size());
			for (std::size_t i = 0; i < wide.size(); ++i)
			{
				const std::uint32_t unit = static_cast<std::uint32_t>(wide[i]);
				if constexpr (sizeof(wchar_t) == 2)
				{
					if (unit >= 0xD800u && unit <= 0xDBFFu)
					{
						if (i + 1 < wide.size())
						{
							const std::uint32_t low = static_cast<std::uint32_t>(wide[i + 1]);
							if (low >= 0xDC00u && low <= 0xDFFFu)
							{
								const char32_t cp =
									0x10000u + (((unit - 0xD800u) << 10u) | (low - 0xDC00u));
								append_utf8_code_point(out, cp);
								++i;
								continue;
							}
						}
						append_utf8_code_point(out, 0xFFFDu);
						continue;
					}
				}
				append_utf8_code_point(out, static_cast<char32_t>(unit));
			}
			return out;
		}

		// Tokenizes a Windows command line following Microsoft CRT quoting rules
		// so quoted paths containing spaces and trailing backslashes round-trip cleanly.
		std::vector<std::string> tokenize_command_line(std::wstring_view command_line)
		{
			std::vector<std::string> args;
			std::size_t i = 0;
			const std::size_t n = command_line.size();

			while (i < n)
			{
				while (i < n && is_cmd_whitespace(command_line[i]))
				{
					++i;
				}
				if (i >= n)
				{
					break;
				}

				std::wstring token;
				bool in_quotes = false;
				while (i < n)
				{
					const wchar_t ch = command_line[i];
					if (ch == L'\\')
					{
						std::size_t backslashes = 0;
						while (i < n && command_line[i] == L'\\')
						{
							++backslashes;
							++i;
						}
						if (i < n && command_line[i] == L'"')
						{
							token.append(backslashes / 2, L'\\');
							if ((backslashes % 2) == 1)
							{
								token.push_back(L'"');
								++i;
							}
							else
							{
								in_quotes = !in_quotes;
								++i;
							}
						}
						else
						{
							token.append(backslashes, L'\\');
						}
						continue;
					}
					if (ch == L'"')
					{
						if (in_quotes && i + 1 < n && command_line[i + 1] == L'"')
						{
							token.push_back(L'"');
							i += 2;
						}
						else
						{
							in_quotes = !in_quotes;
							++i;
						}
						continue;
					}
					if (!in_quotes && is_cmd_whitespace(ch))
					{
						break;
					}
					token.push_back(ch);
					++i;
				}
				args.push_back(wide_to_utf8(token));
			}

			return args;
		}

		StartupArgs parse_startup_tokens(const std::vector<std::string>& tokens)
		{
			StartupArgs result;
			constexpr std::string_view packs_prefix = "--packs-dir=";

			for (std::size_t i = 0; i < tokens.size(); ++i)
			{
				const std::string_view arg = tokens[i];
				if (arg == "--smoke-test")
				{
					result.smoke_test = true;
					continue;
				}
				if (arg == "--packs-dir")
				{
					if (i + 1 >= tokens.size() || tokens[i + 1].empty())
					{
						throw std::invalid_argument(
							"Command line flag '--packs-dir' requires a non-empty directory path.");
					}
					result.packs_dir = tokens[++i];
					continue;
				}
				if (arg.starts_with(packs_prefix))
				{
					const std::string_view value = arg.substr(packs_prefix.size());
					if (value.empty())
					{
						throw std::invalid_argument(
							"Command line flag '--packs-dir=' requires a non-empty directory path.");
					}
					result.packs_dir = std::string(value);
					continue;
				}
			}

			return result;
		}
	}

	std::string_view to_string(ScalingMode mode) noexcept
	{
		switch (mode)
		{
		case ScalingMode::integer_pixel: return "integer_pixel";
		case ScalingMode::aspect_fit: return "aspect_fit";
		}
		return "integer_pixel";
	}

	ScalingMode parse_scaling_mode(std::string_view text)
	{
		if (text == "integer_pixel")
		{
			return ScalingMode::integer_pixel;
		}
		if (text == "aspect_fit")
		{
			return ScalingMode::aspect_fit;
		}
		throw std::invalid_argument(
			"Unknown scaling_mode '" + std::string(text) +
			"' (expected 'integer_pixel' or 'aspect_fit').");
	}

	void sanitize_desktop_prefs(DesktopPrefs& prefs) noexcept
	{
		prefs.client_width = std::clamp(
			prefs.client_width, min_desktop_client_width, max_desktop_client_width);
		prefs.client_height = std::clamp(
			prefs.client_height, min_desktop_client_height, max_desktop_client_height);
	}

	labrador::Vector2I desktop_window_preset_size(int scale) noexcept
	{
		const int clamped = std::clamp(
			scale, desktop_window_preset_scale_min, desktop_window_preset_scale_max);
		return labrador::Vector2I(
			min_desktop_client_width * clamped,
			min_desktop_client_height * clamped);
	}

	std::string serialize_desktop_prefs(const DesktopPrefs& prefs)
	{
		DesktopPrefs sanitized = prefs;
		sanitize_desktop_prefs(sanitized);

		labrador::JsonWriter writer(true);
		writer.begin_object();
		writer.key("client_width");
		writer.integer(static_cast<std::int64_t>(sanitized.client_width));
		writer.key("client_height");
		writer.integer(static_cast<std::int64_t>(sanitized.client_height));
		writer.key("fullscreen");
		writer.boolean(sanitized.fullscreen);
		writer.key("vsync");
		writer.boolean(sanitized.vsync);
		writer.key("scaling_mode");
		writer.string(to_string(sanitized.scaling_mode));
		writer.end_object();
		return writer.finish();
	}

	DesktopPrefs parse_desktop_prefs(
		std::string_view json,
		std::string_view source_name)
	{
		codec::check_json_depth_and_size(
			json, source_name, max_desktop_prefs_json_bytes, max_desktop_prefs_json_depth);
		const labrador::JsonDocument doc =
			labrador::parse_json(json, std::string(source_name));
		const labrador::JsonValue root = doc.root();
		root.reject_unknown_keys(k_desktop_prefs_allowed);

		DesktopPrefs prefs;
		if (root.has("client_width"))
		{
			prefs.client_width = root.integer("client_width");
		}
		if (root.has("client_height"))
		{
			prefs.client_height = root.integer("client_height");
		}
		if (root.has("fullscreen"))
		{
			prefs.fullscreen = root.boolean("fullscreen");
		}
		if (root.has("vsync"))
		{
			prefs.vsync = root.boolean("vsync");
		}
		if (root.has("scaling_mode"))
		{
			prefs.scaling_mode = codec::parse_enum_field(
				root, "scaling_mode", parse_scaling_mode);
		}
		sanitize_desktop_prefs(prefs);
		return prefs;
	}

	std::string desktop_prefs_path()
	{
		return labrador::user_save_directory("ManaClub") + "prefs.json";
	}

	bool desktop_prefs_exists()
	{
		const std::string path = desktop_prefs_path();
		std::error_code ec;
		const std::filesystem::file_status st =
			std::filesystem::symlink_status(labrador::path_from_utf8(path), ec);
		return !ec && st.type() != std::filesystem::file_type::not_found;
	}

	DesktopPrefs load_desktop_prefs(std::string* out_warning)
	{
		if (out_warning != nullptr)
		{
			out_warning->clear();
		}
		const std::string path = desktop_prefs_path();
		std::error_code ec;
		const std::filesystem::file_status st =
			std::filesystem::symlink_status(labrador::path_from_utf8(path), ec);
		if (ec || st.type() == std::filesystem::file_type::not_found)
		{
			return DesktopPrefs{};
		}
		try
		{
			const labrador::JsonDocument doc = codec::read_json_file_bounded(
				path, max_desktop_prefs_json_bytes, max_desktop_prefs_json_depth, true);
			const labrador::JsonValue root = doc.root();
			root.reject_unknown_keys(k_desktop_prefs_allowed);

			DesktopPrefs prefs;
			if (root.has("client_width"))
			{
				prefs.client_width = root.integer("client_width");
			}
			if (root.has("client_height"))
			{
				prefs.client_height = root.integer("client_height");
			}
			if (root.has("fullscreen"))
			{
				prefs.fullscreen = root.boolean("fullscreen");
			}
			if (root.has("vsync"))
			{
				prefs.vsync = root.boolean("vsync");
			}
			if (root.has("scaling_mode"))
			{
				prefs.scaling_mode = codec::parse_enum_field(
					root, "scaling_mode", parse_scaling_mode);
			}
			sanitize_desktop_prefs(prefs);
			return prefs;
		}
		catch (const std::exception& err)
		{
			if (out_warning != nullptr)
			{
				*out_warning =
					"Desktop prefs file '" + path +
					"' was unreadable; using defaults. (" + err.what() + ")";
			}
			return DesktopPrefs{};
		}
	}

	void save_desktop_prefs(const DesktopPrefs& prefs)
	{
		const std::string path = desktop_prefs_path();
		const std::string json = serialize_desktop_prefs(prefs);
		labrador::write_json_file(path.c_str(), json);
		labrador::sync_user_save_directory();
	}

	StartupArgs parse_startup_args(int argc, const char* const* argv)
	{
		std::vector<std::string> tokens;
		if (argv != nullptr && argc > 1)
		{
			tokens.reserve(static_cast<std::size_t>(argc - 1));
			for (int i = 1; i < argc; ++i)
			{
				if (argv[i] != nullptr)
				{
					tokens.emplace_back(argv[i]);
				}
			}
		}
		return parse_startup_tokens(tokens);
	}

	StartupArgs parse_startup_args(std::wstring_view command_line)
	{
		return parse_startup_tokens(tokenize_command_line(command_line));
	}
}
