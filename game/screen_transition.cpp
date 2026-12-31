#include "game/screen_transition.h"

#include "engine/math/rectanglef.h"

#include <algorithm>
#include <cmath>

namespace manaclub::game
{
	namespace
	{
		float quantize_retro_alpha(float raw_alpha) noexcept
		{
			const float clamped = std::clamp(raw_alpha, 0.0f, 1.0f);
			return std::round(clamped * 4.0f) * 0.25f;
		}
	}

	void ScreenTransition::start_fade_in(
		const labrador::Colour& colour,
		float duration,
		bool reduce_motion) noexcept
	{
		this->colour_ = colour;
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

	void ScreenTransition::start_fade_out(
		const labrador::Colour& colour,
		float duration,
		bool reduce_motion) noexcept
	{
		this->colour_ = colour;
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

	float ScreenTransition::alpha() const noexcept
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
			return quantize_retro_alpha(1.0f - (this->elapsed_ / this->duration_));
		case Mode::fade_out:
			if (!(this->duration_ > 0.0f))
			{
				return 1.0f;
			}
			return quantize_retro_alpha(this->elapsed_ / this->duration_);
		}
		return 0.0f;
	}

	void ScreenTransition::draw(
		labrador::DrawList& list,
		float width,
		float height,
		bool reduce_motion) const
	{
		if (reduce_motion || !(width > 0.0f) || !(height > 0.0f))
		{
			return;
		}
		const float a = this->alpha();
		if (a <= 0.0f)
		{
			return;
		}
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, width, height),
			this->colour_.premultiplied(this->colour_.a * a));
	}
}
