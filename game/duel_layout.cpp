#include "game/duel_layout.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace manaclub::game
{
	DuelLayoutRects compute_duel_layout_rects(
		float view_height,
		float safe_top,
		float safe_bottom,
		bool left_handed) noexcept
	{
		DuelLayoutRects r;
		r.view_height = std::max(logical_height, view_height);
		r.safe_top = std::max(0.0f, safe_top);
		r.safe_bottom = std::max(0.0f, safe_bottom);
		r.left_handed = left_handed;

		const float usable_h = r.view_height - r.safe_top - r.safe_bottom;
		r.extra_h = std::max(0.0f, usable_h - logical_height);
		const float compress = std::max(0.0f, logical_height - usable_h);

		const float top_y = std::min(r.safe_top, std::max(0.0f, r.view_height - 58.0f));
		constexpr float opp_bar_h = 58.0f;
		const float center_bar_h = (compress > 0.0f) ? 30.0f : 34.0f;
		const float land_bar_h = (compress > 0.0f) ? 32.0f : 34.0f;
		const float player_bar_h = 32.0f;
		constexpr float banner_h = 24.0f;
		constexpr float bottom_bar_h = 58.0f;

		const float tight_gap = (compress > 0.0f) ? 1.0f : 3.0f;
		const float shrink_slot = (compress > 0.0f)
			? std::min(10.0f, std::ceil(compress * 0.25f))
			: 0.0f;
		r.slot_height = 58.0f + std::min(4.0f, std::floor(r.extra_h * 0.125f)) - shrink_slot;

		r.opp_bar = labrador::RectangleF(0.0f, top_y, logical_width, opp_bar_h);
		r.opp_land_y = top_y + 33.0f;
		r.opp_creature_y = (compress > 0.0f)
			? (r.opp_bar.y + r.opp_bar.height + tight_gap)
			: (top_y + 61.0f + std::floor(r.extra_h * 0.05f));
		r.center_bar = labrador::RectangleF(
			0.0f,
			(compress > 0.0f)
				? (r.opp_creature_y + r.slot_height + tight_gap)
				: (top_y + 123.0f + std::floor(r.extra_h * 0.22f)),
			logical_width,
			center_bar_h);
		r.drag_attack_threshold_y = r.center_bar.y + r.center_bar.height * 0.5f;
		r.player_creature_y = (compress > 0.0f)
			? (r.center_bar.y + r.center_bar.height + tight_gap)
			: (top_y + 161.0f + std::floor(r.extra_h * 0.36f));
		r.player_land_bar = labrador::RectangleF(
			0.0f,
			(compress > 0.0f)
				? (r.player_creature_y + r.slot_height + tight_gap)
				: (top_y + 222.0f + std::floor(r.extra_h * 0.56f)),
			logical_width,
			land_bar_h);
		r.player_land_y = r.player_land_bar.y + ((compress > 0.0f) ? 3.0f : 4.0f);
		r.player_bar = labrador::RectangleF(
			0.0f,
			(compress > 0.0f)
				? (r.player_land_bar.y + r.player_land_bar.height + tight_gap)
				: (top_y + 258.0f + std::floor(r.extra_h * 0.68f)),
			logical_width,
			player_bar_h);
		r.banner_strip = labrador::RectangleF(
			0.0f,
			(compress > 0.0f)
				? (r.player_bar.y + r.player_bar.height + tight_gap)
				: (top_y + 292.0f + std::floor(r.extra_h * 0.78f)),
			logical_width,
			banner_h);

		const float ideal_bottom_y = (usable_h >= logical_height)
			? (top_y + 454.0f + r.extra_h)
			: (r.view_height - r.safe_bottom - bottom_bar_h);
		const float min_bottom_y = r.banner_strip.y + r.banner_strip.height + 2.0f;
		const float max_bottom_y = std::max(0.0f, r.view_height - bottom_bar_h);
		const float bottom_y = std::clamp(ideal_bottom_y, std::min(min_bottom_y, max_bottom_y), max_bottom_y);

		r.bottom_bar = labrador::RectangleF(0.0f, bottom_y, logical_width, bottom_bar_h);

		const float hand_y = std::min(r.banner_strip.y + r.banner_strip.height + 2.0f, bottom_y);
		const float hand_h = std::max(0.0f, bottom_y - hand_y);
		r.hand_area = labrador::RectangleF(0.0f, hand_y, logical_width, hand_h);

		auto m = [left_handed](const labrador::RectangleF& rect) noexcept
		{
			return mirror_rect_x(rect, left_handed);
		};

		// Opponent top bar (all utility buttons >= 24px tall with >= 4px gaps).
		const float opp_row1_y = r.opp_bar.y + 3.0f;
		const float opp_row2_y = opp_row1_y + min_touch_target_height + min_touch_target_gap;
		r.opp_life_rect = m(labrador::RectangleF(4.0f, opp_row1_y, 56.0f, min_touch_target_height));
		r.opp_gy_btn_rect = m(labrador::RectangleF(4.0f, opp_row2_y, 26.0f, min_touch_target_height));
		r.opp_exile_rect = m(labrador::RectangleF(34.0f, opp_row2_y, 26.0f, min_touch_target_height));
		r.opp_portrait_rect = m(labrador::RectangleF(64.0f, r.opp_bar.y + 11.0f, 34.0f, 34.0f));
		r.opp_name_rect = m(labrador::RectangleF(102.0f, r.opp_bar.y + 4.0f, 78.0f, 13.0f));
		r.modifier_badge_rect = m(labrador::RectangleF(102.0f, r.opp_bar.y + 18.0f, 52.0f, 11.0f));
		r.opp_counts_rect = m(labrador::RectangleF(102.0f, r.opp_bar.y + 35.0f, 52.0f, 16.0f));
		r.help_btn_rect = m(labrador::RectangleF(184.0f, opp_row1_y, 24.0f, min_touch_target_height));
		r.log_btn_rect = m(labrador::RectangleF(212.0f, opp_row1_y, 30.0f, min_touch_target_height));
		r.menu_btn_rect = m(labrador::RectangleF(246.0f, opp_row1_y, 38.0f, min_touch_target_height));

		// Center phase bar.
		r.center_text_rect = m(labrador::RectangleF(8.0f, r.center_bar.y + 4.0f, 208.0f, 26.0f));
		r.stack_badge_rect = m(labrador::RectangleF(222.0f, r.center_bar.y + 4.0f, 60.0f, 26.0f));

		// Player land & floating mana strip.
		r.undo_tap_rect = m(labrador::RectangleF(234.0f, r.player_land_bar.y + 4.0f, 48.0f, 26.0f));
		r.floating_mana_area = m(labrador::RectangleF(190.0f, r.player_land_bar.y, 41.0f, r.player_land_bar.height));

		// Player status strip (all utility targets >= 24px tall with >= 4px gaps, zero overlap).
		const float plr_row_y = r.player_bar.y + 4.0f;
		r.player_life_rect = m(labrador::RectangleF(4.0f, plr_row_y, 34.0f, min_touch_target_height));
		r.player_counts_rect = m(labrador::RectangleF(42.0f, plr_row_y, 74.0f, min_touch_target_height));
		r.player_sup_btn_rect = m(labrador::RectangleF(120.0f, plr_row_y, 46.0f, min_touch_target_height));
		r.player_exile_rect = m(labrador::RectangleF(170.0f, plr_row_y, 34.0f, min_touch_target_height));
		r.player_gy_btn_rect = m(labrador::RectangleF(208.0f, plr_row_y, 46.0f, min_touch_target_height));
		r.player_fb_pill_rect = m(labrador::RectangleF(258.0f, plr_row_y, 26.0f, min_touch_target_height));

		// Tutorial / puzzle strip (all buttons >= 24px tall with >= 4px gaps).
		const float ban_y = r.banner_strip.y;
		r.tutorial_banner_rect = labrador::RectangleF(4.0f, ban_y, 280.0f, banner_h);
		r.puzzle_turns_rect = m(labrador::RectangleF(4.0f, ban_y, 76.0f, banner_h));
		r.puzzle_hint_btn = m(labrador::RectangleF(84.0f, ban_y, 58.0f, banner_h));
		r.puzzle_reset_btn = m(labrador::RectangleF(146.0f, ban_y, 58.0f, banner_h));
		r.puzzle_diff_rect = m(labrador::RectangleF(208.0f, ban_y, 76.0f, banner_h));
		const float hint_y = std::max(r.opp_bar.y + r.opp_bar.height + 4.0f, ban_y - 106.0f);
		r.puzzle_hint_overlay = labrador::RectangleF(16.0f, hint_y, 256.0f, 102.0f);

		// Bottom one-thumb action bar.
		const float bot_btn_y = r.bottom_bar.y + 9.0f;
		const float primary_y = r.bottom_bar.y + 6.0f;
		r.left_action_btn = m(labrador::RectangleF(6.0f, bot_btn_y, 68.0f, 38.0f));
		r.mid_action_btn = m(labrador::RectangleF(78.0f, bot_btn_y, 54.0f, 38.0f));
		r.cycle_left_btn = m(labrador::RectangleF(6.0f, bot_btn_y, 54.0f, 38.0f));
		r.cycle_mid_btn = m(labrador::RectangleF(64.0f, bot_btn_y, 68.0f, 38.0f));
		r.ctrl_btn = m(labrador::RectangleF(138.0f, bot_btn_y, 48.0f, 38.0f));
		r.pass_btn = m(labrador::RectangleF(190.0f, primary_y, 92.0f, 44.0f));
		return r;
	}

	std::vector<labrador::RectangleF> compute_duel_slot_frames(
		float y,
		int slot_count,
		float tile_height)
	{
		const int max_slots = std::max(1, slot_count);
		float tile_w = 62.0f;
		float gap = 6.0f;
		if (max_slots <= 3)
		{
			tile_w = 76.0f;
			gap = 8.0f;
		}
		else if (max_slots == 4)
		{
			tile_w = 62.0f;
			gap = 6.0f;
		}
		else if (max_slots == 5)
		{
			tile_w = 52.0f;
			gap = 4.0f;
		}
		else
		{
			gap = 3.0f;
			tile_w = std::max(
				28.0f,
				std::floor((276.0f - static_cast<float>(max_slots - 1) * gap) /
					static_cast<float>(max_slots)));
		}

		const float total_w =
			static_cast<float>(max_slots) * tile_w +
			static_cast<float>(max_slots - 1) * gap;
		const float base_x = std::floor((logical_width - total_w) * 0.5f);

		std::vector<labrador::RectangleF> frames;
		frames.reserve(static_cast<std::size_t>(max_slots));
		for (int i = 0; i < max_slots; ++i)
		{
			frames.emplace_back(
				base_x + static_cast<float>(i) * (tile_w + gap),
				y,
				tile_w,
				tile_height);
		}
		return frames;
	}

	std::vector<labrador::RectangleF> compute_duel_hand_rects(
		std::size_t hand_size,
		float view_height,
		std::optional<std::size_t> selected_index,
		float safe_top,
		float safe_bottom)
	{
		std::vector<labrador::RectangleF> rects;
		if (hand_size == 0)
		{
			return rects;
		}
		const DuelLayoutRects layout = compute_duel_layout_rects(view_height, safe_top, safe_bottom);
		const int n = static_cast<int>(hand_size);
		constexpr float card_w = 48.0f;
		constexpr float card_h = 92.0f;
		constexpr float max_span = 276.0f;
		const float step = (n <= 5)
			? (card_w + 5.0f)
			: std::max(16.0f, std::floor((max_span - card_w) / static_cast<float>(n - 1)));
		const float total_w = card_w + static_cast<float>(n - 1) * step;
		const float base_x = std::floor((logical_width - total_w) * 0.5f);
		const float base_y = layout.bottom_bar.y - 108.0f;
		const float min_y = layout.hand_area.y;
		const float max_y = std::max(min_y, layout.bottom_bar.y - card_h - 2.0f);

		rects.reserve(hand_size);
		for (int i = 0; i < n; ++i)
		{
			const bool is_selected = selected_index.has_value() &&
				*selected_index == static_cast<std::size_t>(i);
			float arch_y = 0.0f;
			if (n >= 4)
			{
				const float t = (2.0f * static_cast<float>(i) / static_cast<float>(n - 1)) - 1.0f;
				arch_y = std::round(t * t * 5.0f);
			}
			const float raw_y = is_selected ? (base_y - 18.0f) : (base_y + arch_y);
			const float y = std::clamp(raw_y, min_y, max_y);
			rects.emplace_back(base_x + static_cast<float>(i) * step, y, card_w, card_h);
		}
		return rects;
	}
}
