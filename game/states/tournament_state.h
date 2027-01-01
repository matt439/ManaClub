#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "rules/match.h"
#include "world/club.h"
#include "world/tournament.h"

#include <memory>
#include <string>
#include <vector>

namespace manaclub::game
{
	class TournamentState final : public labrador::State
	{
	public:
		explicit TournamentState(std::shared_ptr<GameSession> session);
		TournamentState(
			std::shared_ptr<GameSession> session,
			world::TournamentBracket resumed_bracket,
			rules::DuelModifier cup_modifier = rules::DuelModifier::none);

		void init() override;
		void on_resume() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		void refresh_view();
		void save_tournament_resume() const;
		void clear_tournament_resume() const;
		void show_toast(const std::string& text, float duration = 2.0f);
		void start_new_cup();
		void toggle_modifier_cup();
		void cycle_modifier(int delta);
		rules::DuelModifier active_cup_modifier() const noexcept;
		std::vector<world::DeckEntry> active_player_deck_entries() const;
		void launch_current_round();
		void open_prize_pack();

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		bool has_active_cup_ = false;
		bool resumed_init_ = false;
		bool pending_resume_sync_ = false;
		bool modifier_cup_enabled_ = false;
		rules::DuelModifier selected_modifier_ = rules::DuelModifier::pauper;
		world::TournamentBracket bracket_;
		std::size_t focus_index_ = 0;
		std::string toast_text_;
		float toast_timer_ = 0.0f;
		float anim_time_ = 0.0f;
	};
}
