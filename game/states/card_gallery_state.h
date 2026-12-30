#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/ui_theme.h"
#include "world/pack.h"

#include <cstddef>
#include <string>

namespace manaclub::game
{
	class CardGalleryState final : public labrador::State
	{
	public:
		CardGalleryState(
			labrador::Application* app,
			const world::PackData* pack,
			PaletteColours palette);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		void refresh_view();
		void step_card(int delta);
		void update_cached_card_text();

		labrador::Application* app_ = nullptr;
		const world::PackData* pack_ = nullptr;
		PaletteColours palette_;
		labrador::FontHandle title_font_;
		labrador::FontHandle mono_font_;
		labrador::FontHandle small_font_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		PointerTracker pointer_;

		std::size_t card_index_ = 0;
		std::string counter_line_;
		std::string wrapped_rules_;
		std::string wrapped_flavor_;
	};
}
