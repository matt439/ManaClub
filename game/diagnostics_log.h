#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	inline constexpr std::size_t diagnostics_ring_capacity = 256u;

	struct DiagnosticsSnapshot
	{
		std::string active_pack_id;
		int save_schema_version = 0;
		int resume_schema_version = 0;
		std::string platform_label;
		int display_width = 0;
		int display_height = 0;
		float content_scale = 0.0f;
		int refresh_hz = 0;
		double frame_time_ms = 0.0;
		double update_time_ms = 0.0;
		double draw_time_ms = 0.0;
		std::vector<std::string> lines;
	};

	// Initializes the process-wide diagnostics ring buffer and best-effort file
	// sink under <user_save_directory("ManaClub")>/logs/manaclub.log (or
	// `log_dir_override` when non-empty), rotating any existing non-empty
	// manaclub.log to manaclub.log.1 and registering the Labrador callback.
	void init_diagnostics_log(std::string log_dir_override = {}) noexcept;

	// Flushes the log file stream. On native builds (after Application/run_app
	// teardown), also closes the stream, clears session state, and resets the
	// Labrador diagnostic callback to nullptr. On Emscripten, only flushes so
	// callbacks outliving main() never dangle.
	void shutdown_diagnostics_log() noexcept;

	void set_diagnostics_active_pack(std::string_view pack_id) noexcept;
	std::string diagnostics_active_pack();

	void record_diagnostics_line(std::string_view line) noexcept;
	void record_fatal_error(
		std::string_view error,
		std::string_view pack_id = {}) noexcept;

	std::vector<std::string> recent_diagnostics_lines();
	std::string diagnostics_log_path();
	std::string format_diagnostics_report(const DiagnosticsSnapshot& snapshot);
}
