#include "game/post_fx.h"

#include "materials/handheld_lcd.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace manaclub::game
{
	void PostFxController::reset() noexcept
	{
		this->lcd_material_ = {};
		this->lcd_attempted_ = false;
		this->active_filter_ = world::DisplayFilter::off;
		this->active_crt_.reset();
		this->last_viewport_ = labrador::Viewport();
		this->last_bb_size_ = { 0.0f, 0.0f };
		this->last_effective_scale_ = 1.0f;
	}

	bool PostFxController::ensure_lcd_material(labrador::Renderer& renderer)
	{
		if (this->lcd_material_.valid())
		{
			return true;
		}
		if (this->lcd_attempted_)
		{
			return false;
		}
		this->lcd_attempted_ = true;
		if (labrador::handheld_lcd.kind == labrador::MaterialKind::null)
		{
			return false;
		}
		try
		{
			this->lcd_material_ = renderer.add_material(labrador::handheld_lcd);
			return this->lcd_material_.valid();
		}
		catch (...)
		{
			this->lcd_material_ = {};
			return false;
		}
	}

	void PostFxController::sync(
		labrador::Renderer* renderer,
		world::DisplayFilter filter,
		const PortraitView& view,
		const labrador::Vector2F& back_buffer_size)
	{
		if (renderer == nullptr)
		{
			return;
		}
		if (back_buffer_size.x <= 0.0f || back_buffer_size.y <= 0.0f ||
			view.viewport.width <= 0.0f || view.viewport.height <= 0.0f)
		{
			return;
		}

		const float effective_scale = (view.effective_scale > 0.0f && std::isfinite(view.effective_scale))
			? view.effective_scale
			: static_cast<float>(std::max(1, view.integer_scale));

		const bool changed =
			filter != this->active_filter_ ||
			view.viewport.x != this->last_viewport_.x ||
			view.viewport.y != this->last_viewport_.y ||
			view.viewport.width != this->last_viewport_.width ||
			view.viewport.height != this->last_viewport_.height ||
			back_buffer_size.x != this->last_bb_size_.x ||
			back_buffer_size.y != this->last_bb_size_.y ||
			std::fabs(effective_scale - this->last_effective_scale_) > 1e-4f;
		if (!changed)
		{
			return;
		}

		this->last_viewport_ = view.viewport;
		this->last_bb_size_ = back_buffer_size;
		this->last_effective_scale_ = effective_scale;
		this->active_filter_ = filter;
		this->active_crt_.reset();

		const float vp_x = static_cast<float>(view.viewport.x);
		const float vp_y = static_cast<float>(view.viewport.y);
		const float vp_w = static_cast<float>(view.viewport.width);
		const float vp_h = static_cast<float>(view.viewport.height);

		if (filter == world::DisplayFilter::lcd)
		{
			if (this->ensure_lcd_material(*renderer))
			{
				renderer->set_post_material(this->lcd_material_);
				labrador::PostValues values;
				values.set_slot(0, vp_x, vp_y, vp_w, vp_h);
				values.set_slot(1,
					std::max(1.0f, effective_scale),
					0.55f, // grid strength
					0.45f, // warmth
					0.20f  // vignette
				);
				renderer->set_post_values(this->lcd_material_, values);
				return;
			}
			// Fallback cleanly if null backend or material unavailable.
			renderer->set_post_effects({});
			return;
		}

		if (filter == world::DisplayFilter::crt)
		{
			labrador::CrtSettings crt;
			crt.screen = labrador::RectangleF(vp_x, vp_y, vp_w, vp_h);
			crt.curvature = 0.04f;
			// Guard against crt_values() throwing when viewport.height / scanline_count < 4.0f.
			if (vp_h >= 36.0f)
			{
				crt.scanline_count = std::max(8.0f,
					std::min(120.0f, std::floor(vp_h / 4.5f)));
				crt.scanline_strength = 0.28f;
			}
			else
			{
				crt.scanline_count = 8.0f;
				crt.scanline_strength = 0.0f;
			}
			crt.mask_strength = 0.14f;
			crt.vignette = 0.22f;
			crt.aberration = 0.45f;
			crt.brightness = 1.08f;

			const std::array<labrador::PostEffect, 1> chain = { labrador::PostEffect::crt };
			renderer->set_post_effects(chain);
			renderer->set_post_values(labrador::PostEffect::crt,
				labrador::crt_values(crt, back_buffer_size));
			this->active_crt_ = crt;
			return;
		}

		renderer->set_post_effects({});
	}

	labrador::Vector2F PostFxController::unwarp_screen_point(
		const labrador::Vector2F& screen_px) const noexcept
	{
		if (!this->active_crt_.has_value())
		{
			return screen_px;
		}
		const auto unwarped = labrador::crt_source_position(*this->active_crt_, screen_px);
		return unwarped.value_or(screen_px);
	}
}
