#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace manaclub::game
{
	class ProfileState final : public labrador::State
	{
	public:
		explicit ProfileState(std::shared_ptr<GameSession> session);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class Tab : std::uint8_t
		{
			stats,
			achievements,
		};

		void refresh_view();
		void set_tab(Tab tab);
		void step_ach_page(int delta);
		std::size_t ach_total_pages() const noexcept;

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;
		Tab active_tab_ = Tab::stats;
		std::size_t ach_page_ = 0;
		bool played_ach_fanfare_ = false;
		std::size_t focus_index_ = 0; // 0 = STATS tab, 1 = ACHIEVEMENTS tab, (2=prev,3=next on ach), last = BACK
		float anim_time_ = 0.0f;
	};
}
