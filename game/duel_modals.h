#pragma once

#include "engine/math/rectanglef.h"
#include "engine/math/vector2f.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "game/duel_layout.h"
#include "game/duel_target_flow.h"
#include "game/ui_input.h"
#include "game/ui_theme.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace manaclub::game
{
// Safe vertical centering helper shared by every duel overlay:
// places the frame at safe_top + floor(max(0, usable_h - frame_h) * 0.5f)
// clamped strictly inside [safe_top, view_height - safe_bottom].
float modal_centered_y(float frame_height, float view_height, float safe_top = 0.0f,
					   float safe_bottom = 0.0f) noexcept;

labrador::RectangleF centered_modal_rect(float width, float height, float view_height,
										 float safe_top = 0.0f, float safe_bottom = 0.0f) noexcept;

int paged_list_total_pages(std::size_t item_count, int per_page) noexcept;

struct PagedListVisibleRange
{
	int page = 0;
	int pages = 1;
	std::size_t start = 0;
	int count = 0;
};

PagedListVisibleRange compute_paged_list_range(std::size_t item_count, int per_page,
											   int requested_page) noexcept;

enum class PagedListFocus : std::uint8_t
{
	row,
	tab_you,
	tab_opp,
	prev,
	next,
	close,
};

struct PagedListModalState
{
	int owner = 0;
	int page = 0;
	int cursor = 0;
	PagedListFocus focus = PagedListFocus::row;
};

struct PagedListModalSpec
{
	std::string_view title;
	std::string_view subtitle;
	std::string_view empty_text;
	std::string_view tab_you_label;
	std::string_view tab_opp_label;
	std::string_view close_label = "CLOSE";
	std::size_t item_count = 0;
	int per_page = 6;
	bool has_tabs = false;
	bool rows_interactive = true;
	bool dim_backdrop = true;
	float frame_width = 256.0f;
	float frame_height = 368.0f;
	float row_height = 35.0f;
	float row_gap = 4.0f;
	float view_height = logical_height;
	float safe_top = 0.0f;
	float safe_bottom = 0.0f;
	float camera_scale = 1.0f;
};

struct PagedListModalLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF header_rect;
	labrador::RectangleF subtitle_rect;
	labrador::RectangleF tab_you_btn;
	labrador::RectangleF tab_opp_btn;
	labrador::RectangleF row_area;
	labrador::RectangleF prev_btn;
	labrador::RectangleF page_label_rect;
	labrador::RectangleF next_btn;
	labrador::RectangleF close_btn;
	float row_height = 35.0f;
	float row_gap = 4.0f;
	int per_page = 6;

	labrador::RectangleF row_rect(int row_idx) const noexcept;
};

PagedListModalLayout compute_paged_list_layout(const PagedListModalSpec& spec) noexcept;

void clamp_paged_list_state(const PagedListModalSpec& spec, PagedListModalState& state) noexcept;

std::optional<labrador::RectangleF>
paged_list_focus_rect(const PagedListModalSpec& spec, const PagedListModalState& state) noexcept;

enum class PagedListActionKind : std::uint8_t
{
	none,
	row_selected,
	row_inspect,
	tab_changed,
	page_changed,
	closed,
	cursor_moved,
};

struct PagedListAction
{
	PagedListActionKind kind = PagedListActionKind::none;
	std::size_t item_index = 0;
	int owner = 0;
	int page = 0;
};

struct PagedListCallbacks
{
	std::function<void(std::size_t item_index)> on_row;
	std::function<void(std::size_t item_index)> on_inspect;
	std::function<void(int owner)> on_tab;
	std::function<void(int page)> on_page;
	std::function<void()> on_close;
	std::function<void()> on_cursor;
};

PagedListAction handle_paged_list_tap(const PagedListModalSpec& spec, PagedListModalState& state,
									  const labrador::Vector2F& pos) noexcept;

bool handle_paged_list_wheel(const PagedListModalSpec& spec, PagedListModalState& state,
							 float wheel_delta) noexcept;

PagedListAction handle_paged_list_nav(const PagedListModalSpec& spec, PagedListModalState& state,
									  const UiInputSnapshot& ui, bool shift_held = false) noexcept;

void invoke_paged_list_callbacks(const PagedListAction& action,
								 const PagedListCallbacks& callbacks);

void draw_paged_list_modal_shell(labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 labrador::FontHandle mono_font, labrador::FontHandle small_font,
								 const PaletteColours& pal, const PagedListModalSpec& spec,
								 const PagedListModalLayout& layout,
								 const PagedListModalState& state);

void draw_paged_list_modal_footer(labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  labrador::FontHandle mono_font, labrador::FontHandle small_font,
								  const PaletteColours& pal, const PagedListModalSpec& spec,
								  const PagedListModalLayout& layout,
								  const PagedListModalState& state);

void draw_paged_list_focus_ring(labrador::DrawList& list, const PagedListModalSpec& spec,
								const PagedListModalState& state, const PaletteColours& pal,
								float pulse_time);

template <typename DrawRow>
void draw_paged_list_modal(labrador::DrawList& list, const labrador::RenderResources& resources,
						   labrador::FontHandle mono_font, labrador::FontHandle small_font,
						   const PaletteColours& pal, const PagedListModalSpec& spec,
						   const PagedListModalState& state, DrawRow&& draw_row)
{
	const PagedListModalLayout layout = compute_paged_list_layout(spec);
	draw_paged_list_modal_shell(list, resources, mono_font, small_font, pal, spec, layout, state);
	const PagedListVisibleRange range =
		compute_paged_list_range(spec.item_count, spec.per_page, state.page);
	for (int row = 0; row < range.count; ++row)
	{
		const std::size_t item_index = range.start + static_cast<std::size_t>(row);
		draw_row(item_index, layout.row_rect(row));
	}
	draw_paged_list_modal_footer(list, resources, mono_font, small_font, pal, spec, layout, state);
}

// Board-peek header + collapsed banner helpers for choice modals.
enum class ChoiceOverlayKind : std::uint8_t
{
	none,
	scry,
	land_fetch,
	modal_choice,
	x_stepper,
};

struct ChoicePeekBannerLayout
{
	labrador::RectangleF banner;
	labrador::RectangleF text_rect;
	labrador::RectangleF show_btn;
};

ChoicePeekBannerLayout compute_choice_peek_banner_layout(const DuelLayoutRects& layout) noexcept;

void draw_choice_header_with_peek(labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  labrador::FontHandle mono_font, labrador::FontHandle small_font,
								  const PaletteColours& pal, const labrador::RectangleF& title_rect,
								  const labrador::RectangleF& peek_btn, std::string_view title,
								  float camera_scale = 1.0f);

void draw_choice_peek_banner(labrador::DrawList& list, const labrador::RenderResources& resources,
							 labrador::FontHandle mono_font, labrador::FontHandle small_font,
							 const PaletteColours& pal, const DuelLayoutRects& layout,
							 std::string_view title, float camera_scale = 1.0f);

// Safe-centered layouts for all fixed/choice duel modals.
struct ModalChoiceLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	labrador::RectangleF subtitle_rect;
	labrador::RectangleF peek_btn;
	labrador::RectangleF cancel_btn;

	labrador::RectangleF option_rect(int idx, int count) const noexcept;
};

struct XStepperLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	labrador::RectangleF subtitle_rect;
	labrador::RectangleF peek_btn;
	labrador::RectangleF minus_btn;
	labrador::RectangleF value_box;
	labrador::RectangleF plus_btn;
	labrador::RectangleF max_btn;
	labrador::RectangleF cost_rect;
	labrador::RectangleF cast_btn;
	labrador::RectangleF cancel_btn;

	// Cursor mapping: 0=minus, 1=plus, 2=max, 3=cast, 4=cancel, 5=peek.
	labrador::RectangleF cursor_rect(int cursor) const noexcept;
};

struct LandFetchLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	labrador::RectangleF subtitle_rect;
	labrador::RectangleF peek_btn;

	labrador::RectangleF pip_rect(int idx, int count) const noexcept;
};

struct ScryOverlayLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	labrador::RectangleF peek_btn;
	labrador::RectangleF art_box;
	labrador::RectangleF name_rect;
	labrador::Vector2F rules_pos;
	labrador::RectangleF keep_btn;
	labrador::RectangleF bottom_btn;
};

struct MulliganOverlayLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF header_rect;
	labrador::RectangleF subheader_rect;
	labrador::RectangleF keep_btn;
	labrador::RectangleF redraw_btn;
	labrador::RectangleF hint_rect;

	// For count <= 8, matches the classic 4x2 grid. For count > 8 (up to
	// starting_hand_size 20), uses an adaptive grid strictly inside the
	// vertical band between subheader_rect and keep_btn/redraw_btn.
	labrador::RectangleF card_rect(std::size_t index, std::size_t count = 7) const noexcept;
};

struct HelpOverlayLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	float rows_start_y = 0.0f;
	float row_height = 20.0f;
	float row_step = 29.0f;
	labrador::RectangleF close_btn;
};

inline constexpr int rules_help_tab_count = 4;
inline constexpr int rules_help_rows_per_page = 8;
inline constexpr int rules_help_cursor_prev = 4;
inline constexpr int rules_help_cursor_next = 5;
inline constexpr int rules_help_cursor_close = 6;

struct RulesHelpRow
{
	const char* tag;
	const char* text;
};

struct RulesHelpLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	std::array<labrador::RectangleF, rules_help_tab_count> tab_rects;
	float rows_start_y = 0.0f;
	float row_height = 20.0f;
	float row_step = 29.0f;
	labrador::RectangleF prev_btn;
	labrador::RectangleF next_btn;
	labrador::RectangleF page_label_rect;
	labrador::RectangleF close_btn;

	labrador::RectangleF row_rect(int visible_row) const noexcept;
	labrador::RectangleF cursor_rect(int cursor) const noexcept;
};

enum class RulesHelpAction : std::uint8_t
{
	none,
	tab_changed,
	page_changed,
	cursor_moved,
	closed,
};

std::span<const char* const> rules_help_tab_labels() noexcept;
std::span<const RulesHelpRow> rules_help_rows_for_tab(int tab) noexcept;
int rules_help_pages_for_tab(int tab, int extra_mode_rows = 0) noexcept;

RulesHelpLayout compute_rules_help_layout(float view_height, float safe_top = 0.0f,
										  float safe_bottom = 0.0f) noexcept;

struct MenuOverlayLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	std::array<labrador::RectangleF, 4> buttons;
};

struct MenuConfirmLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	labrador::RectangleF body_clip;
	labrador::RectangleF yes_btn;
	labrador::RectangleF cancel_btn;
};

struct ResultOverlayLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	labrador::RectangleF subtitle_rect;
	labrador::RectangleF quote_box;
	labrador::RectangleF next_puzzle_btn;
	labrador::RectangleF retry_seed_btn;
	labrador::RectangleF new_seed_btn;
	labrador::RectangleF rematch_btn;
	labrador::RectangleF hall_btn;
	labrador::RectangleF solo_exit_btn;
};

ModalChoiceLayout compute_modal_choice_layout(float view_height, float safe_top = 0.0f,
											  float safe_bottom = 0.0f) noexcept;

XStepperLayout compute_x_stepper_layout(float view_height, float safe_top = 0.0f,
										float safe_bottom = 0.0f) noexcept;

LandFetchLayout compute_land_fetch_layout(float view_height, float safe_top = 0.0f,
										  float safe_bottom = 0.0f) noexcept;

ScryOverlayLayout compute_scry_overlay_layout(float view_height, float safe_top = 0.0f,
											  float safe_bottom = 0.0f) noexcept;

MulliganOverlayLayout compute_mulligan_overlay_layout(float view_height, float safe_top = 0.0f,
													  float safe_bottom = 0.0f) noexcept;

// Compatibility shim delegating to compute_rules_help_layout() until
// remaining callers migrate to RulesHelpLayout.
HelpOverlayLayout compute_help_overlay_layout(float view_height, float safe_top = 0.0f,
											  float safe_bottom = 0.0f) noexcept;

MenuOverlayLayout compute_menu_overlay_layout(float view_height, float safe_top = 0.0f,
											  float safe_bottom = 0.0f) noexcept;

MenuConfirmLayout compute_menu_confirm_layout(float view_height, float safe_top = 0.0f,
											  float safe_bottom = 0.0f) noexcept;

ResultOverlayLayout compute_result_overlay_layout(float view_height, float safe_top = 0.0f,
												  float safe_bottom = 0.0f) noexcept;

// Unified active-modal variant stack & prompt cursor state replacing loose
// inline overlay flags and cursor ints on DuelState.
enum class DuelModalKind : std::uint8_t
{
	none,
	stack_popup,
	stack_picker,
	ability_picker,
	graveyard,
	support,
	log,
	rules_help,
	menu,
	inspector,
	cast_choice,
	alt_cost_picker,
	loyalty_picker,
	adventure_exile,
};

enum class MenuConfirmAction : std::uint8_t
{
	none,
	restart,
	concede,
	puzzle_reset,
};

struct StackPopupModalData
{
	PagedListModalState list{};
};

struct StackPickerModalData
{
	StackPickerMode mode = StackPickerMode::none;
	std::string card_id;
	std::vector<int> ids;
	PagedListModalState list{};
};

struct AbilityPickerModalData
{
	int perm_id = -1;
	std::vector<std::size_t> indices;
	PagedListModalState list{};
};

struct GraveyardModalData
{
	bool show_exile = false;
	PagedListModalState list{};
};

struct SupportModalData
{
	PagedListModalState list{};
};

struct LogModalData
{
	PagedListModalState list{};
};

struct RulesHelpModalData
{
	int cursor = 0;
	int tab = 0;
	int page = 0;
};

RulesHelpAction handle_rules_help_tap(const RulesHelpLayout& layout, RulesHelpModalData& state,
									  const labrador::Vector2F& pos,
									  int extra_mode_rows = 0) noexcept;

bool handle_rules_help_wheel(RulesHelpModalData& state, float wheel_delta,
							 int extra_mode_rows = 0) noexcept;

RulesHelpAction handle_rules_help_nav(RulesHelpModalData& state, const UiInputSnapshot& ui,
									  int extra_mode_rows = 0) noexcept;

void draw_rules_help_overlay(labrador::DrawList& list, const labrador::RenderResources& resources,
							 labrador::FontHandle title_font, labrador::FontHandle mono_font,
							 labrador::FontHandle small_font, const PaletteColours& pal,
							 const RulesHelpModalData& state, float view_height,
							 float safe_top = 0.0f, float safe_bottom = 0.0f,
							 float camera_scale = 1.0f,
							 std::span<const RulesHelpRow> extra_mode_rows = {});

void draw_rules_help_focus_ring(labrador::DrawList& list, const RulesHelpLayout& layout,
								const RulesHelpModalData& state, const PaletteColours& pal,
								float pulse_time);

struct MenuModalData
{
	int cursor = 0;
	MenuConfirmAction confirm_action = MenuConfirmAction::none;
	int confirm_cursor = 1;
};

struct InspectorModalData
{
	std::string card_id;
	int perm_id = -1;
	std::string stack_summary;
	std::string attached_summary;
	std::string wrapped_rules;
	std::string wrapped_flavor;
	bool show_back_face = false;
};

enum class CastChoiceKind : std::uint8_t
{
	kicker,
	multi_face,
};

enum class CastChoiceAction : std::uint8_t
{
	none,
	left,
	right,
	peek,
	cursor_moved,
	cancelled,
};

struct CastChoiceLayout
{
	labrador::RectangleF frame;
	labrador::RectangleF title_rect;
	labrador::RectangleF subtitle_rect;
	labrador::RectangleF peek_btn;
	labrador::RectangleF left_btn;
	labrador::RectangleF right_btn;
	labrador::RectangleF cancel_btn;

	// Cursor mapping: 0=left, 1=right, 2=cancel, 3=peek.
	labrador::RectangleF cursor_rect(int cursor) const noexcept;
};

struct CastChoiceModalData
{
	std::size_t hand_index = 0;
	std::string card_id;
	CastChoiceKind kind = CastChoiceKind::kicker;
	std::string title;
	std::string subtitle;
	std::string left_label = "NORMAL";
	std::string right_label = "KICKED";
	std::string left_cost_label;
	std::string right_cost_label;
	bool left_enabled = true;
	bool right_enabled = true;
	int cursor = 0;
};

CastChoiceLayout compute_cast_choice_layout(float view_height, float safe_top = 0.0f,
											float safe_bottom = 0.0f) noexcept;
CastChoiceAction handle_cast_choice_tap(const CastChoiceLayout& layout, CastChoiceModalData& state,
										const labrador::Vector2F& pos) noexcept;
CastChoiceAction handle_cast_choice_nav(CastChoiceModalData& state,
										const UiInputSnapshot& ui) noexcept;
void draw_cast_choice_overlay(labrador::DrawList& list, const labrador::RenderResources& resources,
							  labrador::FontHandle mono_font, labrador::FontHandle small_font,
							  const PaletteColours& pal, const CastChoiceModalData& state,
							  float view_height, float safe_top = 0.0f, float safe_bottom = 0.0f,
							  float camera_scale = 1.0f, float pulse_time = 0.0f);

enum class AltCostPickerKind : std::uint8_t
{
	convoke,
	delve,
	escape,
};

struct AltCostPickerModalData
{
	std::size_t source_index = 0;
	std::string card_id;
	AltCostPickerKind kind = AltCostPickerKind::convoke;
	int required_count = 0;
	int max_count = 0;
	std::vector<int> candidate_ids;
	std::vector<int> selected_ids;
	PagedListModalState list{};
};

bool toggle_alt_cost_selection(AltCostPickerModalData& data, int candidate_id);
bool alt_cost_selection_ready(const AltCostPickerModalData& data) noexcept;

struct LoyaltyPickerModalData
{
	int perm_id = -1;
	std::string card_id;
	int current_loyalty = 0;
	std::vector<std::size_t> indices;
	std::vector<bool> enabled;
	PagedListModalState list{};
};

struct AdventureExileModalData
{
	std::vector<std::size_t> exile_indices;
	std::vector<bool> can_cast;
	PagedListModalState list{};
};

using DuelModalPayload =
	std::variant<StackPopupModalData, StackPickerModalData, AbilityPickerModalData,
				 GraveyardModalData, SupportModalData, LogModalData, RulesHelpModalData,
				 MenuModalData, InspectorModalData, CastChoiceModalData, AltCostPickerModalData,
				 LoyaltyPickerModalData, AdventureExileModalData>;

struct ChoicePromptCursors
{
	int result = 0;
	int scry = 0;
	int fetch = 0;
	int modal = 0;
	int x_stepper = 3; // default: CAST
	int mulligan = 0;
};

class DuelModalHost
{
public:
	static constexpr int x_cursor_minus = 0;
	static constexpr int x_cursor_plus = 1;
	static constexpr int x_cursor_max = 2;
	static constexpr int x_cursor_cast = 3;
	static constexpr int x_cursor_cancel = 4;
	static constexpr int x_cursor_peek = 5;

	bool empty() const noexcept
	{
		return this->stack_.empty();
	}
	std::size_t depth() const noexcept
	{
		return this->stack_.size();
	}
	DuelModalKind top_kind() const noexcept;
	bool has(DuelModalKind kind) const noexcept;

	template <typename T> T* find() noexcept
	{
		for (auto it = this->stack_.rbegin(); it != this->stack_.rend(); ++it)
		{
			if (auto* ptr = std::get_if<T>(&*it))
			{
				return ptr;
			}
		}
		return nullptr;
	}

	template <typename T> const T* find() const noexcept
	{
		for (auto it = this->stack_.rbegin(); it != this->stack_.rend(); ++it)
		{
			if (const auto* ptr = std::get_if<T>(&*it))
			{
				return ptr;
			}
		}
		return nullptr;
	}

	template <typename T> T* top_as() noexcept
	{
		if (this->stack_.empty())
		{
			return nullptr;
		}
		return std::get_if<T>(&this->stack_.back());
	}

	template <typename T> const T* top_as() const noexcept
	{
		if (this->stack_.empty())
		{
			return nullptr;
		}
		return std::get_if<T>(&this->stack_.back());
	}

	void clear() noexcept;
	void clear_utility_modals() noexcept;
	void close_kind(DuelModalKind kind) noexcept;
	void pop() noexcept;

	StackPopupModalData& open_stack_popup();
	StackPickerModalData& open_stack_picker(StackPickerMode mode, std::string card_id,
											std::vector<int> ids);
	AbilityPickerModalData& open_ability_picker(int perm_id, std::vector<std::size_t> indices);
	AbilityPickerModalData* ability_picker() noexcept
	{
		return this->find<AbilityPickerModalData>();
	}
	const AbilityPickerModalData* ability_picker() const noexcept
	{
		return this->find<AbilityPickerModalData>();
	}
	GraveyardModalData& open_graveyard(int owner, bool show_exile = false);
	SupportModalData& open_support(int owner);
	LogModalData& open_log();
	RulesHelpModalData& open_rules_help();
	MenuModalData& open_menu(MenuConfirmAction confirm = MenuConfirmAction::none,
							 int confirm_cursor = 1);
	InspectorModalData& open_inspector(InspectorModalData data);
	CastChoiceModalData& open_cast_choice(CastChoiceModalData data);
	AltCostPickerModalData& open_alt_cost_picker(AltCostPickerModalData data);
	LoyaltyPickerModalData& open_loyalty_picker(LoyaltyPickerModalData data);
	AdventureExileModalData& open_adventure_exile(AdventureExileModalData data);

	void sync_choice_overlay(ChoiceOverlayKind kind) noexcept;
	ChoiceOverlayKind active_choice_overlay() const noexcept
	{
		return this->choice_overlay_;
	}
	bool peek_active() const noexcept
	{
		return this->peek_active_;
	}
	bool peek_holding() const noexcept
	{
		return this->peek_holding_;
	}
	void set_peek(bool active, bool holding = false) noexcept;
	void toggle_peek() noexcept;
	bool release_peek_hold() noexcept;

	ChoicePromptCursors& prompt_cursors() noexcept
	{
		return this->cursors_;
	}
	const ChoicePromptCursors& prompt_cursors() const noexcept
	{
		return this->cursors_;
	}

	void reset_all() noexcept;

private:
	void push_or_replace_utility(DuelModalPayload payload);

	std::vector<DuelModalPayload> stack_;
	ChoiceOverlayKind choice_overlay_ = ChoiceOverlayKind::none;
	bool peek_active_ = false;
	bool peek_holding_ = false;
	ChoicePromptCursors cursors_{};
};
} // namespace manaclub::game
