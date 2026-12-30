#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/colour.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "world/pack.h"

#include <cstddef>
#include <string>

namespace manaclub::game
{
	// Portrait-first (288x512) landing state that loads the active pack,
	// applies its 256-color palette theme, and lets the player browse cards
	// with keyboard, mouse, touch, or gamepad.
	class TitleState final : public labrador::State
	{
	public:
		explicit TitleState(labrador::Application* app);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		struct PaletteColours
		{
			labrador::Colour bg = labrador::Colour(20, 24, 36);
			labrador::Colour panel = labrador::Colour(34, 41, 59);
			labrador::Colour border = labrador::Colour(104, 122, 156);
			labrador::Colour accent = labrador::Colour(242, 193, 78);
			labrador::Colour text = labrador::Colour(244, 241, 234);
		};

		void refresh_view();
		void step_card(int delta);
		void update_cached_card_text();

		labrador::Application* app_ = nullptr;
		labrador::FontHandle title_font_;
		labrador::FontHandle mono_font_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;

		world::PackData pack_;
		PaletteColours palette_;
		std::size_t card_index_ = 0;

		std::string card_header_line_;
		std::string card_meta_line_;
		std::string card_wrapped_rules_;
		std::string card_counter_line_;
		std::string stats_line_;
		std::string pack_summary_line_;
	};
}
