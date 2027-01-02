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
#include <string>

namespace manaclub::game
{
class BountyBoardState final : public labrador::State
{
public:
	explicit BountyBoardState(std::shared_ptr<GameSession> session);

	void init() override;
	void on_resume() override;
	void on_activated() override;
	void on_deactivated() override;
	void update(float dt) override;
	void draw(labrador::Renderer& renderer) const override;
	void on_window_size_changed(int width, int height) override;

private:
	enum class BoardTab : std::uint8_t
	{
		bounties,
		missions,
	};

	void refresh_view();
	void ensure_bounties_ready();
	void clamp_selection() noexcept;
	void set_tab(BoardTab tab);
	void step_selection(int delta);
	void step_mission_page(int delta);
	std::size_t total_mission_pages() const noexcept;
	void claim_slot(std::size_t slot_index);
	void claim_all();
	void reroll_slot(std::size_t slot_index);
	void inspect_mission_slot(std::size_t visible_index);
	void apply_mission_choice(std::size_t visible_index, std::size_t choice_index);
	std::string describe_bounty_slot(std::size_t slot_index) const;
	std::string describe_mission_slot(std::size_t visible_index) const;
	void announce_focus() const;
	void show_toast(std::string message, bool is_success);

	void draw_bounties_tab(labrador::DrawList& list, const labrador::RenderResources& resources,
						   const PaletteColours& pal, float eh) const;
	void draw_missions_tab(labrador::DrawList& list, const labrador::RenderResources& resources,
						   const PaletteColours& pal, float eh) const;

	std::shared_ptr<GameSession> session_;
	labrador::Viewport viewport_;
	labrador::Camera camera_ = labrador::Camera::default_camera;
	float view_height_ = logical_height;
	PointerTracker pointer_;

	BoardTab tab_ = BoardTab::bounties;
	std::size_t selected_slot_ = 0;
	std::size_t selected_mission_ = 0;
	std::size_t mission_page_ = 0;
	std::size_t choice_focus_ = 0;
	std::string toast_text_;
	float toast_timer_ = 0.0f;
	bool toast_is_success_ = false;
	float anim_time_ = 0.0f;
	std::uint64_t last_reload_generation_ = 0;
};
} // namespace manaclub::game
