#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "rules/ai.h"
#include "rules/match.h"
#include "world/club.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class SkirmishState final : public labrador::State
	{
	public:
		explicit SkirmishState(std::shared_ptr<GameSession> session);

		void init() override;
		void on_resume() override;
		void on_activated() override;
		void on_deactivated() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		enum class PlaytestMode : std::uint8_t
		{
			solo,
			spectate,
		};

		enum class Seat0Category : std::uint8_t
		{
			custom_deck,
			npc,
		};

		enum class OpponentCategory : std::uint8_t
		{
			mirror,
			custom_deck,
			npc,
		};

		struct NpcOpponentEntry
		{
			std::string club_id;
			std::string club_name;
			world::NpcDef npc;
		};

		struct CustomDeckOpponentEntry
		{
			std::size_t slot_index = 0;
			std::string name;
			int card_count = 0;
			int sideboard_count = 0;
			bool valid = false;
			std::string error;
		};

		void refresh_view();
		void rebuild_opponents();
		void refresh_validation();
		void step_player_slot(int delta);
		void cycle_seat0(int delta);
		void cycle_opponent(int delta);
		void cycle_ai_tier(rules::AiDifficulty& tier, int delta);
		void toggle_modifier_flag(rules::ModifierFlag flag);
		void clear_modifiers();
		void toggle_seed_lock();
		void reroll_locked_seed();
		void apply_sandbox_preset(int preset_index);
		void reset_sandbox_config();
		void show_toast(const std::string& text, float duration = 2.0f);
		void check_return_notifications();
		void reset_session_deck_from_slot();
		void open_sideboard_modal();
		void close_sideboard_modal();
		void perform_sideboard_swap();
		void open_sandbox_modal();
		void close_sandbox_modal();
		void update_sideboard_modal(const PointerSnapshot& ptr, const UiInputSnapshot& ui);
		void update_sandbox_modal(const PointerSnapshot& ptr, const UiInputSnapshot& ui);
		void draw_sideboard_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void draw_sandbox_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void launch_skirmish();

		std::vector<world::DeckEntry> active_player_deck_entries() const;
		std::vector<world::DeckEntry> seat1_deck_entries() const;
		int effective_sandbox_life() const noexcept;
		bool is_nonstandard_sandbox() const noexcept;
		void sync_sandbox_focus_col() noexcept;
		std::string describe_main_focus() const;
		std::string describe_sandbox_focus() const;
		std::string describe_sideboard_focus() const;
		void announce_focus(bool assertive = false) const;
		std::string format_sandbox_summary() const;

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		PlaytestMode playtest_mode_ = PlaytestMode::solo;
		Seat0Category seat0_category_ = Seat0Category::custom_deck;
		OpponentCategory opponent_category_ = OpponentCategory::mirror;

		std::vector<CustomDeckOpponentEntry> custom_deck_opponents_;
		std::vector<NpcOpponentEntry> npc_opponents_;
		std::size_t seat0_npc_index_ = 0;
		std::size_t custom_deck_index_ = 0;
		std::size_t npc_index_ = 0;
		std::size_t player_slot_ = 0;

		rules::AiDifficulty seat0_ai_tier_ = rules::AiDifficulty::veteran;
		rules::AiDifficulty ai_tier_ = rules::AiDifficulty::veteran;
		rules::ModifierFlags modifiers_{};
		std::optional<rules::ModifierFlag> last_focused_mod_flag_;

		bool seed_locked_ = false;
		std::uint64_t locked_seed_ = 1;

		// SandboxConfig preset drawer state
		bool sandbox_modal_open_ = false;
		int sbx_focus_row_ = 0; // 0=life, 1=hand, 2=lands0, 3=lands1, 4=toggles, 5=presets, 6=actions
		int sbx_focus_col_ = 0;
		int sandbox_life_ = 20;
		int sandbox_hand_size_ = 7;
		int sandbox_lands_0_ = 0;
		int sandbox_lands_1_ = 0;
		bool sandbox_skip_mulligan_ = true;
		bool sandbox_goldfish_ai_ = false;
		int sandbox_starting_player_ = 0;

		std::vector<world::DeckEntry> session_main_entries_;
		std::vector<world::DeckEntry> session_sideboard_entries_;
		int session_swaps_made_ = 0;
		bool sb_modal_open_ = false;
		int sb_focus_col_ = 0; // 0 = main, 1 = side, 2 = buttons
		std::size_t sb_main_cursor_ = 0;
		std::size_t sb_side_cursor_ = 0;
		std::size_t sb_main_page_ = 0;
		std::size_t sb_side_page_ = 0;
		int sb_btn_focus_ = 2; // 0 = SWAP 1-1, 1 = RESET, 2 = DONE
		std::optional<std::string> sb_selected_main_id_;
		std::optional<std::string> sb_selected_side_id_;

		std::string active_deck_name_;
		int active_deck_card_count_ = 0;
		int active_deck_sideboard_count_ = 0;
		bool can_launch_ = false;
		bool legality_is_error_ = false;
		bool seat1_mod_warning_ = false;
		std::string legality_status_;
		std::string wrapped_legality_status_;
		std::string wrapped_mod_desc_;

		bool awaiting_duel_return_ = false;
		std::vector<std::string> pre_duel_achievement_ids_;
		int pre_duel_bounties_completed_ = 0;
		int pre_duel_claimable_bounties_ = 0;
		int pre_duel_currency_ = 0;

		std::string toast_text_;
		float toast_timer_ = 0.0f;
		float anim_time_ = 0.0f;
		std::uint64_t last_reload_gen_ = 0;
		bool last_large_text_mode_ = false;
		float last_camera_scale_ = 0.0f;
		// Focus rows:
		// 0=mode/seed, 1=seat0 deck/npc, 2=seat0 ai, 3=seat1 cat, 4=seat1 opp,
		// 5=seat1 ai, 6=modifiers(0..7, 8=CLR), 7=sandbox drawer, 8=start/back
		int focus_row_ = 0;
		int focus_col_ = 0;
	};
}
