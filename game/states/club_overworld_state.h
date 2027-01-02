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
	explicit ClubOverworldState(std::shared_ptr<GameSession> session,
								bool auto_launch_first_duel = false);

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

	struct ResolvedRoomActor
	{
		bool valid = false;
		bool is_rival = false;
		std::string id;
		std::string name;
		std::string title;
		std::string portrait;
		std::string deck_id;
		std::string rematch_deck_id;
		std::string greeting;
		std::string rematch_greeting;
		std::string victory_line;
		std::string defeat_line;
		std::string reward_booster_id;
		std::string duel_bgm;
		int reward_currency = 0;
		int rival_stage_index = -1;
		world::NpcRole role = world::NpcRole::member;
		std::optional<rules::AiDifficulty> ai_tier;
		bool unlocked = false;
		bool defeated = false;
		bool is_secret = false;
		bool pulse_alert = false;
		bool has_post_defeat_greeting = false;
		std::string ambient_line;
		std::string active_deck_id;
		int effective_reward = 0;
	};

	struct PropInspection
	{
		RoomPropKind kind = RoomPropKind::signpost;
		std::optional<world::ClubPropKind> club_prop_kind{};
		std::string title;
		std::string wrapped_text;
	};

	void refresh_view();
	void rebuild_room();
	bool sync_reload_generation();
	void refresh_deck_validation_cache();
	bool is_overlay_open() const noexcept;
	void clear_pending_movement_and_settle() noexcept;
	void suppress_active_pointer() noexcept;
	void sync_room_mood_override();
	void request_current_room_bgm();
	void sync_secret_unlocks(bool notify);
	void cycle_club(int delta, std::optional<GridPos> spawn_override = std::nullopt,
					FacingDir facing_override = FacingDir::up);
	void warp_to_hub();
	void warp_to_club(std::size_t club_index, std::optional<GridPos> spawn_override = std::nullopt,
					  FacingDir facing_override = FacingDir::up);
	void open_fast_travel_map();
	void close_fast_travel_map();
	void change_map_page(int delta);
	void open_modes_drawer();
	void close_modes_drawer();
	void activate_modes_item(std::size_t index);
	void try_auto_launch_first_duel();
	void try_start_step(FacingDir dir);
	bool finish_step();
	void handle_door_arrival(GridPos door_pos);
	void handle_room_tap(const labrador::Vector2F& pos);
	void activate_station(RoomStationKind kind);
	void handle_interact();
	void handle_cancel();
	void open_npc_dialogue(std::size_t npc_index);
	void close_dialogue();
	void open_visitor_dialogue(std::size_t visitor_index);
	void close_visitor_dialogue();
	void execute_visitor_trade();
	void open_master_league_panel();
	void close_master_league_panel();
	void enter_or_advance_master_league();
	void launch_title_defense_duel();
	void open_prop_inspection(const RoomProp& prop);
	void close_prop_inspection();
	bool is_beat_overlay_open() const noexcept
	{
		return !this->active_beat_id_.empty();
	}
	void try_trigger_beat_sheet();
	void refresh_beat_wrapped_text();
	void advance_or_close_beat();
	void select_beat_choice(std::size_t choice_index);
	void skip_active_beat();
	void launch_selected_duel();
	void open_bonus_booster();
	void open_club_hall_list();
	void show_toast(const std::string& text, float duration = 1.9f);
	void announce_map_focus() const;
	void announce_modes_focus() const;
	void announce_dialogue_focus() const;
	void announce_visitor_focus() const;
	void announce_master_focus() const;
	bool handle_pending_transitions();
	ActiveDeckStatus active_deck_status() const;
	ResolvedRoomActor resolve_room_npc(const RoomNpcPlacement& placement) const;
	ResolvedRoomActor resolve_room_npc_by_index(std::size_t npc_index) const;
	std::string interact_prompt_label() const;
	std::size_t total_map_pages() const noexcept;
	std::optional<std::size_t> faced_npc_index() const noexcept;
	std::optional<std::size_t> faced_visitor_index() const noexcept;
	std::optional<FacingDir> read_held_direction(const PointerSnapshot& ptr,
												 bool has_pointer_hold) const noexcept;

	void draw_room(labrador::DrawList& list, const labrador::RenderResources& resources) const;
	void draw_top_hud(labrador::DrawList& list, const labrador::RenderResources& resources) const;
	void draw_controls_panel(labrador::DrawList& list,
							 const labrador::RenderResources& resources) const;
	void draw_dialogue_panel(labrador::DrawList& list,
							 const labrador::RenderResources& resources) const;
	void draw_visitor_panel(labrador::DrawList& list,
							const labrador::RenderResources& resources) const;
	void draw_master_league_panel(labrador::DrawList& list,
								  const labrador::RenderResources& resources) const;
	void draw_prop_panel(labrador::DrawList& list,
						 const labrador::RenderResources& resources) const;
	void draw_beat_panel(labrador::DrawList& list,
						 const labrador::RenderResources& resources) const;
	void draw_fast_travel_map(labrador::DrawList& list,
							  const labrador::RenderResources& resources) const;
	void draw_modes_drawer(labrador::DrawList& list,
						   const labrador::RenderResources& resources) const;

	std::shared_ptr<GameSession> session_;
	labrador::Viewport viewport_;
	labrador::Camera camera_ = labrador::Camera::default_camera;
	float view_height_ = logical_height;
	PointerTracker pointer_;
	bool pointer_contact_active_ = false;
	bool suppress_pointer_until_release_ = false;

	std::size_t club_index_ = 0;
	bool hub_mode_ = true;
	ClubRoom room_;
	ClubRoomTheme room_theme_;

	GridPos player_pos_{4, 6};
	GridPos move_from_{4, 6};
	GridPos move_to_{4, 6};
	FacingDir player_facing_ = FacingDir::up;
	bool moving_ = false;
	float move_progress_ = 0.0f;
	std::vector<GridPos> path_;
	std::optional<std::size_t> pending_talk_npc_index_;
	std::optional<std::size_t> pending_visitor_index_;
	std::optional<RoomStationKind> pending_station_kind_;
	std::optional<GridPos> pending_prop_pos_;
	std::optional<FacingDir> active_dpad_dir_;

	std::optional<std::size_t> dialogue_npc_index_;
	std::string dialogue_wrapped_text_;
	bool dialogue_npc_unlocked_ = false;
	bool dialogue_rematch_mode_ = false;
	int dialogue_focus_ = 0; // 0 = DUEL, 1 = CLOSE, 2 = REMATCH

	std::optional<std::size_t> dialogue_visitor_index_;
	std::string visitor_wrapped_greeting_;
	std::string visitor_wrapped_tip_;
	int visitor_focus_ = 0; // 0 = TRADE, 1 = CLOSE

	bool master_league_open_ = false;
	bool master_confirm_next_tier_ = false;
	int master_focus_ = 0; // 0 = ENTER/DEFEND, 1 = CLOSE, 2 = NEXT TIER

	std::optional<PropInspection> prop_inspection_;

	bool map_open_ = false;
	std::size_t map_page_ = 0;
	std::size_t map_focus_ = 0; // 0 = Hub, 1..vis_clubs = clubs on current page
	bool modes_drawer_open_ = false;
	std::size_t modes_focus_ = 0; // 0..6 = modes, 7 = CLOSE
	bool has_active_spire_run_ = false;
	std::string active_beat_id_;
	std::size_t beat_step_index_ = 0;
	std::size_t beat_choice_focus_ = 0;
	bool beat_showing_response_ = false;
	std::string beat_wrapped_text_;
	bool auto_launch_first_duel_ = false;
	std::optional<std::size_t> pending_sync_club_index_;

	std::string toast_text_;
	float toast_timer_ = 0.0f;
	std::string pending_toast_text_;
	float anim_time_ = 0.0f;
	ScreenTransition transition_;

	std::uint64_t last_reload_generation_ = 0;
	ActiveDeckStatus cached_deck_status_;
	bool cached_club_mod_legal_ = true;
	bool cached_title_defense_mod_legal_ = true;

	bool pending_victory_screen_ = false;
	bool pending_return_to_title_ = false;
};
} // namespace manaclub::game
