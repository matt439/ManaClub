#include "game/post_fx.h"

#include "materials/handheld_lcd.h"
#include "world/pack.h"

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
		return contains_icase(msg, "context is lost") || contains_icase(msg, "device lost") ||
			   contains_icase(msg, "device_lost") || contains_icase(msg, "device removed") ||
			   contains_icase(msg, "HRESULT 887A0005") || contains_icase(msg, "HRESULT 887A0007");
	}

	float clamp01_finite(float v, float fallback = 0.0f) noexcept
	{
		return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : fallback;
	}

	float clamp_range_finite(float v, float lo, float hi, float fallback) noexcept
	{
		return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
	}

	bool parse_hex_rgb(std::string_view hex, std::array<float, 3>& out_rgb) noexcept
	{
		if (!hex.empty() && hex.front() == '#')
		{
			hex.remove_prefix(1);
		}
		if (hex.size() != 6 && hex.size() != 8)
		{
			return false;
		}
		auto hex_digit = [](char ch) noexcept -> int
		{
			if (ch >= '0' && ch <= '9')
			{
				return ch - '0';
			}
			if (ch >= 'a' && ch <= 'f')
			{
				return 10 + (ch - 'a');
			}
			if (ch >= 'A' && ch <= 'F')
			{
				return 10 + (ch - 'A');
			}
			return -1;
		};
		for (std::size_t i = 0; i < 3; ++i)
		{
			const int hi = hex_digit(hex[i * 2]);
			const int lo = hex_digit(hex[i * 2 + 1]);
			if (hi < 0 || lo < 0)
			{
				return false;
			}
			out_rgb[i] = static_cast<float>(hi * 16 + lo) / 255.0f;
		}
		return true;
	}

	MoodParams sanitize_mood(const MoodParams& mood)
	{
		MoodParams out = mood;
		out.strength = clamp01_finite(mood.strength, 0.0f);
		out.quantize_levels = (mood.quantize_levels >= 2) ? std::min(mood.quantize_levels, 64) : 0;
		out.dither_strength = clamp01_finite(mood.dither_strength, 0.0f);
		out.contrast = clamp_range_finite(mood.contrast, 0.25f, 2.5f, 1.0f);
		out.saturation = clamp_range_finite(mood.saturation, 0.0f, 2.5f, 1.0f);
		for (std::size_t i = 0; i < 3; ++i)
		{
			out.shadow[i] = clamp01_finite(mood.shadow[i], 0.0f);
			out.mid_dark[i] = clamp01_finite(mood.mid_dark[i], 0.25f);
			out.mid_light[i] = clamp01_finite(mood.mid_light[i], 0.65f);
			out.highlight[i] = clamp01_finite(mood.highlight[i], 1.0f);
		}
		out.accent_preserve = clamp01_finite(mood.accent_preserve, 0.65f);
		return out;
	}
} // namespace

const std::array<MoodParams, 6>& builtin_mood_presets() noexcept
{
	static const std::array<MoodParams, 6> presets = {{
		MoodParams{
			.id = "neutral",
			.name = "Neutral",
			.strength = 0.0f,
			.quantize_levels = 0,
			.dither_strength = 0.0f,
			.contrast = 1.0f,
			.saturation = 1.0f,
			.shadow = {0.04f, 0.04f, 0.06f},
			.mid_dark = {0.25f, 0.24f, 0.30f},
			.mid_light = {0.62f, 0.60f, 0.66f},
			.highlight = {0.96f, 0.95f, 0.94f},
			.accent_preserve = 0.65f,
		},
		MoodParams{
			.id = "dusk_warm",
			.name = "Dusk Warm",
			.strength = 0.35f,
			.quantize_levels = 0,
			.dither_strength = 0.0f,
			.contrast = 1.05f,
			.saturation = 1.06f,
			.shadow = {0.11f, 0.06f, 0.14f},
			.mid_dark = {0.39f, 0.22f, 0.26f},
			.mid_light = {0.82f, 0.56f, 0.38f},
			.highlight = {1.00f, 0.92f, 0.76f},
			.accent_preserve = 0.72f,
		},
		MoodParams{
			.id = "crimson_tension",
			.name = "Crimson Tension",
			.strength = 0.38f,
			.quantize_levels = 0,
			.dither_strength = 0.0f,
			.contrast = 1.12f,
			.saturation = 0.92f,
			.shadow = {0.09f, 0.02f, 0.05f},
			.mid_dark = {0.38f, 0.09f, 0.14f},
			.mid_light = {0.74f, 0.30f, 0.32f},
			.highlight = {0.99f, 0.84f, 0.82f},
			.accent_preserve = 0.75f,
		},
		MoodParams{
			.id = "astral_spire",
			.name = "Astral Spire",
			.strength = 0.40f,
			.quantize_levels = 0,
			.dither_strength = 0.0f,
			.contrast = 1.08f,
			.saturation = 1.02f,
			.shadow = {0.05f, 0.06f, 0.16f},
			.mid_dark = {0.17f, 0.22f, 0.44f},
			.mid_light = {0.42f, 0.62f, 0.82f},
			.highlight = {0.88f, 0.95f, 1.00f},
			.accent_preserve = 0.70f,
		},
		MoodParams{
			.id = "pocket_green",
			.name = "Pocket Green",
			.strength = 0.85f,
			.quantize_levels = 4,
			.dither_strength = 0.35f,
			.contrast = 1.14f,
			.saturation = 0.15f,
			.shadow = {0.06f, 0.18f, 0.06f},
			.mid_dark = {0.19f, 0.38f, 0.19f},
			.mid_light = {0.55f, 0.67f, 0.06f},
			.highlight = {0.61f, 0.74f, 0.06f},
			.accent_preserve = 0.25f,
		},
		MoodParams{
			.id = "midnight_noir",
			.name = "Midnight Noir",
			.strength = 0.65f,
			.quantize_levels = 8,
			.dither_strength = 0.20f,
			.contrast = 1.22f,
			.saturation = 0.25f,
			.shadow = {0.03f, 0.04f, 0.07f},
			.mid_dark = {0.17f, 0.20f, 0.26f},
			.mid_light = {0.56f, 0.60f, 0.68f},
			.highlight = {0.94f, 0.94f, 0.90f},
			.accent_preserve = 0.80f,
		},
	}};
	return presets;
}

MoodParams resolve_mood_params(const world::PackData* pack, std::string_view mood_id,
							   bool high_contrast)
{
	const auto& presets = builtin_mood_presets();
	if (high_contrast || mood_id.empty() || mood_id == "neutral")
	{
		return presets[0];
	}
	if (pack != nullptr)
	{
		if (const world::MoodThemeDef* theme = world::find_mood(*pack, mood_id); theme != nullptr)
		{
			MoodParams resolved = presets[0];
			resolved.id = theme->id;
			resolved.name = theme->name;
			resolved.strength = theme->strength;
			resolved.quantize_levels = theme->quantize_levels;
			resolved.dither_strength = theme->dither_strength;
			resolved.contrast = theme->contrast;
			resolved.saturation = theme->saturation;
			resolved.accent_preserve = theme->accent_preserve;
			(void)parse_hex_rgb(theme->shadow_hex, resolved.shadow);
			(void)parse_hex_rgb(theme->mid_dark_hex, resolved.mid_dark);
			(void)parse_hex_rgb(theme->mid_light_hex, resolved.mid_light);
			(void)parse_hex_rgb(theme->highlight_hex, resolved.highlight);
			return sanitize_mood(resolved);
		}
	}
	for (const MoodParams& preset : presets)
	{
		if (preset.id == mood_id)
		{
			return preset;
		}
	}
	return presets[0];
}

void PostFxController::reset() noexcept
{
	this->lcd_material_ = {};
	this->lcd_attempted_ = false;
	this->has_synced_ = false;
	this->last_mood_active_ = false;
	this->requested_filter_ = world::DisplayFilter::off;
	this->active_filter_ = world::DisplayFilter::off;
	this->active_crt_.reset();
	this->last_mood_ = {};
	this->last_viewport_ = labrador::Viewport();
	this->last_bb_size_ = {0.0f, 0.0f};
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

void PostFxController::sync(labrador::Renderer* renderer, world::DisplayFilter filter,
							const PortraitView& view, const labrador::Vector2F& back_buffer_size,
							const MoodParams& mood)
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
	const float effective_scale =
		(std::isfinite(view.effective_scale) && view.effective_scale > 0.0f) ? view.effective_scale
																			 : fallback_scale;

	const MoodParams clean_mood = sanitize_mood(mood);
	const bool mood_requested = clean_mood.active();
	const bool using_lcd_material = (filter == world::DisplayFilter::lcd) ||
									(filter == world::DisplayFilter::off && mood_requested);
	const bool lcd_allowed =
		using_lcd_material && !(this->lcd_attempted_ && !this->lcd_material_.valid());
	const world::DisplayFilter expected_active =
		(filter == world::DisplayFilter::lcd && lcd_allowed) ? world::DisplayFilter::lcd
		: (filter == world::DisplayFilter::crt)				 ? world::DisplayFilter::crt
															 : world::DisplayFilter::off;
	const bool expected_mood_active =
		mood_requested && (filter != world::DisplayFilter::crt) && lcd_allowed;

	const bool mood_changed = expected_mood_active != this->last_mood_active_ ||
							  (expected_mood_active && clean_mood != this->last_mood_);

	const bool changed = !this->has_synced_ || filter != this->requested_filter_ ||
						 expected_active != this->active_filter_ || mood_changed ||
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

	auto commit_cache = [&](world::DisplayFilter active, std::optional<labrador::CrtSettings> crt,
							bool mood_is_active) noexcept
	{
		this->has_synced_ = true;
		this->last_mood_active_ = mood_is_active;
		this->requested_filter_ = filter;
		this->active_filter_ = active;
		this->active_crt_ = crt;
		this->last_mood_ = mood_is_active ? clean_mood : MoodParams{};
		this->last_viewport_ = view.viewport;
		this->last_bb_size_ = back_buffer_size;
		this->last_effective_scale_ = effective_scale;
	};

	auto handle_renderer_error = [&](const std::exception* err) noexcept -> bool
	{
		// Renderer state may have changed partially; force retry on next sync().
		this->has_synced_ = false;
		this->last_mood_active_ = false;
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

	if (using_lcd_material)
	{
		if (this->ensure_lcd_material(*renderer))
		{
			labrador::PostValues values;
			values.set_slot(0, vp_x, vp_y, vp_w, vp_h);
			if (filter == world::DisplayFilter::lcd)
			{
				values.set_slot(1, std::max(1.0f, effective_scale),
								0.55f, // grid strength
								0.45f, // warmth
								0.20f  // vignette
				);
			}
			else
			{
				// DisplayFilter::off + mood active: disable all LCD terms while keeping
				// the real effective_scale >= 1.0f for 4x4 Bayer ordered dither cells.
				values.set_slot(1, std::max(1.0f, effective_scale), 0.0f, 0.0f, 0.0f);
			}
			if (mood_requested)
			{
				values.set_slot(2, clean_mood.strength,
								static_cast<float>(clean_mood.quantize_levels), clean_mood.contrast,
								clean_mood.saturation);
				values.set_slot(3, clean_mood.shadow[0], clean_mood.shadow[1], clean_mood.shadow[2],
								0.0f);
				values.set_slot(4, clean_mood.mid_dark[0], clean_mood.mid_dark[1],
								clean_mood.mid_dark[2], 0.0f);
				values.set_slot(5, clean_mood.mid_light[0], clean_mood.mid_light[1],
								clean_mood.mid_light[2], 0.0f);
				values.set_slot(6, clean_mood.highlight[0], clean_mood.highlight[1],
								clean_mood.highlight[2], clean_mood.dither_strength);
				values.set_slot(7, clean_mood.accent_preserve, 0.0f, 0.0f, 0.0f);
			}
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
			commit_cache(filter == world::DisplayFilter::lcd ? world::DisplayFilter::lcd
															 : world::DisplayFilter::off,
						 std::nullopt, mood_requested);
			return;
		}
		// Fallback cleanly if null backend or material unavailable.
		if (!disable_post_effects())
		{
			return;
		}
		commit_cache(world::DisplayFilter::off, std::nullopt, false);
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
			crt.scanline_count = std::max(8.0f, std::min(120.0f, std::floor(vp_h / 4.5f)));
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
		const labrador::PostValues crt_params = labrador::crt_values(crt, back_buffer_size);
		const std::array<labrador::PostEffect, 1> chain = {labrador::PostEffect::crt};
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
		commit_cache(world::DisplayFilter::crt, crt, false);
		return;
	}

	if (!disable_post_effects())
	{
		return;
	}
	commit_cache(world::DisplayFilter::off, std::nullopt, false);
}

bool PostFxController::needs_retry(world::DisplayFilter requested,
								   bool mood_requested) const noexcept
{
	if (!this->has_synced_)
	{
		return true;
	}
	if (requested == world::DisplayFilter::lcd ||
		(requested == world::DisplayFilter::off && mood_requested))
	{
		const bool filter_mismatch = (this->active_filter_ != requested);
		const bool mood_mismatch = mood_requested && !this->last_mood_active_;
		return !this->lcd_attempted_ && (filter_mismatch || mood_mismatch);
	}
	return this->active_filter_ != requested;
}

labrador::Vector2F
PostFxController::unwarp_screen_point(const labrador::Vector2F& screen_px) const noexcept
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
} // namespace manaclub::game
