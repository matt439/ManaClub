#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/overworld_map.h"
#include "game/screen_transition.h"
#include "game/ui_theme.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class ClubOverworldState final : public labrador::State
	{
	public:
		explicit ClubOverworldState(std::shared_ptr<GameSession> session);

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
		void rebuild_room();
		void cycle_club(int delta, std::optional<GridPos> spawn_override = std::nullopt,
			FacingDir facing_override = FacingDir::up);
		void try_start_step(FacingDir dir);
		void finish_step();
		void handle_door_arrival(GridPos door_pos);
		void handle_room_tap(const labrador::Vector2F& pos);
		void activate_station(RoomStationKind kind);
		void handle_interact();
		void handle_cancel();
		void open_npc_dialogue(std::size_t npc_index);
		void close_dialogue();
		void launch_selected_duel();
		void open_bonus_booster();
		void open_club_hall_list();
		void show_toast(const std::string& text, float duration = 1.9f);
		bool handle_pending_transitions();
		ActiveDeckStatus active_deck_status() const;
		std::string interact_prompt_label() const;
		std::optional<std::size_t> faced_npc_index() const noexcept;
		std::optional<FacingDir> read_held_direction(
			const PointerSnapshot& ptr,
			bool has_pointer_hold) const noexcept;

		void draw_room(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_top_hud(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_controls_panel(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_dialogue_panel(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		std::size_t club_index_ = 0;
		bool hub_mode_ = true;
		ClubRoom room_;
		ClubRoomTheme room_theme_;

		GridPos player_pos_{ 4, 6 };
		GridPos move_from_{ 4, 6 };
		GridPos move_to_{ 4, 6 };
		FacingDir player_facing_ = FacingDir::up;
		bool moving_ = false;
		float move_progress_ = 0.0f;
		std::vector<GridPos> path_;
		std::optional<std::size_t> pending_talk_npc_index_;
		std::optional<FacingDir> active_dpad_dir_;

		std::optional<std::size_t> dialogue_npc_index_;
		std::string dialogue_wrapped_text_;
		bool dialogue_npc_unlocked_ = false;
		bool dialogue_rematch_mode_ = false;
		int dialogue_focus_ = 0; // 0 = DUEL, 1 = CLOSE, 2 = REMATCH
		std::optional<RoomStationKind> pending_station_kind_;

		std::string toast_text_;
		float toast_timer_ = 0.0f;
		std::string pending_toast_text_;
		float anim_time_ = 0.0f;
		ScreenTransition transition_;

		bool pending_victory_screen_ = false;
		bool pending_return_to_title_ = false;
	};
}
