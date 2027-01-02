#pragma once

#include "engine/math/rectanglef.h"
#include "game/ui_theme.h"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace manaclub::game
{
inline constexpr float min_touch_target_height = 24.0f;
inline constexpr float min_touch_target_gap = 4.0f;

constexpr labrador::RectangleF mirror_rect_x(const labrador::RectangleF& rect, bool mirrored,
											 float canvas_width = logical_width) noexcept
{
	return mirrored ? labrador::RectangleF(canvas_width - rect.x - rect.width, rect.y, rect.width,
										   rect.height)
					: rect;
}

struct DuelLayoutRects
{
	float view_height = logical_height;
	float extra_h = 0.0f;
	float safe_top = 0.0f;
	float safe_bottom = 0.0f;
	bool left_handed = false;

	float slot_height = 58.0f;
	float opp_land_y = 33.0f;
	float opp_creature_y = 61.0f;
	float player_creature_y = 161.0f;
	float player_land_y = 226.0f;
	float drag_attack_threshold_y = 140.0f;

	// Full horizontal zone bands.
	labrador::RectangleF opp_bar;
	labrador::RectangleF center_bar;
	labrador::RectangleF player_land_bar;
	labrador::RectangleF player_bar;
	labrador::RectangleF banner_strip;
	labrador::RectangleF hand_area;
	labrador::RectangleF bottom_bar;

	// Opponent top bar controls & info (mirrored when left_handed).
	labrador::RectangleF opp_life_rect;
	labrador::RectangleF opp_gy_btn_rect;
	labrador::RectangleF opp_exile_rect;
	labrador::RectangleF opp_portrait_rect;
	labrador::RectangleF opp_name_rect;
	labrador::RectangleF opp_counts_rect;
	labrador::RectangleF modifier_badge_rect;
	labrador::RectangleF help_btn_rect;
	labrador::RectangleF log_btn_rect;
	labrador::RectangleF menu_btn_rect;

	// Center phase bar elements.
	labrador::RectangleF center_text_rect;
	labrador::RectangleF stack_badge_rect;

	// Player land & floating mana strip elements.
	labrador::RectangleF floating_mana_area;
	labrador::RectangleF undo_tap_rect;

	// Player status strip elements.
	labrador::RectangleF player_life_rect;
	labrador::RectangleF player_counts_rect;
	labrador::RectangleF player_sup_btn_rect;
	labrador::RectangleF player_exile_rect;
	labrador::RectangleF player_gy_btn_rect;
	labrador::RectangleF player_fb_pill_rect;

	// Tutorial / puzzle strip & hint overlay.
	labrador::RectangleF tutorial_banner_rect;
	labrador::RectangleF puzzle_turns_rect;
	labrador::RectangleF puzzle_hint_btn;
	labrador::RectangleF puzzle_reset_btn;
	labrador::RectangleF puzzle_diff_rect;
	labrador::RectangleF puzzle_hint_overlay;

	// Bottom one-thumb action bar buttons (mirrored when left_handed).
	labrador::RectangleF left_action_btn;
	labrador::RectangleF mid_action_btn;
	labrador::RectangleF cycle_left_btn;
	labrador::RectangleF cycle_mid_btn;
	labrador::RectangleF ctrl_btn;
	labrador::RectangleF pass_btn;

	// Avatar-edge Loyalty Ally mini-chips (up to 2 per side; only drawn when allies exist).
	std::array<labrador::RectangleF, 2> opp_ally_rects{};
	std::array<labrador::RectangleF, 2> player_ally_rects{};
};

DuelLayoutRects compute_duel_layout_rects(float view_height, float safe_top = 0.0f,
										  float safe_bottom = 0.0f,
										  bool left_handed = false) noexcept;

constexpr bool in_duel_hand_band(const DuelLayoutRects& layout, float y) noexcept
{
	return y >= layout.hand_area.y && y < (layout.hand_area.y + layout.hand_area.height);
}

std::vector<labrador::RectangleF> compute_duel_slot_frames(float y, int slot_count = 4,
														   float tile_height = 62.0f);

inline constexpr float duel_hand_card_width = 48.0f;
inline constexpr float duel_hand_card_height = 92.0f;
inline constexpr std::size_t duel_hand_two_tier_threshold = 11u;

constexpr int duel_hand_tier_count(std::size_t hand_size) noexcept
{
	return (hand_size >= duel_hand_two_tier_threshold) ? 2 : 1;
}

std::vector<labrador::RectangleF> compute_duel_hand_rects(std::size_t hand_size, float view_height,
														  std::optional<std::size_t> selected_index,
														  float safe_top = 0.0f,
														  float safe_bottom = 0.0f);
} // namespace manaclub::game
