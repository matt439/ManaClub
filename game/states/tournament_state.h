#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "world/tournament.h"

#include <memory>
#include <string>

namespace manaclub::game
{
	class TournamentState final : public labrador::State
	{
	public:
		explicit TournamentState(std::shared_ptr<GameSession> session);

		void init() override;
		void on_resume() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		void refresh_view();
		void start_new_cup();
		void launch_current_round();
		void open_prize_pack();

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		bool has_active_cup_ = false;
		world::TournamentBracket bracket_;
		std::string toast_text_;
		float toast_timer_ = 0.0f;
		float anim_time_ = 0.0f;
	};
}
