#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/card_renderer.h"
#include "game/duel_feedback_observer.h"
#include "game/duel_hud.h"
#include "game/duel_layout.h"
#include "game/duel_modals.h"
#include "game/duel_target_flow.h"
#include "game/duel_vfx.h"
#include "game/duel_view_model.h"
#include "game/game_session.h"
#include "game/resume_io.h"
#include "game/screen_transition.h"
#include "game/tutorial_script.h"
#include "game/ui_theme.h"
#include "rules/ai.h"
#include "rules/catalog.h"
#include "rules/match.h"
#include "world/campaign.h"
#include "world/club.h"
#include "world/limited.h"
#include "world/puzzle.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
enum class DuelLaunchMode : std::uint8_t
{
	standard,
	tutorial,
	puzzle,
	skirmish,
	what_if_branch,
	spire,
};

struct PendingWhatIfMatch
{
	rules::MatchState match_state{};
	std::string opp_name;
	std::string deck_name;
	std::string return_replay_id;
};

struct SpireDuelLaunchConfig
{
	std::string spire_encounter_id;
	std::string spire_mood_id;
	world::NpcDef npc{};
	std::vector<std::string> player_deck_cards;
	std::vector<std::string> opp_deck_cards;
	std::uint64_t seed = 1;
	rules::ModifierFlags modifiers{};
	rules::MatchRuleOverrides rule_overrides{};
	rules::AiDifficulty ai_tier = rules::AiDifficulty::veteran;
	bool boss_bgm = false;
};

struct PendingSpireResult
{
	std::string spire_encounter_id;
	bool won = false;
	bool is_draw = false;
	int ending_player_hp = 0;
	bool persisted = false;
};

class DuelState final : public labrador::State
{
public:
	using MatchCompleteCallback = std::function<world::DuelRewardSummary(int outcome)>;
	using MatchCompleteWithTelemetryCallback =
		std::function<world::DuelRewardSummary(int outcome, const world::DuelTelemetry&)>;
	using PuzzleCompleteCallback =
		std::function<world::DuelRewardSummary(int outcome, int action_count)>;
	using TelemetryCallback = std::function<void(const world::DuelTelemetry&)>;
	using ReplayLaunchCallback = std::function<void(const std::string& replay_id)>;

	DuelState(std::shared_ptr<GameSession> session, std::string club_id, world::NpcDef npc,
			  std::uint64_t initial_seed, MatchCompleteCallback on_complete,
			  bool tutorial_mode = false,
			  rules::AiDifficulty ai_tier = rules::AiDifficulty::veteran, bool boss_bgm = false,
			  bool rematch_mode = false, rules::DuelModifier modifier = rules::DuelModifier::none);

	void set_match_complete_with_telemetry_callback(MatchCompleteWithTelemetryCallback cb)
	{
		this->on_complete_with_telemetry_ = std::move(cb);
	}
	void set_telemetry_callback(TelemetryCallback cb)
	{
		this->on_telemetry_ = std::move(cb);
	}
	void set_modifier(rules::DuelModifier modifier) noexcept;
	void set_modifiers(rules::ModifierFlags modifiers) noexcept;
	void set_title_defense(bool enabled) noexcept
	{
		this->is_title_defense_ = enabled;
	}
	bool is_title_defense() const noexcept
	{
		return this->is_title_defense_;
	}
	void set_allow_rematch(bool allow) noexcept
	{
		this->allow_rematch_ = allow;
	}
	void set_rule_overrides(rules::MatchRuleOverrides overrides) noexcept;
	void set_skirmish_mode(bool skirmish) noexcept
	{
		this->skirmish_mode_ = skirmish;
		if (skirmish && this->launch_mode_ == DuelLaunchMode::standard)
		{
			this->launch_mode_ = DuelLaunchMode::skirmish;
		}
	}
	DuelLaunchMode launch_mode() const noexcept
	{
		return this->launch_mode_;
	}
	const std::string& active_duel_mood_id() const noexcept
	{
		return this->active_duel_mood_id_;
	}
	const std::string& saved_replay_id() const noexcept
	{
		return this->saved_replay_id_;
	}
	void set_skirmish_custom_sandbox(bool custom_sandbox) noexcept
	{
		this->skirmish_custom_sandbox_ = custom_sandbox;
	}
	void set_seat_is_ai(int seat, bool is_ai) noexcept;
	bool seat_is_ai(int seat) const noexcept;
	void set_seat_ai_tier(int seat, rules::AiDifficulty tier) noexcept;
	void set_seat_ai_profile(int seat, const rules::AiProfile& profile,
							 const std::vector<world::AiTellLine>& tells = {});
	void set_spectator_mode(bool enabled) noexcept;
	bool is_spectator_mode() const noexcept
	{
		return this->seat_is_ai_[0] && this->seat_is_ai_[1];
	}
	void set_spectator_paused(bool paused) noexcept;
	bool spectator_paused() const noexcept
	{
		return this->spectator_paused_;
	}
	void cycle_spectator_speed() noexcept;
	int spectator_speed() const noexcept
	{
		return this->spectator_speed_;
	}
	void toggle_spectator_peek_hands() noexcept;
	bool spectator_peek_hands() const noexcept
	{
		return this->spectator_peek_hands_;
	}
	void trigger_spectator_step() noexcept;
	void set_safe_area_insets(float safe_top, float safe_bottom) noexcept;
	void set_left_handed(bool left_handed) noexcept;
	bool left_handed() const noexcept
	{
		return this->left_handed_;
	}
	DuelLayoutRects current_layout() const noexcept;
	const DuelViewCache& view_cache() const noexcept
	{
		return this->view_cache_;
	}
	const DuelModalHost& modals() const noexcept
	{
		return this->modals_;
	}
	const world::PostDuelProgressionResult& last_progression() const noexcept
	{
		return this->last_progression_;
	}

	static std::unique_ptr<DuelState> create_tutorial(std::shared_ptr<GameSession> session);

	static std::unique_ptr<DuelState> create_puzzle(std::shared_ptr<GameSession> session,
													world::PuzzleDef puzzle,
													PuzzleCompleteCallback on_solved = {});

	static std::unique_ptr<DuelState> create_resumed(std::shared_ptr<GameSession> session,
													 ResumeSnapshot snapshot,
													 MatchCompleteCallback on_complete = {},
													 bool show_resumed_toast = true);

	// Zero-circular-dependency cross-state handoffs for ReplayState & SpireState.
	static void set_pending_what_if_match(const rules::MatchState& state, std::string opp_name,
										  std::string deck_name,
										  std::string return_replay_id = {});
	static bool has_pending_what_if_match() noexcept;
	static std::optional<PendingWhatIfMatch> consume_pending_what_if_match();
	static std::unique_ptr<DuelState> create_what_if(std::shared_ptr<GameSession> session,
													 PendingWhatIfMatch pending);

	static void set_pending_spire_duel(SpireDuelLaunchConfig pending);
	static bool has_pending_spire_duel() noexcept;
	static std::optional<SpireDuelLaunchConfig> consume_pending_spire_duel();
	static std::unique_ptr<DuelState> create_spire(std::shared_ptr<GameSession> session,
												   SpireDuelLaunchConfig pending,
												   MatchCompleteCallback on_complete = {});
	static std::optional<PendingSpireResult> consume_pending_spire_result();

	static void set_pending_replay_id(std::string replay_id);
	static std::string consume_pending_replay_id();
	static void set_replay_launch_callback(ReplayLaunchCallback cb);

	void set_resume_context(DuelResumeKind kind, int round_index = 0,
							std::optional<world::LimitedRunState> limited_run = std::nullopt);

	void init() override;
	void on_activated() override;
	void on_deactivated() override;
	void on_resume() override;
	void update(float dt) override;
	void draw(labrador::Renderer& renderer) const override;
	void on_window_size_changed(int width, int height) override;

private:
	friend struct DuelModalDispatch;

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

	struct StackItemSnapshot
	{
		int stack_id = 0;
		int controller = 0;
		std::string card_id;
		rules::StackItemKind kind = rules::StackItemKind::spell;
		rules::Target target{};
		int source_permanent_id = 0;
		int saga_chapter = 0;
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

	using BoardSlotItem = DuelBoardSlotItem;
	using CombatTradeBadge = DuelCombatTradeBadge;

	enum class CursorZone : std::uint8_t
	{
		hand,
		lands,
		player_board,
		opp_board,
		controls,
	};

	enum class ControlId : std::uint8_t
	{
		primary,
		ctrl,
		left_action,
		mid_action,
		undo_tap,
		puzzle_hint,
		puzzle_undo,
		puzzle_reset,
		stack,
		supports,
		graveyard,
		exile,
		help,
		log,
		menu,
		phase_pip,
		spectator_peek,
		spectator_speed,
		spectator_pause,
		spectator_step,
	};

	struct ControlEntry
	{
		ControlId id = ControlId::primary;
		labrador::RectangleF rect{};
		std::size_t sub_index = 0;
	};

	struct ControlList
	{
		std::array<ControlEntry, 28> items{};
		std::size_t count = 0;

		void push(ControlId id, const labrador::RectangleF& rect,
				  std::size_t sub_index = 0) noexcept
		{
			if (this->count < this->items.size())
			{
				this->items[this->count++] = ControlEntry{id, rect, sub_index};
			}
		}
	};

	struct SlotOverlayEntry
	{
		const DuelCachedSlotData* data = nullptr;
		labrador::RectangleF draw_rect{};
	};

	struct MatchFeedbackStamp
	{
		bool valid = false;
		std::uint64_t next_command_seq = 0;
		int turn_number = 0;
		int active_player = 0;
		int priority_player = 0;
		rules::Phase phase = rules::Phase::mulligan;
		int human_life = 0;
		int opp_life = 0;
		std::size_t human_hand = 0;
		std::size_t opp_hand = 0;
		std::size_t human_lib = 0;
		std::size_t opp_lib = 0;
		std::size_t human_gy = 0;
		std::size_t opp_gy = 0;
		std::size_t human_exile = 0;
		std::size_t opp_exile = 0;
		std::size_t stack_size = 0;
		std::size_t pending_triggers = 0;
		std::size_t battlefield_size = 0;
		std::size_t action_log_size = 0;
		std::uint64_t action_log_hash = 0;
		std::size_t attackers_size = 0;
		std::size_t blocks_size = 0;
		int human_saga_chapters = 0;
		int opp_saga_chapters = 0;
		int total_perm_damage = 0;

		bool operator==(const MatchFeedbackStamp& other) const noexcept = default;
	};

	struct CoachHintCacheKey
	{
		bool valid = false;
		std::uint64_t reload_generation = 0;
		int human_seat = 0;
		int turn_number = 0;
		rules::Phase phase = rules::Phase::mulligan;
		std::uint64_t next_command_seq = 0;
		int active_player = 0;
		int priority_player = 0;
		bool match_over = false;
		std::size_t stack_size = 0;
		std::size_t pending_triggers = 0;
		bool needs_attackers = false;
		bool needs_blockers = false;
		bool needs_blocker_order = false;
		bool needs_cleanup_discard = false;
		bool needs_scry = false;
		bool needs_forced_discard = false;
		bool needs_forced_sacrifice = false;
		bool needs_land_fetch = false;
		bool needs_trigger_target = false;

		bool operator==(const CoachHintCacheKey& other) const noexcept = default;
	};

	void refresh_view();
	void sync_pack_reload();
	bool sync_forced_prompt_cursor() noexcept;
	std::vector<rules::BlockAssignment>
	filter_illegal_menace_single_blocks(const std::vector<rules::BlockAssignment>& blocks) const;
	void mark_view_cache_dirty() noexcept
	{
		this->view_cache_dirty_ = true;
	}
	DuelViewBuildInput make_view_build_input(const labrador::RenderResources* resources,
											 bool sync_wrapped_log, bool compute_coach,
											 std::string_view precomputed_coach) const noexcept;
	std::uint64_t compute_view_cache_hash() const noexcept;
	void refresh_view_cache();
	void request_duel_bgm();
	void start_match(std::uint64_t seed);
	void leave_to_club_hall();
	void show_toast(const std::string& text, float duration = 1.6f);
	void check_match_finished();
	bool is_custom_sandbox_skirmish() const noexcept;
	void enforce_puzzle_turn_limit();
	bool can_checkpoint_resume() const noexcept;
	void checkpoint_resume_state();
	void clear_duel_resume_checkpoint();
	float current_ai_step_delay() const noexcept;
	float current_auto_pass_delay() const noexcept;
	float current_phase_banner_duration() const noexcept;
	void sync_feedback_snapshots();
	MatchFeedbackStamp compute_feedback_stamp() const noexcept;
	void observe_match_feedback();
	void sync_puzzle_hint_cache(const labrador::RenderResources& resources);
	void toggle_puzzle_hint();
	void record_puzzle_action_snapshot(const rules::MatchState& pre_state);
	void commit_additional_cost_discard(std::size_t hand_index);
	bool execute_forced_discard(std::size_t hand_index);
	void execute_bottom_left_action();
	void execute_bottom_mid_action();
	std::optional<std::size_t> hit_test_hand_card(const std::vector<CardLayoutItem>& layout,
												  const labrador::Vector2F& pos) const noexcept;
	ControlList build_control_entries() const noexcept;
	void open_inspector(const std::string& card_id, int perm_id = -1,
						std::string stack_summary = {}, bool allow_foil = true);
	void close_inspector();
	void clamp_inspector_scroll();
	void open_graveyard_modal(int owner);
	void open_exile_modal(int owner);
	void open_support_modal(int owner);
	void open_log_modal();
	void open_land_tap_picker(rules::ManaColor color);
	void cycle_auto_pass_mode();
	bool handle_phase_pip_tap(const labrador::Vector2F& pos);
	bool handle_blocker_order_tap(const labrador::Vector2F& pos);
	void sync_pending_blocker_order();
	void push_puzzle_undo_snapshot();
	bool pop_puzzle_undo_snapshot();
	bool coach_hint_cache_dirty() noexcept;
	void record_coach_hint_cache();
	int human_seat() const noexcept
	{
		return (this->seat_is_ai_[0] && !this->seat_is_ai_[1]) ? 1 : 0;
	}
	int opp_seat() const noexcept
	{
		return 1 - this->human_seat();
	}
	std::size_t human_seat_idx() const noexcept
	{
		return static_cast<std::size_t>(this->human_seat());
	}
	std::size_t opp_seat_idx() const noexcept
	{
		return static_cast<std::size_t>(this->opp_seat());
	}
	bool is_human_seat(int seat) const noexcept
	{
		return seat >= 0 && seat <= 1 && !this->seat_is_ai_[static_cast<std::size_t>(seat)];
	}
	bool is_ai_seat(int seat) const noexcept
	{
		return seat >= 0 && seat <= 1 && this->seat_is_ai_[static_cast<std::size_t>(seat)];
	}
	int active_ai_seat() const noexcept;
	const std::vector<RulesHelpRow>& active_mode_row_views() const noexcept
	{
		return this->view_cache_.active_mode_row_views;
	}
	int active_mode_row_count() const noexcept
	{
		return static_cast<int>(this->view_cache_.active_mode_rows.size());
	}
	void update_foil_tilt(float dt, const PointerSnapshot& ptr, const UiInputSnapshot& ui);
	bool handle_spectator_tap(const labrador::Vector2F& pos);
	bool zone_viewer_is_exile() const noexcept;
	bool is_ability_picker_open() const noexcept
	{
		return this->modals_.ability_picker() != nullptr;
	}
	int ability_picker_perm_id() const noexcept;
	std::size_t ability_picker_count() const noexcept;
	bool show_graveyard_exile_view() const noexcept;
	std::string describe_focus_for_aria() const;
	void announce_aria_if_needed(bool nav_moved);
	void announce_modal_state_if_changed();
	void announce_inspector_card(const rules::CardDef& def, const rules::Permanent* perm,
								 std::string_view stack_summary,
								 std::string_view attached_summary) const;
	void toggle_rules_help(int initial_tab = -1);
	bool can_toggle_utility_modal() const noexcept;
	void open_stack_picker(StackPickerMode mode, const std::string& card_id, std::vector<int> ids);
	void close_stack_picker();
	void close_top_modal();
	ChoiceOverlayKind active_choice_overlay() const noexcept;
	bool is_bracket_or_limited_mode() const noexcept;
	bool is_menu_restart_disabled() const noexcept;
	bool is_rival_arc_duel() const noexcept;
	bool is_result_rematch_disabled() const noexcept;
	std::optional<std::size_t> next_pack_puzzle_index() const noexcept;
	std::optional<AcademyLessonId> next_academy_lesson_id() const noexcept;
	bool has_next_puzzle_result_action() const noexcept;
	void advance_to_next_puzzle_or_lesson();
	bool is_support_targeting_active() const noexcept;
	labrador::RectangleF result_exit_btn_rect() const noexcept;
	std::optional<std::size_t> first_activatable_ability(int perm_id) const noexcept;
	std::vector<std::size_t> activatable_abilities(int perm_id) const;
	bool open_ability_picker(int perm_id, std::vector<std::size_t> indices);
	void close_ability_picker() noexcept;
	bool activate_or_pick_ability(int perm_id);
	void apply_ability_picker_action(const PagedListAction& action);
	bool primary_action_has_playable_land() const noexcept;
	int incoming_unblocked_damage() const noexcept;
	bool has_instant_priority_play() const noexcept;
	void clear_self_target_confirm() noexcept;
	bool needs_self_target_confirm(const rules::Target& target) const noexcept;
	void clear_primary_confirm() noexcept;
	void reset_transient_interaction_state() noexcept;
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
	bool handle_ui_nav(const UiInputSnapshot& ui);
	void handle_modal_wheel(float wheel_delta);
	bool handle_choice_peek_tap(const labrador::Vector2F& pos, ChoiceOverlayKind kind);
	void draw_nav_focus_ring(labrador::DrawList& list) const;
	void clamp_cursor_index();
	std::size_t cursor_zone_count(CursorZone zone) const;
	std::optional<labrador::RectangleF> focused_main_rect() const;
	void clear_drag() noexcept;
	void handle_drag_started(const PointerSnapshot& ptr);
	void handle_drag_move(const PointerSnapshot& ptr);
	void handle_drag_released(const PointerSnapshot& ptr);
	bool hand_card_needs_drag_target(std::size_t hand_index) const noexcept;
	std::optional<rules::Target>
	hit_test_legal_target(const labrador::Vector2F& pos,
						  const std::vector<rules::Target>& legal) const;
	std::optional<rules::Target>
	hit_test_legal_target_cached(const labrador::Vector2F& pos,
								 const std::vector<rules::Target>& legal) const;
	int hit_test_blockable_attacker(const labrador::Vector2F& pos, int blocker_id) const;
	labrador::Vector2F board_slot_center_for(int controller, int perm_id) const;
	labrador::Colour flight_colour_for_card(const std::string& card_id) const noexcept;
	std::string flight_label_for_card(const std::string& card_id) const;
	void handle_mulligan_tap(const labrador::Vector2F& pos);
	void handle_menu_tap(const labrador::Vector2F& pos);
	void handle_result_tap(const labrador::Vector2F& pos);
	bool handle_puzzle_hud_tap(const labrador::Vector2F& pos);
	void apply_stack_popup_action(const PagedListAction& action);
	void apply_stack_picker_action(const PagedListAction& action);
	void apply_graveyard_action(const PagedListAction& action);
	void apply_support_action(const PagedListAction& action);
	void apply_log_action(const PagedListAction& action);

	static void decay_anim_list(std::vector<PermAnim>& list, float dt);
	static void upsert_anim(std::vector<PermAnim>& list, int instance_id, float duration);
	static float anim_ratio(const std::vector<PermAnim>& list, int instance_id) noexcept;

	bool human_needs_trigger_target() const noexcept;
	bool ai_needs_trigger_target() const noexcept;
	bool try_tap_or_activate_mana_badge(const DuelLandBadge& badge);
	std::vector<int> support_perm_ids_for(int controller) const;
	std::string format_attached_summary(int perm_id) const;

	// Wave 3 MTG v5, Adaptive BGM, Mood, and Replay helpers (lean, zero visual change when idle).
	std::string resolve_duel_mood_id() const;
	void update_adaptive_bgm_intensity() noexcept;
	void record_completed_replay();
	std::vector<int> ally_perm_ids_for(int controller) const;
	std::vector<std::pair<int, labrador::RectangleF>>
	compute_ally_chip_rects(int controller, const DuelLayoutRects& layout) const;
	bool handle_ally_chip_tap(const labrador::Vector2F& pos);
	bool handle_loyalty_overlay_tap(const labrador::Vector2F& pos);
	bool handle_loyalty_target_tap(const labrador::Vector2F& pos);
	bool handle_alt_cast_tap(const labrador::Vector2F& pos);
	bool handle_adv_exile_overlay_tap(const labrador::Vector2F& pos);
	void reset_alt_cast_for_hand(std::optional<std::size_t> hand_idx) noexcept;
	bool has_alt_cast_options_for_selected() const noexcept;
	bool has_active_v5_targeting() const noexcept;
	bool try_cast_with_alt_options(std::size_t hand_index);
	void draw_v5_overlays(labrador::DrawList& list, const labrador::RenderResources& resources,
						  labrador::FontHandle mono_font, labrador::FontHandle small_font,
						  const DuelLayoutRects& layout, const PaletteColours& pal) const;
	void toggle_inspector_face();
	bool is_review_replay_visible() const noexcept;
	labrador::RectangleF review_replay_btn_rect(const ResultOverlayLayout& rl) const noexcept;
	void open_saved_replay();
	bool try_cast_escape_from_graveyard(std::size_t gy_idx);

	std::vector<CardLayoutItem> compute_hand_layout() const;
	std::vector<labrador::RectangleF> compute_slot_frames(float y) const;
	std::vector<BoardSlotItem> compute_board_slots(int controller, float y) const;
	std::vector<BoardSlotHit> to_slot_hits(const std::vector<BoardSlotItem>& slots) const;
	TokenStackVisual summarize_token_stack(const BoardSlotItem& slot) const;
	int representative_perm_id(const BoardSlotItem& slot) const noexcept;
	std::string format_token_stack_summary(const BoardSlotItem& slot) const;
	std::vector<int> eligible_stack_attackers(const std::string& card_id) const;
	void adjust_attacker_stack(const std::string& card_id, int delta, bool toggle_all);
	std::vector<DuelLandBadge> compute_land_badges(int controller,
												   const DuelLayoutRects& layout) const;
	bool primary_button_enabled() const;

	std::shared_ptr<GameSession> session_;
	std::string player_deck_name_;
	std::string club_id_;
	world::NpcDef npc_;
	std::uint64_t seed_ = 1;
	MatchCompleteCallback on_complete_;
	MatchCompleteWithTelemetryCallback on_complete_with_telemetry_;
	PuzzleCompleteCallback on_puzzle_complete_;
	TelemetryCallback on_telemetry_;
	bool tutorial_mode_ = false;
	bool puzzle_mode_ = false;
	bool skirmish_mode_ = false;
	DuelLaunchMode launch_mode_ = DuelLaunchMode::standard;
	std::string spire_encounter_id_;
	std::string spire_mood_id_;
	std::string active_duel_mood_id_;
	std::string what_if_return_replay_id_;
	std::optional<rules::MatchState> what_if_initial_state_;
	int initial_starting_player_ = 0;
	bool initial_with_mulligan_ = true;
	rules::MatchRulesConfig initial_match_config_{};
	std::string saved_replay_id_;
	bool command_log_overflowed_ = false;
	bool inspector_show_back_face_ = false;
	std::vector<rules::AttackerTarget> pending_attacker_ally_targets_;
	int loyalty_picker_perm_id_ = -1;
	std::size_t loyalty_picker_page_ = 0;
	int pending_loyalty_perm_id_ = -1;
	std::size_t pending_loyalty_ability_idx_ = 0;
	bool alt_cast_kicked_ = false;
	bool alt_cast_back_face_ = false;
	std::size_t alt_cast_delve_count_ = 0;
	std::size_t alt_cast_convoke_count_ = 0;
	std::optional<std::size_t> alt_cast_last_hand_idx_;
	bool pending_alt_target_active_ = false;
	std::size_t pending_alt_hand_idx_ = 0;
	rules::CastOptions pending_alt_cast_opts_{};
	bool pending_adv_exile_target_active_ = false;
	std::size_t pending_adv_exile_idx_ = 0;
	bool adv_exile_picker_open_ = false;
	std::size_t adv_exile_picker_page_ = 0;
	bool pending_escape_target_active_ = false;
	std::size_t pending_escape_gy_idx_ = 0;
	rules::CastOptions pending_escape_opts_{};
	std::array<bool, 2> seat_is_ai_{false, true};
	std::array<bool, 2> pre_spectator_seat_is_ai_{false, true};
	std::array<rules::AiDifficulty, 2> seat_ai_tiers_{rules::AiDifficulty::veteran,
													  rules::AiDifficulty::veteran};
	std::array<rules::AiProfile, 2> seat_ai_profiles_{
		rules::AiProfile::from_difficulty(rules::AiDifficulty::veteran),
		rules::AiProfile::from_difficulty(rules::AiDifficulty::veteran)};
	std::array<std::vector<world::AiTellLine>, 2> seat_ai_tells_{};
	std::string active_tell_text_;
	float active_tell_timer_ = 0.0f;
	float tell_cooldown_timer_ = 0.0f;
	std::optional<labrador::RectangleF> last_played_hand_anchor_;
	bool spectator_paused_ = false;
	bool spectator_step_requested_ = false;
	int spectator_speed_ = 1;
	bool spectator_peek_hands_ = false;
	rules::DuelModifier modifier_ = rules::DuelModifier::none;
	rules::ModifierFlags modifiers_{};
	rules::MatchRuleOverrides rule_overrides_{};
	bool goldfish_mode_ = false;
	bool skirmish_has_sandbox_config_ = false;
	bool skirmish_custom_sandbox_ = false;
	rules::SandboxConfig skirmish_sandbox_config_{};
	world::PuzzleDef puzzle_;
	std::optional<AcademyLessonPreset> academy_preset_;
	bool show_puzzle_hint_ = false;
	std::string puzzle_wrapped_hint_;
	std::vector<std::string> puzzle_hints_;
	std::vector<std::string> puzzle_wrapped_hints_;
	std::size_t puzzle_hint_level_ = 0;
	bool puzzle_hints_large_text_ = false;
	float puzzle_hints_camera_scale_ = 0.0f;
	std::vector<rules::MatchState> puzzle_undo_stack_;
	int puzzle_action_count_ = 0;
	bool resumed_from_snapshot_ = false;
	bool show_resumed_toast_ = true;
	std::optional<rules::MatchState> resumed_match_state_;
	DuelResumeKind resume_kind_ = DuelResumeKind::campaign;
	bool is_title_defense_ = false;
	bool allow_rematch_ = true;
	bool exit_or_push_queued_ = false;
	int resume_round_index_ = 0;
	std::optional<world::LimitedRunState> resumed_limited_run_;
	std::optional<world::TournamentBracket> resumed_tournament_;
	rules::DuelModifier resumed_cup_modifier_ = rules::DuelModifier::none;
	rules::ModifierFlags resumed_cup_modifiers_{};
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
	rules::AiThinkJob ai_think_job_;

	std::optional<std::size_t> selected_hand_index_;
	DuelTargetFlow target_flow_;
	std::vector<int> pending_attackers_;
	std::vector<rules::BlockAssignment> pending_blocks_;
	std::vector<int> pending_blocker_order_;
	int pending_order_attacker_id_ = -1;
	std::optional<rules::ManaColor> pending_land_tap_color_;
	float inspector_scroll_ = 0.0f;
	bool inspector_show_reminders_ = true;
	bool inspector_allow_foil_ = true;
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
	std::vector<rules::Target> drag_legal_targets_;

	std::uint64_t seen_reload_generation_ = 0;
	bool pack_reloaded_since_match_start_ = false;
	CoachHintCacheKey coach_hint_cache_key_{};
	std::string cached_coach_hint_;

	DuelModalHost modals_;
	bool primary_confirm_armed_ = false;
	float primary_confirm_timer_ = 0.0f;
	float primary_confirm_debounce_timer_ = 0.0f;
	rules::Phase primary_confirm_phase_ = rules::Phase::main_1;
	int primary_confirm_turn_ = 0;
	std::size_t primary_confirm_stack_size_ = 0;
	std::size_t primary_confirm_pending_attackers_ = 0;
	std::size_t primary_confirm_pending_blocks_ = 0;
	int primary_confirm_priority_player_ = 0;
	bool self_target_confirm_armed_ = false;
	float self_target_confirm_timer_ = 0.0f;
	float self_target_confirm_debounce_timer_ = 0.0f;
	rules::Target self_target_confirm_target_{};

	bool view_cache_dirty_ = true;
	DuelViewCache view_cache_{};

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
	std::size_t last_player_lib_size_ = 0;
	std::size_t last_opp_lib_size_ = 0;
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
	MatchFeedbackStamp last_feedback_stamp_{};
	std::vector<int> scratch_perm_ids_;
	std::vector<int> scratch_creature_ids_;
	std::vector<PermDamageSnapshot> scratch_perm_damages_;
	std::vector<PermSnapshot> scratch_perm_snapshots_;
	std::vector<int> scratch_stack_ids_;
	std::vector<StackItemSnapshot> scratch_stack_items_;
	mutable std::vector<CompactCreatureTileItem> scratch_slot_batch_;
	mutable std::vector<SlotOverlayEntry> scratch_slot_overlays_;
	mutable std::vector<HandCardTileItem> scratch_hand_batch_;
	mutable std::vector<DeferredUiText> scratch_deferred_text_;

	float player_life_flash_ = 0.0f;
	float opp_life_flash_ = 0.0f;
	std::vector<PermAnim> perm_flashes_;
	std::vector<PermAnim> perm_pop_ins_;
	std::vector<PermAnim> trigger_pulses_;
	DuelFeedbackObserver feedback_observer_;
	std::vector<StackItemSnapshot> last_stack_items_;
	std::vector<int> last_attackers_;
	std::vector<rules::BlockAssignment> last_blocks_;

	bool result_recorded_ = false;
	bool match_conceded_ = false;
	world::DuelRewardSummary last_reward_;
	world::PostDuelProgressionResult last_progression_;
	std::string result_wrapped_quote_;
	bool result_quote_large_text_ = false;
	float result_quote_camera_scale_ = 0.0f;
	std::string result_bonus_pack_name_;

	// Main-board keyboard/gamepad cursor state (overlay cursors live in modals_).
	CursorZone cursor_zone_ = CursorZone::hand;
	std::size_t cursor_index_ = 0;
	float focus_pulse_ = 0.0f;
	labrador::Vector2F last_pointer_pos_{logical_width * 0.5f, logical_height * 0.5f};
	labrador::Vector2F foil_tilt_{0.0f, 0.0f};

	// ARIA deduplication state (throttling/coalescing runs inside GameSession).
	bool aria_initialized_ = false;
	int last_aria_turn_ = -1;
	int last_aria_active_player_ = -1;
	rules::Phase last_aria_phase_ = rules::Phase::mulligan;
	int last_aria_priority_player_ = -1;
	DuelModalKind last_aria_modal_kind_ = DuelModalKind::none;
	ChoiceOverlayKind last_aria_choice_overlay_ = ChoiceOverlayKind::none;
	bool last_aria_peek_ = false;
	int last_aria_help_tab_ = -1;
	int last_aria_help_page_ = -1;
	bool last_aria_zone_exile_ = false;
	MenuConfirmAction last_aria_menu_confirm_ = MenuConfirmAction::none;
	std::string last_aria_focus_text_;
};
} // namespace manaclub::game
