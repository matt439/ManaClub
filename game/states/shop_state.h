#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"

#include <cstddef>
#include <memory>
#include <string>

namespace manaclub::game
{
	class ShopState final : public labrador::State
	{
	public:
		explicit ShopState(std::shared_ptr<GameSession> session);

		void init() override;
		void on_resume() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		void refresh_view();
		std::size_t items_per_page() const noexcept;
		std::size_t total_pages() const noexcept;
		void clamp_page() noexcept;
		void step_page(int delta);
		void open_free_bonus_booster();
		void buy_booster(std::size_t booster_index);
		void show_toast(std::string message);

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		PointerTracker pointer_;

		std::size_t page_ = 0;
		float pulse_time_ = 0.0f;
		std::string toast_text_;
		float toast_timer_ = 0.0f;
	};
}
