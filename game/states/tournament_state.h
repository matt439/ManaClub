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

#include <cstddef>
#include <cstdint>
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
			rules::DuelModifier cup_modifier = rules::DuelModifier::none,
			rules::ModifierFlags cup_modifiers = {});

		void init() override;
		void on_activated() override;
		void on_deactivated() override;
		void on_resume() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class FocusZone : std::uint8_t
		{
			format_tabs,
			modifiers,
			content_sub,
			entrants,
			banner,
			bottom_bar,
		};

		enum class SwissSubTab : std::uint8_t
		{
			standings,
			pairings,
		};

		struct DeckLegalityCheck
		{
			bool legal = true;
			std::string error;
			std::vector<std::string> errors;
		};

		struct EntrantSlotHit
		{
			labrador::RectangleF rect;
			int seat = -1;
			std::size_t legacy_round_index = 0;
			bool is_legacy = false;
		};

		void refresh_view();
		void sync_reload_generation();
		void apply_resumed_modifiers(
			rules::DuelModifier cup_modifier,
			rules::ModifierFlags cup_modifiers);
		bool try_restore_tournament_resume();
		void save_tournament_resume();
		void clear_tournament_resume();
		void show_toast(const std::string& text, float duration = 2.0f);
		void announce(std::string_view text, bool assertive = false) const noexcept;

		void start_cup_for_format(world::TournamentFormat format);
		void request_format_switch(world::TournamentFormat format);
		void toggle_modifier_flag_at(std::size_t index);
		void toggle_loaner_deck();

		bool is_format_locked() const noexcept;
		bool is_challenge_cup() const noexcept;
		bool using_loaner_deck() const noexcept;
		rules::ModifierFlags active_cup_modifiers() const noexcept;
		std::vector<world::DeckEntry> active_player_deck_entries() const;
		std::vector<std::string> active_player_deck_cards(std::string* out_name = nullptr) const;
		DeckLegalityCheck check_player_deck_legality() const;

		int next_opponent_seat() const noexcept;
		std::vector<EntrantSlotHit> collect_entrant_hits(float eh) const;
		world::EntrantScoutReport build_scout_report_for_entrant(
			const world::TournamentEntrant& entrant,
			std::string* out_deck_name) const;
		void open_scout_for_seat(int seat);
		void open_scout_for_legacy_round(std::size_t round_index);
		void open_scout_for_next_opponent();
		void cycle_scout_entrant(int delta);
		void close_scout_modal();
		void announce_current_focus() const noexcept;

		void move_focus_vertical(int delta);
		void move_focus_horizontal(int delta);
		void clamp_focus();
		void activate_focus();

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
		bool owns_resume_checkpoint_ = false;
		std::uint64_t last_reload_generation_ = 0;

		world::TournamentFormat selected_format_ = world::TournamentFormat::knockout_8;
		rules::ModifierFlags custom_modifiers_{};
		bool use_loaner_deck_ = false;
		SwissSubTab swiss_sub_tab_ = SwissSubTab::standings;
		int swiss_round_view_ = 0;

		world::TournamentBracket bracket_;

		// Opponent Scouting Modal state.
		bool scout_open_ = false;
		bool scout_is_legacy_ = false;
		std::size_t scout_legacy_index_ = 0;
		world::TournamentEntrant scout_entrant_{};
		world::EntrantScoutReport scout_report_{};
		std::string scout_deck_name_;
		int scout_focus_ = 1; // 0=PREV, 1=CLOSE, 2=NEXT

		// Format-switch confirmation modal (when current_round > 0 && !finished).
		bool confirm_switch_open_ = false;
		world::TournamentFormat pending_format_ = world::TournamentFormat::knockout_8;
		int confirm_switch_focus_ = 0; // 0=CANCEL, 1=SWITCH

		// Keyboard / gamepad navigation state.
		FocusZone focus_zone_ = FocusZone::bottom_bar;
		std::size_t focus_index_ = 2; // defaults to PLAY!

		std::string toast_text_;
		float toast_timer_ = 0.0f;
		float anim_time_ = 0.0f;
	};
}
