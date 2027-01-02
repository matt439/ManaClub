#pragma once

#include "engine/math/rectanglef.h"
#include "engine/math/vector2f.h"
#include "game/duel_layout.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
struct BoardSlotHit
{
	bool is_token_stack = false;
	std::string card_id;
	std::vector<int> instance_ids;
	labrador::RectangleF rect;
};

enum class TargetingMode : std::uint8_t
{
	none,
	spell_from_hand,
	flashback_from_graveyard,
	equip_ability,
	activated_ability,
	trigger_target,
	forced_sacrifice,
};

enum class StackPickerMode : std::uint8_t
{
	none,
	spell_target,
	ability_target,
	trigger_target,
	equip_target,
	sacrifice_target,
	land_tap,
};

struct PendingCastState
{
	bool active = false;
	TargetingMode mode = TargetingMode::none;
	bool from_graveyard = false;
	std::size_t zone_index = 0;
	int source_perm_id = 0;
	std::size_t ability_index = 0;
	int chosen_mode = -1;
	int chosen_x = 0;
	bool x_confirmed = false;
	int max_x = 0;
	int additional_cost_perm_id = 0;
	std::optional<std::size_t> additional_cost_hand_index;
	bool awaiting_mode = false;
	bool awaiting_x = false;
	bool awaiting_sac_perm = false;
	bool awaiting_discard_hand = false;
	bool awaiting_target = false;
	bool counter_target_mode = false;
	bool graveyard_target_mode = false;
	bool support_target_mode = false;
	bool support_only_target_mode = false;
	bool land_target_mode = false;
	int preferred_support_tab = 1;
	rules::Target primary_target{};
	rules::Target secondary_target{};
};

enum class TargetFlowStatus : std::uint8_t
{
	noop,
	advanced,
	committed_spell,
	committed_flashback,
	committed_equip,
	committed_ability,
	committed_trigger,
	committed_sacrifice,
	needs_stack_picker,
	open_stack_popup,
	open_graveyard_picker,
	open_support_picker,
	cancelled,
	invalid_target,
	ward_mana_shortfall,
	failed,
};

struct TargetFlowResult
{
	TargetFlowStatus status = TargetFlowStatus::noop;
	std::string toast;
	float toast_duration = 1.6f;
	int flash_perm_id = 0;
	int ward_tax = 0;
	bool trigger_ai_delay = false;
	bool checkpoint_needed = false;
	bool check_match_over = false;
	bool clear_hand_selection = false;
	bool close_stack_popup = false;
	bool close_support_modal = false;
	bool close_graveyard_modal = false;
	int support_picker_tab = 1;
	StackPickerMode stack_picker_mode = StackPickerMode::none;
	std::string stack_picker_card_id;
	std::vector<int> stack_picker_ids;
};

struct TargetPromptInfo
{
	std::string text;
	bool is_danger = false;
	bool is_accent = false;
};

class DuelTargetFlow
{
public:
	const PendingCastState& state() const noexcept
	{
		return this->state_;
	}

	TargetingMode active_mode(const rules::MatchState& match, int player) const noexcept;

	bool is_targeting(const rules::MatchState& match, int player,
					  std::optional<std::size_t> drag_hand_index = std::nullopt) const noexcept;

	bool is_busy(const rules::MatchState& match, int player) const noexcept;

	bool awaits_modal_overlay() const noexcept;
	bool awaiting_mode() const noexcept
	{
		return this->state_.active && this->state_.awaiting_mode;
	}
	bool awaiting_x() const noexcept
	{
		return this->state_.active && this->state_.awaiting_x;
	}
	bool awaiting_sac_perm() const noexcept
	{
		return this->state_.active && this->state_.awaiting_sac_perm;
	}
	bool awaiting_discard_hand() const noexcept
	{
		return this->state_.active && this->state_.awaiting_discard_hand;
	}
	bool awaiting_target() const noexcept
	{
		return this->state_.active && this->state_.awaiting_target;
	}
	bool counter_target_mode() const noexcept
	{
		return this->state_.active && this->state_.counter_target_mode;
	}
	bool graveyard_target_mode() const noexcept
	{
		return this->state_.active && this->state_.graveyard_target_mode;
	}
	bool support_target_mode() const noexcept
	{
		return this->state_.active && this->state_.support_target_mode;
	}
	bool support_only_target_mode() const noexcept
	{
		return this->state_.active && this->state_.support_only_target_mode;
	}
	bool land_target_mode() const noexcept
	{
		return this->state_.active && this->state_.land_target_mode;
	}
	int preferred_support_tab() const noexcept
	{
		return this->state_.preferred_support_tab;
	}
	bool has_primary_target() const noexcept
	{
		return this->state_.active && this->state_.primary_target.kind != rules::TargetKind::none;
	}
	rules::Target primary_target() const noexcept
	{
		return this->state_.primary_target;
	}

	void reset() noexcept;
	TargetFlowResult cancel(std::string_view toast_msg = "Cast cancelled");

	const rules::CardDef* active_card_def(const rules::MatchState& match,
										  const rules::CardCatalog& catalog,
										  int player) const noexcept;

	std::vector<rules::SpellEffect> active_spell_effects(const rules::CardDef& def) const;

	std::vector<rules::Target>
	legal_targets(const rules::MatchState& match, const rules::CardCatalog& catalog, int player,
				  std::optional<std::size_t> drag_hand_index = std::nullopt) const;

	TargetPromptInfo active_prompt_text(const rules::MatchState& match,
										const rules::CardCatalog& catalog, int player) const;

	int ward_cost_for_target(const rules::MatchState& match, const rules::CardCatalog& catalog,
							 int player, const rules::Target& target) const noexcept;

	std::vector<int> auto_tap_preview(const rules::MatchState& match,
									  const rules::CardCatalog& catalog, int player,
									  std::optional<std::size_t> selected_hand_index) const;

	static bool tokens_have_mixed_state(
		const rules::MatchState& match, const std::vector<int>& ids,
		const std::vector<rules::BlockAssignment>& pending_blocks = {}) noexcept;

	bool hand_card_needs_drag_target(const rules::MatchState& match,
									 const rules::CardCatalog& catalog, int player,
									 std::size_t hand_index) const noexcept;

	static std::optional<rules::Target>
	hit_test_legal_target(const labrador::Vector2F& pos, const DuelLayoutRects& layout,
						  const std::vector<BoardSlotHit>& opp_slots,
						  const std::vector<BoardSlotHit>& plr_slots,
						  const std::vector<rules::Target>& legal, int player = 0);

	static std::optional<rules::Target>
	hit_test_legal_target(const labrador::Vector2F& pos, const DuelLayoutRects& layout,
						  const std::vector<BoardSlotHit>& opp_slots,
						  const std::vector<BoardSlotHit>& plr_slots,
						  const std::vector<rules::Target>& legal, int player,
						  const rules::MatchState& match, const rules::CardCatalog& catalog,
						  std::span<const int> opp_ally_ids = {},
						  std::span<const int> plr_ally_ids = {});

	static std::optional<int> hit_test_opponent_ally(const labrador::Vector2F& pos,
													 const DuelLayoutRects& layout,
													 std::span<const int> opp_ally_ids) noexcept;

	static bool set_attacker_ally_target(const rules::MatchState& match,
										 const rules::CardCatalog& catalog, int player,
										 std::vector<rules::AttackerTarget>& targets,
										 int attacker_id, int ally_perm_id);

	TargetFlowResult begin_cast_from_hand(rules::MatchState& match,
										  const rules::CardCatalog& catalog, int player,
										  std::size_t hand_index);

	TargetFlowResult begin_flashback_from_graveyard(rules::MatchState& match,
													const rules::CardCatalog& catalog, int player,
													std::size_t gy_index);

	TargetFlowResult begin_equip(const rules::MatchState& match, const rules::CardCatalog& catalog,
								 int player, int equipment_perm_id);

	TargetFlowResult begin_ability(rules::MatchState& match, const rules::CardCatalog& catalog,
								   int player, int perm_id, std::size_t ability_index);

	TargetFlowResult select_modal_mode(rules::MatchState& match, const rules::CardCatalog& catalog,
									   int player, int mode_index);

	void adjust_x(int delta) noexcept;
	void set_x_to_max() noexcept;
	TargetFlowResult confirm_x(rules::MatchState& match, const rules::CardCatalog& catalog,
							   int player);

	TargetFlowResult select_additional_cost_sac(rules::MatchState& match,
												const rules::CardCatalog& catalog, int player,
												int perm_id);

	TargetFlowResult select_additional_cost_discard(rules::MatchState& match,
													const rules::CardCatalog& catalog, int player,
													std::size_t hand_index);

	TargetFlowResult
	resolve_target_tap(rules::MatchState& match, const rules::CardCatalog& catalog, int player,
					   const labrador::Vector2F& pos, const DuelLayoutRects& layout,
					   const std::vector<BoardSlotHit>& opp_slots,
					   const std::vector<BoardSlotHit>& plr_slots,
					   const std::vector<rules::BlockAssignment>& pending_blocks = {});

	TargetFlowResult resolve_target_choice(rules::MatchState& match,
										   const rules::CardCatalog& catalog, int player,
										   const rules::Target& target);

	TargetFlowResult commit_pending_cast(rules::MatchState& match,
										 const rules::CardCatalog& catalog, int player);

private:
	TargetFlowResult advance_pending_cast(rules::MatchState& match,
										  const rules::CardCatalog& catalog, int player);

	rules::ManaCost compute_total_cast_cost(const rules::MatchState& match,
											const rules::CardCatalog& catalog, int player,
											const rules::CardDef& def, const rules::Target& primary,
											const rules::Target& secondary) const;

	PendingCastState state_{};
};

// Applies puzzle turn-limit resolution to `match`. Returns true if the
// match outcome was newly assigned (caller should run post-match handling).
bool apply_puzzle_turn_limit(rules::MatchState& match, rules::PuzzleGoal goal, int turn_limit,
							 int human_seat = 0) noexcept;
} // namespace manaclub::game
