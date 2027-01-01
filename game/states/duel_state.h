#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/card_renderer.h"
#include "game/duel_hud.h"
#include "game/duel_layout.h"
#include "game/duel_target_flow.h"
#include "game/duel_vfx.h"
#include "game/game_session.h"
#include "game/resume_io.h"
#include "game/screen_transition.h"
#include "game/ui_theme.h"
#include "rules/ai.h"
#include "rules/catalog.h"
#include "rules/match.h"
#include "world/campaign.h"
#include "world/club.h"
#include "world/limited.h"
#include "world/puzzle.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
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
		using TelemetryCallback =
			std::function<void(const world::DuelTelemetry&)>;

		DuelState(
			std::shared_ptr<GameSession> session,
			std::string club_id,
			world::NpcDef npc,
			std::uint64_t initial_seed,
			MatchCompleteCallback on_complete,
			bool tutorial_mode = false,
			rules::AiDifficulty ai_tier = rules::AiDifficulty::veteran,
			bool boss_bgm = false,
			bool rematch_mode = false,
			rules::DuelModifier modifier = rules::DuelModifier::none);

		void set_telemetry_callback(TelemetryCallback cb) { this->on_telemetry_ = std::move(cb); }
		void set_modifier(rules::DuelModifier modifier) noexcept { this->modifier_ = modifier; }
		void set_skirmish_mode(bool skirmish) noexcept { this->skirmish_mode_ = skirmish; }
		void set_safe_area_insets(float safe_top, float safe_bottom) noexcept;
		void set_left_handed(bool left_handed) noexcept { this->left_handed_ = left_handed; }
		bool left_handed() const noexcept { return this->left_handed_; }
		DuelLayoutRects current_layout() const noexcept;
		const world::PostDuelProgressionResult& last_progression() const noexcept { return this->last_progression_; }

		static std::unique_ptr<DuelState> create_tutorial(
			std::shared_ptr<GameSession> session);

		static std::unique_ptr<DuelState> create_puzzle(
			std::shared_ptr<GameSession> session,
			world::PuzzleDef puzzle,
			MatchCompleteCallback on_solved = {});

		static std::unique_ptr<DuelState> create_resumed(
			std::shared_ptr<GameSession> session,
			ResumeSnapshot snapshot,
			MatchCompleteCallback on_complete = {},
			bool show_resumed_toast = true);

		void set_resume_context(
			DuelResumeKind kind,
			int round_index = 0,
			std::optional<world::LimitedRunState> limited_run = std::nullopt);

		void init() override;
		void on_resume() override;
		void update(float dt) override;
		void draw(labrador::Renderer& renderer) const override;
		void on_window_size_changed(int width, int height) override;

	private:
		struct PermAnim
		{
			int instance_id = 0;
			float timer = 0.0f;
			float duration = 0.25f;
		};

		struct PermDamageSnapshot
		{
			int instance_id = 0;
			int damage = 0;
		};

		struct PermSnapshot
		{
			int instance_id = 0;
			int controller = 0;
			std::string card_id;
			int damage = 0;
			bool is_creature = false;
			labrador::Vector2F last_center{};
		};

		enum class DragKind : std::uint8_t
		{
			none,
			hand_card,
			attacker,
			blocker,
		};

		struct CardLayoutItem
		{
			std::size_t hand_index = 0;
			labrador::RectangleF rect;
		};

		struct BoardSlotItem
		{
			bool is_token_stack = false;
			std::string card_id;
			std::vector<int> instance_ids;
			labrador::RectangleF rect;
		};

		enum class CursorZone : std::uint8_t
		{
			hand,
			player_board,
			opp_board,
			controls,
		};

		enum class MenuConfirmAction : std::uint8_t
		{
			none,
			restart,
			concede,
			puzzle_reset,
		};

		struct CombatTradeBadge
		{
			int perm_id = 0;
			std::string label;
			bool is_danger = false;
			bool is_trade = false;
			bool is_good = false;
			bool is_trample = false;
		};

		void refresh_view();
		void start_match(std::uint64_t seed);
		void leave_to_club_hall();
		void show_toast(const std::string& text, float duration = 1.6f);
		void check_match_finished();
		void enforce_puzzle_turn_limit();
		bool can_checkpoint_resume() const noexcept;
		void checkpoint_resume_state();
		void clear_duel_resume_checkpoint();
		float current_ai_step_delay() const noexcept;
		float current_auto_pass_delay() const noexcept;
		void sync_feedback_snapshots();
		void observe_match_feedback();
		void open_inspector(
			const std::string& card_id,
			int perm_id = -1,
			std::string stack_summary = {});
		void close_inspector();
		void open_graveyard_modal(int owner);
		void open_support_modal(int owner);
		void open_log_modal();
		void toggle_rules_help();
		bool can_toggle_utility_modal() const noexcept;
		void open_stack_picker(
			StackPickerMode mode,
			const std::string& card_id,
			std::vector<int> ids);
		void close_stack_picker();
		void close_top_modal();
		bool is_bracket_or_limited_mode() const noexcept;
		labrador::RectangleF result_exit_btn_rect() const noexcept;
		std::optional<std::size_t> first_activatable_ability(int perm_id) const noexcept;
		float modal_offset_y() const noexcept;
		bool primary_action_has_playable_land() const noexcept;
		int incoming_unblocked_damage() const noexcept;
		bool has_instant_priority_play() const noexcept;
		float clamped_modal_dy(const labrador::RectangleF& frame) const noexcept;
		void clear_self_target_confirm() noexcept;
		bool needs_self_target_confirm(const rules::Target& target) const noexcept;
		void clear_primary_confirm() noexcept;
		bool primary_action_needs_confirm() const noexcept;
		bool primary_confirm_active() const noexcept;
		void trigger_primary_action();
		void try_play_or_begin_targeting(std::size_t hand_index);
		void apply_target_flow_result(const TargetFlowResult& res);
		void dispatch_target_tap(const labrador::Vector2F& pos);
		void dispatch_target_choice(const rules::Target& target);
		void handle_modal_picker_tap(const labrador::Vector2F& pos);
		void handle_x_stepper_tap(const labrador::Vector2F& pos);
		void handle_additional_cost_sac_tap(const labrador::Vector2F& pos);
		void handle_additional_cost_discard_tap(const labrador::Vector2F& pos);
		bool has_flashback_in_graveyard() const noexcept;
		void try_cycle_selected_card();
		void handle_board_tap(const labrador::Vector2F& pos);
		void handle_hand_tap(const labrador::Vector2F& pos);
		bool inspect_card_at(const labrador::Vector2F& pos);
		bool inspect_focused_target();
		bool handle_digit_hotkey(int digit);
		void handle_right_click(const labrador::Vector2F& pos);
		void handle_long_press(const labrador::Vector2F& pos);
		void handle_ui_nav(const UiInputSnapshot& ui);
		void draw_nav_focus_ring(labrador::DrawList& list) const;
		void clamp_cursor_index();
		std::size_t cursor_zone_count(CursorZone zone) const;
		std::optional<labrador::RectangleF> focused_main_rect() const;
		void clear_drag() noexcept;
		void handle_drag_started(const PointerSnapshot& ptr);
		void handle_drag_move(const PointerSnapshot& ptr);
		void handle_drag_released(const PointerSnapshot& ptr);
		bool hand_card_needs_drag_target(std::size_t hand_index) const noexcept;
		std::optional<rules::Target> hit_test_legal_target(
			const labrador::Vector2F& pos,
			const std::vector<rules::Target>& legal) const;
		int hit_test_blockable_attacker(
			const labrador::Vector2F& pos,
			int blocker_id) const;
		labrador::Vector2F board_slot_center_for(int controller, int perm_id) const;
		labrador::Colour flight_colour_for_card(const std::string& card_id) const noexcept;
		std::string flight_label_for_card(const std::string& card_id) const;
		void handle_mulligan_tap(const labrador::Vector2F& pos);
		void handle_stack_popup_tap(const labrador::Vector2F& pos);
		void handle_stack_picker_tap(const labrador::Vector2F& pos);
		void handle_graveyard_tap(const labrador::Vector2F& pos);
		void handle_support_tap(const labrador::Vector2F& pos);
		void handle_log_tap(const labrador::Vector2F& pos);
		void handle_help_tap(const labrador::Vector2F& pos);
		void handle_menu_tap(const labrador::Vector2F& pos);
		void handle_result_tap(const labrador::Vector2F& pos);
		bool handle_puzzle_hud_tap(const labrador::Vector2F& pos);

		static void decay_anim_list(std::vector<PermAnim>& list, float dt);
		static void upsert_anim(std::vector<PermAnim>& list, int instance_id, float duration);
		static float anim_ratio(const std::vector<PermAnim>& list, int instance_id) noexcept;

		bool human_needs_trigger_target() const noexcept;
		bool ai_needs_trigger_target() const noexcept;
		std::vector<int> support_perm_ids_for(int controller) const;
		int attached_count_for(int perm_id) const noexcept;
		std::string format_attached_summary(int perm_id) const;
		std::string format_stack_target_line(const rules::StackItem& item) const;

		std::vector<CardLayoutItem> compute_hand_layout() const;
		std::vector<labrador::RectangleF> compute_slot_frames(float y) const;
		std::vector<BoardSlotItem> compute_board_slots(int controller, float y) const;
		std::vector<BoardSlotHit> to_slot_hits(const std::vector<BoardSlotItem>& slots) const;
		TokenStackVisual summarize_token_stack(const BoardSlotItem& slot) const;
		int representative_perm_id(const BoardSlotItem& slot) const noexcept;
		std::string format_token_stack_summary(const BoardSlotItem& slot) const;
		std::vector<int> eligible_stack_attackers(const std::string& card_id) const;
		void adjust_attacker_stack(const std::string& card_id, int delta, bool toggle_all);
		std::vector<DuelLandBadge> compute_land_badges(int controller, const DuelLayoutRects& layout) const;
		std::vector<CombatTradeBadge> compute_combat_trade_badges(
			const std::vector<rules::BlockAssignment>& active_blocks) const;
		std::string primary_button_label() const;
		bool primary_button_enabled() const;

		std::shared_ptr<GameSession> session_;
		std::string player_deck_name_;
		std::string club_id_;
		world::NpcDef npc_;
		std::uint64_t seed_ = 1;
		MatchCompleteCallback on_complete_;
		TelemetryCallback on_telemetry_;
		bool tutorial_mode_ = false;
		bool puzzle_mode_ = false;
		bool skirmish_mode_ = false;
		rules::DuelModifier modifier_ = rules::DuelModifier::none;
		world::PuzzleDef puzzle_;
		bool show_puzzle_hint_ = false;
		std::string puzzle_wrapped_hint_;
		bool resumed_from_snapshot_ = false;
		bool show_resumed_toast_ = true;
		std::optional<rules::MatchState> resumed_match_state_;
		DuelResumeKind resume_kind_ = DuelResumeKind::campaign;
		int resume_round_index_ = 0;
		std::optional<world::LimitedRunState> resumed_limited_run_;
		std::optional<world::TournamentBracket> resumed_tournament_;
		rules::DuelModifier resumed_cup_modifier_ = rules::DuelModifier::none;
		std::vector<std::string> player_deck_cards_;
		std::vector<std::string> opp_deck_cards_;
		rules::AiDifficulty ai_tier_ = rules::AiDifficulty::veteran;
		bool boss_bgm_ = false;
		bool rematch_mode_ = false;

		labrador::Viewport viewport_;
		labrador::Camera camera_ = labrador::Camera::default_camera;
		float view_height_ = logical_height;
		float safe_top_ = 0.0f;
		float safe_bottom_ = 0.0f;
		bool left_handed_ = false;
		PointerTracker pointer_;

		rules::CardCatalog catalog_;
		rules::MatchState match_;

		bool full_control_ = false;
		std::optional<std::size_t> selected_hand_index_;
		DuelTargetFlow target_flow_;
		std::vector<int> pending_attackers_;
		std::vector<rules::BlockAssignment> pending_blocks_;
		int selected_blocker_id_ = -1;
		std::string selected_attacker_stack_card_id_;
		DragKind drag_kind_ = DragKind::none;
		std::size_t drag_hand_index_ = 0;
		int drag_perm_id_ = -1;
		std::string drag_card_id_;
		labrador::Vector2F drag_origin_{};
		labrador::Vector2F drag_pos_{};
		std::optional<rules::Target> drag_hover_target_;
		int drag_hover_attacker_id_ = -1;

		bool show_stack_popup_ = false;
		int stack_page_ = 0;
		StackPickerMode stack_picker_mode_ = StackPickerMode::none;
		std::string stack_picker_card_id_;
		std::vector<int> stack_picker_ids_;
		int stack_picker_page_ = 0;
		bool show_graveyard_modal_ = false;
		int graveyard_owner_ = 0;
		int graveyard_page_ = 0;
		bool show_support_modal_ = false;
		int support_owner_ = 0;
		int support_page_ = 0;
		bool show_log_modal_ = false;
		int log_page_ = 0;
		bool show_rules_help_ = false;
		bool show_menu_overlay_ = false;
		MenuConfirmAction menu_confirm_action_ = MenuConfirmAction::none;
		int menu_confirm_cursor_ = 1;
		bool primary_confirm_armed_ = false;
		float primary_confirm_timer_ = 0.0f;
		rules::Phase primary_confirm_phase_ = rules::Phase::main_1;
		int primary_confirm_turn_ = 0;
		std::size_t primary_confirm_stack_size_ = 0;
		std::size_t primary_confirm_pending_attackers_ = 0;
		int primary_confirm_priority_player_ = 0;
		bool self_target_confirm_armed_ = false;
		float self_target_confirm_timer_ = 0.0f;
		rules::Target self_target_confirm_target_{};

		std::optional<std::string> inspected_card_id_;
		int inspected_perm_id_ = -1;
		std::string inspected_stack_summary_;
		std::string inspected_attached_summary_;
		std::string inspected_wrapped_rules_;
		std::string inspected_wrapped_flavor_;

		bool human_needs_scry() const noexcept;
		bool human_needs_forced_discard() const noexcept;
		bool human_needs_forced_sacrifice() const noexcept;
		bool human_needs_land_fetch() const noexcept;
		void handle_scry_tap(const labrador::Vector2F& pos);
		void handle_land_fetch_tap(const labrador::Vector2F& pos);
		bool try_activate_human_ability(int perm_id, std::size_t ab_idx);

		float ai_timer_ = 0.0f;
		float auto_pass_timer_ = 0.0f;
		std::string toast_text_;
		float toast_timer_ = 0.0f;
		DuelVfxState vfx_;
		ScreenTransition transition_;
		rules::Phase last_seen_phase_ = rules::Phase::mulligan;
		bool telemetry_reported_ = false;

		int last_player_life_ = 20;
		int last_opp_life_ = 20;
		std::size_t last_player_hand_size_ = 0;
		std::size_t last_opp_hand_size_ = 0;
		std::size_t last_player_gy_size_ = 0;
		std::size_t last_opp_gy_size_ = 0;
		std::size_t last_player_exile_size_ = 0;
		std::size_t last_opp_exile_size_ = 0;
		std::vector<int> last_stack_ids_;
		bool was_mulligan_phase_ = true;
		int last_seen_trigger_stack_id_ = 0;
		std::size_t last_pending_trigger_count_ = 0;
		int last_player_saga_chapters_ = 0;
		int last_opp_saga_chapters_ = 0;
		std::vector<int> last_seen_perm_ids_;
		std::vector<int> last_seen_creature_ids_;
		std::vector<PermDamageSnapshot> last_perm_damages_;
		std::vector<PermSnapshot> last_perm_snapshots_;

		float player_life_flash_ = 0.0f;
		float opp_life_flash_ = 0.0f;
		std::vector<PermAnim> perm_flashes_;
		std::vector<PermAnim> perm_pop_ins_;
		std::vector<PermAnim> trigger_pulses_;

		bool result_recorded_ = false;
		world::DuelRewardSummary last_reward_;
		world::PostDuelProgressionResult last_progression_;
		std::string result_wrapped_quote_;
		std::string result_bonus_pack_name_;

		// Unified Keyboard/Gamepad cursor state
		CursorZone cursor_zone_ = CursorZone::hand;
		std::size_t cursor_index_ = 0;
		int menu_cursor_ = 0;
		int result_cursor_ = 0;
		int scry_cursor_ = 0;
		int fetch_cursor_ = 0;
		int modal_cursor_ = 0;
		int mull_cursor_ = 0; // 0=keep, 1=mull, 2..=hand card
		int stack_cursor_ = 0;
		int picker_cursor_ = 0;
		int gy_cursor_ = 0;
		int sup_cursor_ = 0;
		float focus_pulse_ = 0.0f;
	};
}
