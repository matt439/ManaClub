#pragma once

#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "game/duel_layout.h"
#include "game/ui_theme.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"

#include <cstddef>
#include <span>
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
	};

	struct DuelHudLandStripModel
	{
		std::span<const DuelLandBadge> player_lands;
		const rules::ManaPool* mana_pool = nullptr;
		bool has_undo = false;
	};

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
	};

	const char* duel_phase_short_label(rules::Phase phase) noexcept;

	std::vector<DuelLandBadge> compute_duel_land_badges(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int controller,
		int human_player,
		const DuelLayoutRects& layout,
		std::span<const int> auto_tap_preview = {});

	void draw_duel_top_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const PackAssets* assets,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudTopBarModel& model);

	void draw_duel_center_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudCenterBarModel& model);

	void draw_duel_land_strip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudLandStripModel& model);

	void draw_duel_player_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudPlayerBarModel& model);

	void draw_duel_banner_strip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudBannerModel& model);

	void draw_duel_bottom_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudBottomBarModel& model);
}
