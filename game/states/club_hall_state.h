#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class ClubHallState final : public labrador::State
	{
	public:
		explicit ClubHallState(
			std::shared_ptr<GameSession> session,
			std::size_t initial_club_index = 0,
			std::function<void(std::size_t)> on_club_changed = {});

		void init() override;
		void on_resume() override;
		void on_activated() override;
		void on_deactivated() override;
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

		struct RosterEntry
		{
			bool is_rival = false;
			std::string id;
			std::string name;
			std::string title;
			std::string portrait;
			std::string deck_id;
			std::string reward_booster_id;
			std::string duel_bgm;
			std::string victory_line;
			std::string defeat_line;
			int reward_currency = 0;
			int rival_stage_index = -1;
			world::NpcRole role = world::NpcRole::member;
			std::optional<rules::AiDifficulty> ai_tier;
			std::size_t source_npc_index = 0;
			bool unlocked = false;
			bool defeated = false;
			bool has_rematch_deck = false;
			bool is_secret = false;
			bool pulse_alert = false;
			std::string resolved_greeting;
			std::string ambient_line;
		};

		void refresh_view();
		void sync_pack_bounds(bool force_rewrap = false);
		void rewrap_modal_greeting(const std::vector<RosterEntry>& roster);
		void request_current_club_bgm();
		void sync_secret_unlocks(bool notify);
		void announce_current_focus(
			const std::vector<RosterEntry>& roster,
			bool assertive = false) const;
		void announce_modal_focus(
			const std::vector<RosterEntry>& roster,
			bool assertive = false) const;
		void cycle_club(int delta);
		void warp_to_current_room();
		void change_npc_page(int delta);
		void open_npc_modal(std::size_t roster_index);
		void launch_selected_duel();
		void open_bonus_booster();
		void show_toast(const std::string& text, float duration = 1.9f);
		bool handle_pending_transitions();
		ActiveDeckStatus active_deck_status() const;
		std::vector<RosterEntry> build_club_roster() const;
		std::size_t total_npc_pages(std::size_t roster_count) const noexcept;

		std::shared_ptr<GameSession> session_;
		std::size_t initial_club_index_ = 0;
		std::function<void(std::size_t)> on_club_changed_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		std::size_t club_index_ = 0;
		std::size_t npc_page_ = 0;
		std::optional<std::size_t> modal_npc_index_;
		bool modal_rematch_mode_ = false;
		int modal_focus_ = 0; // 0 = DUEL, 1 = BACK, 2 = REMATCH
		std::size_t focus_index_ = 0;
		std::string modal_wrapped_greeting_;
		bool modal_wrapped_large_text_ = false;
		float modal_wrapped_scale_ = 1.0f;
		std::uint64_t seen_reload_generation_ = 0;

		std::string toast_text_;
		float toast_timer_ = 0.0f;
		std::string pending_toast_text_;
		float anim_time_ = 0.0f;

		bool pending_victory_screen_ = false;
		bool pending_return_to_title_ = false;
	};
}
