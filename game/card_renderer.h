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
		float view_height = logical_height);
}
