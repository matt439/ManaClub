#pragma once

#include "engine/render/colour.h"
#include "engine/render/renderer.h"

namespace manaclub::game
{
	// Lightweight retro handheld screen fade transition helper.
	// Quantizes opacity into crisp 4-step handheld levels (0, 0.25, 0.5, 0.75, 1.0)
	// and automatically suppresses visual fading when reduce_motion is enabled.
	class ScreenTransition
	{
	public:
		void start_fade_in(
			const labrador::Colour& colour,
			float duration = 0.15f,
			bool reduce_motion = false) noexcept;

		void start_fade_out(
			const labrador::Colour& colour,
			float duration = 0.15f,
			bool reduce_motion = false) noexcept;

		void clear() noexcept;
		void update(float dt, bool reduce_motion) noexcept;

		bool active() const noexcept;
		bool is_fading_out() const noexcept;
		bool finished_fade_out() const noexcept;
		bool consume_finished_fade_out() noexcept;

		float alpha() const noexcept;

		void draw(
			labrador::DrawList& list,
			float width,
			float height,
			bool reduce_motion) const;

	private:
		enum class Mode
		{
			none,
			fade_in,
			fade_out,
			hold_out,
		};

		Mode mode_ = Mode::none;
		labrador::Colour colour_ = labrador::Colour::black;
		float elapsed_ = 0.0f;
		float duration_ = 0.15f;
		bool finished_fade_out_ = false;
	};
}
