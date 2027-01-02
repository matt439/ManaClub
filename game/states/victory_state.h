#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"

#include <cstdint>
#include <memory>

namespace manaclub::game
{
class VictoryState final : public labrador::State
{
public:
	explicit VictoryState(std::shared_ptr<GameSession> session);

	void init() override;
	void on_activated() override;
	void on_deactivated() override;
	void update(float dt) override;
	void draw(labrador::Renderer& renderer) const override;
	void on_window_size_changed(int width, int height) override;

private:
	void refresh_view();

	std::shared_ptr<GameSession> session_;
	labrador::Viewport viewport_;
	labrador::Camera camera_ = labrador::Camera::default_camera;
	float view_height_ = logical_height;
	PointerTracker pointer_;
	float anim_time_ = 0.0f;
	int focus_index_ = 0; // 0 = ENTER MASTER LEAGUE (when available), 1 = CONTINUE
	std::uint64_t last_reload_generation_ = 0;
};
} // namespace manaclub::game
