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
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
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
		void cycle_opponent(int delta);
		void cycle_modifier(int delta);
		void cycle_ai_tier(int delta);
		void show_toast(const std::string& text, float duration = 2.0f);
		void check_return_notifications();
		void reset_session_deck_from_slot();
		void open_sideboard_modal();
		void close_sideboard_modal();
		void perform_sideboard_swap();
		void draw_sideboard_modal(
			labrador::DrawList& list,
			const labrador::RenderResources& resources) const;
		void launch_skirmish();

		std::vector<world::DeckEntry> active_player_deck_entries() const;
		std::size_t current_modifier_index() const noexcept;

		std::shared_ptr<GameSession> session_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		PointerTracker pointer_;

		OpponentCategory opponent_category_ = OpponentCategory::mirror;
		std::vector<CustomDeckOpponentEntry> custom_deck_opponents_;
		std::vector<NpcOpponentEntry> npc_opponents_;
		std::size_t custom_deck_index_ = 0;
		std::size_t npc_index_ = 0;
		std::size_t player_slot_ = 0;

		rules::AiDifficulty ai_tier_ = rules::AiDifficulty::veteran;
		rules::DuelModifier modifier_ = rules::DuelModifier::none;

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
		int focus_row_ = 0; // 0=category, 1=opponent, 2=ai_tier, 3=modifier, 4=deck_slot, 5=start, 6=back
	};
}
