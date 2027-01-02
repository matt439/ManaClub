#include "game/screen_transition.h"

#include "engine/math/rectanglef.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace manaclub::game
{
namespace
{
	constexpr std::array<std::uint8_t, 16> bayer4x4 = {
		0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5,
	};

	float quantize_retro_alpha(float raw_alpha) noexcept
	{
		const float clamped = std::clamp(raw_alpha, 0.0f, 1.0f);
		return std::round(clamped * 4.0f) * 0.25f;
	}
} // namespace

void ScreenTransition::start_fade_in(const labrador::Colour& colour, float duration,
									 bool reduce_motion, TransitionStyle style) noexcept
{
	this->colour_ = colour;
	this->style_ = style;
	this->finished_fade_out_ = false;
	if (reduce_motion || !(duration > 0.0f) || !std::isfinite(duration))
	{
		this->mode_ = Mode::none;
		this->elapsed_ = 0.0f;
		this->duration_ = 0.0f;
		return;
	}
	this->mode_ = Mode::fade_in;
	this->elapsed_ = 0.0f;
	this->duration_ = duration;
}

void ScreenTransition::start_fade_out(const labrador::Colour& colour, float duration,
									  bool reduce_motion, TransitionStyle style) noexcept
{
	this->colour_ = colour;
	this->style_ = style;
	if (reduce_motion || !(duration > 0.0f) || !std::isfinite(duration))
	{
		this->mode_ = Mode::none;
		this->elapsed_ = 0.0f;
		this->duration_ = 0.0f;
		this->finished_fade_out_ = true;
		return;
	}
	this->mode_ = Mode::fade_out;
	this->elapsed_ = 0.0f;
	this->duration_ = duration;
	this->finished_fade_out_ = false;
}

void ScreenTransition::clear() noexcept
{
	this->mode_ = Mode::none;
	this->elapsed_ = 0.0f;
	this->duration_ = 0.0f;
	this->finished_fade_out_ = false;
}

void ScreenTransition::update(float dt, bool reduce_motion) noexcept
{
	if (this->mode_ == Mode::none)
	{
		return;
	}
	if (reduce_motion)
	{
		if (this->mode_ == Mode::fade_out)
		{
			this->finished_fade_out_ = true;
		}
		this->mode_ = Mode::none;
		this->elapsed_ = 0.0f;
		this->duration_ = 0.0f;
		return;
	}
	if (this->mode_ == Mode::hold_out)
	{
		return;
	}
	if (!(dt > 0.0f) || !std::isfinite(dt))
	{
		return;
	}

	this->elapsed_ += dt;
	if (this->elapsed_ >= this->duration_)
	{
		if (this->mode_ == Mode::fade_out)
		{
			this->mode_ = Mode::hold_out;
			this->elapsed_ = this->duration_;
			this->finished_fade_out_ = true;
		}
		else
		{
			this->mode_ = Mode::none;
			this->elapsed_ = 0.0f;
			this->duration_ = 0.0f;
		}
	}
}

bool ScreenTransition::active() const noexcept
{
	return this->mode_ == Mode::fade_in || this->mode_ == Mode::fade_out;
}

bool ScreenTransition::is_fading_out() const noexcept
{
	return this->mode_ == Mode::fade_out;
}

bool ScreenTransition::finished_fade_out() const noexcept
{
	return this->finished_fade_out_;
}

bool ScreenTransition::consume_finished_fade_out() noexcept
{
	const bool was_finished = this->finished_fade_out_;
	this->finished_fade_out_ = false;
	if (this->mode_ == Mode::hold_out)
	{
		this->mode_ = Mode::none;
		this->elapsed_ = 0.0f;
		this->duration_ = 0.0f;
	}
	return was_finished;
}

float ScreenTransition::raw_progress() const noexcept
{
	switch (this->mode_)
	{
	case Mode::none:
		return 0.0f;
	case Mode::hold_out:
		return 1.0f;
	case Mode::fade_in:
		if (!(this->duration_ > 0.0f))
		{
			return 0.0f;
		}
		return std::clamp(1.0f - (this->elapsed_ / this->duration_), 0.0f, 1.0f);
	case Mode::fade_out:
		if (!(this->duration_ > 0.0f))
		{
			return 1.0f;
		}
		return std::clamp(this->elapsed_ / this->duration_, 0.0f, 1.0f);
	}
	return 0.0f;
}

float ScreenTransition::alpha() const noexcept
{
	switch (this->mode_)
	{
	case Mode::none:
		return 0.0f;
	case Mode::hold_out:
		return 1.0f;
	case Mode::fade_in:
	case Mode::fade_out:
		return quantize_retro_alpha(this->raw_progress());
	}
	return 0.0f;
}

void ScreenTransition::draw(labrador::DrawList& list, float width, float height,
							bool reduce_motion) const
{
	if (reduce_motion || !(width > 0.0f) || !(height > 0.0f))
	{
		return;
	}
	if (this->style_ == TransitionStyle::fade)
	{
		const float a = this->alpha();
		if (a <= 0.0f)
		{
			return;
		}
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, width, height),
					   this->colour_.premultiplied(this->colour_.a * a));
		return;
	}

	const float cov = this->raw_progress();
	if (cov <= 0.0f)
	{
		return;
	}
	const int threshold = static_cast<int>(std::lround(cov * 16.0f));
	if (threshold <= 0)
	{
		return;
	}
	const labrador::Colour draw_col = this->colour_.premultiplied(this->colour_.a);
	if (threshold >= 16)
	{
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, width, height), draw_col);
		return;
	}

	constexpr float tile = 8.0f;
	const int cols = static_cast<int>(std::ceil(width / tile));
	const int rows = static_cast<int>(std::ceil(height / tile));
	for (int r = 0; r < rows; ++r)
	{
		const float y = static_cast<float>(r) * tile;
		const float h = std::min(tile, height - y);
		const std::size_t row_off = static_cast<std::size_t>(r & 3) * 4u;
		int run_start = -1;
		for (int c = 0; c <= cols; ++c)
		{
			const bool filled =
				(c < cols) &&
				(static_cast<int>(bayer4x4[row_off + static_cast<std::size_t>(c & 3)]) < threshold);
			if (filled && run_start < 0)
			{
				run_start = c;
			}
			else if (!filled && run_start >= 0)
			{
				const float x = static_cast<float>(run_start) * tile;
				const float w = std::min(static_cast<float>(c - run_start) * tile, width - x);
				list.draw_rect(labrador::RectangleF(x, y, w, h), draw_col);
				run_start = -1;
			}
		}
	}
}
} // namespace manaclub::game
