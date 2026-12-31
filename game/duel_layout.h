#pragma once

#include "engine/math/rectanglef.h"
#include "game/ui_theme.h"

#include <cstddef>
#include <vector>

namespace manaclub::game
{
	struct DuelLayoutRects
	{
		float view_height = logical_height;
		float extra_h = 0.0f;
		labrador::RectangleF opp_bar;
		labrador::RectangleF center_bar;
		labrador::RectangleF player_bar;
		labrador::RectangleF hand_area;
		labrador::RectangleF pass_btn;
		labrador::RectangleF ctrl_btn;
		float opp_land_y = 48.0f;
		float opp_creature_y = 84.0f;
		float player_creature_y = 222.0f;
		float player_land_y = 294.0f;
	};

	DuelLayoutRects compute_duel_layout_rects(float view_height) noexcept;

	std::vector<labrador::RectangleF> compute_duel_slot_frames(float y, int slot_count = 4);

	std::vector<labrador::RectangleF> compute_duel_hand_rects(
		std::size_t hand_size,
		float view_height,
		std::optional<std::size_t> selected_index);
}
