#pragma once

#include "engine/math/vector2f.h"
#include "engine/render/material.h"
#include "engine/render/post_effect.h"
#include "engine/render/renderer.h"
#include "game/ui_theme.h"
#include "world/campaign.h"

#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace manaclub::world
{
struct PackData;
}

namespace manaclub::game
{
struct MoodParams
{
	std::string id = "neutral";
	std::string name = "Neutral";
	float strength = 0.0f;		  // 0..1 (<= 0.0001 disables mood grading)
	int quantize_levels = 0;	  // 0 = smooth, >= 2 = ordered-dither quantization levels
	float dither_strength = 0.0f; // 0..1
	float contrast = 1.0f;		  // 0.25..2.5
	float saturation = 1.0f;	  // 0..2.5
	std::array<float, 3> shadow{0.04f, 0.04f, 0.06f};
	std::array<float, 3> mid_dark{0.25f, 0.24f, 0.30f};
	std::array<float, 3> mid_light{0.62f, 0.60f, 0.66f};
	std::array<float, 3> highlight{0.96f, 0.95f, 0.94f};
	float accent_preserve = 0.65f; // 0..1

	bool active() const noexcept
	{
		return std::isfinite(this->strength) && this->strength > 0.0001f;
	}

	bool operator==(const MoodParams& other) const noexcept = default;
};

const std::array<MoodParams, 6>& builtin_mood_presets() noexcept;

// Resolves a mood theme ID (returns neutral when high_contrast is true, empty,
// "neutral", or unrecognized). Wave-1 integration checks pack->palette.moods
// before falling back to builtin_mood_presets().
MoodParams resolve_mood_params(const world::PackData* pack, std::string_view mood_id,
							   bool high_contrast = false);

// Manages Labrador's post-processing chain outside frames (called from update()).
// Supports Off (raw pixels), custom single-pass Handheld LCD + Palette-LUT Mood
// shader, and built-in Retro CRT with automatic scanline-count clamping and CPU
// pointer un-warping. When CRT is selected, CRT takes priority (single pass).
class PostFxController
{
public:
	void reset() noexcept;

	void sync(labrador::Renderer* renderer, world::DisplayFilter filter, const PortraitView& view,
			  const labrador::Vector2F& back_buffer_size, const MoodParams& mood = {});

	// Maps a screen-space pointer coordinate back through the active CRT
	// barrel warp. Returns a finite out-of-viewport sentinel when CRT is
	// active and the point falls in the black past_tube bezel (or is non-finite).
	labrador::Vector2F unwarp_screen_point(const labrador::Vector2F& screen_px) const noexcept;

	world::DisplayFilter active_filter() const noexcept
	{
		return this->active_filter_;
	}

	bool mood_active() const noexcept
	{
		return this->last_mood_active_;
	}

	// Returns true when post-FX has not synced yet or when a retryable
	// mismatch exists between requested filter/mood and active state (e.g., after
	// transient WebGL2 context or GPU device loss).
	bool needs_retry(world::DisplayFilter requested, bool mood_requested = false) const noexcept;

private:
	bool ensure_lcd_material(labrador::Renderer& renderer);

	labrador::MaterialHandle lcd_material_;
	bool lcd_attempted_ = false;
	bool has_synced_ = false;
	bool last_mood_active_ = false;
	world::DisplayFilter requested_filter_ = world::DisplayFilter::off;
	world::DisplayFilter active_filter_ = world::DisplayFilter::off;
	std::optional<labrador::CrtSettings> active_crt_;
	MoodParams last_mood_;
	labrador::Viewport last_viewport_;
	labrador::Vector2F last_bb_size_{0.0f, 0.0f};
	float last_effective_scale_ = 1.0f;
};
} // namespace manaclub::game
