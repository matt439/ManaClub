#pragma once

#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "game/ui_theme.h"
#include "rules/card.h"
#include "rules/match.h"

#include <string>
#include <string_view>

namespace manaclub::game
{
	enum class TileHighlight : std::uint8_t
	{
		normal,
		playable,
		selected,
		attacking,
		blocking,
		target,
		danger,
	};

	struct TokenStackVisual
	{
		int total_count = 1;
		int untapped_count = 0;
		int ready_count = 0;
		int attacking_count = 0;
		int blocking_count = 0;
		int blocked_count = 0;
		int max_plus_counters = 0;
		int max_damage = 0;
		bool has_mixed_stats = false;
	};

	enum class CardFrameStyle : std::uint8_t
	{
		compact_tile,
		hand_tile,
		inspector,
	};

	using CustomCardBackDrawFn = bool(*)(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		const labrador::RectangleF& dst,
		std::string_view card_back_id,
		const void* ctx);

	using CustomCardFrameDrawFn = bool(*)(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		const labrador::RectangleF& dst,
		const rules::CardDef& def,
		CardFrameStyle style,
		const labrador::Colour& border_colour,
		const labrador::Colour& fill_colour,
		const void* ctx);

	struct CardVisualHooks
	{
		CustomCardBackDrawFn draw_card_back = nullptr;
		const void* card_back_ctx = nullptr;
		CustomCardFrameDrawFn draw_card_frame = nullptr;
		const void* card_frame_ctx = nullptr;
	};

	void set_card_visual_hooks(const CardVisualHooks& hooks) noexcept;
	const CardVisualHooks& card_visual_hooks() noexcept;

	void draw_card_back(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		const labrador::RectangleF& rect,
		const PaletteColours& palette,
		std::string_view card_back_id = {},
		const PackAssets* assets = nullptr);

	// Pure formatting helpers shared by DuelState, card rendering, and tests.
	std::string format_roman_numeral(int value);
	std::string format_ward_label(int ward_cost);
	std::string format_additional_cost_label(const rules::AdditionalCostDef& cost);
	std::string format_saga_range_label(const rules::CardDef& def);
	std::string format_card_effect_hint(const rules::CardDef& def);
	const char* format_card_trigger_badge(const rules::CardDef& def) noexcept;
	std::string format_combat_trade_badge(
		bool self_dies,
		bool opponent_dies,
		int trample_damage = 0);
	std::string format_card_reminders(
		const rules::CardDef& def,
		const rules::Permanent* perm = nullptr,
		const rules::MatchState* match = nullptr,
		const rules::CardCatalog* catalog = nullptr);

	void draw_combat_trade_badge(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const labrador::RectangleF& rect,
		bool self_dies,
		bool opponent_dies,
		int trample_damage,
		const PaletteColours& palette);

	float compute_inspector_rules_max_scroll(
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const rules::CardDef& def,
		const rules::Permanent* perm,
		std::string_view wrapped_rules,
		std::string_view wrapped_flavor,
		const rules::MatchState* match = nullptr,
		const rules::CardCatalog* catalog = nullptr,
		bool show_reminders = true,
		float camera_scale = 1.0f,
		float view_height = logical_height);

	void draw_compact_creature_tile(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const labrador::RectangleF& rect,
		const rules::Permanent& perm,
		const rules::CardDef& def,
		const PaletteColours& palette,
		TileHighlight highlight,
		float flash_alpha = 0.0f,
		const PackAssets* assets = nullptr,
		const TokenStackVisual* stack = nullptr,
		const rules::MatchState* match = nullptr,
		const rules::CardCatalog* catalog = nullptr,
		int attached_count = 0,
		bool show_act_badge = false);

	void draw_hand_card_tile(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const labrador::RectangleF& rect,
		const rules::CardDef& def,
		const PaletteColours& palette,
		bool playable,
		bool selected,
		const PackAssets* assets = nullptr);

	void draw_card_inspector_overlay(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle title_font,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const rules::CardDef& def,
		const rules::Permanent* perm,
		const std::string& wrapped_rules,
		const std::string& wrapped_flavor,
		const PaletteColours& palette,
		bool draw_backdrop = true,
		const std::string& footer_hint = "Tap anywhere / Esc to close",
		const PackAssets* assets = nullptr,
		std::string_view stack_summary = {},
		const rules::MatchState* match = nullptr,
		const rules::CardCatalog* catalog = nullptr,
		std::string_view attached_summary = {},
		float view_height = logical_height,
		float rules_scroll_offset = 0.0f,
		bool show_reminders = true);
}
