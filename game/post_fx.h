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

		labrador::Vector2F unwarp_screen_point(const labrador::Vector2F& screen_px) const noexcept;

		world::DisplayFilter active_filter() const noexcept { return this->active_filter_; }

	private:
		bool ensure_lcd_material(labrador::Renderer& renderer);

		labrador::MaterialHandle lcd_material_;
		bool lcd_attempted_ = false;
		world::DisplayFilter active_filter_ = world::DisplayFilter::off;
		std::optional<labrador::CrtSettings> active_crt_;
		labrador::Viewport last_viewport_;
		labrador::Vector2F last_bb_size_{ 0.0f, 0.0f };
		float last_effective_scale_ = 1.0f;
	};
}
