#pragma once

#include "engine/app/application.h"
#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/ui_theme.h"
#include "rules/catalog.h"
#include "rules/match.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
	class DuelState final : public labrador::State
	{
	public:
		using MatchCompleteCallback =
			std::function<world::DuelRewardSummary(int outcome)>;

		DuelState(
			labrador::Application* app,
			const world::PackData* pack,
			PaletteColours palette,
			std::string player_deck_id,
			std::string club_id,
			world::NpcDef npc,
			std::uint64_t initial_seed,
			MatchCompleteCallback on_complete);

		void init() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		struct PermFlash
		{
			int instance_id = 0;
			float timer = 0.0f;
		};

		struct CardLayoutItem
		{
			std::size_t hand_index = 0;
			labrador::RectangleF rect;
		};

		struct PermLayoutItem
		{
			int instance_id = 0;
			labrador::RectangleF rect;
		};

		struct LandBadgeLayout
		{
			rules::ManaColor color = rules::ManaColor::white;
			labrador::RectangleF rect;
			int total = 0;
			int untapped = 0;
			int preview_tap = 0;
		};

		void refresh_view();
		void start_match(std::uint64_t seed);
		void show_toast(const std::string& text, float duration = 1.6f);
		void check_match_finished();
		void open_inspector(const std::string& card_id, int perm_id = -1);
		void close_inspector();
		void trigger_primary_action();
		void try_play_or_begin_targeting(std::size_t hand_index);
		void handle_target_tap(const labrador::Vector2F& pos);
		void handle_board_tap(const labrador::Vector2F& pos);
		void handle_hand_tap(const labrador::Vector2F& pos);
		void handle_long_press(const labrador::Vector2F& pos);
		void handle_mulligan_tap(const labrador::Vector2F& pos);
		void handle_menu_tap(const labrador::Vector2F& pos);
		void handle_result_tap(const labrador::Vector2F& pos);

		std::vector<CardLayoutItem> compute_hand_layout() const;
		std::vector<PermLayoutItem> compute_creature_layout(int controller, float y) const;
		std::vector<LandBadgeLayout> compute_land_badges(int controller, float y) const;
		std::vector<int> current_auto_tap_preview() const;
		std::string primary_button_label() const;
		bool primary_button_enabled() const;

		labrador::Application* app_ = nullptr;
		const world::PackData* pack_ = nullptr;
		PaletteColours palette_;
		std::string player_deck_id_;
		std::string player_deck_name_;
		std::string club_id_;
		world::NpcDef npc_;
		std::uint64_t seed_ = 1;
		MatchCompleteCallback on_complete_;

		labrador::FontHandle title_font_;
		labrador::FontHandle mono_font_;
		labrador::FontHandle small_font_;
		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		PointerTracker pointer_;

		rules::CardCatalog catalog_;
		rules::MatchState match_;

		bool full_control_ = false;
		std::optional<std::size_t> selected_hand_index_;
		std::optional<std::size_t> targeting_hand_index_;
		std::vector<int> pending_attackers_;
		std::vector<rules::BlockAssignment> pending_blocks_;
		int selected_blocker_id_ = -1;

		bool show_stack_popup_ = false;
		bool show_menu_overlay_ = false;
		std::optional<std::string> inspected_card_id_;
		int inspected_perm_id_ = -1;
		std::string inspected_wrapped_rules_;
		std::string inspected_wrapped_flavor_;

		int hand_scroll_ = 0;
		int opp_board_scroll_ = 0;
		int player_board_scroll_ = 0;

		float ai_timer_ = 0.0f;
		float auto_pass_timer_ = 0.0f;
		std::string toast_text_;
		float toast_timer_ = 0.0f;

		int last_player_life_ = 20;
		int last_opp_life_ = 20;
		float player_life_flash_ = 0.0f;
		float opp_life_flash_ = 0.0f;
		std::vector<PermFlash> perm_flashes_;

		bool result_recorded_ = false;
		world::DuelRewardSummary last_reward_;
	};
}
