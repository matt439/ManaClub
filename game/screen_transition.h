#pragma once

#include "engine/render/colour.h"
#include "engine/render/renderer.h"

#include <cstdint>

namespace manaclub::game
{
enum class TransitionStyle : std::uint8_t
{
	fade,
	bayer_dither,
};

// Lightweight retro handheld screen transition helper.
// Supports quantized 4-step alpha fades and row-merged 4x4 Bayer ordered dither
// tiles (8x8 logical px), automatically suppressed when reduce_motion is enabled.
class ScreenTransition
{
public:
	void start_fade_in(const labrador::Colour& colour, float duration = 0.15f,
					   bool reduce_motion = false,
					   TransitionStyle style = TransitionStyle::bayer_dither) noexcept;

	void start_fade_out(const labrador::Colour& colour, float duration = 0.15f,
						bool reduce_motion = false,
						TransitionStyle style = TransitionStyle::bayer_dither) noexcept;

	void set_style(TransitionStyle style) noexcept
	{
		this->style_ = style;
	}
	TransitionStyle style() const noexcept
	{
		return this->style_;
	}

	void clear() noexcept;
	void update(float dt, bool reduce_motion) noexcept;

	bool active() const noexcept;
	bool is_fading_out() const noexcept;
	bool finished_fade_out() const noexcept;
	bool consume_finished_fade_out() noexcept;

	float alpha() const noexcept;

	void draw(labrador::DrawList& list, float width, float height, bool reduce_motion) const;

private:
	enum class Mode
	{
		none,
		fade_in,
		fade_out,
		hold_out,
	};

	float raw_progress() const noexcept;

	Mode mode_ = Mode::none;
	TransitionStyle style_ = TransitionStyle::bayer_dither;
	labrador::Colour colour_ = labrador::Colour::black;
	float elapsed_ = 0.0f;
	float duration_ = 0.15f;
	bool finished_fade_out_ = false;
};
} // namespace manaclub::game
