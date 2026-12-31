#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"

#include <memory>
#include <string>

namespace manaclub::game
{
	class TitleState final : public labrador::State
	{
	public:
		TitleState(labrador::Application* app, bool enable_saves);
		explicit TitleState(std::shared_ptr<GameSession> session);

		void init() override;
		void on_resume() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		void refresh_view();
		void open_overwrite_modal();
		void enter_starter_picker();
		void enter_club_hall();
		void enter_tutorial();
		void open_settings();

		labrador::Application* app_ = nullptr;
		bool enable_saves_ = true;
		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		bool confirm_overwrite_ = false;
		std::string overwrite_message_;
		float anim_time_ = 0.0f;
	};
}
