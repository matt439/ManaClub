#include "game/post_fx.h"

#include "materials/handheld_lcd.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string_view>

namespace manaclub::game
{
	namespace
	{
		bool contains_icase(std::string_view haystack, std::string_view needle) noexcept
		{
			if (needle.empty() || needle.size() > haystack.size())
			{
				return false;
			}
			for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i)
			{
				bool match = true;
				for (std::size_t j = 0; j < needle.size(); ++j)
				{
					const unsigned char a = static_cast<unsigned char>(haystack[i + j]);
					const unsigned char b = static_cast<unsigned char>(needle[j]);
					if (std::tolower(a) != std::tolower(b))
					{
						match = false;
						break;
					}
				}
				if (match)
				{
					return true;
				}
			}
			return false;
		}

		bool is_transient_context_error(std::string_view msg) noexcept
		{
			return contains_icase(msg, "context is lost") ||
				contains_icase(msg, "device lost") ||
				contains_icase(msg, "device_lost") ||
				contains_icase(msg, "device removed") ||
				contains_icase(msg, "HRESULT 887A0005") ||
				contains_icase(msg, "HRESULT 887A0007");
		}
	}

	void PostFxController::reset() noexcept
	{
		this->lcd_material_ = {};
		this->lcd_attempted_ = false;
		this->has_synced_ = false;
		this->requested_filter_ = world::DisplayFilter::off;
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
		if (labrador::handheld_lcd.kind == labrador::MaterialKind::null)
		{
			this->lcd_attempted_ = true;
			return false;
		}
		try
		{
			const labrador::MaterialHandle handle = renderer.add_material(labrador::handheld_lcd);
			if (handle.valid())
			{
				this->lcd_material_ = handle;
				return true;
			}
			this->lcd_attempted_ = true;
			return false;
		}
		catch (const std::invalid_argument&)
		{
			this->lcd_material_ = {};
			this->lcd_attempted_ = true;
			return false;
		}
		catch (const std::logic_error&)
		{
			// Precondition failure (e.g., before create_device or inside an
			// open frame); allow retry on a subsequent sync().
			this->lcd_material_ = {};
			return false;
		}
		catch (const std::exception& err)
		{
			this->lcd_material_ = {};
			if (!is_transient_context_error(err.what()))
			{
				this->lcd_attempted_ = true;
			}
			return false;
		}
		catch (...)
		{
			this->lcd_material_ = {};
			this->lcd_attempted_ = true;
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
		if (!std::isfinite(back_buffer_size.x) || !std::isfinite(back_buffer_size.y) ||
			!(back_buffer_size.x > 0.0f) || !(back_buffer_size.y > 0.0f) ||
			!std::isfinite(view.viewport.x) || !std::isfinite(view.viewport.y) ||
			!std::isfinite(view.viewport.width) || !std::isfinite(view.viewport.height) ||
			!(view.viewport.width > 0.0f) || !(view.viewport.height > 0.0f))
		{
			return;
		}

		const float fallback_scale = static_cast<float>(std::max(1, view.integer_scale));
		const float effective_scale = (std::isfinite(view.effective_scale) && view.effective_scale > 0.0f)
			? view.effective_scale
			: fallback_scale;

		const bool lcd_allowed = (filter == world::DisplayFilter::lcd) &&
			!(this->lcd_attempted_ && !this->lcd_material_.valid());
		const world::DisplayFilter expected_active =
			lcd_allowed ? world::DisplayFilter::lcd
			: (filter == world::DisplayFilter::crt) ? world::DisplayFilter::crt
			: world::DisplayFilter::off;

		const bool changed =
			!this->has_synced_ ||
			filter != this->requested_filter_ ||
			expected_active != this->active_filter_ ||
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

		const float vp_x = view.viewport.x;
		const float vp_y = view.viewport.y;
		const float vp_w = view.viewport.width;
		const float vp_h = view.viewport.height;

		auto commit_cache = [&](world::DisplayFilter active,
			std::optional<labrador::CrtSettings> crt) noexcept
		{
			this->has_synced_ = true;
			this->requested_filter_ = filter;
			this->active_filter_ = active;
			this->active_crt_ = crt;
			this->last_viewport_ = view.viewport;
			this->last_bb_size_ = back_buffer_size;
			this->last_effective_scale_ = effective_scale;
		};

		auto handle_renderer_error = [&](const std::exception* err) noexcept -> bool
		{
			// Renderer state may have changed partially; force retry on next sync().
			this->has_synced_ = false;
			this->active_crt_.reset();
			this->active_filter_ = world::DisplayFilter::off;
			return err != nullptr && is_transient_context_error(err->what());
		};

		auto disable_post_effects = [&]() -> bool
		{
			try
			{
				renderer->set_post_effects({});
				return true;
			}
			catch (const std::exception& err)
			{
				if (handle_renderer_error(&err))
				{
					return false;
				}
				throw;
			}
			catch (...)
			{
				(void)handle_renderer_error(nullptr);
				throw;
			}
		};

		if (filter == world::DisplayFilter::lcd)
		{
			if (this->ensure_lcd_material(*renderer))
			{
				labrador::PostValues values;
				values.set_slot(0, vp_x, vp_y, vp_w, vp_h);
				values.set_slot(1,
					std::max(1.0f, effective_scale),
					0.55f, // grid strength
					0.45f, // warmth
					0.20f  // vignette
				);
				try
				{
					renderer->set_post_material(this->lcd_material_);
					renderer->set_post_values(this->lcd_material_, values);
				}
				catch (const std::exception& err)
				{
					if (handle_renderer_error(&err))
					{
						return;
					}
					throw;
				}
				catch (...)
				{
					(void)handle_renderer_error(nullptr);
					throw;
				}
				commit_cache(world::DisplayFilter::lcd, std::nullopt);
				return;
			}
			// Fallback cleanly if null backend or material unavailable.
			if (!disable_post_effects())
			{
				return;
			}
			commit_cache(world::DisplayFilter::off, std::nullopt);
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

			// Validate and pack before mutating renderer state.
			const labrador::PostValues crt_params =
				labrador::crt_values(crt, back_buffer_size);
			const std::array<labrador::PostEffect, 1> chain = { labrador::PostEffect::crt };
			try
			{
				renderer->set_post_effects(chain);
				renderer->set_post_values(labrador::PostEffect::crt, crt_params);
			}
			catch (const std::exception& err)
			{
				if (handle_renderer_error(&err))
				{
					return;
				}
				throw;
			}
			catch (...)
			{
				(void)handle_renderer_error(nullptr);
				throw;
			}
			commit_cache(world::DisplayFilter::crt, crt);
			return;
		}

		if (!disable_post_effects())
		{
			return;
		}
		commit_cache(world::DisplayFilter::off, std::nullopt);
	}

	bool PostFxController::needs_retry(world::DisplayFilter requested) const noexcept
	{
		if (!this->has_synced_)
		{
			return true;
		}
		if (requested == world::DisplayFilter::lcd)
		{
			return !this->lcd_attempted_ && this->active_filter_ != world::DisplayFilter::lcd;
		}
		return this->active_filter_ != requested;
	}

	labrador::Vector2F PostFxController::unwarp_screen_point(
		const labrador::Vector2F& screen_px) const noexcept
	{
		if (!this->active_crt_.has_value())
		{
			return screen_px;
		}
		const auto unwarped = labrador::crt_source_position(*this->active_crt_, screen_px);
		if (unwarped.has_value())
		{
			return *unwarped;
		}
		// Finite out-of-viewport sentinel so black past_tube bezel taps (and
		// non-finite inputs) do not map onto edge UI controls or overflow std::lround.
		return labrador::Vector2F(
			std::max(-1000000.0f, std::min(0.0f, this->active_crt_->screen.x) - 100000.0f),
			std::max(-1000000.0f, std::min(0.0f, this->active_crt_->screen.y) - 100000.0f));
	}
}
