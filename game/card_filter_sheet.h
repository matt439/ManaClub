#pragma once

#include "engine/math/rectanglef.h"
#include "engine/math/vector2f.h"
#include "engine/render/render_resources.h"
#include "engine/render/renderer.h"
#include "game/ui_input.h"
#include "game/ui_theme.h"
#include "rules/card.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
	enum class OwnershipFilter : std::uint8_t
	{
		all,
		owned,
		missing,
	};

	enum class CardColorFilterBit : std::uint8_t
	{
		white = 1u << 0,
		blue = 1u << 1,
		black = 1u << 2,
		red = 1u << 3,
		green = 1u << 4,
		colorless = 1u << 5,
		multicolor = 1u << 6,
	};

	enum class CardTypeFilterBit : std::uint8_t
	{
		creature = 1u << 0,
		instant = 1u << 1,
		sorcery = 1u << 2,
		artifact = 1u << 3,
		enchantment = 1u << 4,
		land = 1u << 5,
	};

	struct CardFilterState
	{
		std::uint8_t color_mask = 0;    // CardColorFilterBit (W/U/B/R/G/C/M); 0 = any
		std::uint8_t mv_mask = 0;       // bits 0..6 for MV 0,1,2,3,4,5,6+; 0 = any
		std::uint8_t rarity_mask = 0;   // bits 0..2 for C/U/R; 0 = any
		std::uint8_t type_mask = 0;     // CardTypeFilterBit; 0 = any
		OwnershipFilter ownership = OwnershipFilter::all;
		std::uint32_t keyword_mask = 0; // rules::KeywordFlags::bits; 0 = any

		void reset(OwnershipFilter default_ownership = OwnershipFilter::all) noexcept;
		int active_count(
			OwnershipFilter default_ownership = OwnershipFilter::all,
			bool count_ownership = true) const noexcept;
		bool has_mv(int bucket) const noexcept;
		void toggle_mv(int bucket) noexcept;
	};

	struct CardFilterSheetOptions
	{
		bool show_ownership = true;
		OwnershipFilter default_ownership = OwnershipFilter::all;
		const char* title = "FILTER CARDS";
	};

	enum class FilterSheetAction : std::uint8_t
	{
		none,
		changed,
		closed,
	};

	bool card_is_colorless(const rules::CardDef& card) noexcept;
	bool card_is_multicolor(const rules::CardDef& card) noexcept;
	bool card_matches_color_mask(
		const rules::CardDef& card,
		std::uint8_t color_mask) noexcept;
	std::uint8_t card_type_filter_bit(rules::CardType type) noexcept;
	std::uint32_t card_effective_keyword_bits(const rules::CardDef& card) noexcept;
	bool card_matches_facets(
		const rules::CardDef& card,
		const CardFilterState& filter) noexcept;
	std::vector<rules::Keyword> collect_pack_keywords(const world::PackData& pack);
	const char* short_keyword_label(rules::Keyword keyword) noexcept;
	int card_primary_color_index(const rules::CardDef& card) noexcept;
	int card_rarity_sort_rank(rules::CardRarity rarity) noexcept;
	std::string compact_card_meta_text(const rules::CardDef& card);

	struct CardSearchEntry
	{
		std::size_t card_index = 0;
		std::uint8_t color_mask = 0;
		std::uint8_t type_bit = 0;
		std::uint8_t mv_bucket = 0;
		std::uint8_t rarity_bit = 0;
		std::uint8_t rarity_rank = 0;
		std::uint8_t primary_color = 6;
		bool is_land = false;
		bool is_unlimited_land = false;
		int mana_value = 0;
		std::uint32_t keyword_bits = 0;
		std::string name_lower;
		std::string subtype_lower;
		std::string id_lower;
	};

	class CardSearchIndex
	{
	public:
		void rebuild(const world::PackData& pack, std::uint64_t generation = 0);
		void ensure_fresh(const world::PackData& pack, std::uint64_t generation);
		void clear() noexcept;

		bool empty() const noexcept { return this->entries_.empty(); }
		std::uint64_t generation() const noexcept { return this->generation_; }
		const std::vector<CardSearchEntry>& entries() const noexcept { return this->entries_; }
		const std::vector<std::size_t>& sorted_order() const noexcept { return this->sorted_order_; }
		const std::vector<rules::Keyword>& pack_keywords() const noexcept { return this->pack_keywords_; }

		const CardSearchEntry* find_by_card_index(std::size_t card_index) const noexcept;
		bool matches_facets(
			const CardSearchEntry& entry,
			const CardFilterState& filter) const noexcept;
		bool matches_text(
			const CardSearchEntry& entry,
			std::string_view lower_query) const noexcept;

		std::vector<const rules::CardDef*> query(
			const world::PackData& pack,
			const CardFilterState& filter,
			const world::CampaignSave* save = nullptr) const;
		std::vector<std::size_t> query_indices(
			const world::PackData& pack,
			const CardFilterState& filter,
			const world::CampaignSave* save = nullptr,
			bool include_unlimited_in_ownership = false,
			bool pack_order = false) const;

	private:
		bool is_compatible(const world::PackData& pack) const noexcept;

		std::vector<CardSearchEntry> entries_;
		std::vector<std::size_t> entry_by_card_index_;
		std::vector<std::size_t> sorted_order_;
		std::vector<rules::Keyword> pack_keywords_;
		const world::PackData* pack_ptr_ = nullptr;
		std::size_t pack_card_count_ = 0;
		std::uint64_t generation_ = 0;
		bool built_ = false;
	};

	class CardFilterSheet
	{
	public:
		bool is_open() const noexcept { return this->open_; }
		void open(
			const world::PackData& pack,
			const CardFilterSheetOptions& options);
		void close() noexcept { this->open_ = false; }

		FilterSheetAction handle_tap(
			const labrador::Vector2F& pos,
			float view_height,
			CardFilterState& filter,
			const CardFilterSheetOptions& options);
		FilterSheetAction handle_wheel(float wheel_delta) noexcept;
		FilterSheetAction handle_nav(
			const UiInputSnapshot& ui,
			CardFilterState& filter,
			const CardFilterSheetOptions& options);

		void draw(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle mono_font,
			labrador::FontHandle small_font,
			const PaletteColours& palette,
			const CardFilterState& filter,
			const CardFilterSheetOptions& options,
			int match_count,
			float view_height,
			bool show_focus,
			float pulse_time) const;

	private:
		enum class ChipKind : std::uint8_t
		{
			mv,
			color,
			rarity,
			type,
			ownership,
			keyword,
			kw_up,
			kw_down,
			reset,
			close,
		};

		struct Chip
		{
			ChipKind kind = ChipKind::mv;
			std::uint32_t value = 0;
			std::string label;
			labrador::RectangleF rect;
			std::size_t row = 0;
			std::size_t kw_row = 0; // relative row inside keyword viewport (for scroll)
			bool is_keyword_cell = false;
		};

		void rebuild_layout(const CardFilterSheetOptions& options);
		FilterSheetAction activate_chip(
			const Chip& chip,
			CardFilterState& filter,
			const CardFilterSheetOptions& options);
		bool is_chip_selected(
			const Chip& chip,
			const CardFilterState& filter) const noexcept;
		bool is_chip_visible(const Chip& chip) const noexcept;
		labrador::RectangleF visual_chip_rect(
			const Chip& chip,
			float mid_eh) const noexcept;
		void clamp_scroll() noexcept;
		void ensure_focus_visible() noexcept;
		void move_focus_horizontal(int dir) noexcept;
		void move_focus_vertical(int dir) noexcept;

		bool open_ = false;
		std::vector<rules::Keyword> pack_keywords_;
		std::vector<Chip> chips_;
		std::size_t focus_index_ = 0;
		std::size_t keyword_scroll_row_ = 0;
		std::size_t keyword_total_rows_ = 0;
		float kw_section_top_ = 282.0f;
	};
}
