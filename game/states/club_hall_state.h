#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

namespace manaclub::game
{
	class ClubHallState final : public labrador::State
	{
	public:
		explicit ClubHallState(std::shared_ptr<GameSession> session);

		void init() override;
		void on_resume() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		struct ActiveDeckStatus
		{
			std::string name;
			int card_count = 0;
			bool valid = false;
			std::string error;
		};

		void refresh_view();
		void cycle_club(int delta);
		void change_npc_page(int delta);
		void open_npc_modal(std::size_t npc_index);
		void launch_selected_duel();
		void open_bonus_booster();
		void show_toast(const std::string& text, float duration = 1.9f);
		bool handle_pending_transitions();
		ActiveDeckStatus active_deck_status() const;
		std::size_t total_npc_pages() const noexcept;

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		std::size_t club_index_ = 0;
		std::size_t npc_page_ = 0;
		std::optional<std::size_t> modal_npc_index_;
		int modal_focus_ = 0; // 0 = DUEL, 1 = BACK
		std::size_t focus_index_ = 0;
		std::string modal_wrapped_greeting_;

		std::string toast_text_;
		float toast_timer_ = 0.0f;
		float anim_time_ = 0.0f;

		bool pending_victory_screen_ = false;
		bool pending_return_to_title_ = false;
	};
}
