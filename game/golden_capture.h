#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"

#include <memory>
#include <string>

namespace manaclub::game
{
struct GoldenCaptureConfig
{
	bool update = false;
	std::string golden_dir = "tests/golden";
	std::string report_path;
	int max_channel_diff = 4;
	double max_diff_pixel_ratio = 0.025;
	double max_mean_abs_error = 1.5;
};

// Creates a deterministic offscreen capture state that renders and verifies
// (or updates) the checked-in demo-pack golden PNGs using
// Renderer::read_back_buffer() strictly inside update().
// Writes 0 on success or 1 on failure into *out_exit_code before quitting.
std::unique_ptr<labrador::State> create_golden_capture_state(labrador::Application& app,
															 GoldenCaptureConfig config,
															 int* out_exit_code);
} // namespace manaclub::game
