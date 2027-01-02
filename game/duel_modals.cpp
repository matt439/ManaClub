#include "game/duel_modals.h"

#include <algorithm>
#include <cmath>

namespace manaclub::game
{
namespace
{
	constexpr float peek_btn_w = 38.0f;
	constexpr float peek_btn_h = 24.0f;
	constexpr float peek_header_pad = 6.0f;

	labrador::RectangleF make_peek_btn(const labrador::RectangleF& frame) noexcept
	{
		return labrador::RectangleF(frame.x + frame.width - peek_btn_w - peek_header_pad,
									frame.y + peek_header_pad, peek_btn_w, peek_btn_h);
	}

	bool is_utility_kind(DuelModalKind kind) noexcept
	{
		switch (kind)
		{
		case DuelModalKind::stack_popup:
		case DuelModalKind::stack_picker:
		case DuelModalKind::ability_picker:
		case DuelModalKind::graveyard:
		case DuelModalKind::support:
		case DuelModalKind::log:
		case DuelModalKind::rules_help:
		case DuelModalKind::cast_choice:
		case DuelModalKind::alt_cost_picker:
		case DuelModalKind::loyalty_picker:
		case DuelModalKind::adventure_exile:
			return true;
		case DuelModalKind::none:
		case DuelModalKind::menu:
		case DuelModalKind::inspector:
			return false;
		}
		return false;
	}

	DuelModalKind payload_kind(const DuelModalPayload& payload) noexcept
	{
		if (std::holds_alternative<StackPopupModalData>(payload))
			return DuelModalKind::stack_popup;
		if (std::holds_alternative<StackPickerModalData>(payload))
			return DuelModalKind::stack_picker;
		if (std::holds_alternative<AbilityPickerModalData>(payload))
			return DuelModalKind::ability_picker;
		if (std::holds_alternative<GraveyardModalData>(payload))
			return DuelModalKind::graveyard;
		if (std::holds_alternative<SupportModalData>(payload))
			return DuelModalKind::support;
		if (std::holds_alternative<LogModalData>(payload))
			return DuelModalKind::log;
		if (std::holds_alternative<RulesHelpModalData>(payload))
			return DuelModalKind::rules_help;
		if (std::holds_alternative<MenuModalData>(payload))
			return DuelModalKind::menu;
		if (std::holds_alternative<InspectorModalData>(payload))
			return DuelModalKind::inspector;
		if (std::holds_alternative<CastChoiceModalData>(payload))
			return DuelModalKind::cast_choice;
		if (std::holds_alternative<AltCostPickerModalData>(payload))
			return DuelModalKind::alt_cost_picker;
		if (std::holds_alternative<LoyaltyPickerModalData>(payload))
			return DuelModalKind::loyalty_picker;
		if (std::holds_alternative<AdventureExileModalData>(payload))
			return DuelModalKind::adventure_exile;
		return DuelModalKind::none;
	}

	int wrap_index(int cur, int delta, int count) noexcept
	{
		if (count <= 0)
		{
			return 0;
		}
		int next = (cur + delta) % count;
		return (next < 0) ? (next + count) : next;
	}

	constexpr std::array<const char*, rules_help_tab_count> k_rules_help_tab_labels = {{
		"KWD",
		"TURN",
		"CTRL",
		"MODE",
	}};

	constexpr std::array<RulesHelpRow, 18> k_rules_help_kwd_rows = {{
		{"FLY", "Flying: Blocked by Fly/Reach."},
		{"HASTE", "Haste (HST): Attacks/taps now."},
		{"2ST", "Double Strike: 1st + reg dmg."},
		{"FST", "First Strike: Strikes first."},
		{"VIG", "Vigilance: No tap to attack."},
		{"DTH", "Deathtouch: Any dmg kills."},
		{"TRM", "Trample: Excess hits player."},
		{"LFK", "Lifelink: Dmg heals you."},
		{"RCH", "Reach: Can block Flying."},
		{"MEN", "Menace: Needs 2+ blockers."},
		{"HEX", "Hexproof: Foes can't target."},
		{"IND", "Indestructible: Survives kill."},
		{"DEF", "Defender: Cannot attack."},
		{"PRW", "Prowess: +1/+1 noncreature."},
		{"FLS", "Flash: Cast at instant speed."},
		{"WARD", "Ward N: Foes pay +N mana."},
		{"!ATK", "Can't attack this match."},
		{"!BLK", "Can't block this match."},
	}};

	constexpr std::array<RulesHelpRow, 11> k_rules_help_turn_rows = {{
		{"UNTAP", "Untap your permanents."},
		{"UPK", "Upkeep triggers & stops."},
		{"DRAW", "Draw a card (skip T1 P1)."},
		{"M1", "Main 1: Lands & sorceries."},
		{"ATK", "Declare attackers (drag/tap)."},
		{"BLK", "Assign blockers to attackers."},
		{"ORDER", "Multi-block: tap to reorder."},
		{"DMG", "1st strike then regular dmg."},
		{"M2", "Main 2: Post-combat plays."},
		{"END", "End step triggers & clean."},
		{"STOPS", "Tap phase pips to set stops."},
	}};

	constexpr std::array<RulesHelpRow, 10> k_rules_help_ctrl_rows = {{
		{"TAP", "Tap hand once sel, twice cast."},
		{"HOLD", "Hold card/land to inspect/pick."},
		{"DRAG", "Drag up to cast/atk/block."},
		{"PEEK", "Hold/tap PEEK on choice modal."},
		{"AUTO", "CTRL cycles AUTO/HOLD/YIELD."},
		{"UNDO", "Undo safe taps/lands pre-info."},
		{"EXILE", "Tap E:N to inspect Exile zone."},
		{"KEYS", "C=mode G=GY L=log H=? I=info."},
		{"SCRL", "Wheel/Up/Down scrolls rules."},
		{"PAD", "LB/RB or Tab cycles board zones."},
	}};

	constexpr std::array<RulesHelpRow, 9> k_rules_help_mode_rows = {{
		{"SCRY", "Scry: Keep top or send bottom."},
		{"CYC", "Cycle: Discard + draw card."},
		{"FB", "Flashback: Cast from GY once."},
		{"SAGA", "Saga: Chapter each turn."},
		{"EQP", "Equip: Attach artifact to unit."},
		{"FIGHT", "Fight: Two units deal power."},
		{"FETCH", "Fetch: Put basic land tapped."},
		{"CLUE", "Puzzles: CLUE steps, Z=undo."},
		{"COACH", "Casual Assist shows COACH."},
	}};

	void draw_modal_clipped_text(labrador::DrawList& list, labrador::FontHandle font,
								 std::string_view text, const labrador::RectangleF& clip_world,
								 const labrador::Vector2F& pos, const labrador::Colour& colour)
	{
		const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
		labrador::RectangleI next_clip =
			world_rect_to_clip(clip_world, list.camera(), list.viewport());
		if (prev_clip.has_value())
		{
			const int cx0 = std::max(prev_clip->x, next_clip.x);
			const int cy0 = std::max(prev_clip->y, next_clip.y);
			const int cx1 =
				std::min(prev_clip->x + prev_clip->width, next_clip.x + next_clip.width);
			const int cy1 =
				std::min(prev_clip->y + prev_clip->height, next_clip.y + next_clip.height);
			next_clip =
				labrador::RectangleI(cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
		}
		list.set_clip_rect(next_clip);
		draw_ui_text(list, font, text, pos, colour);
		if (prev_clip.has_value())
		{
			list.set_clip_rect(*prev_clip);
		}
		else
		{
			list.clear_clip_rect();
		}
	}
} // namespace

float modal_centered_y(float frame_height, float view_height, float safe_top,
					   float safe_bottom) noexcept
{
	const float top = std::max(0.0f, safe_top);
	const float bottom = std::max(0.0f, safe_bottom);
	const float usable_h = std::max(0.0f, view_height - top - bottom);
	const float extra_h = std::max(0.0f, usable_h - frame_height);
	const float max_y = std::max(top, view_height - bottom - frame_height);
	return std::clamp(top + std::floor(extra_h * 0.5f), top, max_y);
}

labrador::RectangleF centered_modal_rect(float width, float height, float view_height,
										 float safe_top, float safe_bottom) noexcept
{
	const float x = std::floor((logical_width - width) * 0.5f);
	const float y = modal_centered_y(height, view_height, safe_top, safe_bottom);
	return labrador::RectangleF(x, y, width, height);
}

int paged_list_total_pages(std::size_t item_count, int per_page) noexcept
{
	if (item_count == 0 || per_page <= 0)
	{
		return 1;
	}
	return static_cast<int>((item_count + static_cast<std::size_t>(per_page) - 1u) /
							static_cast<std::size_t>(per_page));
}

PagedListVisibleRange compute_paged_list_range(std::size_t item_count, int per_page,
											   int requested_page) noexcept
{
	PagedListVisibleRange out;
	out.pages = paged_list_total_pages(item_count, per_page);
	out.page = std::clamp(requested_page, 0, out.pages - 1);
	if (per_page <= 0 || item_count == 0)
	{
		return out;
	}
	out.start = static_cast<std::size_t>(out.page * per_page);
	if (out.start < item_count)
	{
		out.count = static_cast<int>(
			std::min<std::size_t>(static_cast<std::size_t>(per_page), item_count - out.start));
	}
	return out;
}

labrador::RectangleF PagedListModalLayout::row_rect(int row_idx) const noexcept
{
	return labrador::RectangleF(this->row_area.x,
								this->row_area.y + static_cast<float>(row_idx) *
													   (this->row_height + this->row_gap),
								this->row_area.width, this->row_height);
}

PagedListModalLayout compute_paged_list_layout(const PagedListModalSpec& spec) noexcept
{
	PagedListModalLayout layout;
	const float usable_h = std::max(120.0f, spec.view_height - std::max(0.0f, spec.safe_top) -
												std::max(0.0f, spec.safe_bottom));
	const float frame_h = std::min(spec.frame_height, usable_h);
	const float frame_w = std::min(spec.frame_width, logical_width - 8.0f);
	layout.frame =
		centered_modal_rect(frame_w, frame_h, spec.view_height, spec.safe_top, spec.safe_bottom);
	layout.header_rect = labrador::RectangleF(layout.frame.x + 8.0f, layout.frame.y + 8.0f,
											  layout.frame.width - 16.0f, 22.0f);

	float content_top = layout.frame.y + 34.0f;
	if (!spec.subtitle.empty())
	{
		layout.subtitle_rect = labrador::RectangleF(layout.frame.x + 8.0f, layout.frame.y + 30.0f,
													layout.frame.width - 16.0f, 14.0f);
		content_top = layout.frame.y + 48.0f;
	}
	if (spec.has_tabs)
	{
		const float tab_w = std::floor((layout.frame.width - 32.0f) * 0.5f);
		layout.tab_you_btn =
			labrador::RectangleF(layout.frame.x + 12.0f, content_top, tab_w, 28.0f);
		layout.tab_opp_btn =
			labrador::RectangleF(layout.tab_you_btn.x + tab_w + 8.0f, content_top, tab_w, 28.0f);
		content_top += 36.0f;
	}

	constexpr float footer_h = 36.0f;
	constexpr float footer_pad = 12.0f;
	const float footer_y = layout.frame.y + layout.frame.height - footer_h - footer_pad;
	const float avail_rows_h = std::max(0.0f, footer_y - 8.0f - content_top);

	layout.per_page = std::max(1, spec.per_page);
	layout.row_gap = spec.row_gap;
	const float ideal_total = static_cast<float>(layout.per_page) * spec.row_height +
							  static_cast<float>(layout.per_page - 1) * spec.row_gap;
	layout.row_height =
		(ideal_total <= avail_rows_h || avail_rows_h <= 0.0f)
			? spec.row_height
			: std::max(18.0f, std::floor((avail_rows_h -
										  static_cast<float>(layout.per_page - 1) * spec.row_gap) /
										 static_cast<float>(layout.per_page)));
	layout.row_area = labrador::RectangleF(layout.frame.x + 12.0f, content_top,
										   layout.frame.width - 24.0f, avail_rows_h);

	layout.prev_btn = labrador::RectangleF(layout.frame.x + 12.0f, footer_y, 52.0f, footer_h);
	layout.close_btn = labrador::RectangleF(layout.frame.x + layout.frame.width - 68.0f, footer_y,
											56.0f, footer_h);
	layout.next_btn = labrador::RectangleF(layout.close_btn.x - 58.0f, footer_y, 52.0f, footer_h);
	layout.page_label_rect = labrador::RectangleF(
		layout.prev_btn.x + layout.prev_btn.width + 4.0f, footer_y,
		std::max(16.0f, layout.next_btn.x - (layout.prev_btn.x + layout.prev_btn.width + 8.0f)),
		footer_h);
	return layout;
}

void clamp_paged_list_state(const PagedListModalSpec& spec, PagedListModalState& state) noexcept
{
	const PagedListVisibleRange range =
		compute_paged_list_range(spec.item_count, spec.per_page, state.page);
	state.page = range.page;
	if (range.count > 0)
	{
		state.cursor = std::clamp(state.cursor, 0, range.count - 1);
	}
	else
	{
		state.cursor = 0;
	}

	if (!spec.has_tabs &&
		(state.focus == PagedListFocus::tab_you || state.focus == PagedListFocus::tab_opp))
	{
		state.focus = PagedListFocus::close;
	}
	if (range.pages <= 1 &&
		(state.focus == PagedListFocus::prev || state.focus == PagedListFocus::next))
	{
		state.focus = PagedListFocus::close;
	}
	if (state.focus == PagedListFocus::row && (!spec.rows_interactive || range.count == 0))
	{
		state.focus = PagedListFocus::close;
	}
}

std::optional<labrador::RectangleF> paged_list_focus_rect(const PagedListModalSpec& spec,
														  const PagedListModalState& state) noexcept
{
	PagedListModalState clamped = state;
	clamp_paged_list_state(spec, clamped);
	const PagedListModalLayout layout = compute_paged_list_layout(spec);
	const PagedListVisibleRange range =
		compute_paged_list_range(spec.item_count, spec.per_page, clamped.page);

	switch (clamped.focus)
	{
	case PagedListFocus::row:
		if (spec.rows_interactive && range.count > 0)
		{
			return layout.row_rect(std::clamp(clamped.cursor, 0, range.count - 1));
		}
		return layout.close_btn;
	case PagedListFocus::tab_you:
		return spec.has_tabs ? std::optional<labrador::RectangleF>(layout.tab_you_btn)
							 : std::nullopt;
	case PagedListFocus::tab_opp:
		return spec.has_tabs ? std::optional<labrador::RectangleF>(layout.tab_opp_btn)
							 : std::nullopt;
	case PagedListFocus::prev:
		return layout.prev_btn;
	case PagedListFocus::next:
		return layout.next_btn;
	case PagedListFocus::close:
		return layout.close_btn;
	}
	return layout.close_btn;
}

PagedListAction handle_paged_list_tap(const PagedListModalSpec& spec, PagedListModalState& state,
									  const labrador::Vector2F& pos) noexcept
{
	PagedListAction act;
	clamp_paged_list_state(spec, state);
	const PagedListModalLayout layout = compute_paged_list_layout(spec);
	const PagedListVisibleRange range =
		compute_paged_list_range(spec.item_count, spec.per_page, state.page);

	if (contains(layout.close_btn, pos) || !contains(layout.frame, pos))
	{
		act.kind = PagedListActionKind::closed;
		return act;
	}
	if (spec.has_tabs && contains(layout.tab_you_btn, pos))
	{
		state.owner = 0;
		state.page = 0;
		state.cursor = 0;
		state.focus = PagedListFocus::tab_you;
		act.kind = PagedListActionKind::tab_changed;
		act.owner = 0;
		return act;
	}
	if (spec.has_tabs && contains(layout.tab_opp_btn, pos))
	{
		state.owner = 1;
		state.page = 0;
		state.cursor = 0;
		state.focus = PagedListFocus::tab_opp;
		act.kind = PagedListActionKind::tab_changed;
		act.owner = 1;
		return act;
	}
	if (range.pages > 1 && contains(layout.prev_btn, pos))
	{
		if (range.page > 0)
		{
			state.page = range.page - 1;
			state.cursor = 0;
			state.focus = PagedListFocus::prev;
			act.kind = PagedListActionKind::page_changed;
			act.page = state.page;
		}
		return act;
	}
	if (range.pages > 1 && contains(layout.next_btn, pos))
	{
		if (range.page + 1 < range.pages)
		{
			state.page = range.page + 1;
			state.cursor = 0;
			state.focus = PagedListFocus::next;
			act.kind = PagedListActionKind::page_changed;
			act.page = state.page;
		}
		return act;
	}
	if (spec.rows_interactive)
	{
		for (int row = 0; row < range.count; ++row)
		{
			if (contains(layout.row_rect(row), pos))
			{
				state.cursor = row;
				state.focus = PagedListFocus::row;
				act.kind = PagedListActionKind::row_selected;
				act.item_index = range.start + static_cast<std::size_t>(row);
				return act;
			}
		}
	}
	return act;
}

bool handle_paged_list_wheel(const PagedListModalSpec& spec, PagedListModalState& state,
							 float wheel_delta) noexcept
{
	if (std::abs(wheel_delta) <= 0.001f)
	{
		return false;
	}
	const PagedListVisibleRange range =
		compute_paged_list_range(spec.item_count, spec.per_page, state.page);
	if (range.pages <= 1)
	{
		return false;
	}
	const int step = (wheel_delta > 0.0f) ? -1 : 1;
	const int next_page = std::clamp(range.page + step, 0, range.pages - 1);
	if (next_page == range.page)
	{
		return false;
	}
	state.page = next_page;
	state.cursor = 0;
	clamp_paged_list_state(spec, state);
	return true;
}

PagedListAction handle_paged_list_nav(const PagedListModalSpec& spec, PagedListModalState& state,
									  const UiInputSnapshot& ui, bool shift_held) noexcept
{
	PagedListAction act;
	clamp_paged_list_state(spec, state);
	const PagedListVisibleRange range =
		compute_paged_list_range(spec.item_count, spec.per_page, state.page);

	const bool left = ui.is_pressed(UiNavAction::left);
	const bool right = ui.is_pressed(UiNavAction::right);
	const bool up = ui.is_pressed(UiNavAction::up);
	const bool down = ui.is_pressed(UiNavAction::down);
	const bool confirm = ui.is_pressed(UiNavAction::confirm);
	const bool cancel = ui.is_pressed(UiNavAction::cancel);
	const bool alt_x = ui.is_pressed(UiNavAction::alt_x);
	const bool alt_y = ui.is_pressed(UiNavAction::alt_y);
	const bool tab_prev = ui.is_pressed(UiNavAction::tab_prev);
	const bool tab_next = ui.is_pressed(UiNavAction::tab_next);
	const bool back = ui.is_pressed(UiNavAction::back);

	if (cancel || alt_y)
	{
		act.kind = PagedListActionKind::closed;
		return act;
	}

	if (spec.has_tabs && (tab_prev || tab_next || back))
	{
		const int next_owner =
			(tab_prev || (back && shift_held)) ? 0 : (tab_next ? 1 : ((state.owner == 0) ? 1 : 0));
		state.owner = next_owner;
		state.page = 0;
		state.cursor = 0;
		if (state.focus == PagedListFocus::tab_you || state.focus == PagedListFocus::tab_opp)
		{
			state.focus = (next_owner == 0) ? PagedListFocus::tab_you : PagedListFocus::tab_opp;
		}
		act.kind = PagedListActionKind::tab_changed;
		act.owner = next_owner;
		return act;
	}

	auto enter_footer = [&]() noexcept
	{
		if (range.pages > 1)
		{
			state.focus =
				(range.page + 1 < range.pages) ? PagedListFocus::next : PagedListFocus::prev;
		}
		else
		{
			state.focus = PagedListFocus::close;
		}
	};

	auto step_footer = [&](int delta) noexcept
	{
		std::array<PagedListFocus, 3> order{};
		int n = 0;
		if (range.pages > 1)
		{
			order[n++] = PagedListFocus::prev;
			order[n++] = PagedListFocus::next;
		}
		order[n++] = PagedListFocus::close;
		int idx = 0;
		for (int i = 0; i < n; ++i)
		{
			if (order[i] == state.focus)
			{
				idx = i;
				break;
			}
		}
		state.focus = order[wrap_index(idx, delta, n)];
		act.kind = PagedListActionKind::cursor_moved;
	};

	if (state.focus == PagedListFocus::tab_you || state.focus == PagedListFocus::tab_opp)
	{
		if (left || right)
		{
			state.owner = (state.owner == 0) ? 1 : 0;
			state.page = 0;
			state.cursor = 0;
			state.focus = (state.owner == 0) ? PagedListFocus::tab_you : PagedListFocus::tab_opp;
			act.kind = PagedListActionKind::tab_changed;
			act.owner = state.owner;
		}
		else if (down)
		{
			if (spec.rows_interactive && range.count > 0)
			{
				state.focus = PagedListFocus::row;
				state.cursor = 0;
			}
			else
			{
				enter_footer();
			}
			act.kind = PagedListActionKind::cursor_moved;
		}
		else if (up)
		{
			state.focus = PagedListFocus::close;
			act.kind = PagedListActionKind::cursor_moved;
		}
		else if (confirm)
		{
			act.kind = PagedListActionKind::tab_changed;
			act.owner = state.owner;
		}
		return act;
	}

	if (state.focus == PagedListFocus::prev || state.focus == PagedListFocus::next ||
		state.focus == PagedListFocus::close)
	{
		if (left)
		{
			step_footer(-1);
		}
		else if (right)
		{
			step_footer(1);
		}
		else if (up)
		{
			if (spec.rows_interactive && range.count > 0)
			{
				state.focus = PagedListFocus::row;
				state.cursor = range.count - 1;
			}
			else if (spec.has_tabs)
			{
				state.focus =
					(state.owner == 0) ? PagedListFocus::tab_you : PagedListFocus::tab_opp;
			}
			else if (range.pages > 1)
			{
				step_footer(-1);
				return act;
			}
			act.kind = PagedListActionKind::cursor_moved;
		}
		else if (down)
		{
			if (spec.has_tabs)
			{
				state.focus =
					(state.owner == 0) ? PagedListFocus::tab_you : PagedListFocus::tab_opp;
			}
			else if (spec.rows_interactive && range.count > 0)
			{
				state.focus = PagedListFocus::row;
				state.cursor = 0;
			}
			else if (range.pages > 1)
			{
				step_footer(1);
				return act;
			}
			act.kind = PagedListActionKind::cursor_moved;
		}
		else if (confirm)
		{
			if (state.focus == PagedListFocus::close)
			{
				act.kind = PagedListActionKind::closed;
			}
			else if (state.focus == PagedListFocus::prev && range.page > 0)
			{
				state.page = range.page - 1;
				state.cursor = 0;
				act.kind = PagedListActionKind::page_changed;
				act.page = state.page;
			}
			else if (state.focus == PagedListFocus::next && range.page + 1 < range.pages)
			{
				state.page = range.page + 1;
				state.cursor = 0;
				act.kind = PagedListActionKind::page_changed;
				act.page = state.page;
			}
		}
		return act;
	}

	// Row focus (spec.rows_interactive && range.count > 0).
	if (left && range.pages > 1 && range.page > 0)
	{
		state.page = range.page - 1;
		state.cursor = 0;
		act.kind = PagedListActionKind::page_changed;
		act.page = state.page;
	}
	else if (right && range.pages > 1 && range.page + 1 < range.pages)
	{
		state.page = range.page + 1;
		state.cursor = 0;
		act.kind = PagedListActionKind::page_changed;
		act.page = state.page;
	}
	else if (up)
	{
		if (state.cursor > 0)
		{
			--state.cursor;
		}
		else if (spec.has_tabs)
		{
			state.focus = (state.owner == 0) ? PagedListFocus::tab_you : PagedListFocus::tab_opp;
		}
		else
		{
			enter_footer();
		}
		act.kind = PagedListActionKind::cursor_moved;
	}
	else if (down)
	{
		if (state.cursor + 1 < range.count)
		{
			++state.cursor;
		}
		else
		{
			enter_footer();
		}
		act.kind = PagedListActionKind::cursor_moved;
	}
	else if (alt_x && range.count > 0)
	{
		act.kind = PagedListActionKind::row_inspect;
		act.item_index =
			range.start + static_cast<std::size_t>(std::clamp(state.cursor, 0, range.count - 1));
	}
	else if (confirm && range.count > 0)
	{
		act.kind = PagedListActionKind::row_selected;
		act.item_index =
			range.start + static_cast<std::size_t>(std::clamp(state.cursor, 0, range.count - 1));
	}
	return act;
}

void invoke_paged_list_callbacks(const PagedListAction& action, const PagedListCallbacks& callbacks)
{
	switch (action.kind)
	{
	case PagedListActionKind::none:
		break;
	case PagedListActionKind::row_selected:
		if (callbacks.on_row)
			callbacks.on_row(action.item_index);
		break;
	case PagedListActionKind::row_inspect:
		if (callbacks.on_inspect)
			callbacks.on_inspect(action.item_index);
		break;
	case PagedListActionKind::tab_changed:
		if (callbacks.on_tab)
			callbacks.on_tab(action.owner);
		break;
	case PagedListActionKind::page_changed:
		if (callbacks.on_page)
			callbacks.on_page(action.page);
		break;
	case PagedListActionKind::closed:
		if (callbacks.on_close)
			callbacks.on_close();
		break;
	case PagedListActionKind::cursor_moved:
		if (callbacks.on_cursor)
			callbacks.on_cursor();
		break;
	}
}

void draw_paged_list_modal_shell(labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 labrador::FontHandle mono_font, labrador::FontHandle small_font,
								 const PaletteColours& pal, const PagedListModalSpec& spec,
								 const PagedListModalLayout& layout,
								 const PagedListModalState& state)
{
	if (spec.dim_backdrop)
	{
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, spec.view_height),
					   labrador::Colour::black.premultiplied(0.76f));
	}
	draw_panel(list, layout.frame, pal.accent, pal.panel, 2.0f);
	draw_centered_text(list, resources, mono_font, layout.header_rect,
					   truncate_text(resources, mono_font, spec.title,
									 layout.header_rect.width - 4.0f, spec.camera_scale),
					   pal.accent);
	if (!spec.subtitle.empty())
	{
		draw_centered_text(list, resources, small_font, layout.subtitle_rect,
						   truncate_text(resources, small_font, spec.subtitle,
										 layout.subtitle_rect.width - 4.0f, spec.camera_scale),
						   pal.text_muted);
	}
	if (spec.has_tabs)
	{
		draw_button(list, resources, small_font, layout.tab_you_btn, spec.tab_you_label, pal, true,
					state.owner == 0);
		draw_button(list, resources, small_font, layout.tab_opp_btn, spec.tab_opp_label, pal, true,
					state.owner == 1);
	}
	if (spec.item_count == 0 && !spec.empty_text.empty())
	{
		draw_centered_text(list, resources, mono_font, layout.row_area, spec.empty_text,
						   pal.text_muted);
	}
}

void draw_paged_list_modal_footer(labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  labrador::FontHandle mono_font, labrador::FontHandle small_font,
								  const PaletteColours& pal, const PagedListModalSpec& spec,
								  const PagedListModalLayout& layout,
								  const PagedListModalState& state)
{
	const PagedListVisibleRange range =
		compute_paged_list_range(spec.item_count, spec.per_page, state.page);
	if (range.pages > 1 || spec.has_tabs || !spec.rows_interactive)
	{
		draw_button(list, resources, mono_font, layout.prev_btn, "<", pal, range.page > 0);
		draw_centered_text(list, resources, small_font, layout.page_label_rect,
						   std::to_string(range.page + 1) + "/" + std::to_string(range.pages),
						   pal.text_muted);
		draw_button(list, resources, mono_font, layout.next_btn, ">", pal,
					range.page + 1 < range.pages);
	}
	draw_button(list, resources, small_font, layout.close_btn, spec.close_label, pal, true, false,
				true);
}

void draw_paged_list_focus_ring(labrador::DrawList& list, const PagedListModalSpec& spec,
								const PagedListModalState& state, const PaletteColours& pal,
								float pulse_time)
{
	if (const std::optional<labrador::RectangleF> rect = paged_list_focus_rect(spec, state))
	{
		draw_focus_ring(list, *rect, pal, pulse_time);
	}
}

ChoicePeekBannerLayout compute_choice_peek_banner_layout(const DuelLayoutRects& layout) noexcept
{
	ChoicePeekBannerLayout out;
	out.banner =
		labrador::RectangleF(6.0f, layout.bottom_bar.y + 8.0f, logical_width - 12.0f, 42.0f);
	out.show_btn = labrador::RectangleF(out.banner.x + out.banner.width - 62.0f,
										out.banner.y + 7.0f, 54.0f, 28.0f);
	out.text_rect =
		labrador::RectangleF(out.banner.x + 8.0f, out.banner.y + 6.0f,
							 std::max(40.0f, out.show_btn.x - (out.banner.x + 14.0f)), 30.0f);
	return out;
}

void draw_choice_header_with_peek(labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  labrador::FontHandle mono_font, labrador::FontHandle small_font,
								  const PaletteColours& pal, const labrador::RectangleF& title_rect,
								  const labrador::RectangleF& peek_btn, std::string_view title,
								  float camera_scale)
{
	draw_centered_text(
		list, resources, mono_font, title_rect,
		truncate_text(resources, mono_font, title, title_rect.width - 4.0f, camera_scale),
		pal.accent);
	draw_button(list, resources, small_font, peek_btn, "PEEK", pal, true, false, false);
}

void draw_choice_peek_banner(labrador::DrawList& list, const labrador::RenderResources& resources,
							 labrador::FontHandle mono_font, labrador::FontHandle small_font,
							 const PaletteColours& pal, const DuelLayoutRects& layout,
							 std::string_view title, float camera_scale)
{
	const ChoicePeekBannerLayout bl = compute_choice_peek_banner_layout(layout);
	draw_panel(list, bl.banner, pal.accent, pal.panel, 2.0f);
	draw_centered_text(
		list, resources, mono_font,
		labrador::RectangleF(bl.text_rect.x, bl.text_rect.y, bl.text_rect.width, 16.0f),
		truncate_text(resources, mono_font, title, bl.text_rect.width - 4.0f, camera_scale),
		pal.accent);
	draw_centered_text(
		list, resources, small_font,
		labrador::RectangleF(bl.text_rect.x, bl.text_rect.y + 15.0f, bl.text_rect.width, 14.0f),
		"Peeking board - tap banner to return", pal.text_muted);
	draw_button(list, resources, small_font, bl.show_btn, "SHOW", pal, true, false, true);
}

labrador::RectangleF ModalChoiceLayout::option_rect(int idx, int count) const noexcept
{
	constexpr float gap = 6.0f;
	const float top = this->frame.y + 52.0f;
	const float avail = 176.0f;
	const float h = std::min(40.0f, (avail - gap * static_cast<float>(std::max(0, count - 1))) /
										static_cast<float>(std::max(1, count)));
	return labrador::RectangleF(this->frame.x + 14.0f, top + static_cast<float>(idx) * (h + gap),
								this->frame.width - 28.0f, h);
}

ModalChoiceLayout compute_modal_choice_layout(float view_height, float safe_top,
											  float safe_bottom) noexcept
{
	ModalChoiceLayout out;
	out.frame = centered_modal_rect(252.0f, 286.0f, view_height, safe_top, safe_bottom);
	out.peek_btn = make_peek_btn(out.frame);
	out.title_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 8.0f,
										  out.peek_btn.x - out.frame.x - 12.0f, 20.0f);
	out.subtitle_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 32.0f,
											 out.frame.width - 16.0f, 16.0f);
	out.cancel_btn = labrador::RectangleF(out.frame.x + 58.0f, out.frame.y + 240.0f, 136.0f, 34.0f);
	return out;
}

labrador::RectangleF XStepperLayout::cursor_rect(int cursor) const noexcept
{
	switch (cursor)
	{
	case DuelModalHost::x_cursor_minus:
		return this->minus_btn;
	case DuelModalHost::x_cursor_plus:
		return this->plus_btn;
	case DuelModalHost::x_cursor_max:
		return this->max_btn;
	case DuelModalHost::x_cursor_cancel:
		return this->cancel_btn;
	case DuelModalHost::x_cursor_peek:
		return this->peek_btn;
	case DuelModalHost::x_cursor_cast:
	default:
		return this->cast_btn;
	}
}

XStepperLayout compute_x_stepper_layout(float view_height, float safe_top,
										float safe_bottom) noexcept
{
	XStepperLayout out;
	out.frame = centered_modal_rect(244.0f, 206.0f, view_height, safe_top, safe_bottom);
	out.peek_btn = make_peek_btn(out.frame);
	out.title_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 8.0f,
										  out.peek_btn.x - out.frame.x - 12.0f, 20.0f);
	out.subtitle_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 32.0f,
											 out.frame.width - 16.0f, 16.0f);
	const float row_y = out.frame.y + 76.0f;
	out.minus_btn = labrador::RectangleF(out.frame.x + 14.0f, row_y, 48.0f, 38.0f);
	out.value_box = labrador::RectangleF(out.frame.x + 68.0f, row_y, 46.0f, 38.0f);
	out.plus_btn = labrador::RectangleF(out.frame.x + 120.0f, row_y, 48.0f, 38.0f);
	out.max_btn = labrador::RectangleF(out.frame.x + 174.0f, row_y, 56.0f, 38.0f);
	out.cost_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 124.0f,
										 out.frame.width - 16.0f, 18.0f);
	out.cast_btn = labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 156.0f, 108.0f, 36.0f);
	out.cancel_btn =
		labrador::RectangleF(out.frame.x + 130.0f, out.frame.y + 156.0f, 100.0f, 36.0f);
	return out;
}

labrador::RectangleF LandFetchLayout::pip_rect(int idx, int count) const noexcept
{
	const int n = std::max(1, count);
	constexpr float btn_w = 38.0f;
	constexpr float btn_h = 44.0f;
	constexpr float gap = 8.0f;
	const float total_w = static_cast<float>(n) * btn_w + static_cast<float>(n - 1) * gap;
	const float start_x = std::floor((logical_width - total_w) * 0.5f);
	return labrador::RectangleF(start_x + static_cast<float>(idx) * (btn_w + gap),
								this->frame.y + 58.0f, btn_w, btn_h);
}

LandFetchLayout compute_land_fetch_layout(float view_height, float safe_top,
										  float safe_bottom) noexcept
{
	LandFetchLayout out;
	out.frame = centered_modal_rect(248.0f, 128.0f, view_height, safe_top, safe_bottom);
	out.peek_btn = make_peek_btn(out.frame);
	out.title_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 8.0f,
										  out.peek_btn.x - out.frame.x - 12.0f, 20.0f);
	out.subtitle_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 34.0f,
											 out.frame.width - 16.0f, 16.0f);
	return out;
}

ScryOverlayLayout compute_scry_overlay_layout(float view_height, float safe_top,
											  float safe_bottom) noexcept
{
	ScryOverlayLayout out;
	out.frame = centered_modal_rect(252.0f, 290.0f, view_height, safe_top, safe_bottom);
	out.peek_btn = make_peek_btn(out.frame);
	out.title_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 8.0f,
										  out.peek_btn.x - out.frame.x - 12.0f, 22.0f);
	out.art_box = labrador::RectangleF(out.frame.x + 66.0f, out.frame.y + 40.0f, 120.0f, 80.0f);
	out.name_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 128.0f,
										 out.frame.width - 16.0f, 22.0f);
	out.rules_pos = labrador::Vector2F(out.frame.x + 14.0f, out.frame.y + 156.0f);
	out.keep_btn = labrador::RectangleF(out.frame.x + 10.0f, out.frame.y + 232.0f, 110.0f, 44.0f);
	out.bottom_btn =
		labrador::RectangleF(out.frame.x + 132.0f, out.frame.y + 232.0f, 110.0f, 44.0f);
	return out;
}

labrador::RectangleF MulliganOverlayLayout::card_rect(std::size_t index,
													  std::size_t count) const noexcept
{
	if (count <= 8u)
	{
		const int row = static_cast<int>(index) / 4;
		const int col = static_cast<int>(index) % 4;
		return labrador::RectangleF(this->frame.x + 12.0f + static_cast<float>(col) * 58.0f,
									this->frame.y + 70.0f + static_cast<float>(row) * 102.0f, 52.0f,
									94.0f);
	}

	// Adaptive grid strictly inside the band between subheader_rect and keep_btn/redraw_btn:
	// 9..12 -> 4x3 (56x77), 13..15 -> 5x3 (44x77), 16..20 -> 5x4 (44x57).
	constexpr float pad_x = 10.0f;
	constexpr float pad_y = 6.0f;
	constexpr float gap_x = 4.0f;
	constexpr float gap_y = 4.0f;

	const std::size_t cols =
		(count <= 12u)
			? std::size_t{4}
			: ((count <= 20u)
				   ? std::size_t{5}
				   : static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<double>(count)))));
	const std::size_t rows = (count + cols - 1u) / cols;

	const float avail_w = std::max(0.0f, this->frame.width - pad_x * 2.0f);
	const float band_top = this->subheader_rect.y + this->subheader_rect.height + pad_y;
	const float band_bottom = std::min(this->keep_btn.y, this->redraw_btn.y) - pad_y;
	const float avail_h = std::max(0.0f, band_bottom - band_top);

	const float card_w =
		std::max(1.0f, std::floor((avail_w - static_cast<float>(cols - 1u) * gap_x) /
								  static_cast<float>(cols)));
	const float card_h =
		std::max(1.0f, std::floor((avail_h - static_cast<float>(rows - 1u) * gap_y) /
								  static_cast<float>(rows)));

	const float total_w = static_cast<float>(cols) * card_w + static_cast<float>(cols - 1u) * gap_x;
	const float total_h = static_cast<float>(rows) * card_h + static_cast<float>(rows - 1u) * gap_y;
	const float start_x = this->frame.x + std::floor((this->frame.width - total_w) * 0.5f);
	const float start_y = band_top + std::floor((avail_h - total_h) * 0.5f);

	const std::size_t col = index % cols;
	const std::size_t row = index / cols;
	return labrador::RectangleF(start_x + static_cast<float>(col) * (card_w + gap_x),
								start_y + static_cast<float>(row) * (card_h + gap_y), card_w,
								card_h);
}

MulliganOverlayLayout compute_mulligan_overlay_layout(float view_height, float safe_top,
													  float safe_bottom) noexcept
{
	MulliganOverlayLayout out;
	out.frame = centered_modal_rect(256.0f, 366.0f, view_height, safe_top, safe_bottom);
	out.header_rect =
		labrador::RectangleF(out.frame.x, out.frame.y + 12.0f, out.frame.width, 26.0f);
	out.subheader_rect =
		labrador::RectangleF(out.frame.x, out.frame.y + 42.0f, out.frame.width, 18.0f);
	out.keep_btn = labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 312.0f, 108.0f, 38.0f);
	out.redraw_btn =
		labrador::RectangleF(out.frame.x + 134.0f, out.frame.y + 312.0f, 108.0f, 38.0f);
	const float hint_max_y = std::max(safe_top, view_height - safe_bottom - 20.0f);
	out.hint_rect = labrador::RectangleF(
		22.0f, std::min(out.frame.y + out.frame.height + 6.0f, hint_max_y), 244.0f, 18.0f);
	return out;
}

std::span<const char* const> rules_help_tab_labels() noexcept
{
	return k_rules_help_tab_labels;
}

std::span<const RulesHelpRow> rules_help_rows_for_tab(int tab) noexcept
{
	switch (std::clamp(tab, 0, rules_help_tab_count - 1))
	{
	case 0:
		return k_rules_help_kwd_rows;
	case 1:
		return k_rules_help_turn_rows;
	case 2:
		return k_rules_help_ctrl_rows;
	default:
		return k_rules_help_mode_rows;
	}
}

int rules_help_pages_for_tab(int tab, int extra_mode_rows) noexcept
{
	const int clamped_tab = std::clamp(tab, 0, rules_help_tab_count - 1);
	const std::size_t extra = (clamped_tab == 3 && extra_mode_rows > 0)
								  ? static_cast<std::size_t>(extra_mode_rows)
								  : std::size_t{0};
	const std::size_t n = rules_help_rows_for_tab(clamped_tab).size() + extra;
	return std::max(1,
					static_cast<int>((n + static_cast<std::size_t>(rules_help_rows_per_page) - 1u) /
									 static_cast<std::size_t>(rules_help_rows_per_page)));
}

labrador::RectangleF RulesHelpLayout::row_rect(int visible_row) const noexcept
{
	return labrador::RectangleF(this->frame.x + 10.0f,
								this->rows_start_y +
									static_cast<float>(visible_row) * this->row_step,
								this->frame.width - 20.0f, this->row_height);
}

labrador::RectangleF RulesHelpLayout::cursor_rect(int cursor) const noexcept
{
	const int hc = std::clamp(cursor, 0, rules_help_cursor_close);
	if (hc < rules_help_tab_count)
	{
		return this->tab_rects[static_cast<std::size_t>(hc)];
	}
	if (hc == rules_help_cursor_prev)
	{
		return this->prev_btn;
	}
	if (hc == rules_help_cursor_next)
	{
		return this->next_btn;
	}
	return this->close_btn;
}

RulesHelpLayout compute_rules_help_layout(float view_height, float safe_top,
										  float safe_bottom) noexcept
{
	RulesHelpLayout out;
	const float usable_h =
		std::max(280.0f, view_height - std::max(0.0f, safe_top) - std::max(0.0f, safe_bottom));
	const float frame_h = std::min(464.0f, usable_h);
	out.frame = centered_modal_rect(268.0f, frame_h, view_height, safe_top, safe_bottom);
	out.title_rect = labrador::RectangleF(out.frame.x, out.frame.y + 6.0f, out.frame.width, 22.0f);

	constexpr float pad = 10.0f;
	constexpr float tab_gap = 3.0f;
	const float total_w = out.frame.width - pad * 2.0f;
	const float tab_w =
		std::floor((total_w - tab_gap * static_cast<float>(rules_help_tab_count - 1)) /
				   static_cast<float>(rules_help_tab_count));
	for (int t = 0; t < rules_help_tab_count; ++t)
	{
		out.tab_rects[static_cast<std::size_t>(t)] =
			labrador::RectangleF(out.frame.x + pad + static_cast<float>(t) * (tab_w + tab_gap),
								 out.frame.y + 30.0f, tab_w, 24.0f);
	}

	out.rows_start_y = out.frame.y + 58.0f;
	out.close_btn = labrador::RectangleF(out.frame.x + out.frame.width - 78.0f,
										 out.frame.y + out.frame.height - 44.0f, 68.0f, 36.0f);
	out.prev_btn =
		labrador::RectangleF(out.frame.x + 10.0f, out.close_btn.y, 50.0f, out.close_btn.height);
	out.next_btn =
		labrador::RectangleF(out.frame.x + 64.0f, out.close_btn.y, 50.0f, out.close_btn.height);
	const float label_x = out.next_btn.x + out.next_btn.width + 4.0f;
	out.page_label_rect = labrador::RectangleF(label_x, out.close_btn.y,
											   std::max(16.0f, out.close_btn.x - label_x - 4.0f),
											   out.close_btn.height);

	const float avail_h = std::max(100.0f, out.close_btn.y - 6.0f - out.rows_start_y);
	out.row_step =
		std::min(34.0f, std::floor(avail_h / static_cast<float>(rules_help_rows_per_page)));
	out.row_height = std::max(18.0f, out.row_step - 3.0f);
	return out;
}

HelpOverlayLayout compute_help_overlay_layout(float view_height, float safe_top,
											  float safe_bottom) noexcept
{
	const RulesHelpLayout rl = compute_rules_help_layout(view_height, safe_top, safe_bottom);
	return HelpOverlayLayout{
		rl.frame, rl.title_rect, rl.rows_start_y, rl.row_height, rl.row_step, rl.close_btn,
	};
}

RulesHelpAction handle_rules_help_tap(const RulesHelpLayout& layout, RulesHelpModalData& state,
									  const labrador::Vector2F& pos, int extra_mode_rows) noexcept
{
	state.tab = std::clamp(state.tab, 0, rules_help_tab_count - 1);
	const int pages = rules_help_pages_for_tab(state.tab, extra_mode_rows);
	state.page = std::clamp(state.page, 0, pages - 1);

	if (contains(layout.close_btn, pos) || !contains(layout.frame, pos))
	{
		return RulesHelpAction::closed;
	}
	for (int t = 0; t < rules_help_tab_count; ++t)
	{
		if (contains(layout.tab_rects[static_cast<std::size_t>(t)], pos))
		{
			const bool changed = (state.tab != t || state.page != 0);
			state.tab = t;
			state.page = 0;
			state.cursor = t;
			return changed ? RulesHelpAction::tab_changed : RulesHelpAction::cursor_moved;
		}
	}
	if (contains(layout.prev_btn, pos) && state.page > 0)
	{
		--state.page;
		state.cursor = rules_help_cursor_prev;
		return RulesHelpAction::page_changed;
	}
	if (contains(layout.next_btn, pos) && state.page + 1 < pages)
	{
		++state.page;
		state.cursor = rules_help_cursor_next;
		return RulesHelpAction::page_changed;
	}
	return RulesHelpAction::none;
}

bool handle_rules_help_wheel(RulesHelpModalData& state, float wheel_delta,
							 int extra_mode_rows) noexcept
{
	if (std::abs(wheel_delta) <= 0.001f)
	{
		return false;
	}
	state.tab = std::clamp(state.tab, 0, rules_help_tab_count - 1);
	const int pages = rules_help_pages_for_tab(state.tab, extra_mode_rows);
	if (pages <= 1)
	{
		return false;
	}
	const int cur = std::clamp(state.page, 0, pages - 1);
	const int next = std::clamp(cur + (wheel_delta > 0.0f ? -1 : 1), 0, pages - 1);
	if (next == cur)
	{
		return false;
	}
	state.page = next;
	return true;
}

RulesHelpAction handle_rules_help_nav(RulesHelpModalData& state, const UiInputSnapshot& ui,
									  int extra_mode_rows) noexcept
{
	state.tab = std::clamp(state.tab, 0, rules_help_tab_count - 1);
	const int pages = rules_help_pages_for_tab(state.tab, extra_mode_rows);
	state.page = std::clamp(state.page, 0, pages - 1);
	state.cursor = std::clamp(state.cursor, 0, rules_help_cursor_close);

	if (ui.is_pressed(UiNavAction::cancel) || ui.is_pressed(UiNavAction::alt_y))
	{
		return RulesHelpAction::closed;
	}
	if (ui.is_pressed(UiNavAction::tab_prev))
	{
		state.tab = wrap_index(state.tab, -1, rules_help_tab_count);
		state.page = 0;
		state.cursor = state.tab;
		return RulesHelpAction::tab_changed;
	}
	if (ui.is_pressed(UiNavAction::tab_next))
	{
		state.tab = wrap_index(state.tab, 1, rules_help_tab_count);
		state.page = 0;
		state.cursor = state.tab;
		return RulesHelpAction::tab_changed;
	}

	if (ui.is_pressed(UiNavAction::left))
	{
		if (state.cursor < rules_help_tab_count)
		{
			state.tab = wrap_index(state.tab, -1, rules_help_tab_count);
			state.page = 0;
			state.cursor = state.tab;
			return RulesHelpAction::tab_changed;
		}
		state.cursor =
			(state.cursor == rules_help_cursor_prev) ? rules_help_cursor_close : (state.cursor - 1);
		return RulesHelpAction::cursor_moved;
	}
	if (ui.is_pressed(UiNavAction::right))
	{
		if (state.cursor < rules_help_tab_count)
		{
			state.tab = wrap_index(state.tab, 1, rules_help_tab_count);
			state.page = 0;
			state.cursor = state.tab;
			return RulesHelpAction::tab_changed;
		}
		state.cursor =
			(state.cursor == rules_help_cursor_close) ? rules_help_cursor_prev : (state.cursor + 1);
		return RulesHelpAction::cursor_moved;
	}
	if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
	{
		state.cursor = (state.cursor < rules_help_tab_count) ? rules_help_cursor_close : state.tab;
		return RulesHelpAction::cursor_moved;
	}
	if (ui.is_pressed(UiNavAction::confirm))
	{
		if (state.cursor < rules_help_tab_count)
		{
			if (state.tab != state.cursor || state.page != 0)
			{
				state.tab = state.cursor;
				state.page = 0;
				return RulesHelpAction::tab_changed;
			}
			return RulesHelpAction::none;
		}
		if (state.cursor == rules_help_cursor_prev && state.page > 0)
		{
			--state.page;
			return RulesHelpAction::page_changed;
		}
		if (state.cursor == rules_help_cursor_next && state.page + 1 < pages)
		{
			++state.page;
			return RulesHelpAction::page_changed;
		}
		if (state.cursor == rules_help_cursor_close)
		{
			return RulesHelpAction::closed;
		}
	}
	return RulesHelpAction::none;
}

void draw_rules_help_overlay(labrador::DrawList& list, const labrador::RenderResources& resources,
							 labrador::FontHandle title_font, labrador::FontHandle mono_font,
							 labrador::FontHandle small_font, const PaletteColours& pal,
							 const RulesHelpModalData& state, float view_height, float safe_top,
							 float safe_bottom, float camera_scale,
							 std::span<const RulesHelpRow> extra_mode_rows)
{
	const RulesHelpLayout hl = compute_rules_help_layout(view_height, safe_top, safe_bottom);
	const int cur_tab = std::clamp(state.tab, 0, rules_help_tab_count - 1);
	const std::span<const RulesHelpRow> base_rows = rules_help_rows_for_tab(cur_tab);
	const bool prepend_extra = (cur_tab == 3 && !extra_mode_rows.empty());
	std::vector<RulesHelpRow> combined_rows;
	std::span<const RulesHelpRow> rows = base_rows;
	if (prepend_extra)
	{
		combined_rows.reserve(extra_mode_rows.size() + base_rows.size());
		combined_rows.insert(combined_rows.end(), extra_mode_rows.begin(), extra_mode_rows.end());
		combined_rows.insert(combined_rows.end(), base_rows.begin(), base_rows.end());
		rows = combined_rows;
	}
	const int extra_count = prepend_extra ? static_cast<int>(extra_mode_rows.size()) : 0;
	const int pages = rules_help_pages_for_tab(cur_tab, extra_count);
	const int cur_page = std::clamp(state.page, 0, pages - 1);

	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, view_height),
				   labrador::Colour::black.premultiplied(0.76f));
	draw_panel(list, hl.frame, pal.accent, pal.panel, 2.0f);
	draw_centered_text(list, resources, title_font, hl.title_rect, "RULES & CONTROLS", pal.accent);

	const auto tab_labels = rules_help_tab_labels();
	for (int t = 0; t < rules_help_tab_count; ++t)
	{
		draw_button(list, resources, small_font, hl.tab_rects[static_cast<std::size_t>(t)],
					tab_labels[static_cast<std::size_t>(t)], pal, true, cur_tab == t, cur_tab == t);
	}

	const std::size_t start = static_cast<std::size_t>(cur_page * rules_help_rows_per_page);
	const std::size_t end =
		std::min(rows.size(), start + static_cast<std::size_t>(rules_help_rows_per_page));
	const bool cb_or_hc = colorblind_mode() || high_contrast_mode();
	for (std::size_t i = start; i < end; ++i)
	{
		const int visible_row = static_cast<int>(i - start);
		const labrador::RectangleF row_box = hl.row_rect(visible_row);
		draw_panel(list, row_box, pal.border, pal.panel_alt, 1.0f);
		const float badge_h = std::max(13.0f, row_box.height - 8.0f);
		const labrador::RectangleF badge(row_box.x + 4.0f,
										 row_box.y + std::floor((row_box.height - badge_h) * 0.5f),
										 38.0f, badge_h);
		const labrador::Colour badge_col =
			(cur_tab == 0)
				? pal.mana_colors[i % pal.mana_colors.size()]
				: ((prepend_extra && i < extra_mode_rows.size()) ? pal.success : pal.accent);
		if (cb_or_hc)
		{
			draw_panel(list, badge, contrasting_ink(pal.panel_alt), badge_col, 1.0f);
		}
		else
		{
			list.draw_rect(badge, badge_col);
		}
		draw_centered_text(list, resources, small_font, badge, rows[i].tag,
						   contrasting_ink(badge_col));
		const labrador::RectangleF text_clip(row_box.x + 46.0f, row_box.y + 1.0f,
											 row_box.width - 50.0f, row_box.height - 2.0f);
		const float text_x = std::floor(row_box.x + 48.0f);
		const float max_text_w = row_box.width - 54.0f;
		if (row_box.height >= 22.0f)
		{
			std::string wrapped =
				wrap_utf8_text(resources, small_font, rows[i].text, max_text_w, camera_scale);
			const std::size_t first_nl = wrapped.find('\n');
			if (first_nl != std::string::npos)
			{
				std::string line2 = wrapped.substr(first_nl + 1u);
				for (char& ch : line2)
				{
					if (ch == '\n')
					{
						ch = ' ';
					}
				}
				wrapped = wrapped.substr(0, first_nl + 1u) +
						  truncate_text(resources, small_font, line2, max_text_w, camera_scale);
			}
			const labrador::Vector2F text_sz =
				measure_ui_text(resources, small_font, wrapped, camera_scale);
			const float text_y =
				std::floor(row_box.y + std::max(1.0f, (row_box.height - text_sz.y) * 0.5f));
			draw_modal_clipped_text(list, small_font, wrapped, text_clip,
									labrador::Vector2F(text_x, text_y), pal.text);
		}
		else
		{
			draw_modal_clipped_text(
				list, small_font,
				truncate_text(resources, small_font, rows[i].text, max_text_w, camera_scale),
				text_clip,
				labrador::Vector2F(
					text_x, std::floor(row_box.y + std::floor((row_box.height - 10.0f) * 0.5f))),
				pal.text);
		}
	}

	draw_button(list, resources, small_font, hl.prev_btn, "PREV", pal, cur_page > 0);
	draw_button(list, resources, small_font, hl.next_btn, "NEXT", pal, cur_page + 1 < pages);
	draw_centered_text(list, resources, small_font, hl.page_label_rect,
					   std::to_string(cur_page + 1) + "/" + std::to_string(pages), pal.text_muted);
	draw_button(list, resources, mono_font, hl.close_btn, "CLOSE", pal, true, false, true);
}

void draw_rules_help_focus_ring(labrador::DrawList& list, const RulesHelpLayout& layout,
								const RulesHelpModalData& state, const PaletteColours& pal,
								float pulse_time)
{
	draw_focus_ring(list, layout.cursor_rect(state.cursor), pal, pulse_time);
}

MenuOverlayLayout compute_menu_overlay_layout(float view_height, float safe_top,
											  float safe_bottom) noexcept
{
	MenuOverlayLayout out;
	out.frame = centered_modal_rect(208.0f, 244.0f, view_height, safe_top, safe_bottom);
	out.title_rect = labrador::RectangleF(out.frame.x, out.frame.y + 12.0f, out.frame.width, 28.0f);
	for (std::size_t i = 0; i < 4; ++i)
	{
		out.buttons[i] = labrador::RectangleF(out.frame.x + 20.0f,
											  out.frame.y + 52.0f + static_cast<float>(i) * 44.0f,
											  168.0f, 36.0f);
	}
	return out;
}

MenuConfirmLayout compute_menu_confirm_layout(float view_height, float safe_top,
											  float safe_bottom) noexcept
{
	MenuConfirmLayout out;
	out.frame = centered_modal_rect(236.0f, 148.0f, view_height, safe_top, safe_bottom);
	out.title_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 10.0f,
										  out.frame.width - 16.0f, 22.0f);
	out.body_clip = labrador::RectangleF(out.frame.x + 10.0f, out.frame.y + 38.0f,
										 out.frame.width - 20.0f, 48.0f);
	out.yes_btn = labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 96.0f, 100.0f, 36.0f);
	out.cancel_btn = labrador::RectangleF(out.frame.x + 122.0f, out.frame.y + 96.0f, 100.0f, 36.0f);
	return out;
}

ResultOverlayLayout compute_result_overlay_layout(float view_height, float safe_top,
												  float safe_bottom) noexcept
{
	ResultOverlayLayout out;
	out.frame = centered_modal_rect(256.0f, 276.0f, view_height, safe_top, safe_bottom);
	out.title_rect = labrador::RectangleF(out.frame.x, out.frame.y + 12.0f, out.frame.width, 32.0f);
	out.subtitle_rect =
		labrador::RectangleF(out.frame.x, out.frame.y + 44.0f, out.frame.width, 16.0f);
	out.quote_box = labrador::RectangleF(out.frame.x + 12.0f, out.frame.y + 68.0f, 232.0f, 48.0f);
	out.next_puzzle_btn =
		labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 182.0f, 228.0f, 32.0f);
	out.retry_seed_btn =
		labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 182.0f, 108.0f, 32.0f);
	out.new_seed_btn =
		labrador::RectangleF(out.frame.x + 134.0f, out.frame.y + 182.0f, 108.0f, 32.0f);
	out.rematch_btn =
		labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 220.0f, 108.0f, 38.0f);
	out.hall_btn = labrador::RectangleF(out.frame.x + 134.0f, out.frame.y + 220.0f, 108.0f, 38.0f);
	out.solo_exit_btn =
		labrador::RectangleF(out.frame.x + 74.0f, out.frame.y + 220.0f, 108.0f, 38.0f);
	return out;
}

DuelModalKind DuelModalHost::top_kind() const noexcept
{
	if (this->stack_.empty())
	{
		return DuelModalKind::none;
	}
	return payload_kind(this->stack_.back());
}

bool DuelModalHost::has(DuelModalKind kind) const noexcept
{
	for (const DuelModalPayload& payload : this->stack_)
	{
		if (payload_kind(payload) == kind)
		{
			return true;
		}
	}
	return false;
}

void DuelModalHost::clear() noexcept
{
	this->stack_.clear();
}

void DuelModalHost::clear_utility_modals() noexcept
{
	this->stack_.erase(std::remove_if(this->stack_.begin(), this->stack_.end(),
									  [](const DuelModalPayload& payload)
									  { return is_utility_kind(payload_kind(payload)); }),
					   this->stack_.end());
}

void DuelModalHost::close_kind(DuelModalKind kind) noexcept
{
	this->stack_.erase(std::remove_if(this->stack_.begin(), this->stack_.end(),
									  [kind](const DuelModalPayload& payload)
									  { return payload_kind(payload) == kind; }),
					   this->stack_.end());
}

void DuelModalHost::pop() noexcept
{
	if (!this->stack_.empty())
	{
		this->stack_.pop_back();
	}
}

void DuelModalHost::push_or_replace_utility(DuelModalPayload payload)
{
	this->clear_utility_modals();
	this->stack_.push_back(std::move(payload));
}

StackPopupModalData& DuelModalHost::open_stack_popup()
{
	StackPopupModalData data;
	data.list.focus = PagedListFocus::row;
	this->push_or_replace_utility(std::move(data));
	return std::get<StackPopupModalData>(this->stack_.back());
}

StackPickerModalData& DuelModalHost::open_stack_picker(StackPickerMode mode, std::string card_id,
													   std::vector<int> ids)
{
	StackPickerModalData data;
	data.mode = mode;
	data.card_id = std::move(card_id);
	data.ids = std::move(ids);
	data.list.focus = PagedListFocus::row;
	this->push_or_replace_utility(std::move(data));
	return std::get<StackPickerModalData>(this->stack_.back());
}

AbilityPickerModalData& DuelModalHost::open_ability_picker(int perm_id,
														   std::vector<std::size_t> indices)
{
	AbilityPickerModalData data;
	data.perm_id = perm_id;
	data.indices = std::move(indices);
	data.list.focus = PagedListFocus::row;
	this->push_or_replace_utility(std::move(data));
	return std::get<AbilityPickerModalData>(this->stack_.back());
}

GraveyardModalData& DuelModalHost::open_graveyard(int owner, bool show_exile)
{
	GraveyardModalData data;
	data.show_exile = show_exile;
	data.list.owner = owner;
	data.list.focus = PagedListFocus::row;
	this->push_or_replace_utility(std::move(data));
	return std::get<GraveyardModalData>(this->stack_.back());
}

SupportModalData& DuelModalHost::open_support(int owner)
{
	SupportModalData data;
	data.list.owner = owner;
	data.list.focus = PagedListFocus::row;
	this->push_or_replace_utility(std::move(data));
	return std::get<SupportModalData>(this->stack_.back());
}

LogModalData& DuelModalHost::open_log()
{
	LogModalData data;
	data.list.focus = PagedListFocus::close;
	this->push_or_replace_utility(std::move(data));
	return std::get<LogModalData>(this->stack_.back());
}

RulesHelpModalData& DuelModalHost::open_rules_help()
{
	RulesHelpModalData data;
	this->push_or_replace_utility(std::move(data));
	return std::get<RulesHelpModalData>(this->stack_.back());
}

MenuModalData& DuelModalHost::open_menu(MenuConfirmAction confirm, int confirm_cursor)
{
	if (MenuModalData* existing = this->find<MenuModalData>())
	{
		existing->confirm_action = confirm;
		existing->confirm_cursor = confirm_cursor;
		return *existing;
	}
	MenuModalData data;
	data.confirm_action = confirm;
	data.confirm_cursor = confirm_cursor;
	this->stack_.push_back(std::move(data));
	return std::get<MenuModalData>(this->stack_.back());
}

InspectorModalData& DuelModalHost::open_inspector(InspectorModalData data)
{
	if (InspectorModalData* existing = this->top_as<InspectorModalData>())
	{
		*existing = std::move(data);
		return *existing;
	}
	this->close_kind(DuelModalKind::inspector);
	this->stack_.push_back(std::move(data));
	return std::get<InspectorModalData>(this->stack_.back());
}

CastChoiceModalData& DuelModalHost::open_cast_choice(CastChoiceModalData data)
{
	data.cursor = data.left_enabled ? 0 : (data.right_enabled ? 1 : 2);
	this->push_or_replace_utility(std::move(data));
	return std::get<CastChoiceModalData>(this->stack_.back());
}

AltCostPickerModalData& DuelModalHost::open_alt_cost_picker(AltCostPickerModalData data)
{
	data.list.focus = PagedListFocus::row;
	this->push_or_replace_utility(std::move(data));
	return std::get<AltCostPickerModalData>(this->stack_.back());
}

LoyaltyPickerModalData& DuelModalHost::open_loyalty_picker(LoyaltyPickerModalData data)
{
	data.list.focus = PagedListFocus::row;
	this->push_or_replace_utility(std::move(data));
	return std::get<LoyaltyPickerModalData>(this->stack_.back());
}

AdventureExileModalData& DuelModalHost::open_adventure_exile(AdventureExileModalData data)
{
	data.list.focus = PagedListFocus::row;
	this->push_or_replace_utility(std::move(data));
	return std::get<AdventureExileModalData>(this->stack_.back());
}

labrador::RectangleF CastChoiceLayout::cursor_rect(int cursor) const noexcept
{
	switch (cursor)
	{
	case 0:
		return this->left_btn;
	case 1:
		return this->right_btn;
	case 3:
		return this->peek_btn;
	case 2:
	default:
		return this->cancel_btn;
	}
}

CastChoiceLayout compute_cast_choice_layout(float view_height, float safe_top,
											float safe_bottom) noexcept
{
	CastChoiceLayout out;
	out.frame = centered_modal_rect(252.0f, 168.0f, view_height, safe_top, safe_bottom);
	out.peek_btn = make_peek_btn(out.frame);
	out.title_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 8.0f,
										  out.peek_btn.x - out.frame.x - 12.0f, 20.0f);
	out.subtitle_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 32.0f,
											 out.frame.width - 16.0f, 16.0f);
	const float btn_y = out.frame.y + 62.0f;
	out.left_btn = labrador::RectangleF(out.frame.x + 12.0f, btn_y, 110.0f, 48.0f);
	out.right_btn = labrador::RectangleF(out.frame.x + 130.0f, btn_y, 110.0f, 48.0f);
	out.cancel_btn = labrador::RectangleF(out.frame.x + 66.0f, out.frame.y + 122.0f, 120.0f, 34.0f);
	return out;
}

CastChoiceAction handle_cast_choice_tap(const CastChoiceLayout& layout, CastChoiceModalData& state,
										const labrador::Vector2F& pos) noexcept
{
	if (contains(layout.peek_btn, pos))
	{
		state.cursor = 3;
		return CastChoiceAction::peek;
	}
	if (contains(layout.cancel_btn, pos) || !contains(layout.frame, pos))
	{
		return CastChoiceAction::cancelled;
	}
	if (contains(layout.left_btn, pos) && state.left_enabled)
	{
		state.cursor = 0;
		return CastChoiceAction::left;
	}
	if (contains(layout.right_btn, pos) && state.right_enabled)
	{
		state.cursor = 1;
		return CastChoiceAction::right;
	}
	return CastChoiceAction::none;
}

CastChoiceAction handle_cast_choice_nav(CastChoiceModalData& state,
										const UiInputSnapshot& ui) noexcept
{
	if (ui.is_pressed(UiNavAction::cancel) || ui.is_pressed(UiNavAction::alt_y))
	{
		return CastChoiceAction::cancelled;
	}
	if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
	{
		if (state.cursor == 0 || state.cursor == 1)
		{
			state.cursor = 1 - state.cursor;
			return CastChoiceAction::cursor_moved;
		}
		if (state.cursor == 2)
		{
			state.cursor = 3;
			return CastChoiceAction::cursor_moved;
		}
		state.cursor = 2;
		return CastChoiceAction::cursor_moved;
	}
	if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
	{
		state.cursor = (state.cursor == 0 || state.cursor == 1) ? 2 : 0;
		return CastChoiceAction::cursor_moved;
	}
	if (ui.is_pressed(UiNavAction::confirm))
	{
		if (state.cursor == 0 && state.left_enabled)
			return CastChoiceAction::left;
		if (state.cursor == 1 && state.right_enabled)
			return CastChoiceAction::right;
		if (state.cursor == 3)
			return CastChoiceAction::peek;
		if (state.cursor == 2)
			return CastChoiceAction::cancelled;
	}
	return CastChoiceAction::none;
}

void draw_cast_choice_overlay(labrador::DrawList& list, const labrador::RenderResources& resources,
							  labrador::FontHandle mono_font, labrador::FontHandle small_font,
							  const PaletteColours& pal, const CastChoiceModalData& state,
							  float view_height, float safe_top, float safe_bottom,
							  float camera_scale, float pulse_time)
{
	const CastChoiceLayout cl = compute_cast_choice_layout(view_height, safe_top, safe_bottom);
	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, view_height),
				   labrador::Colour::black.premultiplied(0.74f));
	draw_panel(list, cl.frame, pal.accent, pal.panel, 2.0f);
	const std::string_view title =
		!state.title.empty() ? std::string_view(state.title)
							 : (state.kind == CastChoiceKind::kicker
									? std::string_view("KICKER OPTION")
									: std::string_view("CHOOSE FACE"));
	draw_choice_header_with_peek(list, resources, mono_font, small_font, pal, cl.title_rect,
								 cl.peek_btn, title, camera_scale);
	if (!state.subtitle.empty())
	{
		draw_centered_text(list, resources, small_font, cl.subtitle_rect,
						   truncate_text(resources, small_font, state.subtitle,
										 cl.subtitle_rect.width - 4.0f, camera_scale),
						   pal.text_muted);
	}
	auto draw_choice_btn = [&](const labrador::RectangleF& rect, std::string_view lbl,
							   std::string_view cost_lbl, bool enabled, bool active)
	{
		draw_button(list, resources, mono_font, rect, "", pal, enabled, active, active);
		const float top_h = cost_lbl.empty() ? rect.height : (rect.height * 0.56f);
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(rect.x + 2.0f, rect.y + 2.0f, rect.width - 4.0f,
												top_h),
						   truncate_text(resources, mono_font, lbl, rect.width - 6.0f,
										 camera_scale),
						   enabled ? (active ? contrasting_ink(pal.accent) : pal.text)
								   : pal.text_muted);
		if (!cost_lbl.empty())
		{
			draw_centered_text(list, resources, small_font,
							   labrador::RectangleF(rect.x + 2.0f, rect.y + top_h,
													rect.width - 4.0f, rect.height - top_h - 2.0f),
							   truncate_text(resources, small_font, cost_lbl, rect.width - 6.0f,
											 camera_scale),
							   enabled ? (active ? contrasting_ink(pal.accent) : pal.accent)
									   : pal.text_muted);
		}
	};
	draw_choice_btn(cl.left_btn, state.left_label, state.left_cost_label, state.left_enabled,
					state.cursor == 0 && state.left_enabled);
	draw_choice_btn(cl.right_btn, state.right_label, state.right_cost_label, state.right_enabled,
					state.cursor == 1 && state.right_enabled);
	draw_button(list, resources, small_font, cl.cancel_btn, "CANCEL", pal, true, false, false);
	draw_focus_ring(list, cl.cursor_rect(state.cursor), pal, pulse_time);
}

bool toggle_alt_cost_selection(AltCostPickerModalData& data, int candidate_id)
{
	auto it = std::find(data.selected_ids.begin(), data.selected_ids.end(), candidate_id);
	if (it != data.selected_ids.end())
	{
		data.selected_ids.erase(it);
		return true;
	}
	if (std::find(data.candidate_ids.begin(), data.candidate_ids.end(), candidate_id) ==
		data.candidate_ids.end())
	{
		return false;
	}
	if (data.max_count > 0 && static_cast<int>(data.selected_ids.size()) >= data.max_count)
	{
		return false;
	}
	data.selected_ids.push_back(candidate_id);
	return true;
}

bool alt_cost_selection_ready(const AltCostPickerModalData& data) noexcept
{
	const int selected = static_cast<int>(data.selected_ids.size());
	if (data.required_count > 0)
	{
		return selected == data.required_count;
	}
	return data.max_count <= 0 || selected <= data.max_count;
}

void DuelModalHost::sync_choice_overlay(ChoiceOverlayKind kind) noexcept
{
	if (kind != this->choice_overlay_)
	{
		this->choice_overlay_ = kind;
		this->peek_active_ = false;
		this->peek_holding_ = false;
		if (kind == ChoiceOverlayKind::x_stepper)
		{
			this->cursors_.x_stepper = x_cursor_cast;
		}
		else if (kind == ChoiceOverlayKind::modal_choice)
		{
			this->cursors_.modal = 0;
		}
		else if (kind == ChoiceOverlayKind::scry)
		{
			this->cursors_.scry = 0;
		}
		else if (kind == ChoiceOverlayKind::land_fetch)
		{
			this->cursors_.fetch = 0;
		}
	}
}

void DuelModalHost::set_peek(bool active, bool holding) noexcept
{
	this->peek_active_ = active;
	this->peek_holding_ = active && holding;
}

void DuelModalHost::toggle_peek() noexcept
{
	this->peek_active_ = !this->peek_active_;
	this->peek_holding_ = false;
}

bool DuelModalHost::release_peek_hold() noexcept
{
	if (this->peek_holding_)
	{
		this->peek_holding_ = false;
		this->peek_active_ = false;
		return true;
	}
	return false;
}

void DuelModalHost::reset_all() noexcept
{
	this->stack_.clear();
	this->choice_overlay_ = ChoiceOverlayKind::none;
	this->peek_active_ = false;
	this->peek_holding_ = false;
	this->cursors_ = {};
}
} // namespace manaclub::game
