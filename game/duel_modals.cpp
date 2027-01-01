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
			return labrador::RectangleF(
				frame.x + frame.width - peek_btn_w - peek_header_pad,
				frame.y + peek_header_pad,
				peek_btn_w,
				peek_btn_h);
		}

		bool is_utility_kind(DuelModalKind kind) noexcept
		{
			switch (kind)
			{
			case DuelModalKind::stack_popup:
			case DuelModalKind::stack_picker:
			case DuelModalKind::graveyard:
			case DuelModalKind::support:
			case DuelModalKind::log:
			case DuelModalKind::rules_help:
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
			if (std::holds_alternative<StackPopupModalData>(payload)) return DuelModalKind::stack_popup;
			if (std::holds_alternative<StackPickerModalData>(payload)) return DuelModalKind::stack_picker;
			if (std::holds_alternative<GraveyardModalData>(payload)) return DuelModalKind::graveyard;
			if (std::holds_alternative<SupportModalData>(payload)) return DuelModalKind::support;
			if (std::holds_alternative<LogModalData>(payload)) return DuelModalKind::log;
			if (std::holds_alternative<RulesHelpModalData>(payload)) return DuelModalKind::rules_help;
			if (std::holds_alternative<MenuModalData>(payload)) return DuelModalKind::menu;
			if (std::holds_alternative<InspectorModalData>(payload)) return DuelModalKind::inspector;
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
	}

	float modal_centered_y(
		float frame_height,
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		const float top = std::max(0.0f, safe_top);
		const float bottom = std::max(0.0f, safe_bottom);
		const float usable_h = std::max(0.0f, view_height - top - bottom);
		const float extra_h = std::max(0.0f, usable_h - frame_height);
		const float max_y = std::max(top, view_height - bottom - frame_height);
		return std::clamp(top + std::floor(extra_h * 0.5f), top, max_y);
	}

	labrador::RectangleF centered_modal_rect(
		float width,
		float height,
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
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
		return static_cast<int>(
			(item_count + static_cast<std::size_t>(per_page) - 1u) /
			static_cast<std::size_t>(per_page));
	}

	PagedListVisibleRange compute_paged_list_range(
		std::size_t item_count,
		int per_page,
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
			out.count = static_cast<int>(std::min<std::size_t>(
				static_cast<std::size_t>(per_page),
				item_count - out.start));
		}
		return out;
	}

	labrador::RectangleF PagedListModalLayout::row_rect(int row_idx) const noexcept
	{
		return labrador::RectangleF(
			this->row_area.x,
			this->row_area.y + static_cast<float>(row_idx) * (this->row_height + this->row_gap),
			this->row_area.width,
			this->row_height);
	}

	PagedListModalLayout compute_paged_list_layout(const PagedListModalSpec& spec) noexcept
	{
		PagedListModalLayout layout;
		const float usable_h = std::max(120.0f, spec.view_height - std::max(0.0f, spec.safe_top) - std::max(0.0f, spec.safe_bottom));
		const float frame_h = std::min(spec.frame_height, usable_h);
		const float frame_w = std::min(spec.frame_width, logical_width - 8.0f);
		layout.frame = centered_modal_rect(frame_w, frame_h, spec.view_height, spec.safe_top, spec.safe_bottom);
		layout.header_rect = labrador::RectangleF(layout.frame.x + 8.0f, layout.frame.y + 8.0f, layout.frame.width - 16.0f, 22.0f);

		float content_top = layout.frame.y + 34.0f;
		if (!spec.subtitle.empty())
		{
			layout.subtitle_rect = labrador::RectangleF(layout.frame.x + 8.0f, layout.frame.y + 30.0f, layout.frame.width - 16.0f, 14.0f);
			content_top = layout.frame.y + 48.0f;
		}
		if (spec.has_tabs)
		{
			const float tab_w = std::floor((layout.frame.width - 32.0f) * 0.5f);
			layout.tab_you_btn = labrador::RectangleF(layout.frame.x + 12.0f, content_top, tab_w, 28.0f);
			layout.tab_opp_btn = labrador::RectangleF(layout.tab_you_btn.x + tab_w + 8.0f, content_top, tab_w, 28.0f);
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
		layout.row_height = (ideal_total <= avail_rows_h || avail_rows_h <= 0.0f)
			? spec.row_height
			: std::max(18.0f, std::floor((avail_rows_h - static_cast<float>(layout.per_page - 1) * spec.row_gap) /
				static_cast<float>(layout.per_page)));
		layout.row_area = labrador::RectangleF(
			layout.frame.x + 12.0f,
			content_top,
			layout.frame.width - 24.0f,
			avail_rows_h);

		layout.prev_btn = labrador::RectangleF(layout.frame.x + 12.0f, footer_y, 52.0f, footer_h);
		layout.close_btn = labrador::RectangleF(layout.frame.x + layout.frame.width - 68.0f, footer_y, 56.0f, footer_h);
		layout.next_btn = labrador::RectangleF(layout.close_btn.x - 58.0f, footer_y, 52.0f, footer_h);
		layout.page_label_rect = labrador::RectangleF(
			layout.prev_btn.x + layout.prev_btn.width + 4.0f,
			footer_y,
			std::max(16.0f, layout.next_btn.x - (layout.prev_btn.x + layout.prev_btn.width + 8.0f)),
			footer_h);
		return layout;
	}

	void clamp_paged_list_state(
		const PagedListModalSpec& spec,
		PagedListModalState& state) noexcept
	{
		const PagedListVisibleRange range = compute_paged_list_range(spec.item_count, spec.per_page, state.page);
		state.page = range.page;
		if (range.count > 0)
		{
			state.cursor = std::clamp(state.cursor, 0, range.count - 1);
		}
		else
		{
			state.cursor = 0;
		}

		if (!spec.has_tabs && (state.focus == PagedListFocus::tab_you || state.focus == PagedListFocus::tab_opp))
		{
			state.focus = PagedListFocus::close;
		}
		if (range.pages <= 1 && (state.focus == PagedListFocus::prev || state.focus == PagedListFocus::next))
		{
			state.focus = PagedListFocus::close;
		}
		if (state.focus == PagedListFocus::row && (!spec.rows_interactive || range.count == 0))
		{
			state.focus = PagedListFocus::close;
		}
	}

	std::optional<labrador::RectangleF> paged_list_focus_rect(
		const PagedListModalSpec& spec,
		const PagedListModalState& state) noexcept
	{
		PagedListModalState clamped = state;
		clamp_paged_list_state(spec, clamped);
		const PagedListModalLayout layout = compute_paged_list_layout(spec);
		const PagedListVisibleRange range = compute_paged_list_range(spec.item_count, spec.per_page, clamped.page);

		switch (clamped.focus)
		{
		case PagedListFocus::row:
			if (spec.rows_interactive && range.count > 0)
			{
				return layout.row_rect(std::clamp(clamped.cursor, 0, range.count - 1));
			}
			return layout.close_btn;
		case PagedListFocus::tab_you:
			return spec.has_tabs ? std::optional<labrador::RectangleF>(layout.tab_you_btn) : std::nullopt;
		case PagedListFocus::tab_opp:
			return spec.has_tabs ? std::optional<labrador::RectangleF>(layout.tab_opp_btn) : std::nullopt;
		case PagedListFocus::prev:
			return layout.prev_btn;
		case PagedListFocus::next:
			return layout.next_btn;
		case PagedListFocus::close:
			return layout.close_btn;
		}
		return layout.close_btn;
	}

	PagedListAction handle_paged_list_tap(
		const PagedListModalSpec& spec,
		PagedListModalState& state,
		const labrador::Vector2F& pos) noexcept
	{
		PagedListAction act;
		clamp_paged_list_state(spec, state);
		const PagedListModalLayout layout = compute_paged_list_layout(spec);
		const PagedListVisibleRange range = compute_paged_list_range(spec.item_count, spec.per_page, state.page);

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

	bool handle_paged_list_wheel(
		const PagedListModalSpec& spec,
		PagedListModalState& state,
		float wheel_delta) noexcept
	{
		if (std::abs(wheel_delta) <= 0.001f)
		{
			return false;
		}
		const PagedListVisibleRange range = compute_paged_list_range(spec.item_count, spec.per_page, state.page);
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

	PagedListAction handle_paged_list_nav(
		const PagedListModalSpec& spec,
		PagedListModalState& state,
		const UiInputSnapshot& ui,
		bool shift_held) noexcept
	{
		PagedListAction act;
		clamp_paged_list_state(spec, state);
		const PagedListVisibleRange range = compute_paged_list_range(spec.item_count, spec.per_page, state.page);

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

		if (spec.has_tabs && (tab_prev || (back && shift_held)))
		{
			state.owner = 0;
			state.page = 0;
			state.cursor = 0;
			act.kind = PagedListActionKind::tab_changed;
			act.owner = 0;
			return act;
		}
		if (spec.has_tabs && (tab_next || back))
		{
			state.owner = 1;
			state.page = 0;
			state.cursor = 0;
			act.kind = PagedListActionKind::tab_changed;
			act.owner = 1;
			return act;
		}

		auto enter_footer = [&]() noexcept
		{
			if (range.pages > 1)
			{
				state.focus = (range.page + 1 < range.pages)
					? PagedListFocus::next
					: PagedListFocus::prev;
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

		if (state.focus == PagedListFocus::prev ||
			state.focus == PagedListFocus::next ||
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
					state.focus = (state.owner == 0) ? PagedListFocus::tab_you : PagedListFocus::tab_opp;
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
					state.focus = (state.owner == 0) ? PagedListFocus::tab_you : PagedListFocus::tab_opp;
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
			act.item_index = range.start + static_cast<std::size_t>(std::clamp(state.cursor, 0, range.count - 1));
		}
		else if (confirm && range.count > 0)
		{
			act.kind = PagedListActionKind::row_selected;
			act.item_index = range.start + static_cast<std::size_t>(std::clamp(state.cursor, 0, range.count - 1));
		}
		return act;
	}

	void invoke_paged_list_callbacks(
		const PagedListAction& action,
		const PagedListCallbacks& callbacks)
	{
		switch (action.kind)
		{
		case PagedListActionKind::none:
			break;
		case PagedListActionKind::row_selected:
			if (callbacks.on_row) callbacks.on_row(action.item_index);
			break;
		case PagedListActionKind::row_inspect:
			if (callbacks.on_inspect) callbacks.on_inspect(action.item_index);
			break;
		case PagedListActionKind::tab_changed:
			if (callbacks.on_tab) callbacks.on_tab(action.owner);
			break;
		case PagedListActionKind::page_changed:
			if (callbacks.on_page) callbacks.on_page(action.page);
			break;
		case PagedListActionKind::closed:
			if (callbacks.on_close) callbacks.on_close();
			break;
		case PagedListActionKind::cursor_moved:
			if (callbacks.on_cursor) callbacks.on_cursor();
			break;
		}
	}

	void draw_paged_list_modal_shell(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const PaletteColours& pal,
		const PagedListModalSpec& spec,
		const PagedListModalLayout& layout,
		const PagedListModalState& state)
	{
		if (spec.dim_backdrop)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, spec.view_height),
				labrador::Colour::black.premultiplied(0.76f));
		}
		draw_panel(list, layout.frame, pal.accent, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono_font, layout.header_rect,
			truncate_text(resources, mono_font, spec.title, layout.header_rect.width - 4.0f, spec.camera_scale),
			pal.accent);
		if (!spec.subtitle.empty())
		{
			draw_centered_text(list, resources, small_font, layout.subtitle_rect,
				truncate_text(resources, small_font, spec.subtitle, layout.subtitle_rect.width - 4.0f, spec.camera_scale),
				pal.text_muted);
		}
		if (spec.has_tabs)
		{
			draw_button(list, resources, small_font, layout.tab_you_btn,
				spec.tab_you_label, pal, true, state.owner == 0);
			draw_button(list, resources, small_font, layout.tab_opp_btn,
				spec.tab_opp_label, pal, true, state.owner == 1);
		}
		if (spec.item_count == 0 && !spec.empty_text.empty())
		{
			draw_centered_text(list, resources, mono_font, layout.row_area,
				spec.empty_text, pal.text_muted);
		}
	}

	void draw_paged_list_modal_footer(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const PaletteColours& pal,
		const PagedListModalSpec& spec,
		const PagedListModalLayout& layout,
		const PagedListModalState& state)
	{
		const PagedListVisibleRange range = compute_paged_list_range(spec.item_count, spec.per_page, state.page);
		if (range.pages > 1 || spec.has_tabs || !spec.rows_interactive)
		{
			draw_button(list, resources, mono_font, layout.prev_btn, "<", pal, range.page > 0);
			draw_centered_text(list, resources, small_font, layout.page_label_rect,
				std::to_string(range.page + 1) + "/" + std::to_string(range.pages), pal.text_muted);
			draw_button(list, resources, mono_font, layout.next_btn, ">", pal, range.page + 1 < range.pages);
		}
		draw_button(list, resources, small_font, layout.close_btn,
			spec.close_label, pal, true, false, true);
	}

	void draw_paged_list_focus_ring(
		labrador::DrawList& list,
		const PagedListModalSpec& spec,
		const PagedListModalState& state,
		const PaletteColours& pal,
		float pulse_time)
	{
		if (const std::optional<labrador::RectangleF> rect = paged_list_focus_rect(spec, state))
		{
			draw_focus_ring(list, *rect, pal, pulse_time);
		}
	}

	ChoicePeekBannerLayout compute_choice_peek_banner_layout(
		const DuelLayoutRects& layout) noexcept
	{
		ChoicePeekBannerLayout out;
		out.banner = labrador::RectangleF(
			6.0f,
			layout.bottom_bar.y + 8.0f,
			logical_width - 12.0f,
			42.0f);
		out.show_btn = labrador::RectangleF(
			out.banner.x + out.banner.width - 62.0f,
			out.banner.y + 7.0f,
			54.0f,
			28.0f);
		out.text_rect = labrador::RectangleF(
			out.banner.x + 8.0f,
			out.banner.y + 6.0f,
			std::max(40.0f, out.show_btn.x - (out.banner.x + 14.0f)),
			30.0f);
		return out;
	}

	void draw_choice_header_with_peek(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const PaletteColours& pal,
		const labrador::RectangleF& title_rect,
		const labrador::RectangleF& peek_btn,
		std::string_view title,
		float camera_scale)
	{
		draw_centered_text(list, resources, mono_font, title_rect,
			truncate_text(resources, mono_font, title, title_rect.width - 4.0f, camera_scale),
			pal.accent);
		draw_button(list, resources, small_font, peek_btn, "PEEK", pal, true, false, false);
	}

	void draw_choice_peek_banner(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const PaletteColours& pal,
		const DuelLayoutRects& layout,
		std::string_view title,
		float camera_scale)
	{
		const ChoicePeekBannerLayout bl = compute_choice_peek_banner_layout(layout);
		draw_panel(list, bl.banner, pal.accent, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono_font,
			labrador::RectangleF(bl.text_rect.x, bl.text_rect.y, bl.text_rect.width, 16.0f),
			truncate_text(resources, mono_font, title, bl.text_rect.width - 4.0f, camera_scale),
			pal.accent);
		draw_centered_text(list, resources, small_font,
			labrador::RectangleF(bl.text_rect.x, bl.text_rect.y + 15.0f, bl.text_rect.width, 14.0f),
			"Peeking board - tap banner to return",
			pal.text_muted);
		draw_button(list, resources, small_font, bl.show_btn, "SHOW", pal, true, false, true);
	}

	labrador::RectangleF ModalChoiceLayout::option_rect(int idx, int count) const noexcept
	{
		constexpr float gap = 6.0f;
		const float top = this->frame.y + 52.0f;
		const float avail = 176.0f;
		const float h = std::min(
			40.0f,
			(avail - gap * static_cast<float>(std::max(0, count - 1))) /
				static_cast<float>(std::max(1, count)));
		return labrador::RectangleF(
			this->frame.x + 14.0f,
			top + static_cast<float>(idx) * (h + gap),
			this->frame.width - 28.0f,
			h);
	}

	ModalChoiceLayout compute_modal_choice_layout(
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		ModalChoiceLayout out;
		out.frame = centered_modal_rect(252.0f, 286.0f, view_height, safe_top, safe_bottom);
		out.peek_btn = make_peek_btn(out.frame);
		out.title_rect = labrador::RectangleF(
			out.frame.x + 8.0f,
			out.frame.y + 8.0f,
			out.peek_btn.x - out.frame.x - 12.0f,
			20.0f);
		out.subtitle_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 32.0f, out.frame.width - 16.0f, 16.0f);
		out.cancel_btn = labrador::RectangleF(out.frame.x + 58.0f, out.frame.y + 240.0f, 136.0f, 34.0f);
		return out;
	}

	labrador::RectangleF XStepperLayout::cursor_rect(int cursor) const noexcept
	{
		switch (cursor)
		{
		case DuelModalHost::x_cursor_minus: return this->minus_btn;
		case DuelModalHost::x_cursor_plus: return this->plus_btn;
		case DuelModalHost::x_cursor_max: return this->max_btn;
		case DuelModalHost::x_cursor_cancel: return this->cancel_btn;
		case DuelModalHost::x_cursor_peek: return this->peek_btn;
		case DuelModalHost::x_cursor_cast:
		default:
			return this->cast_btn;
		}
	}

	XStepperLayout compute_x_stepper_layout(
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		XStepperLayout out;
		out.frame = centered_modal_rect(244.0f, 206.0f, view_height, safe_top, safe_bottom);
		out.peek_btn = make_peek_btn(out.frame);
		out.title_rect = labrador::RectangleF(
			out.frame.x + 8.0f,
			out.frame.y + 8.0f,
			out.peek_btn.x - out.frame.x - 12.0f,
			20.0f);
		out.subtitle_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 32.0f, out.frame.width - 16.0f, 16.0f);
		const float row_y = out.frame.y + 76.0f;
		out.minus_btn = labrador::RectangleF(out.frame.x + 14.0f, row_y, 48.0f, 38.0f);
		out.value_box = labrador::RectangleF(out.frame.x + 68.0f, row_y, 46.0f, 38.0f);
		out.plus_btn = labrador::RectangleF(out.frame.x + 120.0f, row_y, 48.0f, 38.0f);
		out.max_btn = labrador::RectangleF(out.frame.x + 174.0f, row_y, 56.0f, 38.0f);
		out.cost_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 124.0f, out.frame.width - 16.0f, 18.0f);
		out.cast_btn = labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 156.0f, 108.0f, 36.0f);
		out.cancel_btn = labrador::RectangleF(out.frame.x + 130.0f, out.frame.y + 156.0f, 100.0f, 36.0f);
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
		return labrador::RectangleF(
			start_x + static_cast<float>(idx) * (btn_w + gap),
			this->frame.y + 58.0f,
			btn_w,
			btn_h);
	}

	LandFetchLayout compute_land_fetch_layout(
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		LandFetchLayout out;
		out.frame = centered_modal_rect(248.0f, 128.0f, view_height, safe_top, safe_bottom);
		out.peek_btn = make_peek_btn(out.frame);
		out.title_rect = labrador::RectangleF(
			out.frame.x + 8.0f,
			out.frame.y + 8.0f,
			out.peek_btn.x - out.frame.x - 12.0f,
			20.0f);
		out.subtitle_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 34.0f, out.frame.width - 16.0f, 16.0f);
		return out;
	}

	ScryOverlayLayout compute_scry_overlay_layout(
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		ScryOverlayLayout out;
		out.frame = centered_modal_rect(252.0f, 290.0f, view_height, safe_top, safe_bottom);
		out.peek_btn = make_peek_btn(out.frame);
		out.title_rect = labrador::RectangleF(
			out.frame.x + 8.0f,
			out.frame.y + 8.0f,
			out.peek_btn.x - out.frame.x - 12.0f,
			22.0f);
		out.art_box = labrador::RectangleF(out.frame.x + 66.0f, out.frame.y + 40.0f, 120.0f, 80.0f);
		out.name_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 128.0f, out.frame.width - 16.0f, 22.0f);
		out.rules_pos = labrador::Vector2F(out.frame.x + 14.0f, out.frame.y + 156.0f);
		out.keep_btn = labrador::RectangleF(out.frame.x + 10.0f, out.frame.y + 232.0f, 110.0f, 44.0f);
		out.bottom_btn = labrador::RectangleF(out.frame.x + 132.0f, out.frame.y + 232.0f, 110.0f, 44.0f);
		return out;
	}

	labrador::RectangleF MulliganOverlayLayout::card_rect(std::size_t index) const noexcept
	{
		const int row = static_cast<int>(index) / 4;
		const int col = static_cast<int>(index) % 4;
		return labrador::RectangleF(
			this->frame.x + 12.0f + static_cast<float>(col) * 58.0f,
			this->frame.y + 70.0f + static_cast<float>(row) * 102.0f,
			52.0f,
			94.0f);
	}

	MulliganOverlayLayout compute_mulligan_overlay_layout(
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		MulliganOverlayLayout out;
		out.frame = centered_modal_rect(256.0f, 366.0f, view_height, safe_top, safe_bottom);
		out.header_rect = labrador::RectangleF(out.frame.x, out.frame.y + 12.0f, out.frame.width, 26.0f);
		out.subheader_rect = labrador::RectangleF(out.frame.x, out.frame.y + 42.0f, out.frame.width, 18.0f);
		out.keep_btn = labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 312.0f, 108.0f, 38.0f);
		out.redraw_btn = labrador::RectangleF(out.frame.x + 134.0f, out.frame.y + 312.0f, 108.0f, 38.0f);
		const float hint_max_y = std::max(safe_top, view_height - safe_bottom - 20.0f);
		out.hint_rect = labrador::RectangleF(
			22.0f,
			std::min(out.frame.y + out.frame.height + 6.0f, hint_max_y),
			244.0f,
			18.0f);
		return out;
	}

	HelpOverlayLayout compute_help_overlay_layout(
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		HelpOverlayLayout out;
		const float usable_h = std::max(280.0f, view_height - std::max(0.0f, safe_top) - std::max(0.0f, safe_bottom));
		const float frame_h = std::min(464.0f, usable_h);
		out.frame = centered_modal_rect(268.0f, frame_h, view_height, safe_top, safe_bottom);
		out.title_rect = labrador::RectangleF(out.frame.x, out.frame.y + 6.0f, out.frame.width, 24.0f);
		out.rows_start_y = out.frame.y + 32.0f;
		out.close_btn = labrador::RectangleF(
			out.frame.x + std::floor((out.frame.width - 120.0f) * 0.5f),
			out.frame.y + out.frame.height - 44.0f,
			120.0f,
			36.0f);
		const float avail = std::max(130.0f, out.close_btn.y - 6.0f - out.rows_start_y);
		out.row_step = std::min(29.0f, std::floor(avail / 13.0f));
		out.row_height = std::max(16.0f, out.row_step - 3.0f);
		return out;
	}

	MenuOverlayLayout compute_menu_overlay_layout(
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		MenuOverlayLayout out;
		out.frame = centered_modal_rect(208.0f, 244.0f, view_height, safe_top, safe_bottom);
		out.title_rect = labrador::RectangleF(out.frame.x, out.frame.y + 12.0f, out.frame.width, 28.0f);
		for (std::size_t i = 0; i < 4; ++i)
		{
			out.buttons[i] = labrador::RectangleF(
				out.frame.x + 20.0f,
				out.frame.y + 52.0f + static_cast<float>(i) * 44.0f,
				168.0f,
				36.0f);
		}
		return out;
	}

	MenuConfirmLayout compute_menu_confirm_layout(
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		MenuConfirmLayout out;
		out.frame = centered_modal_rect(236.0f, 148.0f, view_height, safe_top, safe_bottom);
		out.title_rect = labrador::RectangleF(out.frame.x + 8.0f, out.frame.y + 10.0f, out.frame.width - 16.0f, 22.0f);
		out.body_clip = labrador::RectangleF(out.frame.x + 10.0f, out.frame.y + 38.0f, out.frame.width - 20.0f, 48.0f);
		out.yes_btn = labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 96.0f, 100.0f, 36.0f);
		out.cancel_btn = labrador::RectangleF(out.frame.x + 122.0f, out.frame.y + 96.0f, 100.0f, 36.0f);
		return out;
	}

	ResultOverlayLayout compute_result_overlay_layout(
		float view_height,
		float safe_top,
		float safe_bottom) noexcept
	{
		ResultOverlayLayout out;
		out.frame = centered_modal_rect(256.0f, 276.0f, view_height, safe_top, safe_bottom);
		out.title_rect = labrador::RectangleF(out.frame.x, out.frame.y + 12.0f, out.frame.width, 32.0f);
		out.subtitle_rect = labrador::RectangleF(out.frame.x, out.frame.y + 44.0f, out.frame.width, 16.0f);
		out.quote_box = labrador::RectangleF(out.frame.x + 12.0f, out.frame.y + 68.0f, 232.0f, 48.0f);
		out.rematch_btn = labrador::RectangleF(out.frame.x + 14.0f, out.frame.y + 220.0f, 108.0f, 38.0f);
		out.hall_btn = labrador::RectangleF(out.frame.x + 134.0f, out.frame.y + 220.0f, 108.0f, 38.0f);
		out.solo_exit_btn = labrador::RectangleF(out.frame.x + 74.0f, out.frame.y + 220.0f, 108.0f, 38.0f);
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
		this->stack_.erase(
			std::remove_if(this->stack_.begin(), this->stack_.end(),
				[](const DuelModalPayload& payload)
				{
					return is_utility_kind(payload_kind(payload));
				}),
			this->stack_.end());
	}

	void DuelModalHost::close_kind(DuelModalKind kind) noexcept
	{
		this->stack_.erase(
			std::remove_if(this->stack_.begin(), this->stack_.end(),
				[kind](const DuelModalPayload& payload)
				{
					return payload_kind(payload) == kind;
				}),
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

	StackPickerModalData& DuelModalHost::open_stack_picker(
		StackPickerMode mode,
		std::string card_id,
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

	GraveyardModalData& DuelModalHost::open_graveyard(int owner)
	{
		GraveyardModalData data;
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
}
