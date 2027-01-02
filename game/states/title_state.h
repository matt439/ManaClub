#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/resume_io.h"
#include "game/tutorial_script.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class TitleState final : public labrador::State
	{
	public:
		TitleState(labrador::Application* app, bool enable_saves);
		explicit TitleState(std::shared_ptr<GameSession> session);

		void init() override;
		void on_resume() override;
		void on_activated() override;
		void on_deactivated() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		struct PendingTournamentReturn
		{
			world::TournamentBracket bracket;
			rules::DuelModifier cup_modifier = rules::DuelModifier::none;
			rules::ModifierFlags cup_modifiers{};
			bool resume_checkpointed = false;
		};

		void refresh_view();
		void refresh_resume_state();
		void refresh_academy_lessons();
		void surface_session_warning();
		void show_toast(const std::string& text, float duration = 2.4f);
		void resume_saved_session();
		void discard_saved_session();
		void open_pack_select();
		void open_overwrite_modal();
		void open_discard_resume_modal();
		void open_academy_picker();
		void close_academy_picker();
		void launch_academy_lesson(std::size_t index);
		void enter_starter_picker();
		void enter_club_hall();
		void enter_tutorial();
		void open_settings();
		void announce_title_focus() const;
		void announce_academy_focus() const;
		int count_completed_lessons() const noexcept;

		labrador::Application* app_ = nullptr;
		bool enable_saves_ = true;
		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		bool confirm_overwrite_ = false;
		int modal_focus_ = 1; // 0 = START NEW, 1 = CANCEL
		bool confirm_discard_resume_ = false;
		int discard_modal_focus_ = 1; // 0 = DISCARD, 1 = CANCEL
		bool academy_picker_open_ = false;
		std::size_t academy_focus_ = 0;
		std::vector<AcademyLessonPreset> academy_lessons_;
		bool allow_auto_resume_ = false;
		std::size_t focus_index_ = 0;
		std::string overwrite_message_;
		std::string discard_resume_message_;
		std::string last_resume_error_;
		std::optional<ResumeSnapshot> resume_snapshot_;
		std::optional<world::LimitedRunState> pending_limited_return_;
		std::optional<PendingTournamentReturn> pending_tournament_return_;
		bool pending_victory_screen_ = false;
		std::uint64_t seen_reload_generation_ = 0;
		std::string toast_text_;
		float toast_timer_ = 0.0f;
		float anim_time_ = 0.0f;
	};
}
