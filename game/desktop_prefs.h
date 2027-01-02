#pragma once

#include "engine/math/vector2i.h"
#include "game/ui_theme.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace manaclub::game
{
	inline constexpr int current_desktop_prefs_schema_version = 1;
	inline constexpr int default_desktop_client_width = 576;
	inline constexpr int default_desktop_client_height = 1024;
	inline constexpr int min_desktop_client_width = 288;
	inline constexpr int min_desktop_client_height = 512;
	inline constexpr int max_desktop_client_width = 16384;
	inline constexpr int max_desktop_client_height = 16384;
	inline constexpr int desktop_window_preset_scale_min = 1;
	inline constexpr int desktop_window_preset_scale_max = 3;
	inline constexpr std::size_t max_desktop_prefs_json_bytes = 64u * 1024u;
	inline constexpr std::size_t max_desktop_prefs_json_depth = 8u;

	struct DesktopPrefs
	{
		int schema_version = current_desktop_prefs_schema_version;
		int client_width = default_desktop_client_width;
		int client_height = default_desktop_client_height;
		bool fullscreen = false;
		bool vsync = true;
		ScalingMode scaling_mode = ScalingMode::integer_pixel;
	};

	struct StartupArgs
	{
		bool smoke_test = false;
		std::string packs_dir;
		bool golden_check = false;
		bool golden_update = false;
		std::string golden_dir;
		std::string golden_report;
	};

	std::string_view to_string(ScalingMode mode) noexcept;
	ScalingMode parse_scaling_mode(std::string_view text);

	void sanitize_desktop_prefs(DesktopPrefs& prefs) noexcept;
	labrador::Vector2I desktop_window_preset_size(int scale) noexcept;

	std::string serialize_desktop_prefs(const DesktopPrefs& prefs);
	DesktopPrefs parse_desktop_prefs(
		std::string_view json,
		std::string_view source_name = "prefs.json");

	std::string desktop_prefs_path();
	std::string desktop_prefs_path(std::string_view dir);
	bool desktop_prefs_exists();
	bool desktop_prefs_exists(std::string_view dir);
	DesktopPrefs load_desktop_prefs(std::string* out_warning = nullptr);
	DesktopPrefs load_desktop_prefs(
		std::string_view dir,
		std::string* out_warning = nullptr);
	void save_desktop_prefs(const DesktopPrefs& prefs);
	void save_desktop_prefs(
		const DesktopPrefs& prefs,
		std::string_view dir);

	StartupArgs parse_startup_args(int argc, const char* const* argv);
	StartupArgs parse_startup_args(std::wstring_view command_line);
}
