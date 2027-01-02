#pragma once

#include "engine/math/rectanglef.h"
#include "engine/math/vector2f.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/duel_hud.h"
#include "game/duel_layout.h"
#include "game/duel_modals.h"
#include "game/duel_target_flow.h"
#include "game/tutorial_script.h"
#include "game/ui_theme.h"
#include "rules/catalog.h"
#include "rules/match.h"
#include "world/campaign.h"
#include "world/pack.h"
#include "world/puzzle.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game
{
struct DuelBoardSlotItem
{
	bool is_token_stack = false;
	std::string card_id;
	std::vector<int> instance_ids;
	labrador::RectangleF rect;
};

struct DuelCombatTradeBadge
{
	int perm_id = 0;
	std::string label;
	bool is_danger = false;
	bool is_trade = false;
	bool is_good = false;
	bool is_trample = false;
	bool self_dies = false;
	bool opp_dies = false;
	int trample_damage = 0;
	bool has_double_strike = false;
};

struct DuelUnblockedFaceTag
{
	int perm_id = 0;
	int damage = 0;
	bool has_double_strike = false;
	bool is_trample = false;
};

struct DuelLiveLinkArrow
{
	labrador::Vector2F from{};
	labrador::Vector2F to{};
	bool is_stack = false;
	bool is_harmful = false;
	bool is_top_stack = true;
	bool is_secondary = false;
};

struct DuelBlockerOrderBadge
{
	int perm_id = 0;
	int order_rank = 1;
};

struct DuelArrowGroup
{
	bool player_blocking = true;
	int src_idx = 0;
	int dst_idx = 0;
	int count = 0;
};

struct DuelCachedHandItem
{
	std::size_t hand_index = 0;
	labrador::RectangleF rect;
	bool playable = false;
	bool can_cycle = false;
	bool foiled = false;
};

struct DuelCachedSlotData
{
	DuelBoardSlotItem slot;
	int representative_perm_id = -1;
	int attached_count = 0;
	TokenStackVisual token_visual;
	bool is_target = false;
	bool is_can_attack = false;
	bool is_selected_blocker = false;
	bool is_attacking = false;
	bool is_blocking = false;
	bool is_selected_stack = false;
	bool is_primary_fight = false;
	bool is_sac_candidate = false;
	bool has_activatable_ability = false;
	bool foiled = false;
	std::string stack_summary;
	std::string ward_label;
};

struct DuelCachedSupportRow
{
	int perm_id = 0;
	std::vector<int> instance_ids;
	bool is_token_stack = false;
	int ready_count = 0;
	int tapped_count = 0;
	std::string tag;
	std::string status;
	std::string right_label;
	bool is_saga = false;
	bool can_activate = false;
	bool can_equip_any = false;
};

struct DuelViewCache
{
	bool valid = false;
	std::uint64_t state_hash = 0;

	DuelLayoutRects layout{};
	std::vector<labrador::RectangleF> opp_slot_frames;
	std::vector<labrador::RectangleF> plr_slot_frames;
	std::vector<DuelCachedSlotData> opp_slots;
	std::vector<DuelCachedSlotData> plr_slots;
	std::vector<DuelCachedHandItem> hand_items;
	std::vector<DuelLandBadge> opp_lands;
	std::vector<DuelLandBadge> plr_lands;
	std::vector<rules::Target> legal_targets;
	std::vector<rules::BlockAssignment> preview_blocks;
	std::vector<DuelCombatTradeBadge> trade_badges;
	std::vector<DuelArrowGroup> arrow_groups;
	std::vector<DuelUnblockedFaceTag> face_tags;
	std::vector<DuelLiveLinkArrow> live_links;
	std::vector<DuelBlockerOrderBadge> blocker_order_badges;

	DuelLandTotals opp_land_totals{};
	DuelLandTotals plr_land_totals{};
	bool can_undo_safe = false;
	std::optional<rules::UndoActionKind> undo_kind;
	std::optional<rules::ManaColor> undo_refund_color;
	int projected_opp_delta = 0;
	int projected_plr_delta = 0;
	int projected_opp_life = 20;
	int projected_plr_life = 20;
	bool projected_opp_lethal = false;
	bool projected_plr_lethal = false;
	rules::CastBlockReason selected_cast_block_reason = rules::CastBlockReason::none;
	std::string selected_shortfall_label;
	std::array<bool, rules::mana_color_count> shortfall_pulse_colors{};
	std::string ctrl_label = "AUTO";
	bool ctrl_active = false;
	bool ctrl_accent = false;
	std::string puzzle_hint_label;
	std::string coach_hint;
	bool has_playmat_cosmetic = false;
	labrador::Colour playmat_primary{};
	labrador::Colour playmat_secondary{};
	labrador::Colour playmat_accent{};

	std::vector<int> player_support_ids;
	std::vector<int> opp_support_ids;
	int player_support_count = 0;
	int opp_support_count = 0;
	std::vector<DuelCachedSupportRow> player_support_rows;
	std::vector<DuelCachedSupportRow> opp_support_rows;
	std::vector<DuelAllyChipItem> opp_allies;
	std::vector<DuelAllyChipItem> player_allies;
	std::vector<std::string> adventure_exile_cards;
	std::size_t adventure_exile_count = 0;
	bool can_escape_from_gy = false;
	std::vector<bool> player_gy_can_flashback;
	std::vector<bool> player_gy_can_escape;
	std::vector<std::string> stack_target_lines;
	std::vector<std::string> wrapped_log_lines;
	std::vector<std::string> wrapped_log_source;
	float wrapped_log_camera_scale = 0.0f;
	bool wrapped_log_large_text = false;

	TargetPromptInfo prompt{};
	std::string status_line;
	bool status_accent = false;
	bool status_danger = false;
	bool is_targeting = false;
	bool is_drag_targeting = false;
	bool human_needs_trigger = false;
	bool human_needs_sac = false;
	bool human_needs_discard = false;
	bool human_needs_fetch = false;
	bool human_needs_scry = false;
	bool has_flashback = false;
	bool opp_is_legal_target = false;
	bool plr_is_legal_target = false;
	bool support_targeting_equip = false;
	bool primary_confirm_active = false;
	std::string modifier_short_tag;
	int opp_emblem_count = 0;
	int plr_emblem_count = 0;
	std::vector<std::pair<std::string, std::string>> active_mode_rows;
	std::vector<RulesHelpRow> active_mode_row_views;
	std::vector<bool> mulligan_hand_foiled;
	bool inspector_foiled = false;

	std::vector<bool> modal_option_legal;
	std::string x_cost_line;
	std::size_t x_preview_land_count = 0;
	std::string scry_wrapped_rules;
	std::string scry_card_id;
	float scry_camera_scale = 0.0f;
	bool scry_large_text = false;

	std::string tutorial_hint;
	std::string puzzle_diff_label;
	int puzzle_turns_left = 0;
	bool puzzle_is_survive = false;

	std::string primary_label;
	bool primary_enabled = false;
	bool primary_accent = false;
	bool primary_small_font = false;
	bool left_visible = false;
	std::string left_label;
	bool left_enabled = false;
	bool left_active = false;
	bool mid_visible = false;
	std::string mid_label;
	bool mid_enabled = false;
	bool mid_active = false;
	bool mid_accent = false;
	bool use_cycle_widths = false;
};

enum class DuelViewDragKind : std::uint8_t
{
	none,
	hand_card,
	attacker,
	blocker,
};

struct DuelViewBuildInput
{
	const rules::MatchState* match = nullptr;
	const rules::CardCatalog* catalog = nullptr;
	const world::PackData* pack = nullptr;
	const world::CampaignSave* save = nullptr;
	const PaletteColours* palette = nullptr;
	const DuelTargetFlow* target_flow = nullptr;
	const DuelModalHost* modals = nullptr;
	const world::PuzzleDef* puzzle = nullptr;
	const AcademyLessonPreset* academy_preset = nullptr;
	const labrador::RenderResources* resources = nullptr;
	labrador::FontHandle small_font{};

	int human_seat = 0;
	bool seat0_is_ai = false;
	bool seat1_is_ai = true;
	bool spectator_mode = false;
	bool spectator_paused = false;
	int spectator_speed = 1;
	bool spectator_peek_hands = false;
	int active_ai_seat = -1;
	bool puzzle_mode = false;
	bool tutorial_mode = false;
	bool skirmish_mode = false;
	std::uint64_t reload_generation = 0;

	std::size_t puzzle_hint_count = 0;
	std::size_t puzzle_hint_level = 0;
	bool show_puzzle_hint = false;
	std::size_t puzzle_undo_depth = 0;

	std::optional<std::size_t> selected_hand_index;
	std::span<const int> pending_attackers{};
	std::span<const rules::BlockAssignment> pending_blocks{};
	std::span<const int> pending_blocker_order{};
	int selected_blocker_id = -1;
	std::string_view selected_attacker_stack_card_id{};

	DuelViewDragKind drag_kind = DuelViewDragKind::none;
	std::size_t drag_hand_index = 0;
	int drag_perm_id = -1;
	int drag_hover_attacker_id = -1;
	std::optional<rules::Target> drag_hover_target;

	bool zone_viewer_show_exile = false;
	int ability_picker_perm_id = -1;
	std::size_t ability_picker_count = 0;
	bool inspector_allow_foil = true;
	bool primary_confirm_active = false;
	bool toast_active = false;
	std::string_view toast_text{};

	float view_height = logical_height;
	float safe_top = 0.0f;
	float safe_bottom = 0.0f;
	bool left_handed = false;
	float camera_scale = 1.0f;
	bool large_text = false;
	bool colorblind = false;
	bool high_contrast = false;

	bool compute_coach_hint = false;
	std::string_view precomputed_coach_hint{};
	bool sync_wrapped_log = true;
};

std::uint64_t compute_duel_view_cache_hash(const DuelViewBuildInput& input) noexcept;
void build_duel_view_cache(const DuelViewBuildInput& input, DuelViewCache& out);
} // namespace manaclub::game
