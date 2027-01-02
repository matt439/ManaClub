#pragma once

#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "game/duel_layout.h"
#include "game/ui_theme.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
class PackAssets;

struct DuelLandBadge
{
	rules::ManaColor color = rules::ManaColor::white;
	labrador::RectangleF rect;
	int total = 0;
	int untapped = 0;
	int preview_tap = 0;
	bool has_dual = false;
	bool shortfall_pulse = false;
	bool is_colorless = false;
	bool has_non_land = false;
};

struct DuelLandTotals
{
	int untapped = 0;
	int total = 0;
	bool has_any_dual = false;
	int non_land_untapped = 0;
	int non_land_total = 0;
	int colorless_untapped = 0;
	int colorless_total = 0;
};

struct DuelManaSources
{
	std::vector<DuelLandBadge> badges;
	DuelLandTotals totals{};
};

struct DuelHudTopBarModel
{
	std::string_view opponent_name;
	std::string_view opponent_portrait;
	int opponent_life = 20;
	int opponent_hand_count = 0;
	int opponent_library_count = 0;
	int opponent_graveyard_count = 0;
	int opponent_exile_count = 0;
	bool opponent_is_legal_target = false;
	bool opponent_life_flashing = false;
	bool show_rules_help = false;
	bool show_log_modal = false;
	bool show_menu_overlay = false;
	bool show_opp_graveyard = false;
	std::string_view modifier_short_tag;
	std::span<const DuelLandBadge> opponent_lands;
	float camera_scale = 1.0f;
	int opponent_support_count = 0;
	bool show_opp_support = false;
	bool show_opp_exile = false;
	int projected_life_delta = 0;
	int projected_life = 20;
	bool projected_lethal = false;
	float pulse_time = 0.0f;
	bool reduce_motion = false;
	int opponent_emblem_count = 0;
	bool spectator_mode = false;
	// >0 moves H/L counts into the name row so the avatar-column ally chips stay clear.
	int opponent_ally_count = 0;
};

struct DuelHudCenterBarModel
{
	int turn_number = 1;
	bool player_active = true;
	rules::Phase phase = rules::Phase::main_1;
	std::string_view status_line;
	bool highlight_accent = false;
	bool status_is_danger = false;
	std::size_t stack_size = 0;
	float camera_scale = 1.0f;
	bool player_has_priority = true;
	rules::PhaseStopMask phase_stops{};
	bool spectator_mode = false;
};

struct DuelHudLandStripModel
{
	std::span<const DuelLandBadge> player_lands;
	const rules::ManaPool* mana_pool = nullptr;
	bool has_undo = false;
	int total_lands = 0;
	int untapped_lands = 0;
	bool has_any_dual = false;
	std::optional<rules::UndoActionKind> undo_kind;
	std::optional<rules::ManaColor> undo_refund_color;
	float pulse_time = 0.0f;
	bool reduce_motion = false;
	int opponent_emblem_count = 0;
	bool spectator_mode = false;
};

using DuelAvatarChipDrawFn = void (*)(labrador::DrawList& list,
									  const labrador::RenderResources& resources,
									  labrador::FontHandle small_font, const PackAssets* assets,
									  std::string_view avatar_id, std::string_view fallback_name,
									  const labrador::RectangleF& rect, const PaletteColours& pal,
									  const void* ctx);

struct DuelHudPlayerBarModel
{
	int player_life = 20;
	int hand_count = 0;
	int library_count = 0;
	int support_count = 0;
	int exile_count = 0;
	int graveyard_count = 0;
	bool player_is_legal_target = false;
	bool player_life_flashing = false;
	bool support_active = false;
	bool graveyard_active = false;
	bool has_flashback = false;
	bool exile_active = false;
	int projected_life_delta = 0;
	int projected_life = 20;
	bool projected_lethal = false;
	float pulse_time = 0.0f;
	bool reduce_motion = false;
	std::string_view equipped_card_back_id;
	const PackAssets* assets = nullptr;
	std::string_view equipped_avatar_id;
	std::string_view player_name;
	DuelAvatarChipDrawFn draw_avatar_chip = nullptr;
	const void* avatar_chip_ctx = nullptr;
	int player_emblem_count = 0;
	bool spectator_mode = false;
};

struct DuelHudBannerModel
{
	bool puzzle_mode = false;
	int puzzle_turns_left = 0;
	bool puzzle_has_hint = false;
	bool puzzle_hint_open = false;
	std::string_view puzzle_difficulty_label;
	bool show_tutorial_banner = false;
	std::string_view tutorial_hint;
	float camera_scale = 1.0f;
	std::string_view puzzle_hint_label;
	bool puzzle_has_undo = false;
	bool show_coach_banner = false;
	std::string_view coach_hint;
	bool puzzle_is_survive = false;
};

struct DuelHudBottomBarModel
{
	bool left_visible = false;
	std::string_view left_label;
	bool left_enabled = true;
	bool left_active = false;
	bool mid_visible = false;
	std::string_view mid_label;
	bool mid_enabled = true;
	bool mid_active = false;
	bool mid_accent = false;
	bool use_cycle_widths = false;
	bool full_control = false;
	std::string_view primary_label;
	bool primary_enabled = true;
	bool primary_accent = false;
	std::string_view ctrl_label = "AUTO";
	bool ctrl_accent = false;
	std::string_view cast_shortfall_label;
	bool primary_small_font = false;
};

const char* duel_phase_short_label(rules::Phase phase) noexcept;

inline constexpr std::size_t duel_phase_pip_count = 8;
rules::Phase duel_phase_pip_phase(std::size_t index) noexcept;
const char* duel_phase_pip_label(std::size_t index) noexcept;
std::array<labrador::RectangleF, duel_phase_pip_count>
duel_phase_pip_rects(const DuelLayoutRects& layout) noexcept;
std::array<labrador::RectangleF, duel_phase_pip_count>
duel_phase_pip_hit_rects(const DuelLayoutRects& layout) noexcept;
labrador::RectangleF duel_player_avatar_rect(const DuelLayoutRects& layout) noexcept;
labrador::RectangleF duel_opp_sup_rect(const DuelLayoutRects& layout, bool has_modifier) noexcept;
labrador::RectangleF duel_puzzle_undo_rect(const DuelLayoutRects& layout, bool has_undo) noexcept;
labrador::RectangleF duel_floating_mana_bounds(std::span<const DuelLandBadge> player_lands,
											   bool has_any_dual, bool has_undo) noexcept;

DuelManaSources compute_duel_mana_sources(const rules::MatchState& match,
										  const rules::CardCatalog& catalog, int player_index,
										  const std::vector<int>& auto_tap_preview = {});

DuelLandTotals compute_duel_land_totals(const rules::MatchState& match,
										const rules::CardCatalog& catalog, int controller) noexcept;

std::vector<DuelLandBadge> compute_duel_land_badges(const rules::MatchState& match,
													const rules::CardCatalog& catalog,
													int controller, int human_player,
													const DuelLayoutRects& layout,
													std::span<const int> auto_tap_preview = {});

void draw_duel_top_bar(labrador::DrawList& list, const labrador::RenderResources& resources,
					   labrador::FontHandle mono_font, labrador::FontHandle small_font,
					   const PackAssets* assets, const DuelLayoutRects& layout,
					   const PaletteColours& pal, const DuelHudTopBarModel& model);

void draw_duel_center_bar(labrador::DrawList& list, const labrador::RenderResources& resources,
						  labrador::FontHandle mono_font, labrador::FontHandle small_font,
						  const DuelLayoutRects& layout, const PaletteColours& pal,
						  const DuelHudCenterBarModel& model);

void draw_duel_land_strip(labrador::DrawList& list, const labrador::RenderResources& resources,
						  labrador::FontHandle small_font, const DuelLayoutRects& layout,
						  const PaletteColours& pal, const DuelHudLandStripModel& model);

void draw_duel_player_bar(labrador::DrawList& list, const labrador::RenderResources& resources,
						  labrador::FontHandle mono_font, labrador::FontHandle small_font,
						  const DuelLayoutRects& layout, const PaletteColours& pal,
						  const DuelHudPlayerBarModel& model);

void draw_duel_banner_strip(labrador::DrawList& list, const labrador::RenderResources& resources,
							labrador::FontHandle small_font, const DuelLayoutRects& layout,
							const PaletteColours& pal, const DuelHudBannerModel& model);

struct DuelAllyChipItem
{
	int perm_id = 0;
	std::string card_id;
	std::string name;
	std::string art_key;
	int loyalty = 0;
	bool can_activate = false;
	bool activated_this_turn = false;
	bool selected = false;
	bool is_legal_target = false;
	bool is_attack_target = false;
	std::optional<rules::ManaColor> color{};
};

void draw_ally_chips(labrador::DrawList& list, const labrador::RenderResources& resources,
					 labrador::FontHandle small_font, const PackAssets* assets,
					 std::span<const labrador::RectangleF, 2> rects,
					 std::span<const DuelAllyChipItem> allies, const PaletteColours& pal,
					 float pulse_time = 0.0f, bool reduce_motion = false);

void draw_duel_bottom_bar(labrador::DrawList& list, const labrador::RenderResources& resources,
						  labrador::FontHandle mono_font, labrador::FontHandle small_font,
						  const DuelLayoutRects& layout, const PaletteColours& pal,
						  const DuelHudBottomBarModel& model);
} // namespace manaclub::game
