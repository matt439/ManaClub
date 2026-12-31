#include "game/duel_layout.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace manaclub::game
{
	DuelLayoutRects compute_duel_layout_rects(float view_height) noexcept
	{
		DuelLayoutRects r;
		r.view_height = std::max(logical_height, view_height);
		r.extra_h = std::max(0.0f, r.view_height - logical_height);

		r.opp_bar = labrador::RectangleF(4.0f, 4.0f, 280.0f, 40.0f);
		r.opp_land_y = 48.0f;
		r.opp_creature_y = 84.0f;
		r.center_bar = labrador::RectangleF(4.0f, 166.0f + std::floor(r.extra_h * 0.25f), 280.0f, 34.0f);
		r.player_creature_y = 212.0f + std::floor(r.extra_h * 0.4f);
		r.player_land_y = 286.0f + std::floor(r.extra_h * 0.55f);
		r.player_bar = labrador::RectangleF(4.0f, 326.0f + std::floor(r.extra_h * 0.7f), 280.0f, 28.0f);
		r.hand_area = labrador::RectangleF(4.0f, 360.0f + r.extra_h, 210.0f, 146.0f);
		r.pass_btn = labrador::RectangleF(216.0f, 424.0f + r.extra_h, 68.0f, 48.0f);
		r.ctrl_btn = labrador::RectangleF(216.0f, 476.0f + r.extra_h, 68.0f, 30.0f);
		return r;
	}

	std::vector<labrador::RectangleF> compute_duel_slot_frames(float y, int slot_count)
	{
		const int safe_slots = std::max(1, slot_count);
		constexpr float left_pad = 6.0f;
		constexpr float gap = 6.0f;
		constexpr float usable_w = logical_width - left_pad * 2.0f;
		const float tile_w = std::floor((usable_w - gap * static_cast<float>(safe_slots - 1)) /
			static_cast<float>(safe_slots));
		std::vector<labrador::RectangleF> frames;
		frames.reserve(static_cast<std::size_t>(safe_slots));
		for (int i = 0; i < safe_slots; ++i)
		{
			const float x = left_pad + static_cast<float>(i) * (tile_w + gap);
			frames.push_back(labrador::RectangleF(x, y, tile_w, 64.0f));
		}
		return frames;
	}

	std::vector<labrador::RectangleF> compute_duel_hand_rects(
		std::size_t hand_size,
		float view_height,
		std::optional<std::size_t> selected_index)
	{
		std::vector<labrador::RectangleF> rects;
		if (hand_size == 0)
		{
			return rects;
		}
		const float eh = std::max(0.0f, view_height - logical_height);
		constexpr float card_w = 62.0f;
		constexpr float card_h = 92.0f;
		constexpr float area_x = 4.0f;
		constexpr float area_w = 208.0f;
		const float base_y = 408.0f + eh;

		float step = (hand_size == 1)
			? 0.0f
			: std::min(card_w + 2.0f, (area_w - card_w) / static_cast<float>(hand_size - 1));
		if (step < 0.0f)
		{
			step = 0.0f;
		}

		rects.reserve(hand_size);
		for (std::size_t i = 0; i < hand_size; ++i)
		{
			const bool sel = selected_index.has_value() && *selected_index == i;
			const float x = std::floor(area_x + static_cast<float>(i) * step);
			const float y = sel ? (base_y - 18.0f) : base_y;
			rects.push_back(labrador::RectangleF(x, y, card_w, card_h));
		}
		return rects;
	}
}
