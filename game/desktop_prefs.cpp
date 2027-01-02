#include "game/desktop_prefs.h"

#include "engine/app/content_root.h"
#include "engine/assets/json.h"
#include "engine/core/file_path.h"
#include "game/hardened_fs.h"
#include "game/json_codec.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		void write_scaling_mode(
			labrador::JsonWriter& writer,
			std::string_view key,
			const ScalingMode& mode)
		{
			writer.key(key);
			writer.string(to_string(mode));
		}

		void read_scaling_mode(
			const labrador::JsonValue& node,
			const char* key,
			ScalingMode& out,
			int /*version*/)
		{
			out = codec::parse_enum_field(node, key, parse_scaling_mode);
		}

		struct DesktopPrefsSchema
		{
			static constexpr auto fields = std::make_tuple(
				codec::Field<DesktopPrefs, &DesktopPrefs::schema_version, 1>{
					"schema_version", codec::FieldPresence::optional },
				codec::Field<DesktopPrefs, &DesktopPrefs::client_width, 1>{
					"client_width", codec::FieldPresence::optional },
				codec::Field<DesktopPrefs, &DesktopPrefs::client_height, 1>{
					"client_height", codec::FieldPresence::optional },
				codec::Field<DesktopPrefs, &DesktopPrefs::fullscreen, 1>{
					"fullscreen", codec::FieldPresence::optional },
				codec::Field<DesktopPrefs, &DesktopPrefs::vsync, 1>{
					"vsync", codec::FieldPresence::optional },
				codec::Field<DesktopPrefs, &DesktopPrefs::scaling_mode, 1>{
					"scaling_mode", codec::FieldPresence::optional,
					write_scaling_mode, read_scaling_mode });
		};

		DesktopPrefs parse_desktop_prefs_root(const labrador::JsonValue& root)
		{
			const int version = root.has("schema_version") ? root.integer("schema_version") : 1;
			if (version < 1 || version > current_desktop_prefs_schema_version)
			{
				throw std::runtime_error(
					root.where() + ": unsupported desktop prefs schema_version " +
					std::to_string(version) +
					" (expected 1.." + std::to_string(current_desktop_prefs_schema_version) + ").");
			}
			codec::reject_unknown_keys_for_version<1, current_desktop_prefs_schema_version, DesktopPrefsSchema>(
				root, version);
			DesktopPrefs prefs;
			codec::read_fields<DesktopPrefsSchema>(root, prefs, version);
			prefs.schema_version = version;
			sanitize_desktop_prefs(prefs);
			return prefs;
		}

		std::optional<DesktopPrefs> load_and_verify_desktop_prefs_file(
			const std::string& candidate_path)
		{
			const std::optional<labrador::JsonDocument> doc =
				codec::read_optional_json_file_bounded(
					candidate_path,
					max_desktop_prefs_json_bytes,
					max_desktop_prefs_json_depth,
					true);
			if (!doc.has_value())
			{
				return std::nullopt;
			}
			return parse_desktop_prefs_root(doc->root());
		}

		bool validate_regular_or_missing_path(
			const std::string& candidate_path,
			std::string_view label)
		{
			const std::filesystem::path native = codec::normalize_path_for_symlink_check(
				labrador::path_from_utf8(codec::trim_trailing_separators(candidate_path)));
			std::error_code ec;
			const std::filesystem::file_status st =
				std::filesystem::symlink_status(native, ec);
			if (ec && !fs_hardening::is_not_found_error(ec))
			{
				throw std::runtime_error(
					"Failed to inspect " + std::string(label) + " '" + candidate_path +
					"': " + ec.message());
			}
			if (codec::is_symlink_entry(native))
			{
				throw std::runtime_error(
					std::string(label) + " path '" + candidate_path +
					"' is a symlink or inaccessible.");
			}
			if (ec || st.type() == std::filesystem::file_type::not_found)
			{
				return false;
			}
			if (st.type() != std::filesystem::file_type::regular)
			{
				throw std::runtime_error(
					std::string(label) + " path '" + candidate_path +
					"' is not a regular file.");
			}
			return true;
		}

		void rotate_verified_desktop_prefs_backup(
			const std::string& path,
			const std::string& bak_path)
		{
			std::string existing_text;
			bool existing_valid = false;
			try
			{
				const std::optional<labrador::JsonDocument> existing_doc =
					codec::read_optional_json_file_bounded(
						path, max_desktop_prefs_json_bytes, max_desktop_prefs_json_depth, true,
						&existing_text);
				if (existing_doc.has_value())
				{
					(void)parse_desktop_prefs_root(existing_doc->root());
					existing_valid = true;
				}
			}
			catch (const std::exception&)
			{
				// Never overwrite a valid .bak with an unreadable or corrupt primary.
				existing_valid = false;
			}

			if (!existing_valid)
			{
				return;
			}
			labrador::write_json_file(bak_path.c_str(), existing_text);
		}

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
			constexpr std::string_view golden_dir_prefix = "--golden-dir=";
			constexpr std::string_view golden_report_prefix = "--golden-report=";

			for (std::size_t i = 0; i < tokens.size(); ++i)
			{
				const std::string_view arg = tokens[i];
				if (arg == "--smoke-test")
				{
					result.smoke_test = true;
					continue;
				}
				if (arg == "--golden-check")
				{
					result.golden_check = true;
					continue;
				}
				if (arg == "--golden-update")
				{
					result.golden_update = true;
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
				if (arg == "--golden-dir")
				{
					if (i + 1 >= tokens.size() || tokens[i + 1].empty())
					{
						throw std::invalid_argument(
							"Command line flag '--golden-dir' requires a non-empty directory path.");
					}
					result.golden_dir = tokens[++i];
					continue;
				}
				if (arg.starts_with(golden_dir_prefix))
				{
					const std::string_view value = arg.substr(golden_dir_prefix.size());
					if (value.empty())
					{
						throw std::invalid_argument(
							"Command line flag '--golden-dir=' requires a non-empty directory path.");
					}
					result.golden_dir = std::string(value);
					continue;
				}
				if (arg == "--golden-report")
				{
					if (i + 1 >= tokens.size() || tokens[i + 1].empty())
					{
						throw std::invalid_argument(
							"Command line flag '--golden-report' requires a non-empty file path.");
					}
					result.golden_report = tokens[++i];
					continue;
				}
				if (arg.starts_with(golden_report_prefix))
				{
					const std::string_view value = arg.substr(golden_report_prefix.size());
					if (value.empty())
					{
						throw std::invalid_argument(
							"Command line flag '--golden-report=' requires a non-empty file path.");
					}
					result.golden_report = std::string(value);
					continue;
				}
			}

			if (result.golden_check && result.golden_update)
			{
				throw std::invalid_argument(
					"Command line flags '--golden-check' and '--golden-update' cannot be used together.");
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
		codec::write_fields<DesktopPrefsSchema>(
			writer,
			sanitized,
			current_desktop_prefs_schema_version,
			current_desktop_prefs_schema_version);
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
		return parse_desktop_prefs_root(doc.root());
	}

	namespace
	{
		bool desktop_prefs_exists_at(const std::string& path)
		{
			const std::string bak_path = codec::backup_path_for(path);
			const auto path_present_or_error = [](const std::string& candidate)
			{
				const std::filesystem::path native = codec::normalize_path_for_symlink_check(
					labrador::path_from_utf8(codec::trim_trailing_separators(candidate)));
				std::error_code ec;
				const std::filesystem::file_status st = std::filesystem::symlink_status(native, ec);
				if (ec)
				{
					return ec != std::errc::no_such_file_or_directory;
				}
				return st.type() != std::filesystem::file_type::not_found;
			};
			return path_present_or_error(path) || path_present_or_error(bak_path);
		}

		DesktopPrefs load_desktop_prefs_at(
			const std::string& path,
			std::string* out_warning)
		{
			if (out_warning != nullptr)
			{
				out_warning->clear();
			}
			const std::string bak_path = codec::backup_path_for(path);

			try
			{
				const std::optional<DesktopPrefs> primary =
					load_and_verify_desktop_prefs_file(path);
				if (primary.has_value())
				{
					return *primary;
				}
			}
			catch (const std::exception& primary_err)
			{
				try
				{
					const std::optional<DesktopPrefs> recovered =
						load_and_verify_desktop_prefs_file(bak_path);
					if (recovered.has_value())
					{
						if (out_warning != nullptr)
						{
							*out_warning =
								"Desktop prefs file '" + path +
								"' was unreadable; restored backup. (" +
								primary_err.what() + ")";
						}
						return *recovered;
					}
				}
				catch (const std::exception& bak_err)
				{
					if (out_warning != nullptr)
					{
						*out_warning =
							"Desktop prefs file '" + path +
							"' and backup were unreadable; using defaults. (" +
							primary_err.what() + " | " + bak_err.what() + ")";
					}
					return DesktopPrefs{};
				}
				if (out_warning != nullptr)
				{
					*out_warning =
						"Desktop prefs file '" + path +
						"' was unreadable; using defaults. (" + primary_err.what() + ")";
				}
				return DesktopPrefs{};
			}

			try
			{
				const std::optional<DesktopPrefs> recovered =
					load_and_verify_desktop_prefs_file(bak_path);
				if (recovered.has_value())
				{
					if (out_warning != nullptr)
					{
						*out_warning =
							"Desktop prefs file '" + path + "' was missing; restored backup.";
					}
					return *recovered;
				}
			}
			catch (const std::exception& bak_err)
			{
				if (out_warning != nullptr)
				{
					*out_warning =
						"Desktop prefs file '" + path +
						"' was missing and backup unreadable; using defaults. (" +
						bak_err.what() + ")";
				}
				return DesktopPrefs{};
			}

			return DesktopPrefs{};
		}

		void save_desktop_prefs_at(
			const DesktopPrefs& prefs,
			const std::string& path,
			bool sync_user_dir)
		{
			const std::string json = serialize_desktop_prefs(prefs);
			const std::string bak_path = codec::backup_path_for(path);
			const bool primary_exists =
				validate_regular_or_missing_path(path, "Desktop prefs");
			(void)validate_regular_or_missing_path(bak_path, "Desktop prefs backup");
			if (primary_exists)
			{
				rotate_verified_desktop_prefs_backup(path, bak_path);
			}
			labrador::write_json_file(path.c_str(), json);
			if (sync_user_dir)
			{
				labrador::sync_user_save_directory();
			}
		}
	}

	std::string desktop_prefs_path()
	{
		return desktop_prefs_path(labrador::user_save_directory("ManaClub"));
	}

	std::string desktop_prefs_path(std::string_view dir)
	{
		if (dir.empty() || dir.find('\0') != std::string_view::npos)
		{
			throw std::invalid_argument(
				"desktop_prefs directory must be non-empty without NUL bytes.");
		}
		std::string path(dir);
		if (path.back() != '/' && path.back() != '\\')
		{
			path.push_back('/');
		}
		path += "prefs.json";
		return path;
	}

	bool desktop_prefs_exists()
	{
		return desktop_prefs_exists_at(desktop_prefs_path());
	}

	bool desktop_prefs_exists(std::string_view dir)
	{
		return desktop_prefs_exists_at(desktop_prefs_path(dir));
	}

	DesktopPrefs load_desktop_prefs(std::string* out_warning)
	{
		try
		{
			return load_desktop_prefs_at(desktop_prefs_path(), out_warning);
		}
		catch (const std::exception& err)
		{
			if (out_warning != nullptr)
			{
				*out_warning =
					std::string("Desktop prefs directory was unavailable; using defaults. (") +
					err.what() + ")";
			}
			return DesktopPrefs{};
		}
	}

	DesktopPrefs load_desktop_prefs(
		std::string_view dir,
		std::string* out_warning)
	{
		return load_desktop_prefs_at(desktop_prefs_path(dir), out_warning);
	}

	void save_desktop_prefs(const DesktopPrefs& prefs)
	{
		save_desktop_prefs_at(prefs, desktop_prefs_path(), true);
	}

	void save_desktop_prefs(
		const DesktopPrefs& prefs,
		std::string_view dir)
	{
		save_desktop_prefs_at(prefs, desktop_prefs_path(dir), false);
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
