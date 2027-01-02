#pragma once

#include "engine/math/vector2f.h"
#include "engine/render/material.h"
#include "engine/render/post_effect.h"
#include "engine/render/renderer.h"
#include "game/ui_theme.h"
#include "world/campaign.h"

#include <optional>

namespace manaclub::game
{
	// Manages Labrador's post-processing chain outside frames (called from update()).
	// Supports Off (raw pixels), custom Handheld LCD shader, and built-in Retro CRT
	// with automatic scanline-count clamping and CPU pointer un-warping.
	class PostFxController
	{
	public:
		void reset() noexcept;

		void sync(
			labrador::Renderer* renderer,
			world::DisplayFilter filter,
			const PortraitView& view,
			const labrador::Vector2F& back_buffer_size);

		// Maps a screen-space pointer coordinate back through the active CRT
		// barrel warp. Returns a finite out-of-viewport sentinel when CRT is
		// active and the point falls in the black past_tube bezel (or is non-finite).
		labrador::Vector2F unwarp_screen_point(const labrador::Vector2F& screen_px) const noexcept;

		world::DisplayFilter active_filter() const noexcept { return this->active_filter_; }

		// Returns true when post-FX has not synced yet or when a retryable
		// mismatch exists between requested and active_filter_ (e.g., after
		// transient WebGL2 context or GPU device loss).
		bool needs_retry(world::DisplayFilter requested) const noexcept;

	private:
		bool ensure_lcd_material(labrador::Renderer& renderer);

		labrador::MaterialHandle lcd_material_;
		bool lcd_attempted_ = false;
		bool has_synced_ = false;
		world::DisplayFilter requested_filter_ = world::DisplayFilter::off;
		world::DisplayFilter active_filter_ = world::DisplayFilter::off;
		std::optional<labrador::CrtSettings> active_crt_;
		labrador::Viewport last_viewport_;
		labrador::Vector2F last_bb_size_{ 0.0f, 0.0f };
		float last_effective_scale_ = 1.0f;
	};
}
