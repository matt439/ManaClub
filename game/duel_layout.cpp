#include "game/duel_layout.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace manaclub::game
{
DuelLayoutRects compute_duel_layout_rects(float view_height, float safe_top, float safe_bottom,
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
	const float shrink_slot =
		(compress > 0.0f) ? std::min(10.0f, std::ceil(compress * 0.25f)) : 0.0f;
	r.slot_height = 58.0f + std::min(4.0f, std::floor(r.extra_h * 0.125f)) - shrink_slot;

	r.opp_bar = labrador::RectangleF(0.0f, top_y, logical_width, opp_bar_h);
	r.opp_land_y = top_y + 33.0f;
	r.opp_creature_y = (compress > 0.0f) ? (r.opp_bar.y + r.opp_bar.height + tight_gap)
										 : (top_y + 61.0f + std::floor(r.extra_h * 0.05f));
	r.center_bar =
		labrador::RectangleF(0.0f,
							 (compress > 0.0f) ? (r.opp_creature_y + r.slot_height + tight_gap)
											   : (top_y + 123.0f + std::floor(r.extra_h * 0.22f)),
							 logical_width, center_bar_h);
	r.drag_attack_threshold_y = r.center_bar.y + r.center_bar.height * 0.5f;
	r.player_creature_y = (compress > 0.0f) ? (r.center_bar.y + r.center_bar.height + tight_gap)
											: (top_y + 161.0f + std::floor(r.extra_h * 0.36f));
	r.player_land_bar =
		labrador::RectangleF(0.0f,
							 (compress > 0.0f) ? (r.player_creature_y + r.slot_height + tight_gap)
											   : (top_y + 222.0f + std::floor(r.extra_h * 0.56f)),
							 logical_width, land_bar_h);
	r.player_land_y = r.player_land_bar.y + ((compress > 0.0f) ? 3.0f : 4.0f);
	r.player_bar = labrador::RectangleF(
		0.0f,
		(compress > 0.0f) ? (r.player_land_bar.y + r.player_land_bar.height + tight_gap)
						  : (top_y + 258.0f + std::floor(r.extra_h * 0.68f)),
		logical_width, player_bar_h);
	r.banner_strip =
		labrador::RectangleF(0.0f,
							 (compress > 0.0f) ? (r.player_bar.y + r.player_bar.height + tight_gap)
											   : (top_y + 292.0f + std::floor(r.extra_h * 0.78f)),
							 logical_width, banner_h);

	const float ideal_bottom_y = (usable_h >= logical_height)
									 ? (top_y + 454.0f + r.extra_h)
									 : (r.view_height - r.safe_bottom - bottom_bar_h);
	const float min_bottom_y = r.banner_strip.y + r.banner_strip.height + 2.0f;
	const float max_bottom_y = std::max(0.0f, r.view_height - bottom_bar_h);
	const float bottom_y =
		std::clamp(ideal_bottom_y, std::min(min_bottom_y, max_bottom_y), max_bottom_y);

	r.bottom_bar = labrador::RectangleF(0.0f, bottom_y, logical_width, bottom_bar_h);

	const float hand_y = std::min(r.banner_strip.y + r.banner_strip.height + 2.0f, bottom_y);
	const float hand_h = std::max(0.0f, bottom_y - hand_y);
	r.hand_area = labrador::RectangleF(0.0f, hand_y, logical_width, hand_h);

	auto m = [left_handed](const labrador::RectangleF& rect) noexcept
	{ return mirror_rect_x(rect, left_handed); };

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
	r.floating_mana_area =
		m(labrador::RectangleF(190.0f, r.player_land_bar.y, 41.0f, r.player_land_bar.height));

	// Player status strip (all utility targets >= 24px tall with >= 4px gaps, zero overlap).
	const float plr_row_y = r.player_bar.y + 4.0f;
	r.player_life_rect = m(labrador::RectangleF(4.0f, plr_row_y, 34.0f, min_touch_target_height));
	r.player_counts_rect =
		m(labrador::RectangleF(42.0f, plr_row_y, 74.0f, min_touch_target_height));
	r.player_sup_btn_rect =
		m(labrador::RectangleF(120.0f, plr_row_y, 46.0f, min_touch_target_height));
	r.player_exile_rect =
		m(labrador::RectangleF(170.0f, plr_row_y, 34.0f, min_touch_target_height));
	r.player_gy_btn_rect =
		m(labrador::RectangleF(208.0f, plr_row_y, 46.0f, min_touch_target_height));
	r.player_fb_pill_rect =
		m(labrador::RectangleF(258.0f, plr_row_y, 26.0f, min_touch_target_height));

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

	// Avatar-edge Loyalty Ally mini-chips (24x24 touch targets, mirrored when left_handed).
	// Every bar row is saturated (up to 6 opp badges reach x=281, up to 6 player badges + dual
	// total chip reach x=197, and the mana pool/UNDO fill the rest), so chips live in lanes that
	// never collide with any land badge or total chip:
	//  - opp: bottom of the avatar column (x 102..153, clear of badges starting at x=156),
	//  - player: left end of the banner strip (below the land strip and player bar).
	// Zero pixels are drawn when a side has no allies.
	const float opp_ally_y = r.opp_bar.y + 33.0f;
	r.opp_ally_rects[0] = m(labrador::RectangleF(102.0f, opp_ally_y, 24.0f, 24.0f));
	r.opp_ally_rects[1] = m(labrador::RectangleF(129.0f, opp_ally_y, 24.0f, 24.0f));
	r.player_ally_rects[0] = m(labrador::RectangleF(4.0f, ban_y, 24.0f, banner_h));
	r.player_ally_rects[1] = m(labrador::RectangleF(31.0f, ban_y, 24.0f, banner_h));
	return r;
}

std::vector<labrador::RectangleF> compute_duel_slot_frames(float y, int slot_count,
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
		constexpr float max_row_width = 276.0f;
		gap = (max_slots <= 9) ? 3.0f : ((max_slots <= 18) ? 2.0f : 1.0f);
		if (static_cast<float>(max_slots) + static_cast<float>(max_slots - 1) * gap > max_row_width)
		{
			gap = 0.0f;
		}
		const float avail_w = max_row_width - static_cast<float>(max_slots - 1) * gap;
		const float fitted_w = std::floor(avail_w / static_cast<float>(max_slots));
		tile_w = (fitted_w >= 1.0f) ? fitted_w : (max_row_width / static_cast<float>(max_slots));
	}

	const float total_w =
		static_cast<float>(max_slots) * tile_w + static_cast<float>(max_slots - 1) * gap;
	const float base_x = std::floor((logical_width - total_w) * 0.5f);

	std::vector<labrador::RectangleF> frames;
	frames.reserve(static_cast<std::size_t>(max_slots));
	for (int i = 0; i < max_slots; ++i)
	{
		frames.emplace_back(base_x + static_cast<float>(i) * (tile_w + gap), y, tile_w,
							tile_height);
	}
	return frames;
}

namespace
{
	void layout_hand_row_x(int count, std::optional<int> selected_in_row,
						   std::vector<float>& out_xs)
	{
		out_xs.clear();
		if (count <= 0)
		{
			return;
		}
		out_xs.resize(static_cast<std::size_t>(count), 0.0f);

		constexpr float margin_x = 4.0f;
		constexpr float card_w = duel_hand_card_width;
		constexpr float max_span = logical_width - margin_x * 2.0f;
		constexpr float max_x = logical_width - margin_x - card_w;

		if (count == 1)
		{
			out_xs[0] = std::floor((logical_width - card_w) * 0.5f);
			return;
		}

		const float raw_step =
			(count <= 5) ? (card_w + 5.0f)
						 : std::floor((max_span - card_w) / static_cast<float>(count - 1));
		const float safe_base_step =
			(count <= 5) ? raw_step
						 : std::min(raw_step, (max_span - card_w) / static_cast<float>(count - 1));
		const float total_w = card_w + static_cast<float>(count - 1) * safe_base_step;
		const float base_x = std::floor((logical_width - total_w) * 0.5f);

		if (!selected_in_row.has_value() || count <= 5)
		{
			for (int i = 0; i < count; ++i)
			{
				const float raw_x = base_x + static_cast<float>(i) * safe_base_step;
				out_xs[static_cast<std::size_t>(i)] =
					std::clamp(std::floor(raw_x), margin_x, max_x);
			}
			return;
		}

		// Horizontal focus-spread: push neighbors outward around the selected card
		// so its full 48px width stays unobstructed while every card stays within
		// [margin_x, logical_width - margin_x].
		const int sel = std::clamp(*selected_in_row, 0, count - 1);
		const int left_count = sel;
		const int right_count = count - 1 - sel;
		const float desired_gap = (count <= 8) ? 2.0f : 0.0f;
		float clear = card_w + desired_gap;
		float min_step = (count <= 10)
							 ? 14.0f
							 : std::max(2.0f, std::floor((max_span - card_w) /
														 static_cast<float>(count - 1) * 0.5f));

		float sx_min = (left_count == 0)
						   ? margin_x
						   : (margin_x + static_cast<float>(left_count - 1) * min_step + clear);
		float sx_max = (right_count == 0)
						   ? max_x
						   : (max_x - static_cast<float>(right_count - 1) * min_step - clear);

		if (sx_min > sx_max)
		{
			clear = card_w;
			min_step = (count > 2)
						   ? std::max(0.0f, (max_span - card_w) / static_cast<float>(count - 1))
						   : 0.0f;
			sx_min = (left_count == 0)
						 ? margin_x
						 : (margin_x + static_cast<float>(left_count - 1) * min_step + clear);
			sx_max = (right_count == 0)
						 ? max_x
						 : (max_x - static_cast<float>(right_count - 1) * min_step - clear);
		}

		const float ideal_sx = base_x + static_cast<float>(sel) * safe_base_step;
		const float sx = (sx_min <= sx_max) ? std::floor(std::clamp(ideal_sx, sx_min, sx_max))
											: std::floor(std::clamp(ideal_sx, margin_x, max_x));
		out_xs[static_cast<std::size_t>(sel)] = std::clamp(sx, margin_x, max_x);

		if (left_count > 0)
		{
			const float rightmost_left = std::max(margin_x, sx - clear);
			if (left_count == 1)
			{
				out_xs[0] = std::clamp(std::floor(std::min(base_x, rightmost_left)), margin_x,
									   rightmost_left);
			}
			else
			{
				const float span = std::max(0.0f, rightmost_left - margin_x);
				const float step_l =
					std::min(card_w + 5.0f, span / static_cast<float>(left_count - 1));
				const float start_l = rightmost_left - step_l * static_cast<float>(left_count - 1);
				for (int i = 0; i < left_count; ++i)
				{
					out_xs[static_cast<std::size_t>(i)] = std::clamp(
						std::floor(start_l + static_cast<float>(i) * step_l), margin_x, max_x);
				}
			}
		}

		if (right_count > 0)
		{
			const float leftmost_right = std::min(max_x, sx + clear);
			if (right_count == 1)
			{
				const float ideal_last = base_x + static_cast<float>(count - 1) * safe_base_step;
				out_xs[static_cast<std::size_t>(count - 1)] = std::clamp(
					std::floor(std::max(ideal_last, leftmost_right)), leftmost_right, max_x);
			}
			else
			{
				const float span = std::max(0.0f, max_x - leftmost_right);
				const float step_r =
					std::min(card_w + 5.0f, span / static_cast<float>(right_count - 1));
				for (int i = 0; i < right_count; ++i)
				{
					out_xs[static_cast<std::size_t>(sel + 1 + i)] =
						std::clamp(std::floor(leftmost_right + static_cast<float>(i) * step_r),
								   margin_x, max_x);
				}
			}
		}
	}
} // namespace

std::vector<labrador::RectangleF> compute_duel_hand_rects(std::size_t hand_size, float view_height,
														  std::optional<std::size_t> selected_index,
														  float safe_top, float safe_bottom)
{
	std::vector<labrador::RectangleF> rects;
	if (hand_size == 0)
	{
		return rects;
	}
	const DuelLayoutRects layout = compute_duel_layout_rects(view_height, safe_top, safe_bottom);
	constexpr float card_w = duel_hand_card_width;
	constexpr float card_h = duel_hand_card_height;
	const float min_y = layout.hand_area.y;
	const float max_y = std::max(min_y, layout.bottom_bar.y - card_h - 2.0f);
	const float slack_y = std::max(0.0f, max_y - min_y);
	float raise_px = 18.0f;
	if (layout.hand_area.height < 136.0f)
	{
		raise_px = std::clamp(std::floor(slack_y * 0.5f), 0.0f, 14.0f);
	}
	else if (layout.hand_area.height < 148.0f)
	{
		raise_px = 14.0f;
	}
	const float top_offset = (layout.hand_area.height < 136.0f)
								 ? std::clamp(std::floor(slack_y * 0.2f), 0.0f, 4.0f)
								 : 4.0f;

	const std::optional<std::size_t> valid_sel =
		(selected_index.has_value() && *selected_index < hand_size) ? selected_index : std::nullopt;

	rects.reserve(hand_size);
	std::vector<float> row_xs;

	if (duel_hand_tier_count(hand_size) == 1)
	{
		const int n = static_cast<int>(hand_size);
		const std::optional<int> sel_in_row =
			valid_sel.has_value() ? std::optional<int>(static_cast<int>(*valid_sel)) : std::nullopt;
		layout_hand_row_x(n, sel_in_row, row_xs);

		// Keep unselected base low enough that raised cards clear tutorial/puzzle banners on
		// 288x512.
		const float lo = std::min(min_y + raise_px, max_y);
		const float base_y = std::clamp(layout.bottom_bar.y - 108.0f, lo, max_y);
		for (int i = 0; i < n; ++i)
		{
			const bool is_selected = sel_in_row.has_value() && *sel_in_row == i;
			float arch_y = 0.0f;
			if (n >= 4)
			{
				const float t = (2.0f * static_cast<float>(i) / static_cast<float>(n - 1)) - 1.0f;
				arch_y = std::round(t * t * 5.0f);
			}
			const float raw_y = is_selected ? (base_y - raise_px) : (base_y + arch_y);
			const float y = std::clamp(raw_y, min_y, max_y);
			rects.emplace_back(row_xs[static_cast<std::size_t>(i)], y, card_w, card_h);
		}
		return rects;
	}

	// Two-tier anti-crowding fan for 11+ cards (keeps 16+ card hands readable and <= 288px wide).
	const int n = static_cast<int>(hand_size);
	const int top_count = (n + 1) / 2;
	const int bot_count = n - top_count;
	const float top_y = std::clamp(min_y + top_offset, min_y, max_y);
	const float bot_y = max_y;

	const std::optional<int> sel_top =
		(valid_sel.has_value() && static_cast<int>(*valid_sel) < top_count)
			? std::optional<int>(static_cast<int>(*valid_sel))
			: std::nullopt;
	layout_hand_row_x(top_count, sel_top, row_xs);
	for (int i = 0; i < top_count; ++i)
	{
		const bool is_selected = sel_top.has_value() && *sel_top == i;
		const float y = std::clamp(is_selected ? (top_y - top_offset) : top_y, min_y, max_y);
		rects.emplace_back(row_xs[static_cast<std::size_t>(i)], y, card_w, card_h);
	}

	const std::optional<int> sel_bot =
		(valid_sel.has_value() && static_cast<int>(*valid_sel) >= top_count)
			? std::optional<int>(static_cast<int>(*valid_sel) - top_count)
			: std::nullopt;
	layout_hand_row_x(bot_count, sel_bot, row_xs);
	for (int i = 0; i < bot_count; ++i)
	{
		const bool is_selected = sel_bot.has_value() && *sel_bot == i;
		const float y = std::clamp(is_selected ? (bot_y - raise_px) : bot_y, min_y, max_y);
		rects.emplace_back(row_xs[static_cast<std::size_t>(i)], y, card_w, card_h);
	}
	return rects;
}
} // namespace manaclub::game
