#include "game/states/deck_builder_state.h"

#include "engine/core/state_context.h"
#include "engine/core/utf8.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/platform_transfer.h"
#include "world/deck_code.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string_view>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t rows_per_page = 6;
		constexpr std::size_t max_deck_name_chars = 16;
		constexpr int max_basic_land_copies = 99;
		constexpr float row_height = 39.0f;
		constexpr float row_gap = 2.0f;
		constexpr float row_x = 10.0f;
		constexpr float row_width = 268.0f;
		constexpr float list_start_y = 201.0f;

		constexpr std::size_t kw_cols = 5;
		constexpr float kw_chip_w = 49.0f;
		constexpr float kw_chip_h = 26.0f;
		constexpr float kw_gap_x = 3.0f;
		constexpr float kw_gap_y = 4.0f;
		constexpr std::size_t kw_visible_rows_with_own = 4;
		constexpr std::size_t kw_visible_rows_no_own = 5;

		const labrador::RectangleF filter_sheet_rect(8.0f, 18.0f, 272.0f, 476.0f);
		const labrador::RectangleF filter_sheet_reset_btn(16.0f, 442.0f, 124.0f, 42.0f);
		const labrador::RectangleF filter_sheet_done_btn(148.0f, 442.0f, 124.0f, 42.0f);

		struct KeywordLabelEntry
		{
			rules::Keyword keyword;
			const char* label;
		};

		constexpr std::array<KeywordLabelEntry, 17> k_keyword_labels = {{
			{ rules::Keyword::flying, "FLY" },
			{ rules::Keyword::haste, "HST" },
			{ rules::Keyword::first_strike, "1ST" },
			{ rules::Keyword::vigilance, "VIG" },
			{ rules::Keyword::deathtouch, "DTH" },
			{ rules::Keyword::trample, "TRM" },
			{ rules::Keyword::lifelink, "LFK" },
			{ rules::Keyword::reach, "RCH" },
			{ rules::Keyword::menace, "MEN" },
			{ rules::Keyword::hexproof, "HEX" },
			{ rules::Keyword::indestructible, "IND" },
			{ rules::Keyword::defender, "DEF" },
			{ rules::Keyword::flash, "FLS" },
			{ rules::Keyword::double_strike, "2ST" },
			{ rules::Keyword::prowess, "PRW" },
			{ rules::Keyword::cant_attack, "!ATK" },
			{ rules::Keyword::cant_block, "!BLK" },
		}};

		int count_bits_u32(std::uint32_t value) noexcept
		{
			int count = 0;
			while (value != 0u)
			{
				value &= (value - 1u);
				++count;
			}
			return count;
		}

		std::size_t card_colored_pip_kinds(const rules::CardDef& card) noexcept
		{
			if (card.type == rules::CardType::land)
			{
				return rules::card_mana_colors(card).size();
			}
			std::size_t count = 0;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (card.cost.colored[c] > 0)
				{
					++count;
				}
			}
			if (count == 0 && card.color.has_value())
			{
				return 1;
			}
			return count;
		}

		int salvage_coin_refund(const world::PackData& pack, rules::CardRarity rarity) noexcept
		{
			switch (rarity)
			{
			case rules::CardRarity::common: return std::max(0, pack.duplicate_refund.common);
			case rules::CardRarity::uncommon: return std::max(0, pack.duplicate_refund.uncommon);
			case rules::CardRarity::rare: return std::max(0, pack.duplicate_refund.rare);
			}
			return 0;
		}

		struct InspectorActionBar
		{
			labrador::RectangleF craft_btn;
			labrador::RectangleF salvage_btn;
			labrador::RectangleF close_btn;
		};

		InspectorActionBar deck_inspector_action_bar(float view_height) noexcept
		{
			const float frame_y = 76.0f + std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
			const float y = frame_y + 332.0f;
			return InspectorActionBar{
				labrador::RectangleF(16.0f, y, 88.0f, 34.0f),
				labrador::RectangleF(108.0f, y, 88.0f, 34.0f),
				labrador::RectangleF(200.0f, y, 72.0f, 34.0f),
			};
		}

		const labrador::RectangleF slot_prev_btn(6.0f, 4.0f, 28.0f, 32.0f);
		const labrador::RectangleF slot_label_box(36.0f, 4.0f, 126.0f, 32.0f);
		const labrador::RectangleF slot_next_btn(164.0f, 4.0f, 28.0f, 32.0f);
		const labrador::RectangleF top_back_btn(200.0f, 4.0f, 82.0f, 32.0f);

		const labrador::RectangleF header_panel(6.0f, 38.0f, 276.0f, 46.0f);
		const labrador::RectangleF rename_btn(136.0f, 41.0f, 70.0f, 20.0f);
		const labrador::RectangleF use_deck_btn(209.0f, 41.0f, 69.0f, 20.0f);
		const labrador::RectangleF export_code_btn(136.0f, 63.0f, 70.0f, 18.0f);
		const labrador::RectangleF import_code_btn(209.0f, 63.0f, 69.0f, 18.0f);

		const labrador::RectangleF curve_panel(6.0f, 86.0f, 276.0f, 32.0f);
		const labrador::RectangleF stats_open_btn(132.0f, 90.0f, 46.0f, 24.0f);
		const labrador::RectangleF auto_lands_btn(181.0f, 90.0f, 47.0f, 24.0f);
		const labrador::RectangleF auto_build_btn(231.0f, 90.0f, 47.0f, 24.0f);
		const labrador::RectangleF land_panel(6.0f, 120.0f, 276.0f, 30.0f);

		const labrador::RectangleF stats_modal_rect(10.0f, 24.0f, 268.0f, 464.0f);
		const labrador::RectangleF stats_tab_stats_btn(18.0f, 47.0f, 122.0f, 19.0f);
		const labrador::RectangleF stats_tab_goldfish_btn(148.0f, 47.0f, 122.0f, 19.0f);
		const labrador::RectangleF stats_auto_btn(18.0f, 416.0f, 122.0f, 28.0f);
		const labrador::RectangleF stats_auto_build_btn(148.0f, 416.0f, 122.0f, 28.0f);
		const labrador::RectangleF stats_reset_btn(18.0f, 448.0f, 122.0f, 28.0f);
		const labrador::RectangleF stats_close_btn(148.0f, 448.0f, 122.0f, 28.0f);
		const labrador::RectangleF gf_play_draw_btn(18.0f, 70.0f, 74.0f, 20.0f);

		constexpr std::array<rules::ModifierFlag, 4> k_deck_format_flags = {{
			rules::ModifierFlag::pauper,
			rules::ModifierFlag::singleton,
			rules::ModifierFlag::peasant,
			rules::ModifierFlag::tribal,
		}};

		constexpr std::array<const char*, 4> k_deck_format_short = {{
			"PA", "1X", "PE", "TR",
		}};

		constexpr std::array<const char*, 4> k_deck_format_desc = {{
			"Commons only",
			"Max 1 non-basic",
			"0 rare, <=5 unc",
			"12+ / 50% tribe",
		}};

		labrador::RectangleF header_mod_chip_rect(std::size_t index) noexcept
		{
			return labrador::RectangleF(
				48.0f + static_cast<float>(index) * 21.0f,
				65.0f,
				20.0f,
				13.0f);
		}

		labrador::RectangleF stats_mod_chip_rect(std::size_t index) noexcept
		{
			const std::size_t col = index % 2;
			const std::size_t row = index / 2;
			return labrador::RectangleF(
				18.0f + static_cast<float>(col) * 130.0f,
				335.0f + static_cast<float>(row) * 38.0f,
				122.0f,
				34.0f);
		}

		labrador::RectangleF gf_hand_row_rect(std::size_t index) noexcept
		{
			return labrador::RectangleF(
				22.0f,
				143.0f + static_cast<float>(index) * 23.0f,
				244.0f,
				21.0f);
		}

		std::uint64_t splitmix64_next(std::uint64_t& state) noexcept
		{
			std::uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
			return z ^ (z >> 31);
		}

		void shuffle_ids_det(std::vector<std::string>& cards, std::uint64_t seed) noexcept
		{
			std::uint64_t rng = seed ^ 0xA5A5A5A5A5A5A5A5ULL;
			for (std::size_t i = cards.size(); i > 1; --i)
			{
				const std::size_t j = static_cast<std::size_t>(splitmix64_next(rng) % i);
				std::swap(cards[i - 1], cards[j]);
			}
		}

		std::vector<std::string> expand_custom_deck_cards(const world::CustomDeck& deck)
		{
			std::vector<std::string> out;
			for (const world::DeckEntry& e : deck.entries)
			{
				for (int i = 0; i < e.count; ++i)
				{
					out.push_back(e.card_id);
				}
			}
			return out;
		}

		const labrador::RectangleF deck_tab_btn(6.0f, 153.0f, 90.0f, 21.0f);
		const labrador::RectangleF collection_tab_btn(99.0f, 153.0f, 90.0f, 21.0f);
		const labrador::RectangleF sideboard_tab_btn(192.0f, 153.0f, 90.0f, 21.0f);
		const labrador::RectangleF upgrade_sort_btn(189.0f, 176.0f, 38.0f, 19.0f);
		const labrador::RectangleF filter_sheet_btn(230.0f, 176.0f, 52.0f, 19.0f);

		const labrador::RectangleF list_panel(6.0f, 198.0f, 276.0f, 254.0f);
		const labrador::RectangleF list_clip_world(8.0f, 200.0f, 272.0f, 250.0f);

		const labrador::RectangleF bottom_prev_btn(6.0f, 460.0f, 68.0f, 42.0f);
		const labrador::RectangleF bottom_page_box(76.0f, 460.0f, 52.0f, 42.0f);
		const labrador::RectangleF bottom_next_btn(130.0f, 460.0f, 68.0f, 42.0f);
		const labrador::RectangleF bottom_back_btn(204.0f, 460.0f, 78.0f, 42.0f);

		const labrador::RectangleF rename_modal_rect(8.0f, 34.0f, 272.0f, 444.0f);
		const labrador::RectangleF rename_preview_rect(16.0f, 64.0f, 256.0f, 32.0f);
		const labrador::RectangleF rename_cancel_btn(16.0f, 414.0f, 124.0f, 42.0f);
		const labrador::RectangleF rename_save_btn(148.0f, 414.0f, 124.0f, 42.0f);

		constexpr std::array<std::string_view, 6> name_presets = {{
			"Aggro",
			"Control",
			"Midrange",
			"Fliers",
			"Counters",
			"Vanguard",
		}};

		struct ConfirmModalLayout
		{
			labrador::RectangleF panel;
			labrador::RectangleF yes_btn;
			labrador::RectangleF cancel_btn;
		};

		ConfirmModalLayout confirm_modal_layout(float view_height) noexcept
		{
			const float eh = std::max(0.0f, view_height - logical_height);
			const float my = 160.0f + std::floor(eh * 0.5f);
			return ConfirmModalLayout{
				labrador::RectangleF(18.0f, my, 252.0f, 176.0f),
				labrador::RectangleF(30.0f, my + 128.0f, 108.0f, 36.0f),
				labrador::RectangleF(150.0f, my + 128.0f, 108.0f, 36.0f),
			};
		}

		// 0 = ALL, 1..5 = W/U/B/R/G, 6 = C (colorless), 7 = M (multicolor)
		labrador::RectangleF color_filter_rect(std::size_t index) noexcept
		{
			if (index == 0)
			{
				return labrador::RectangleF(6.0f, 176.0f, 26.0f, 19.0f);
			}
			return labrador::RectangleF(
				34.0f + static_cast<float>(index - 1) * 22.0f,
				176.0f,
				20.0f,
				19.0f);
		}

		labrador::RectangleF curve_bar_hit_rect(std::size_t bucket) noexcept
		{
			constexpr float base_x = 10.0f;
			constexpr float col_w = 16.0f;
			constexpr float col_gap = 1.0f;
			return labrador::RectangleF(
				base_x + static_cast<float>(bucket) * (col_w + col_gap),
				curve_panel.y,
				col_w,
				curve_panel.height);
		}

		labrador::RectangleF stats_curve_bar_hit_rect(std::size_t bucket) noexcept
		{
			return labrador::RectangleF(
				30.0f + static_cast<float>(bucket) * 33.0f,
				112.0f,
				24.0f,
				67.0f);
		}

		labrador::RectangleF preset_pill_rect(std::size_t index) noexcept
		{
			const std::size_t col = index % 3;
			const std::size_t row = index / 3;
			return labrador::RectangleF(
				16.0f + static_cast<float>(col) * 87.0f,
				102.0f + static_cast<float>(row) * 28.0f,
				82.0f,
				24.0f);
		}

		labrador::RectangleF list_row_rect(std::size_t visual_index) noexcept
		{
			return labrador::RectangleF(
				row_x,
				list_start_y + static_cast<float>(visual_index) * (row_height + row_gap),
				row_width,
				row_height);
		}

		labrador::RectangleF row_minus_rect(const labrador::RectangleF& row) noexcept
		{
			return labrador::RectangleF(row.x + 176.0f, row.y + 6.0f, 26.0f, 27.0f);
		}

		labrador::RectangleF row_count_rect(const labrador::RectangleF& row) noexcept
		{
			return labrador::RectangleF(row.x + 203.0f, row.y + 6.0f, 36.0f, 27.0f);
		}

		labrador::RectangleF row_plus_rect(const labrador::RectangleF& row) noexcept
		{
			return labrador::RectangleF(row.x + 240.0f, row.y + 6.0f, 26.0f, 27.0f);
		}

		labrador::RectangleF row_unowned_price_rect(const labrador::RectangleF& row) noexcept
		{
			return labrador::RectangleF(row.x + 176.0f, row.y + 6.0f, 90.0f, 27.0f);
		}

		std::size_t utf8_code_point_count(std::string_view text) noexcept
		{
			std::size_t count = 0;
			std::size_t idx = 0;
			while (idx < text.size())
			{
				(void)labrador::next_utf8_code_point(text, idx);
				++count;
			}
			return count;
		}

		std::string truncate_utf8_code_points(std::string_view text, std::size_t max_chars)
		{
			std::size_t count = 0;
			std::size_t idx = 0;
			while (idx < text.size() && count < max_chars)
			{
				(void)labrador::next_utf8_code_point(text, idx);
				++count;
			}
			return std::string(text.substr(0, idx));
		}

		const world::DeckDef* resolve_starter_deck_def(
			const world::CampaignSave& save,
			const world::PackData& pack) noexcept
		{
			if (!save.selected_deck_id.empty())
			{
				if (const world::DeckDef* found = world::find_deck(pack, save.selected_deck_id))
				{
					return found;
				}
			}
			if (!pack.starter_deck_ids.empty())
			{
				if (const world::DeckDef* found = world::find_deck(pack, pack.starter_deck_ids.front()))
				{
					return found;
				}
			}
			if (!pack.decks.empty())
			{
				return &pack.decks.front();
			}
			return nullptr;
		}

		std::vector<rules::ManaColor> preferred_colors_from_stats(
			const world::DeckStats& stats)
		{
			struct ColorPip
			{
				rules::ManaColor color;
				int pips;
			};
			std::vector<ColorPip> ranked;
			ranked.reserve(rules::mana_color_count);
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (stats.color_pips[c] > 0)
				{
					ranked.push_back(ColorPip{ static_cast<rules::ManaColor>(c), stats.color_pips[c] });
				}
			}
			std::sort(ranked.begin(), ranked.end(),
				[](const ColorPip& a, const ColorPip& b)
				{
					if (a.pips != b.pips) return a.pips > b.pips;
					return static_cast<int>(a.color) < static_cast<int>(b.color);
				});
			std::vector<rules::ManaColor> out;
			const std::size_t take = std::min<std::size_t>(ranked.size(), 2u);
			out.reserve(take);
			for (std::size_t i = 0; i < take; ++i)
			{
				out.push_back(ranked[i].color);
			}
			return out;
		}

		std::string unowned_inspector_footer(
			const world::PackData& pack,
			const rules::CardDef& card)
		{
			const int price = world::single_card_price(pack, card);
			if (price > 0)
			{
				return "Unowned | Single: " + std::to_string(price) + " " + pack.currency_name;
			}
			return "Unowned | Not sold as single";
		}

		std::string filter_button_label(int active_count)
		{
			if (active_count <= 0)
			{
				return "FILTER";
			}
			return "FLT(" + std::to_string(active_count) + ")";
		}

		// Row-aware vertical navigation across the 7-column key grid (0..34),
		// the 4-key utility row (35..38), and the 2-button footer (39..40).
		template <typename RectAt>
		std::size_t move_rename_focus_vertical(
			std::size_t key_count,
			const RectAt& rect_at,
			std::size_t current,
			int dir) noexcept
		{
			const std::size_t total_focus = key_count + 2u;
			if (total_focus <= 1u)
			{
				return 0;
			}
			if (current >= total_focus)
			{
				return 0;
			}
			struct RowRange
			{
				std::size_t begin;
				std::size_t end;
			};
			constexpr std::array<RowRange, 7> k_rows = {{
				{ 0u, 7u },   // A..G
				{ 7u, 14u },  // H..N
				{ 14u, 21u }, // O..U
				{ 21u, 28u }, // V..1
				{ 28u, 35u }, // 2..8
				{ 35u, 39u }, // 9, SPC, DEL, CLR
				{ 39u, 41u }, // CANCEL, SAVE
			}};
			if (total_focus != 41u)
			{
				const int n = static_cast<int>(total_focus);
				return static_cast<std::size_t>((static_cast<int>(current) + dir + n) % n);
			}
			std::size_t cur_row = 0;
			for (std::size_t r = 0; r < k_rows.size(); ++r)
			{
				if (current >= k_rows[r].begin && current < k_rows[r].end)
				{
					cur_row = r;
					break;
				}
			}
			const int row_count = static_cast<int>(k_rows.size());
			const std::size_t target_row = static_cast<std::size_t>(
				(static_cast<int>(cur_row) + dir + row_count) % row_count);
			const RowRange range = k_rows[target_row];
			const labrador::RectangleF cur_rect = rect_at(current);
			const float cur_cx = cur_rect.x + cur_rect.width * 0.5f;
			std::size_t best_idx = range.begin;
			float best_dist = 1e9f;
			for (std::size_t idx = range.begin; idx < range.end; ++idx)
			{
				const labrador::RectangleF r = rect_at(idx);
				const float cx = r.x + r.width * 0.5f;
				const float dist = std::fabs(cx - cur_cx);
				if (dist < best_dist)
				{
					best_dist = dist;
					best_idx = idx;
				}
			}
			return best_idx;
		}
	}

	void CardFilterState::reset(OwnershipFilter default_ownership) noexcept
	{
		this->color_mask = 0;
		this->mv_mask = 0;
		this->rarity_mask = 0;
		this->type_mask = 0;
		this->ownership = default_ownership;
		this->keyword_mask = 0;
	}

	int CardFilterState::active_count(
		OwnershipFilter default_ownership,
		bool count_ownership) const noexcept
	{
		int count = count_bits_u32(this->color_mask)
			+ count_bits_u32(this->mv_mask)
			+ count_bits_u32(this->rarity_mask)
			+ count_bits_u32(this->type_mask)
			+ count_bits_u32(this->keyword_mask);
		if (count_ownership && this->ownership != default_ownership)
		{
			++count;
		}
		return count;
	}

	bool CardFilterState::has_mv(int bucket) const noexcept
	{
		if (bucket < 0 || bucket > 6)
		{
			return false;
		}
		return (this->mv_mask & static_cast<std::uint8_t>(1u << bucket)) != 0u;
	}

	void CardFilterState::toggle_mv(int bucket) noexcept
	{
		if (bucket < 0 || bucket > 6)
		{
			return;
		}
		this->mv_mask ^= static_cast<std::uint8_t>(1u << bucket);
	}

	bool card_is_colorless(const rules::CardDef& card) noexcept
	{
		return card_colored_pip_kinds(card) == 0;
	}

	bool card_is_multicolor(const rules::CardDef& card) noexcept
	{
		return card_colored_pip_kinds(card) >= 2;
	}

	bool card_matches_color_mask(
		const rules::CardDef& card,
		std::uint8_t color_mask) noexcept
	{
		if (color_mask == 0u)
		{
			return true;
		}

		const bool is_land = (card.type == rules::CardType::land);
		bool has_any_cost_color = false;
		if (!is_land)
		{
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (card.cost.colored[c] > 0)
				{
					has_any_cost_color = true;
					break;
				}
			}
		}

		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const std::uint8_t bit = static_cast<std::uint8_t>(1u << c);
			if ((color_mask & bit) == 0u)
			{
				continue;
			}
			const auto mc = static_cast<rules::ManaColor>(c);
			if (is_land)
			{
				if (rules::card_produces_color(card, mc))
				{
					return true;
				}
			}
			else if (card.cost.colored[c] > 0 ||
				(!has_any_cost_color && card.color.has_value() && *card.color == mc))
			{
				return true;
			}
		}

		if ((color_mask & static_cast<std::uint8_t>(CardColorFilterBit::colorless)) != 0u &&
			card_is_colorless(card))
		{
			return true;
		}
		if ((color_mask & static_cast<std::uint8_t>(CardColorFilterBit::multicolor)) != 0u &&
			card_is_multicolor(card))
		{
			return true;
		}
		return false;
	}

	std::uint8_t card_type_filter_bit(rules::CardType type) noexcept
	{
		switch (type)
		{
		case rules::CardType::creature: return static_cast<std::uint8_t>(CardTypeFilterBit::creature);
		case rules::CardType::instant: return static_cast<std::uint8_t>(CardTypeFilterBit::instant);
		case rules::CardType::sorcery: return static_cast<std::uint8_t>(CardTypeFilterBit::sorcery);
		case rules::CardType::artifact: return static_cast<std::uint8_t>(CardTypeFilterBit::artifact);
		case rules::CardType::enchantment: return static_cast<std::uint8_t>(CardTypeFilterBit::enchantment);
		case rules::CardType::land: return static_cast<std::uint8_t>(CardTypeFilterBit::land);
		}
		return 0u;
	}

	std::uint32_t card_effective_keyword_bits(const rules::CardDef& card) noexcept
	{
		std::uint32_t bits = card.keywords.bits | card.grants_keywords.bits;
		for (const rules::StaticBuffDef& buff : card.static_buffs)
		{
			bits |= buff.keywords.bits;
		}
		return bits;
	}

	bool card_matches_facets(
		const rules::CardDef& card,
		const CardFilterState& filter) noexcept
	{
		if (!card_matches_color_mask(card, filter.color_mask))
		{
			return false;
		}
		if (filter.mv_mask != 0u)
		{
			if (card.type == rules::CardType::land)
			{
				return false;
			}
			const int bucket = std::clamp(card.cost.total(), 0, 6);
			if (!filter.has_mv(bucket))
			{
				return false;
			}
		}
		if (filter.rarity_mask != 0u)
		{
			const std::uint8_t rbit = static_cast<std::uint8_t>(
				1u << static_cast<std::uint8_t>(card.rarity));
			if ((filter.rarity_mask & rbit) == 0u)
			{
				return false;
			}
		}
		if (filter.type_mask != 0u)
		{
			if ((filter.type_mask & card_type_filter_bit(card.type)) == 0u)
			{
				return false;
			}
		}
		if (filter.keyword_mask != 0u)
		{
			if ((card_effective_keyword_bits(card) & filter.keyword_mask) == 0u)
			{
				return false;
			}
		}
		return true;
	}

	std::vector<rules::Keyword> collect_pack_keywords(const world::PackData& pack)
	{
		std::uint32_t present = 0u;
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.is_token)
			{
				continue;
			}
			present |= card_effective_keyword_bits(card);
		}
		std::vector<rules::Keyword> out;
		for (const KeywordLabelEntry& entry : k_keyword_labels)
		{
			if ((present & rules::KeywordFlags::mask(entry.keyword)) != 0u)
			{
				out.push_back(entry.keyword);
			}
		}
		return out;
	}

	const char* short_keyword_label(rules::Keyword keyword) noexcept
	{
		for (const KeywordLabelEntry& entry : k_keyword_labels)
		{
			if (entry.keyword == keyword)
			{
				return entry.label;
			}
		}
		return "KW";
	}

	// Canonical color sort bucket: W=0, U=1, B=2, R=3, G=4, Multi=5, Colorless=6.
	int card_primary_color_index(const rules::CardDef& card) noexcept
	{
		if (card.type == rules::CardType::land)
		{
			const auto colors = rules::card_mana_colors(card);
			if (colors.empty()) return 6;
			if (colors.size() >= 2) return 5;
			return static_cast<int>(rules::color_index(colors.front()));
		}
		std::size_t color_count = 0;
		int first_color = 6;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (card.cost.colored[c] > 0)
			{
				if (color_count == 0)
				{
					first_color = static_cast<int>(c);
				}
				++color_count;
			}
		}
		if (color_count >= 2) return 5;
		if (color_count == 1) return first_color;
		if (card.color.has_value())
		{
			return static_cast<int>(rules::color_index(*card.color));
		}
		return 6;
	}

	int card_rarity_sort_rank(rules::CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::rare: return 0;
		case rules::CardRarity::uncommon: return 1;
		case rules::CardRarity::common: return 2;
		}
		return 2;
	}

	std::string compact_card_meta_text(const rules::CardDef& card)
	{
		switch (card.type)
		{
		case rules::CardType::land:
		{
			const std::vector<rules::ManaColor> colors = rules::card_mana_colors(card);
			if (colors.empty())
			{
				return "LND";
			}
			std::string out = "LND +";
			for (std::size_t i = 0; i < colors.size(); ++i)
			{
				if (i > 0) out.push_back('/');
				out.push_back(rules::to_char(colors[i]));
			}
			return out;
		}
		case rules::CardType::creature:
			return "CRT " + std::to_string(card.power) + "/" + std::to_string(card.toughness);
		case rules::CardType::sorcery:
			return "SORC";
		case rules::CardType::instant:
			return "INST";
		case rules::CardType::artifact:
			return card.is_equipment ? "EQP" : "ART";
		case rules::CardType::enchantment:
			return card.is_aura ? "AURA" : "ENCH";
		}
		return "";
	}

	void CardFilterSheet::open(
		const world::PackData& pack,
		const CardFilterSheetOptions& options)
	{
		this->pack_keywords_ = collect_pack_keywords(pack);
		this->keyword_scroll_row_ = 0;
		this->rebuild_layout(options);
		this->focus_index_ = this->chips_.empty() ? 0 : (this->chips_.size() - 1);
		this->open_ = true;
	}

	void CardFilterSheet::rebuild_layout(const CardFilterSheetOptions& options)
	{
		this->chips_.clear();
		std::size_t row = 0;

		// Row 0: Color (W, U, B, R, G, C, M)
		constexpr std::array<const char*, 7> color_labels = {{ "W", "U", "B", "R", "G", "C", "M" }};
		for (std::size_t i = 0; i < color_labels.size(); ++i)
		{
			this->chips_.push_back(Chip{
				ChipKind::color,
				static_cast<std::uint32_t>(1u << i),
				color_labels[i],
				labrador::RectangleF(16.0f + static_cast<float>(i) * 37.0f, 60.0f, 34.0f, 24.0f),
				row,
				0,
				false,
			});
		}
		++row;

		// Row 1: Mana Value (0..6+)
		constexpr std::array<const char*, 7> mv_labels = {{ "0", "1", "2", "3", "4", "5", "6+" }};
		for (std::size_t i = 0; i < mv_labels.size(); ++i)
		{
			this->chips_.push_back(Chip{
				ChipKind::mv,
				static_cast<std::uint32_t>(i),
				mv_labels[i],
				labrador::RectangleF(16.0f + static_cast<float>(i) * 37.0f, 102.0f, 34.0f, 24.0f),
				row,
				0,
				false,
			});
		}
		++row;

		// Row 2: Rarity (C, U, R)
		constexpr std::array<const char*, 3> rarity_labels = {{ "COMMON", "UNCOM", "RARE" }};
		for (std::size_t i = 0; i < rarity_labels.size(); ++i)
		{
			this->chips_.push_back(Chip{
				ChipKind::rarity,
				static_cast<std::uint32_t>(1u << i),
				rarity_labels[i],
				labrador::RectangleF(16.0f + static_cast<float>(i) * 86.0f, 144.0f, 83.0f, 24.0f),
				row,
				0,
				false,
			});
		}
		++row;

		// Rows 3-4: Granular CardType (CRT/INST/SORC, ART/ENCH/LND)
		struct TypeChipDef
		{
			const char* label;
			CardTypeFilterBit bit;
		};
		constexpr std::array<TypeChipDef, 6> type_defs = {{
			{ "CRT", CardTypeFilterBit::creature },
			{ "INST", CardTypeFilterBit::instant },
			{ "SORC", CardTypeFilterBit::sorcery },
			{ "ART", CardTypeFilterBit::artifact },
			{ "ENCH", CardTypeFilterBit::enchantment },
			{ "LND", CardTypeFilterBit::land },
		}};
		for (std::size_t i = 0; i < type_defs.size(); ++i)
		{
			const std::size_t col = i % 3;
			const std::size_t tr = i / 3;
			this->chips_.push_back(Chip{
				ChipKind::type,
				static_cast<std::uint32_t>(type_defs[i].bit),
				type_defs[i].label,
				labrador::RectangleF(
					16.0f + static_cast<float>(col) * 86.0f,
					186.0f + static_cast<float>(tr) * 25.0f,
					83.0f,
					22.0f),
				row + tr,
				0,
				false,
			});
		}
		row += 2;

		// Optional Ownership row
		if (options.show_ownership)
		{
			constexpr std::array<const char*, 3> own_labels = {{ "ALL", "OWNED", "MISSING" }};
			for (std::size_t i = 0; i < own_labels.size(); ++i)
			{
				this->chips_.push_back(Chip{
					ChipKind::ownership,
					static_cast<std::uint32_t>(i),
					own_labels[i],
					labrador::RectangleF(16.0f + static_cast<float>(i) * 86.0f, 252.0f, 83.0f, 24.0f),
					row,
					0,
					false,
				});
			}
			++row;
			this->kw_section_top_ = 284.0f;
		}
		else
		{
			this->kw_section_top_ = 244.0f;
		}

		// Pack Keywords grid
		const std::size_t visible_kw_rows = options.show_ownership
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		this->keyword_total_rows_ = this->pack_keywords_.empty()
			? 0
			: ((this->pack_keywords_.size() + kw_cols - 1) / kw_cols);
		if (this->keyword_total_rows_ > visible_kw_rows)
		{
			this->chips_.push_back(Chip{
				ChipKind::kw_up,
				0,
				"UP",
				labrador::RectangleF(204.0f, this->kw_section_top_ - 2.0f, 32.0f, 16.0f),
				row,
				0,
				false,
			});
			this->chips_.push_back(Chip{
				ChipKind::kw_down,
				0,
				"DN",
				labrador::RectangleF(239.0f, this->kw_section_top_ - 2.0f, 32.0f, 16.0f),
				row,
				0,
				false,
			});
			++row;
		}

		const float kw_grid_y = this->kw_section_top_ + 18.0f;
		for (std::size_t i = 0; i < this->pack_keywords_.size(); ++i)
		{
			const rules::Keyword kw = this->pack_keywords_[i];
			const std::size_t kr = i / kw_cols;
			const std::size_t kc = i % kw_cols;
			this->chips_.push_back(Chip{
				ChipKind::keyword,
				rules::KeywordFlags::mask(kw),
				short_keyword_label(kw),
				labrador::RectangleF(
					16.0f + static_cast<float>(kc) * (kw_chip_w + kw_gap_x),
					kw_grid_y + static_cast<float>(kr) * (kw_chip_h + kw_gap_y),
					kw_chip_w,
					kw_chip_h),
				row + kr,
				kr,
				true,
			});
		}
		row += this->keyword_total_rows_;

		// Bottom action buttons (RESET / DONE)
		this->chips_.push_back(Chip{
			ChipKind::reset,
			0,
			"RESET",
			filter_sheet_reset_btn,
			row,
			0,
			false,
		});
		this->chips_.push_back(Chip{
			ChipKind::close,
			0,
			"DONE",
			filter_sheet_done_btn,
			row,
			0,
			false,
		});
		this->clamp_scroll();
	}

	bool CardFilterSheet::is_chip_selected(
		const Chip& chip,
		const CardFilterState& filter) const noexcept
	{
		switch (chip.kind)
		{
		case ChipKind::color:
			return (filter.color_mask & static_cast<std::uint8_t>(chip.value)) != 0u;
		case ChipKind::mv:
			return filter.has_mv(static_cast<int>(chip.value));
		case ChipKind::rarity:
			return (filter.rarity_mask & static_cast<std::uint8_t>(chip.value)) != 0u;
		case ChipKind::type:
			return (filter.type_mask & static_cast<std::uint8_t>(chip.value)) != 0u;
		case ChipKind::ownership:
			return static_cast<std::uint32_t>(filter.ownership) == chip.value;
		case ChipKind::keyword:
			return (filter.keyword_mask & chip.value) != 0u;
		case ChipKind::kw_up:
		case ChipKind::kw_down:
		case ChipKind::reset:
		case ChipKind::close:
			return false;
		}
		return false;
	}

	bool CardFilterSheet::is_chip_visible(const Chip& chip) const noexcept
	{
		if (!chip.is_keyword_cell)
		{
			return true;
		}
		const std::size_t vis_rows = (this->kw_section_top_ > 260.0f)
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		return chip.kw_row >= this->keyword_scroll_row_ &&
			chip.kw_row < this->keyword_scroll_row_ + vis_rows;
	}

	labrador::RectangleF CardFilterSheet::visual_chip_rect(
		const Chip& chip,
		float mid_eh) const noexcept
	{
		float dy = mid_eh;
		if (chip.is_keyword_cell)
		{
			dy -= static_cast<float>(this->keyword_scroll_row_) * (kw_chip_h + kw_gap_y);
		}
		return offset_rect_y(chip.rect, dy);
	}

	void CardFilterSheet::clamp_scroll() noexcept
	{
		const std::size_t vis_rows = (this->kw_section_top_ > 260.0f)
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		if (this->keyword_total_rows_ <= vis_rows)
		{
			this->keyword_scroll_row_ = 0;
			return;
		}
		const std::size_t max_scroll = this->keyword_total_rows_ - vis_rows;
		if (this->keyword_scroll_row_ > max_scroll)
		{
			this->keyword_scroll_row_ = max_scroll;
		}
	}

	void CardFilterSheet::ensure_focus_visible() noexcept
	{
		if (this->focus_index_ >= this->chips_.size())
		{
			return;
		}
		const Chip& chip = this->chips_[this->focus_index_];
		if (!chip.is_keyword_cell)
		{
			return;
		}
		const std::size_t vis_rows = (this->kw_section_top_ > 260.0f)
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		if (chip.kw_row < this->keyword_scroll_row_)
		{
			this->keyword_scroll_row_ = chip.kw_row;
		}
		else if (chip.kw_row >= this->keyword_scroll_row_ + vis_rows)
		{
			this->keyword_scroll_row_ = chip.kw_row + 1 - vis_rows;
		}
		this->clamp_scroll();
	}

	void CardFilterSheet::move_focus_horizontal(int dir) noexcept
	{
		if (this->chips_.empty())
		{
			return;
		}
		const std::size_t cur_row = this->chips_[this->focus_index_].row;
		std::vector<std::size_t> row_indices;
		std::size_t pos_in_row = 0;
		for (std::size_t i = 0; i < this->chips_.size(); ++i)
		{
			if (this->chips_[i].row == cur_row)
			{
				if (i == this->focus_index_)
				{
					pos_in_row = row_indices.size();
				}
				row_indices.push_back(i);
			}
		}
		if (row_indices.size() <= 1)
		{
			return;
		}
		const int n = static_cast<int>(row_indices.size());
		const int next_pos = (static_cast<int>(pos_in_row) + dir + n) % n;
		this->focus_index_ = row_indices[static_cast<std::size_t>(next_pos)];
		this->ensure_focus_visible();
	}

	void CardFilterSheet::move_focus_vertical(int dir) noexcept
	{
		if (this->chips_.empty())
		{
			return;
		}
		const Chip& cur = this->chips_[this->focus_index_];
		const float cur_cx = cur.rect.x + cur.rect.width * 0.5f;
		std::size_t max_row = 0;
		for (const Chip& c : this->chips_)
		{
			max_row = std::max(max_row, c.row);
		}
		const std::size_t row_count = max_row + 1;
		const std::size_t target_row = static_cast<std::size_t>(
			(static_cast<int>(cur.row) + dir + static_cast<int>(row_count)) %
			static_cast<int>(row_count));

		std::size_t best_idx = this->focus_index_;
		float best_dist = 1e9f;
		for (std::size_t i = 0; i < this->chips_.size(); ++i)
		{
			if (this->chips_[i].row != target_row)
			{
				continue;
			}
			const float cx = this->chips_[i].rect.x + this->chips_[i].rect.width * 0.5f;
			const float dist = std::fabs(cx - cur_cx);
			if (dist < best_dist)
			{
				best_dist = dist;
				best_idx = i;
			}
		}
		this->focus_index_ = best_idx;
		this->ensure_focus_visible();
	}

	FilterSheetAction CardFilterSheet::activate_chip(
		const Chip& chip,
		CardFilterState& filter,
		const CardFilterSheetOptions& options)
	{
		switch (chip.kind)
		{
		case ChipKind::color:
			filter.color_mask ^= static_cast<std::uint8_t>(chip.value);
			return FilterSheetAction::changed;
		case ChipKind::mv:
			filter.toggle_mv(static_cast<int>(chip.value));
			return FilterSheetAction::changed;
		case ChipKind::rarity:
			filter.rarity_mask ^= static_cast<std::uint8_t>(chip.value);
			return FilterSheetAction::changed;
		case ChipKind::type:
			filter.type_mask ^= static_cast<std::uint8_t>(chip.value);
			return FilterSheetAction::changed;
		case ChipKind::ownership:
			filter.ownership = static_cast<OwnershipFilter>(chip.value);
			return FilterSheetAction::changed;
		case ChipKind::keyword:
			filter.keyword_mask ^= chip.value;
			return FilterSheetAction::changed;
		case ChipKind::kw_up:
			if (this->keyword_scroll_row_ > 0)
			{
				--this->keyword_scroll_row_;
			}
			return FilterSheetAction::none;
		case ChipKind::kw_down:
			++this->keyword_scroll_row_;
			this->clamp_scroll();
			return FilterSheetAction::none;
		case ChipKind::reset:
			filter.reset(options.default_ownership);
			return FilterSheetAction::changed;
		case ChipKind::close:
			this->open_ = false;
			return FilterSheetAction::closed;
		}
		return FilterSheetAction::none;
	}

	FilterSheetAction CardFilterSheet::handle_tap(
		const labrador::Vector2F& pos,
		float view_height,
		CardFilterState& filter,
		const CardFilterSheetOptions& options)
	{
		if (!this->open_)
		{
			return FilterSheetAction::none;
		}
		const float mid_eh = std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
		const labrador::RectangleF sheet = offset_rect_y(filter_sheet_rect, mid_eh);
		if (!contains(sheet, pos))
		{
			this->open_ = false;
			return FilterSheetAction::closed;
		}

		for (std::size_t i = 0; i < this->chips_.size(); ++i)
		{
			const Chip& chip = this->chips_[i];
			if (!this->is_chip_visible(chip))
			{
				continue;
			}
			if (contains(this->visual_chip_rect(chip, mid_eh), pos))
			{
				this->focus_index_ = i;
				return this->activate_chip(chip, filter, options);
			}
		}
		return FilterSheetAction::none;
	}

	FilterSheetAction CardFilterSheet::handle_wheel(float wheel_delta) noexcept
	{
		if (!this->open_ || wheel_delta == 0.0f)
		{
			return FilterSheetAction::none;
		}
		if (wheel_delta > 0.0f && this->keyword_scroll_row_ > 0)
		{
			--this->keyword_scroll_row_;
		}
		else if (wheel_delta < 0.0f)
		{
			++this->keyword_scroll_row_;
			this->clamp_scroll();
		}
		return FilterSheetAction::none;
	}

	FilterSheetAction CardFilterSheet::handle_nav(
		const UiInputSnapshot& ui,
		CardFilterState& filter,
		const CardFilterSheetOptions& options)
	{
		if (!this->open_)
		{
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::cancel) || ui.is_pressed(UiNavAction::alt_x))
		{
			this->open_ = false;
			return FilterSheetAction::closed;
		}
		if (ui.is_pressed(UiNavAction::alt_y))
		{
			filter.reset(options.default_ownership);
			return FilterSheetAction::changed;
		}
		if (ui.is_pressed(UiNavAction::left))
		{
			this->move_focus_horizontal(-1);
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::right))
		{
			this->move_focus_horizontal(1);
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->move_focus_vertical(-1);
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->move_focus_vertical(1);
			return FilterSheetAction::none;
		}
		if (ui.is_pressed(UiNavAction::confirm) && this->focus_index_ < this->chips_.size())
		{
			return this->activate_chip(this->chips_[this->focus_index_], filter, options);
		}
		return FilterSheetAction::none;
	}

	void CardFilterSheet::draw(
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
		float pulse_time) const
	{
		if (!this->open_)
		{
			return;
		}
		const float mid_eh = std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, view_height),
			labrador::Colour::black.premultiplied(0.78f));
		draw_panel(list, offset_rect_y(filter_sheet_rect, mid_eh), palette.accent, palette.panel, 2.0f);

		// Title + live match count
		draw_ui_text(list, mono_font, options.title != nullptr ? options.title : "FILTER CARDS",
			labrador::Vector2F(18.0f, 26.0f + mid_eh), palette.accent);
		const std::string count_lbl = std::to_string(match_count) + " CARDS";
		const float count_w = measure_ui_text(resources, small_font, count_lbl, list.camera().scale).x;
		draw_ui_text(list, small_font, count_lbl,
			labrador::Vector2F(std::floor(270.0f - count_w), 29.0f + mid_eh),
			match_count > 0 ? palette.success : palette.danger);

		// Section labels
		draw_ui_text(list, small_font, "COLOR / COLORLESS / MULTI",
			labrador::Vector2F(16.0f, 46.0f + mid_eh), palette.text_muted);
		draw_ui_text(list, small_font, "MANA VALUE",
			labrador::Vector2F(16.0f, 88.0f + mid_eh), palette.text_muted);
		draw_ui_text(list, small_font, "RARITY",
			labrador::Vector2F(16.0f, 130.0f + mid_eh), palette.text_muted);
		draw_ui_text(list, small_font, "CARD TYPE",
			labrador::Vector2F(16.0f, 172.0f + mid_eh), palette.text_muted);
		if (options.show_ownership)
		{
			draw_ui_text(list, small_font, "OWNERSHIP",
				labrador::Vector2F(16.0f, 238.0f + mid_eh), palette.text_muted);
		}
		draw_ui_text(list, small_font, "KEYWORDS",
			labrador::Vector2F(16.0f, this->kw_section_top_ + mid_eh), palette.text_muted);

		if (this->pack_keywords_.empty())
		{
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(16.0f, this->kw_section_top_ + 20.0f + mid_eh, 256.0f, 64.0f),
				"No keywords in this pack", palette.text_muted);
		}

		const int active = filter.active_count(options.default_ownership, true);
		const std::size_t vis_kw_rows = (this->kw_section_top_ > 260.0f)
			? kw_visible_rows_with_own
			: kw_visible_rows_no_own;
		const std::size_t max_scroll = (this->keyword_total_rows_ > vis_kw_rows)
			? (this->keyword_total_rows_ - vis_kw_rows)
			: 0u;

		for (const Chip& chip : this->chips_)
		{
			if (!this->is_chip_visible(chip))
			{
				continue;
			}
			const labrador::RectangleF r = this->visual_chip_rect(chip, mid_eh);
			const bool selected = this->is_chip_selected(chip, filter);

			if (chip.kind == ChipKind::color)
			{
				labrador::Colour swatch = palette.accent;
				if (chip.value < (1u << 5))
				{
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						if (chip.value == (1u << c))
						{
							swatch = palette.mana_colors[c];
							break;
						}
					}
				}
				else if (chip.value == static_cast<std::uint32_t>(CardColorFilterBit::colorless))
				{
					swatch = palette.mana_generic;
				}
				draw_panel(
					list, r,
					selected ? palette.text : palette.border,
					selected ? swatch : palette.panel_alt,
					selected ? 2.0f : 1.0f);
				draw_centered_text(
					list, resources, small_font, r, chip.label,
					selected ? contrasting_ink(swatch) : swatch);
			}
			else if (chip.kind == ChipKind::rarity)
			{
				rules::CardRarity rar = rules::CardRarity::common;
				if (chip.value == (1u << 1)) rar = rules::CardRarity::uncommon;
				else if (chip.value == (1u << 2)) rar = rules::CardRarity::rare;
				const labrador::Colour rcol = rarity_colour(rar, palette);
				draw_panel(
					list, r,
					selected ? palette.text : rcol,
					selected ? rcol : palette.panel_alt,
					selected ? 2.0f : 1.0f);
				draw_centered_text(
					list, resources, small_font, r, chip.label,
					selected ? contrasting_ink(rcol) : palette.text);
			}
			else if (chip.kind == ChipKind::reset)
			{
				draw_button(list, resources, mono_font, r, chip.label, palette, active > 0);
			}
			else if (chip.kind == ChipKind::close)
			{
				draw_button(list, resources, mono_font, r, chip.label, palette, true, false, true);
			}
			else if (chip.kind == ChipKind::kw_up)
			{
				draw_button(list, resources, small_font, r, chip.label, palette,
					this->keyword_scroll_row_ > 0);
			}
			else if (chip.kind == ChipKind::kw_down)
			{
				draw_button(list, resources, small_font, r, chip.label, palette,
					this->keyword_scroll_row_ < max_scroll);
			}
			else
			{
				draw_button(
					list, resources, small_font, r, chip.label, palette,
					true, selected, selected);
			}
		}

		if (show_focus && this->focus_index_ < this->chips_.size())
		{
			const Chip& focused = this->chips_[this->focus_index_];
			if (this->is_chip_visible(focused))
			{
				draw_focus_ring(
					list, this->visual_chip_rect(focused, mid_eh), palette, pulse_time);
			}
		}
	}

	DeckBuilderState::DeckBuilderState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
	}

	void DeckBuilderState::init()
	{
		if (this->session_ == nullptr || this->session_->app == nullptr)
		{
			return;
		}
		world::CampaignSave& save = this->session_->save;
		if (save.custom_decks.size() != world::max_custom_deck_slots)
		{
			world::sanitize_save(save, this->session_->pack);
		}
		if (save.active_deck_slot >= 0 &&
			static_cast<std::size_t>(save.active_deck_slot) < save.custom_decks.size())
		{
			this->selected_slot_ = static_cast<std::size_t>(save.active_deck_slot);
		}
		else
		{
			this->selected_slot_ = 0;
		}

		this->filter_.reset(OwnershipFilter::owned);
		this->filter_sheet_.close();
		this->upgrade_sort_ = false;
		this->confirm_action_ = ConfirmAction::none;
		this->pending_import_summary_.reset();
		this->pending_salvage_card_id_.reset();
		this->inspector_action_focus_ = 2;
		this->rebuild_basic_lands();
		this->rebuild_rename_keys();
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->focus_zone_ = 2;
		this->curve_focus_ = 0;
		this->header_focus_ = 0;
		this->land_focus_ = 0;
		this->bar_focus_ = 1;
		this->list_focus_ = 0;
		this->stats_modal_tab_ = 0;
		this->stats_modal_focus_ = 3;
		this->rename_focus_ = 0;
		this->focus_pulse_ = 0.0f;
		this->seen_reload_generation_ = this->session_->reload_generation();
		this->last_aria_focus_.clear();
		this->reset_goldfish_state();
		this->session_->stop_rumble();
		this->refresh_view();
		if (const world::CustomDeck* deck = this->current_deck())
		{
			this->session_->announce_accessibility(
				"Deck Builder, Slot " + std::to_string(this->selected_slot_ + 1) +
				" of " + std::to_string(save.custom_decks.size()) + ", " + deck->name,
				false);
		}
	}

	void DeckBuilderState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void DeckBuilderState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void DeckBuilderState::refresh_view()
	{
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void DeckBuilderState::on_pack_reloaded()
	{
		if (this->session_ == nullptr || this->session_->app == nullptr)
		{
			return;
		}
		world::CampaignSave& save = this->session_->save;
		if (save.custom_decks.size() != world::max_custom_deck_slots)
		{
			world::sanitize_save(save, this->session_->pack);
		}
		if (save.custom_decks.empty())
		{
			this->selected_slot_ = 0;
		}
		else if (this->selected_slot_ >= save.custom_decks.size())
		{
			this->selected_slot_ = 0;
		}
		this->filter_sheet_.close();
		if (this->confirm_action_ == ConfirmAction::salvage_card ||
			this->confirm_action_ == ConfirmAction::import_deck)
		{
			this->confirm_action_ = ConfirmAction::none;
			this->pending_salvage_card_id_.reset();
			this->pending_import_summary_.reset();
		}
		if (this->inspected_card_id_.has_value())
		{
			const rules::CardDef* card =
				world::find_card(this->session_->pack, *this->inspected_card_id_);
			if (card == nullptr)
			{
				this->inspected_card_id_.reset();
				this->inspected_wrapped_rules_.clear();
				this->inspected_wrapped_flavor_.clear();
			}
			else if (const labrador::RenderResources* resources =
				this->session_->app->render_resources())
			{
				this->inspected_wrapped_rules_ = wrap_utf8_text(
					*resources, route_accessible_font(this->session_->mono_font),
					card->rules_text, 218.0f, this->camera_.scale);
				this->inspected_wrapped_flavor_ = wrap_utf8_text(
					*resources, route_accessible_font(this->session_->small_font),
					card->flavor_text, 218.0f, this->camera_.scale);
			}
		}
		this->rebuild_basic_lands();
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->sync_goldfish_after_deck_change();
		this->clamp_page();
		const std::size_t start = this->page_ * rows_per_page;
		const std::size_t vis_rows = (this->filtered_card_ids_.size() > start)
			? std::min(rows_per_page, this->filtered_card_ids_.size() - start)
			: 0;
		if (this->list_focus_ > vis_rows)
		{
			this->list_focus_ = vis_rows;
		}
		if (this->land_tiles_.empty())
		{
			this->land_focus_ = 0;
			if (this->focus_zone_ == 4)
			{
				this->focus_zone_ = 1;
			}
		}
		else if (this->land_focus_ >= this->land_tiles_.size())
		{
			this->land_focus_ = 0;
		}
		this->last_aria_focus_.clear();
		this->refresh_view();
	}

	void DeckBuilderState::rebuild_basic_lands()
	{
		this->land_tiles_.clear();
		std::vector<const rules::CardDef*> lands;
		for (const rules::CardDef& card : this->session_->pack.cards)
		{
			if (world::is_unlimited_land(card) &&
				card.produces.has_value() &&
				card.produces_colors.empty())
			{
				lands.push_back(&card);
			}
		}
		std::sort(lands.begin(), lands.end(),
			[](const rules::CardDef* a, const rules::CardDef* b)
			{
				const int ca = card_primary_color_index(*a);
				const int cb = card_primary_color_index(*b);
				if (ca != cb) return ca < cb;
				return a->name < b->name;
			});

		const std::size_t count = std::min<std::size_t>(lands.size(), 5);
		if (count == 0)
		{
			return;
		}
		const float gap = 4.0f;
		const float avail_w = land_panel.width - gap * static_cast<float>(count - 1);
		const float tile_w = std::floor(avail_w / static_cast<float>(count));
		const float total_w = tile_w * static_cast<float>(count) + gap * static_cast<float>(count - 1);
		const float start_x = land_panel.x + std::floor((land_panel.width - total_w) * 0.5f);

		for (std::size_t i = 0; i < count; ++i)
		{
			const float x = start_x + static_cast<float>(i) * (tile_w + gap);
			const float y = land_panel.y;
			const float h = land_panel.height;
			const float btn_w = std::min(16.0f, std::floor((tile_w - 18.0f) * 0.5f));
			LandTileLayout tile;
			tile.card_id = lands[i]->id;
			tile.tile_rect = labrador::RectangleF(x, y, tile_w, h);
			tile.minus_rect = labrador::RectangleF(x + 1.0f, y + 2.0f, btn_w, h - 4.0f);
			tile.plus_rect = labrador::RectangleF(x + tile_w - 1.0f - btn_w, y + 2.0f, btn_w, h - 4.0f);
			this->land_tiles_.push_back(std::move(tile));
		}
	}

	void DeckBuilderState::rebuild_rename_keys()
	{
		this->rename_keys_.clear();
		constexpr std::array<char, 36> chars = {{
			'A', 'B', 'C', 'D', 'E', 'F', 'G',
			'H', 'I', 'J', 'K', 'L', 'M', 'N',
			'O', 'P', 'Q', 'R', 'S', 'T', 'U',
			'V', 'W', 'X', 'Y', 'Z', '0', '1',
			'2', '3', '4', '5', '6', '7', '8',
			'9',
		}};

		constexpr float start_x = 16.0f;
		constexpr float start_y = 166.0f;
		constexpr float key_w = 34.0f;
		constexpr float key_h = 34.0f;
		constexpr float gap_x = 3.0f;
		constexpr float gap_y = 4.0f;

		for (std::size_t i = 0; i < chars.size(); ++i)
		{
			const std::size_t col = i % 7;
			const std::size_t row = i / 7;
			const std::string label(1, chars[i]);
			this->rename_keys_.push_back(RenameKey{
				label,
				label,
				labrador::RectangleF(
					start_x + static_cast<float>(col) * (key_w + gap_x),
					start_y + static_cast<float>(row) * (key_h + gap_y),
					key_w,
					key_h),
			});
		}

		const float util_y = start_y + 5.0f * (key_h + gap_y);
		this->rename_keys_.push_back(RenameKey{
			"SPC",
			"SPC",
			labrador::RectangleF(53.0f, util_y, 71.0f, key_h),
		});
		this->rename_keys_.push_back(RenameKey{
			"DEL",
			"DEL",
			labrador::RectangleF(127.0f, util_y, 71.0f, key_h),
		});
		this->rename_keys_.push_back(RenameKey{
			"CLR",
			"CLR",
			labrador::RectangleF(201.0f, util_y, 71.0f, key_h),
		});
	}

	world::CustomDeck* DeckBuilderState::current_deck() noexcept
	{
		if (this->session_ == nullptr ||
			this->selected_slot_ >= this->session_->save.custom_decks.size())
		{
			return nullptr;
		}
		return &this->session_->save.custom_decks[this->selected_slot_];
	}

	const world::CustomDeck* DeckBuilderState::current_deck() const noexcept
	{
		if (this->session_ == nullptr ||
			this->selected_slot_ >= this->session_->save.custom_decks.size())
		{
			return nullptr;
		}
		return &this->session_->save.custom_decks[this->selected_slot_];
	}

	int DeckBuilderState::count_in_deck(const std::string& card_id) const noexcept
	{
		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return 0;
		}
		int total = 0;
		for (const world::DeckEntry& entry : deck->entries)
		{
			if (entry.card_id == card_id && entry.count > 0)
			{
				total += entry.count;
			}
		}
		return total;
	}

	int DeckBuilderState::count_in_sideboard(const std::string& card_id) const noexcept
	{
		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return 0;
		}
		int total = 0;
		for (const world::DeckEntry& entry : deck->sideboard)
		{
			if (entry.card_id == card_id && entry.count > 0)
			{
				total += entry.count;
			}
		}
		return total;
	}

	const world::DeckUpgradeSuggestion* DeckBuilderState::find_upgrade_suggestion(
		const std::string& card_id) const noexcept
	{
		for (const world::DeckUpgradeSuggestion& s : this->upgrade_suggestions_)
		{
			if (s.add_card_id == card_id)
			{
				return &s;
			}
		}
		return nullptr;
	}

	void DeckBuilderState::rebuild_deck_stats()
	{
		this->land_count_ = 0;
		this->creature_count_ = 0;
		this->spell_count_ = 0;
		this->total_count_ = 0;
		this->sideboard_count_ = 0;
		this->upgrade_suggestions_.clear();

		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			this->validation_ = world::DeckValidationResult{ false, 0, "No deck slot", 0 };
			this->format_legalities_ = {};
			this->combined_modifier_legality_ = world::ModifierLegalityResult{};
			this->pauper_legality_ = world::ModifierLegalityResult{};
			this->singleton_legality_ = world::ModifierLegalityResult{};
			this->deck_stats_ = world::DeckStats{};
			return;
		}

		this->validation_ = world::validate_custom_deck(
			*deck, this->session_->save, this->session_->pack);
		for (std::size_t i = 0; i < k_deck_format_flags.size(); ++i)
		{
			this->format_legalities_[i] = world::validate_deck_for_modifiers(
				deck->entries,
				deck->sideboard,
				this->session_->pack,
				rules::ModifierFlags{ rules::ModifierFlags::mask(k_deck_format_flags[i]) });
		}
		this->pauper_legality_ = this->format_legalities_[0];
		this->singleton_legality_ = this->format_legalities_[1];
		this->combined_modifier_legality_ = this->active_modifier_flags_.empty()
			? world::ModifierLegalityResult{}
			: world::validate_deck_for_modifiers(
				deck->entries, deck->sideboard, this->session_->pack, this->active_modifier_flags_);
		this->deck_stats_ = world::compute_deck_stats(*deck, this->session_->pack);
		this->upgrade_suggestions_ = world::suggest_deck_upgrades(
			*deck,
			this->session_->save,
			this->session_->pack,
			std::max<std::size_t>(12u, this->session_->pack.cards.size()));

		this->total_count_ = this->deck_stats_.total_cards;
		this->sideboard_count_ = this->deck_stats_.sideboard_cards;
		this->land_count_ = this->deck_stats_.lands;
		this->creature_count_ = this->deck_stats_.creatures;
		this->spell_count_ = this->deck_stats_.spells + this->deck_stats_.supports;
		if (this->stats_modal_open_ && this->stats_modal_tab_ == 1)
		{
			this->rebuild_goldfish_odds();
		}
	}

	void DeckBuilderState::toggle_modifier_flag(rules::ModifierFlag flag)
	{
		const bool had_pauper = this->active_modifier_flags_.has(rules::ModifierFlag::pauper);
		const bool had_peasant = this->active_modifier_flags_.has(rules::ModifierFlag::peasant);
		this->active_modifier_flags_ = world::toggle_modifier_flag(this->active_modifier_flags_, flag);
		this->rebuild_deck_stats();
		this->session_->audio.play_sfx(SfxId::ui_tap);

		const world::ModifierInfo& info = world::modifier_flag_info(flag);
		const bool now_on = this->active_modifier_flags_.has(flag);
		if (!now_on)
		{
			this->show_toast("Cleared " + info.label, 1.4f);
			return;
		}
		if (flag == rules::ModifierFlag::pauper && had_peasant)
		{
			this->show_toast("Pauper ON (Peasant cleared)", 1.9f);
			return;
		}
		if (flag == rules::ModifierFlag::peasant && had_pauper)
		{
			this->show_toast("Peasant ON (Pauper cleared)", 1.9f);
			return;
		}
		const world::ModifierLegalityResult& check = this->combined_modifier_legality_;
		if (check.legal)
		{
			this->show_toast(world::format_modifiers_short(this->active_modifier_flags_) + ": OK", 1.5f);
		}
		else
		{
			this->show_toast(info.label + ": NO (" + std::to_string(check.offending_count) + " issue)", 2.0f);
		}
	}

	void DeckBuilderState::open_stats_modal(int initial_tab)
	{
		this->stats_modal_tab_ = std::clamp(initial_tab, 0, 1);
		this->stats_modal_focus_ = 3;
		this->stats_modal_open_ = true;
		if (this->stats_modal_tab_ == 1)
		{
			this->rebuild_goldfish_odds();
			if (this->total_count_ >= 7 && this->goldfish_hand_.empty())
			{
				this->goldfish_deal_new_hand(false);
			}
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(
			this->stats_modal_tab_ == 1 ? "Goldfish lab opened" : "Deck Stats opened",
			false);
	}

	void DeckBuilderState::reset_goldfish_state()
	{
		this->goldfish_hand_num_ = 0;
		this->goldfish_mulligans_ = 0;
		this->goldfish_kept_ = false;
		this->goldfish_turn_ = 0;
		this->goldfish_library_.clear();
		this->goldfish_hand_.clear();
		this->goldfish_bottom_marks_.clear();
		this->goldfish_lands_in_play_ = 0;
		this->goldfish_creatures_played_ = 0;
		this->goldfish_spells_played_ = 0;
		this->goldfish_turn_logs_ = {};
		this->goldfish_odds_keep_pct_ = 0;
		this->goldfish_odds_screw_pct_ = 0;
		this->goldfish_odds_flood_pct_ = 0;
		this->goldfish_odds_t3_3lands_pct_ = 0;
		this->goldfish_odds_t3_lands_tenths_ = 0;
	}

	void DeckBuilderState::sync_goldfish_after_deck_change()
	{
		this->reset_goldfish_state();
		if (this->stats_modal_open_ && this->stats_modal_tab_ == 1)
		{
			if (this->stats_modal_focus_ >= 5 && this->stats_modal_focus_ <= 11)
			{
				this->stats_modal_focus_ = 3;
			}
			if (this->total_count_ >= 7)
			{
				this->goldfish_deal_new_hand(false);
			}
			else
			{
				this->rebuild_goldfish_odds();
			}
		}
	}

	void DeckBuilderState::rebuild_goldfish_odds()
	{
		this->goldfish_odds_keep_pct_ = 0;
		this->goldfish_odds_screw_pct_ = 0;
		this->goldfish_odds_flood_pct_ = 0;
		this->goldfish_odds_t3_3lands_pct_ = 0;
		this->goldfish_odds_t3_lands_tenths_ = 0;

		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		std::vector<std::string> base = expand_custom_deck_cards(*deck);
		if (base.size() < 7u)
		{
			return;
		}

		const int trials = 100;
		int keep_count = 0;
		int screw_count = 0;
		int flood_count = 0;
		int t3_3plus = 0;
		int t3_lands_sum = 0;

		for (int t = 0; t < trials; ++t)
		{
			std::vector<std::string> sim = base;
			shuffle_ids_det(sim, this->goldfish_seed_ + static_cast<std::uint64_t>(t) * 131ULL + 17ULL);
			int opening_lands = 0;
			for (std::size_t i = 0; i < 7u; ++i)
			{
				const rules::CardDef* def = world::find_card(this->session_->pack, sim[i]);
				if (def != nullptr && def->type == rules::CardType::land)
				{
					++opening_lands;
				}
			}
			if (opening_lands <= 1) ++screw_count;
			else if (opening_lands >= 6) ++flood_count;
			else ++keep_count;

			// On the play draws 2 extra cards by Turn 3 (total 9 cards seen); on draw sees 10.
			const std::size_t seen = std::min(sim.size(), static_cast<std::size_t>(this->goldfish_on_draw_ ? 10 : 9));
			int lands_seen = 0;
			for (std::size_t i = 0; i < seen; ++i)
			{
				const rules::CardDef* def = world::find_card(this->session_->pack, sim[i]);
				if (def != nullptr && def->type == rules::CardType::land)
				{
					++lands_seen;
				}
			}
			const int t3_lands = std::min(3, lands_seen);
			t3_lands_sum += t3_lands;
			if (t3_lands >= 3)
			{
				++t3_3plus;
			}
		}

		this->goldfish_odds_keep_pct_ = keep_count;
		this->goldfish_odds_screw_pct_ = screw_count;
		this->goldfish_odds_flood_pct_ = flood_count;
		this->goldfish_odds_t3_3lands_pct_ = t3_3plus;
		this->goldfish_odds_t3_lands_tenths_ = (t3_lands_sum * 10) / trials;
	}

	void DeckBuilderState::goldfish_deal_new_hand(bool advance_seed)
	{
		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			this->reset_goldfish_state();
			return;
		}
		std::vector<std::string> cards = expand_custom_deck_cards(*deck);
		if (cards.size() < 7u)
		{
			this->reset_goldfish_state();
			this->rebuild_goldfish_odds();
			return;
		}
		if (advance_seed)
		{
			this->goldfish_seed_ += 0x9E37ULL;
		}
		this->goldfish_hand_num_ += 1;
		this->goldfish_mulligans_ = 0;
		this->goldfish_kept_ = false;
		this->goldfish_turn_ = 0;
		this->goldfish_lands_in_play_ = 0;
		this->goldfish_creatures_played_ = 0;
		this->goldfish_spells_played_ = 0;
		this->goldfish_turn_logs_ = {};

		shuffle_ids_det(cards, this->goldfish_seed_);
		this->goldfish_hand_.assign(cards.begin(), cards.begin() + 7);
		this->goldfish_library_.assign(cards.begin() + 7, cards.end());
		this->goldfish_bottom_marks_.assign(this->goldfish_hand_.size(), false);
		this->rebuild_goldfish_odds();
	}

	void DeckBuilderState::goldfish_mulligan()
	{
		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		std::vector<std::string> cards = expand_custom_deck_cards(*deck);
		if (this->total_count_ < 7 || cards.size() < 7u)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Need 7+ cards to mulligan", 1.6f);
			return;
		}
		if (this->goldfish_kept_)
		{
			this->goldfish_deal_new_hand(true);
			this->session_->audio.play_sfx(SfxId::card_flip);
			return;
		}
		if (this->goldfish_mulligans_ >= 6)
		{
			return;
		}
		this->goldfish_mulligans_ = std::min(6, this->goldfish_mulligans_ + 1);
		this->goldfish_turn_ = 0;
		this->goldfish_turn_logs_ = {};
		const std::uint64_t mull_seed =
			this->goldfish_seed_ + static_cast<std::uint64_t>(this->goldfish_mulligans_) * 0x517CC1B7ULL;
		shuffle_ids_det(cards, mull_seed);
		this->goldfish_hand_.assign(cards.begin(), cards.begin() + 7);
		this->goldfish_library_.assign(cards.begin() + 7, cards.end());
		this->goldfish_bottom_marks_.assign(this->goldfish_hand_.size(), false);
		this->session_->audio.play_sfx(SfxId::card_flip);
	}

	void DeckBuilderState::goldfish_toggle_bottom_index(std::size_t hand_index)
	{
		if (this->goldfish_kept_ || this->goldfish_mulligans_ <= 0 ||
			hand_index >= this->goldfish_hand_.size())
		{
			return;
		}
		if (this->goldfish_bottom_marks_.size() != this->goldfish_hand_.size())
		{
			this->goldfish_bottom_marks_.assign(this->goldfish_hand_.size(), false);
		}
		if (this->goldfish_bottom_marks_[hand_index])
		{
			this->goldfish_bottom_marks_[hand_index] = false;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.5f);
			return;
		}
		int marked = 0;
		for (const bool b : this->goldfish_bottom_marks_)
		{
			if (b) ++marked;
		}
		if (marked >= this->goldfish_mulligans_)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Already marked " + std::to_string(this->goldfish_mulligans_) + " to bottom", 1.4f);
			return;
		}
		this->goldfish_bottom_marks_[hand_index] = true;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.65f);
	}

	void DeckBuilderState::goldfish_keep_hand()
	{
		if (this->total_count_ < 7 || this->goldfish_kept_ || this->goldfish_hand_.empty())
		{
			return;
		}
		if (this->goldfish_bottom_marks_.size() != this->goldfish_hand_.size())
		{
			this->goldfish_bottom_marks_.assign(this->goldfish_hand_.size(), false);
		}
		int need = std::min(this->goldfish_mulligans_, static_cast<int>(this->goldfish_hand_.size()));
		int marked = 0;
		for (const bool b : this->goldfish_bottom_marks_)
		{
			if (b) ++marked;
		}

		// Auto-select remaining bottom picks (London Mulligan heuristic: trim >3 lands or highest MV).
		while (marked < need)
		{
			int land_kept = 0;
			for (std::size_t i = 0; i < this->goldfish_hand_.size(); ++i)
			{
				if (this->goldfish_bottom_marks_[i]) continue;
				const rules::CardDef* def = world::find_card(this->session_->pack, this->goldfish_hand_[i]);
				if (def != nullptr && def->type == rules::CardType::land) ++land_kept;
			}
			std::size_t pick = this->goldfish_hand_.size();
			int worst_score = -1000;
			for (std::size_t i = 0; i < this->goldfish_hand_.size(); ++i)
			{
				if (this->goldfish_bottom_marks_[i]) continue;
				const rules::CardDef* def = world::find_card(this->session_->pack, this->goldfish_hand_[i]);
				int score = 0;
				if (def != nullptr && def->type == rules::CardType::land)
				{
					score = (land_kept > 3) ? 90 : ((land_kept <= 2) ? -50 : 10);
				}
				else if (def != nullptr)
				{
					score = def->cost.total() * 10 + (def->type == rules::CardType::creature ? 0 : 2);
				}
				if (score > worst_score)
				{
					worst_score = score;
					pick = i;
				}
			}
			if (pick >= this->goldfish_hand_.size())
			{
				break;
			}
			this->goldfish_bottom_marks_[pick] = true;
			++marked;
		}

		std::vector<std::string> kept_hand;
		for (std::size_t i = 0; i < this->goldfish_hand_.size(); ++i)
		{
			if (this->goldfish_bottom_marks_[i])
			{
				this->goldfish_library_.push_back(this->goldfish_hand_[i]);
			}
			else
			{
				kept_hand.push_back(this->goldfish_hand_[i]);
			}
		}
		this->goldfish_hand_ = std::move(kept_hand);
		this->goldfish_bottom_marks_.assign(this->goldfish_hand_.size(), false);
		this->goldfish_kept_ = true;
		this->goldfish_turn_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void DeckBuilderState::goldfish_step_turn()
	{
		if (this->total_count_ < 7)
		{
			return;
		}
		if (!this->goldfish_kept_)
		{
			this->goldfish_keep_hand();
			return;
		}
		if (this->goldfish_turn_ >= 3)
		{
			this->goldfish_deal_new_hand(true);
			this->session_->audio.play_sfx(SfxId::card_flip);
			return;
		}

		this->goldfish_turn_ += 1;
		const int t = this->goldfish_turn_;
		std::string drawn_name;
		if ((t > 1 || this->goldfish_on_draw_) && !this->goldfish_library_.empty())
		{
			std::string drawn = std::move(this->goldfish_library_.front());
			this->goldfish_library_.erase(this->goldfish_library_.begin());
			const rules::CardDef* ddef = world::find_card(this->session_->pack, drawn);
			drawn_name = (ddef != nullptr) ? ddef->name : drawn;
			this->goldfish_hand_.push_back(std::move(drawn));
		}

		// Play 1 land if available (prefer basic lands or any land).
		std::string played_land_name;
		for (std::size_t i = 0; i < this->goldfish_hand_.size(); ++i)
		{
			const rules::CardDef* def = world::find_card(this->session_->pack, this->goldfish_hand_[i]);
			if (def != nullptr && def->type == rules::CardType::land)
			{
				played_land_name = def->name;
				this->goldfish_hand_.erase(this->goldfish_hand_.begin() + static_cast<std::ptrdiff_t>(i));
				this->goldfish_lands_in_play_ += 1;
				break;
			}
		}

		// Greedily cast curve-fitting non-land spells within total mana available.
		int avail_mana = this->goldfish_lands_in_play_;
		std::vector<std::string> casts;
		while (avail_mana >= 0)
		{
			std::size_t best_idx = this->goldfish_hand_.size();
			int best_score = -1;
			int best_cost = 0;
			for (std::size_t i = 0; i < this->goldfish_hand_.size(); ++i)
			{
				const rules::CardDef* def = world::find_card(this->session_->pack, this->goldfish_hand_[i]);
				if (def == nullptr || def->type == rules::CardType::land)
				{
					continue;
				}
				const int mv = def->cost.total();
				if (mv > avail_mana)
				{
					continue;
				}
				const int score = mv * 10 + (def->type == rules::CardType::creature ? 5 : 1);
				if (score > best_score)
				{
					best_score = score;
					best_idx = i;
					best_cost = mv;
				}
			}
			if (best_idx >= this->goldfish_hand_.size())
			{
				break;
			}
			const rules::CardDef* chosen = world::find_card(this->session_->pack, this->goldfish_hand_[best_idx]);
			if (chosen != nullptr)
			{
				if (chosen->type == rules::CardType::creature) this->goldfish_creatures_played_ += 1;
				else this->goldfish_spells_played_ += 1;
				casts.push_back(chosen->name);
			}
			this->goldfish_hand_.erase(this->goldfish_hand_.begin() + static_cast<std::ptrdiff_t>(best_idx));
			avail_mana -= best_cost;
		}

		this->goldfish_bottom_marks_.assign(this->goldfish_hand_.size(), false);

		std::string line = "T" + std::to_string(t) + ": ";
		if (!played_land_name.empty())
		{
			line += "L" + std::to_string(this->goldfish_lands_in_play_);
		}
		else
		{
			line += "Miss(L" + std::to_string(this->goldfish_lands_in_play_) + ")";
		}
		if (!casts.empty())
		{
			line += " | " + casts.front();
			if (casts.size() > 1u)
			{
				line += " +" + std::to_string(casts.size() - 1u);
			}
		}
		else
		{
			line += " | Pass";
		}
		if (!drawn_name.empty() && casts.empty() && played_land_name.empty())
		{
			line += " (drw " + drawn_name + ")";
		}
		this->goldfish_turn_logs_[static_cast<std::size_t>(t - 1)] = std::move(line);
		this->session_->audio.play_sfx(SfxId::card_flip);
	}

	void DeckBuilderState::rebuild_filtered_cards()
	{
		this->filtered_card_ids_.clear();
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;

		std::vector<const rules::CardDef*> matches;
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.is_token)
			{
				continue;
			}
			if (this->mode_ == ListMode::deck)
			{
				if (this->count_in_deck(card.id) <= 0)
				{
					continue;
				}
			}
			else if (this->mode_ == ListMode::sideboard)
			{
				const bool in_sb = (this->count_in_sideboard(card.id) > 0);
				const bool is_land = world::is_unlimited_land(card);
				const int owned = is_land
					? 0
					: world::owned_card_count(save, pack, card.id);
				if (this->filter_.ownership == OwnershipFilter::owned &&
					!in_sb && !is_land && owned <= 0)
				{
					continue;
				}
				if (this->filter_.ownership == OwnershipFilter::missing &&
					(in_sb || is_land || owned > 0))
				{
					continue;
				}
			}
			else
			{
				const bool is_land = world::is_unlimited_land(card);
				const int owned = is_land
					? 0
					: world::owned_card_count(save, pack, card.id);
				if (this->filter_.ownership == OwnershipFilter::owned &&
					!is_land && owned <= 0)
				{
					continue;
				}
				if (this->filter_.ownership == OwnershipFilter::missing &&
					(is_land || owned > 0))
				{
					continue;
				}
			}

			if (!card_matches_facets(card, this->filter_))
			{
				continue;
			}

			matches.push_back(&card);
		}

		std::sort(matches.begin(), matches.end(),
			[this](const rules::CardDef* a, const rules::CardDef* b)
			{
				if (this->upgrade_sort_)
				{
					const world::DeckUpgradeSuggestion* ua = this->find_upgrade_suggestion(a->id);
					const world::DeckUpgradeSuggestion* ub = this->find_upgrade_suggestion(b->id);
					if ((ua != nullptr) != (ub != nullptr))
					{
						return ua != nullptr;
					}
					if (ua != nullptr && ub != nullptr && ua->score_delta != ub->score_delta)
					{
						return ua->score_delta > ub->score_delta;
					}
				}
				else if (this->mode_ == ListMode::sideboard)
				{
					const bool a_sb = (this->count_in_sideboard(a->id) > 0);
					const bool b_sb = (this->count_in_sideboard(b->id) > 0);
					if (a_sb != b_sb)
					{
						return a_sb;
					}
				}
				const bool a_land = (a->type == rules::CardType::land);
				const bool b_land = (b->type == rules::CardType::land);
				if (a_land != b_land)
				{
					return !a_land;
				}
				if (!a_land)
				{
					const int ca = a->cost.total();
					const int cb = b->cost.total();
					if (ca != cb) return ca < cb;
				}
				const int col_a = card_primary_color_index(*a);
				const int col_b = card_primary_color_index(*b);
				if (col_a != col_b) return col_a < col_b;
				return a->name < b->name;
			});

		this->filtered_card_ids_.reserve(matches.size());
		for (const rules::CardDef* card : matches)
		{
			this->filtered_card_ids_.push_back(card->id);
		}
		this->clamp_page();
	}

	std::size_t DeckBuilderState::total_pages() const noexcept
	{
		if (this->filtered_card_ids_.empty())
		{
			return 1;
		}
		return (this->filtered_card_ids_.size() + rows_per_page - 1) / rows_per_page;
	}

	void DeckBuilderState::clamp_page()
	{
		const std::size_t pages = this->total_pages();
		if (this->page_ >= pages)
		{
			this->page_ = pages - 1;
		}
	}

	void DeckBuilderState::clamp_list_focus_after_removal(std::size_t prev_vis_rows) noexcept
	{
		const bool was_on_row = (this->list_focus_ < prev_vis_rows);
		const std::size_t new_start = this->page_ * rows_per_page;
		const std::size_t new_vis_rows = (this->filtered_card_ids_.size() > new_start)
			? std::min(rows_per_page, this->filtered_card_ids_.size() - new_start)
			: 0;
		if (was_on_row)
		{
			this->list_focus_ = (new_vis_rows > 0)
				? std::min(this->list_focus_, new_vis_rows - 1)
				: 0;
		}
		else
		{
			this->list_focus_ = new_vis_rows;
		}
	}

	void DeckBuilderState::select_slot(std::size_t slot_index)
	{
		if (slot_index >= this->session_->save.custom_decks.size() ||
			slot_index == this->selected_slot_)
		{
			return;
		}
		this->selected_slot_ = slot_index;
		this->page_ = 0;
		this->list_focus_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->sync_goldfish_after_deck_change();
		if (const world::CustomDeck* deck = this->current_deck())
		{
			this->session_->announce_accessibility(
				"Slot " + std::to_string(this->selected_slot_ + 1) +
				" of " + std::to_string(this->session_->save.custom_decks.size()) +
				", " + deck->name,
				false);
		}
	}

	void DeckBuilderState::step_slot(int delta)
	{
		const std::size_t slot_count = this->session_->save.custom_decks.size();
		if (slot_count <= 1)
		{
			return;
		}
		const int n = static_cast<int>(slot_count);
		const int next = ((static_cast<int>(this->selected_slot_) + delta) % n + n) % n;
		this->select_slot(static_cast<std::size_t>(next));
	}

	void DeckBuilderState::try_activate_selected_slot()
	{
		const int slot_int = static_cast<int>(this->selected_slot_);
		if (this->session_->save.active_deck_slot == slot_int)
		{
			return;
		}
		this->rebuild_deck_stats();
		if (!this->validation_.valid)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(
				this->validation_.error.empty()
					? "Deck is not legal"
					: this->validation_.error,
				2.4f);
			return;
		}
		this->session_->save.active_deck_slot = slot_int;
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Active deck updated!", 1.4f);
	}

	void DeckBuilderState::add_card(const std::string& card_id)
	{
		world::CustomDeck* deck = this->current_deck();
		const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
		if (deck == nullptr || card == nullptr)
		{
			return;
		}
		const int max_deck_cards = world::max_total_deck_cards(this->session_->pack);
		if (this->total_count_ >= max_deck_cards)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(
				"Deck full (" + std::to_string(max_deck_cards) + "/" +
				std::to_string(max_deck_cards) + ")");
			return;
		}

		const int in_deck = this->count_in_deck(card_id);
		const int in_sb = this->count_in_sideboard(card_id);
		const bool is_land = world::is_unlimited_land(*card);
		if (is_land)
		{
			if (in_deck >= max_basic_land_copies)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Max 99 copies of a land");
				return;
			}
		}
		else
		{
			const int max_copies = std::max(1, this->session_->pack.max_copies_per_card);
			const int owned = world::owned_card_count(
				this->session_->save, this->session_->pack, card_id);
			const int limit = std::min(owned, max_copies);
			if (in_deck + in_sb >= limit)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				if (owned == 0)
				{
					const int price = world::single_card_price(this->session_->pack, *card);
					if (price > 0)
					{
						this->show_toast(
							"Unowned (" + std::to_string(price) + " " +
							this->session_->pack.currency_name + " in Shop)",
							2.2f);
					}
					else
					{
						this->show_toast("Unowned (not sold as single)", 2.0f);
					}
				}
				else if (in_sb > 0)
				{
					this->show_toast(
						"Joint cap " + std::to_string(limit) + " (SB: " + std::to_string(in_sb) + ")",
						2.0f);
				}
				else if (owned < max_copies)
				{
					this->show_toast("Own only " + std::to_string(owned));
				}
				else
				{
					this->show_toast("Max " + std::to_string(max_copies) + " copies");
				}
				return;
			}
		}

		bool updated = false;
		for (world::DeckEntry& entry : deck->entries)
		{
			if (entry.card_id == card_id)
			{
				entry.count += 1;
				updated = true;
				break;
			}
		}
		if (!updated)
		{
			deck->entries.push_back(world::DeckEntry{ card_id, 1 });
		}

		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.85f);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->sync_goldfish_after_deck_change();
	}

	void DeckBuilderState::remove_card(const std::string& card_id)
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		const std::size_t prev_start = this->page_ * rows_per_page;
		const std::size_t prev_vis_rows = (this->filtered_card_ids_.size() > prev_start)
			? std::min(rows_per_page, this->filtered_card_ids_.size() - prev_start)
			: 0;
		bool changed = false;
		for (auto it = deck->entries.begin(); it != deck->entries.end(); ++it)
		{
			if (it->card_id != card_id)
			{
				continue;
			}
			it->count -= 1;
			if (it->count <= 0)
			{
				deck->entries.erase(it);
			}
			changed = true;
			break;
		}
		if (!changed)
		{
			return;
		}

		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_back, 0.75f);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->clamp_list_focus_after_removal(prev_vis_rows);
		this->sync_goldfish_after_deck_change();
	}

	void DeckBuilderState::add_sideboard_card(const std::string& card_id)
	{
		world::CustomDeck* deck = this->current_deck();
		const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
		if (deck == nullptr || card == nullptr)
		{
			return;
		}
		if (this->sideboard_count_ >= static_cast<int>(world::max_sideboard_cards))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(
				"Sideboard full (" + std::to_string(world::max_sideboard_cards) + "/" +
				std::to_string(world::max_sideboard_cards) + ")");
			return;
		}

		const int in_main = this->count_in_deck(card_id);
		const int in_sb = this->count_in_sideboard(card_id);
		const bool is_land = world::is_unlimited_land(*card);
		if (is_land)
		{
			if (in_sb >= max_basic_land_copies)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Max 99 copies of a land");
				return;
			}
		}
		else
		{
			const int max_copies = std::max(1, this->session_->pack.max_copies_per_card);
			const int owned = world::owned_card_count(
				this->session_->save, this->session_->pack, card_id);
			const int limit = std::min(owned, max_copies);
			if (in_main + in_sb >= limit)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				if (owned == 0)
				{
					const int price = world::single_card_price(this->session_->pack, *card);
					if (price > 0)
					{
						this->show_toast(
							"Unowned (" + std::to_string(price) + " " +
							this->session_->pack.currency_name + " in Shop)",
							2.2f);
					}
					else
					{
						this->show_toast("Unowned (not sold as single)", 2.0f);
					}
				}
				else if (in_main > 0)
				{
					this->show_toast(
						"Joint cap " + std::to_string(limit) + " (Main: " + std::to_string(in_main) + ")",
						2.0f);
				}
				else if (owned < max_copies)
				{
					this->show_toast("Own only " + std::to_string(owned));
				}
				else
				{
					this->show_toast("Max " + std::to_string(max_copies) + " copies");
				}
				return;
			}
		}

		bool updated = false;
		for (world::DeckEntry& entry : deck->sideboard)
		{
			if (entry.card_id == card_id)
			{
				entry.count += 1;
				updated = true;
				break;
			}
		}
		if (!updated)
		{
			deck->sideboard.push_back(world::DeckEntry{ card_id, 1 });
		}

		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.85f);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::remove_sideboard_card(const std::string& card_id)
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		const std::size_t prev_start = this->page_ * rows_per_page;
		const std::size_t prev_vis_rows = (this->filtered_card_ids_.size() > prev_start)
			? std::min(rows_per_page, this->filtered_card_ids_.size() - prev_start)
			: 0;
		bool changed = false;
		for (auto it = deck->sideboard.begin(); it != deck->sideboard.end(); ++it)
		{
			if (it->card_id != card_id)
			{
				continue;
			}
			it->count -= 1;
			if (it->count <= 0)
			{
				deck->sideboard.erase(it);
			}
			changed = true;
			break;
		}
		if (!changed)
		{
			return;
		}

		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_back, 0.75f);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->clamp_list_focus_after_removal(prev_vis_rows);
	}

	void DeckBuilderState::toggle_upgrade_sort()
	{
		this->upgrade_sort_ = !this->upgrade_sort_;
		this->page_ = 0;
		this->list_focus_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (this->upgrade_sort_ && this->mode_ == ListMode::deck)
		{
			this->mode_ = ListMode::collection;
		}
		this->rebuild_filtered_cards();
		if (this->upgrade_sort_)
		{
			if (this->upgrade_suggestions_.empty())
			{
				this->show_toast("No owned upgrades right now", 1.8f);
			}
			else
			{
				this->show_toast(
					std::to_string(this->upgrade_suggestions_.size()) + " upgrade(s) pinned first",
					1.8f);
			}
		}
	}

	void DeckBuilderState::set_mode(ListMode mode)
	{
		if (this->mode_ == mode)
		{
			return;
		}
		this->mode_ = mode;
		this->page_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::clear_color_filter()
	{
		if (this->filter_.color_mask == 0u)
		{
			return;
		}
		this->filter_.color_mask = 0u;
		this->page_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::toggle_color_bit(std::uint8_t bit)
	{
		this->filter_.color_mask ^= bit;
		this->page_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::toggle_mv_bucket(int bucket)
	{
		this->filter_.toggle_mv(bucket);
		this->page_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->rebuild_filtered_cards();
	}

	CardFilterSheetOptions DeckBuilderState::filter_sheet_options() const noexcept
	{
		return CardFilterSheetOptions{
			true,
			OwnershipFilter::owned,
			"FILTER CARDS",
		};
	}

	void DeckBuilderState::open_filter_sheet()
	{
		this->filter_sheet_.open(this->session_->pack, this->filter_sheet_options());
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility("Filter cards sheet opened", false);
	}

	void DeckBuilderState::on_filter_changed()
	{
		if (this->mode_ == ListMode::deck && this->filter_.ownership != OwnershipFilter::owned)
		{
			this->mode_ = ListMode::collection;
		}
		this->page_ = 0;
		this->list_focus_ = 0;
		this->rebuild_filtered_cards();
	}

	void DeckBuilderState::step_page(int delta)
	{
		const std::size_t pages = this->total_pages();
		if (pages <= 1)
		{
			return;
		}
		int next = static_cast<int>(this->page_) + delta;
		const int max_idx = static_cast<int>(pages) - 1;
		next = std::clamp(next, 0, max_idx);
		if (static_cast<std::size_t>(next) != this->page_)
		{
			this->page_ = static_cast<std::size_t>(next);
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.7f);
		}
	}

	void DeckBuilderState::open_rename_modal()
	{
		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		this->rename_draft_ = truncate_utf8_code_points(deck->name, max_deck_name_chars);
		this->cursor_timer_ = 0.0f;
		this->rename_focus_ = 0;
		this->rename_open_ = true;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility("Rename Deck modal opened", false);
	}

	void DeckBuilderState::close_rename_modal()
	{
		this->rename_open_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
	}

	void DeckBuilderState::confirm_rename()
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			this->rename_open_ = false;
			return;
		}
		const std::string trimmed = trim_utf8(this->rename_draft_);
		if (trimmed.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Name cannot be empty");
			return;
		}
		deck->name = truncate_utf8_code_points(trimmed, max_deck_name_chars);
		this->session_->persist_save();
		this->rename_open_ = false;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Deck renamed!", 1.2f);
	}

	void DeckBuilderState::handle_rename_tap(const labrador::Vector2F& pos)
	{
		if (contains(rename_cancel_btn, pos))
		{
			this->close_rename_modal();
			return;
		}
		if (contains(rename_save_btn, pos))
		{
			this->confirm_rename();
			return;
		}

		for (std::size_t i = 0; i < name_presets.size(); ++i)
		{
			if (contains(preset_pill_rect(i), pos))
			{
				this->rename_draft_ = truncate_utf8_code_points(name_presets[i], max_deck_name_chars);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
		}

		for (const RenameKey& key : this->rename_keys_)
		{
			if (!contains(key.rect, pos))
			{
				continue;
			}
			if (key.token == "CLR")
			{
				this->rename_draft_.clear();
				this->session_->audio.play_sfx(SfxId::ui_back, 0.7f);
			}
			else if (key.token == "DEL")
			{
				if (!this->rename_draft_.empty())
				{
					pop_utf8_code_point(this->rename_draft_);
				}
				this->session_->audio.play_sfx(SfxId::ui_back, 0.7f);
			}
			else if (key.token == "SPC")
			{
				if (utf8_code_point_count(this->rename_draft_) < max_deck_name_chars &&
					!this->rename_draft_.empty() &&
					this->rename_draft_.back() != ' ')
				{
					this->rename_draft_.push_back(' ');
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.65f);
				}
			}
			else if (!key.token.empty())
			{
				if (utf8_code_point_count(this->rename_draft_) < max_deck_name_chars)
				{
					this->rename_draft_.append(key.token);
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.65f);
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back, 0.6f);
					this->show_toast("Max 16 characters", 1.1f);
				}
			}
			return;
		}
	}

	void DeckBuilderState::open_inspector(const std::string& card_id)
	{
		const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
		if (card == nullptr)
		{
			return;
		}
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->inspected_card_id_ = card_id;
		this->inspector_action_focus_ = 2;
		this->inspected_wrapped_rules_ = wrap_utf8_text(
			*resources, route_accessible_font(this->session_->mono_font),
			card->rules_text, 218.0f, this->camera_.scale);
		this->inspected_wrapped_flavor_ = wrap_utf8_text(
			*resources, route_accessible_font(this->session_->small_font),
			card->flavor_text, 218.0f, this->camera_.scale);
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.8f);
		this->session_->announce_accessibility("Inspecting " + card->name, false);
	}

	void DeckBuilderState::close_inspector()
	{
		this->inspected_card_id_.reset();
		this->inspected_wrapped_rules_.clear();
		this->inspected_wrapped_flavor_.clear();
		this->session_->audio.play_sfx(SfxId::ui_back, 0.7f);
	}

	void DeckBuilderState::craft_inspected_card()
	{
		if (!this->inspected_card_id_.has_value())
		{
			return;
		}
		const world::PackData& pack = this->session_->pack;
		const std::string& cid = *this->inspected_card_id_;
		const rules::CardDef* card = world::find_card(pack, cid);
		if (card == nullptr || card->is_token || world::is_unlimited_land(*card))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Cannot craft this card");
			return;
		}
		const int cost = world::single_card_craft_cost(pack, *card);
		if (!card->purchasable_single || cost <= 0)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Card not craftable");
			return;
		}
		const int max_copies = std::max(1, pack.max_copies_per_card);
		if (world::owned_card_count(this->session_->save, pack, cid) >= max_copies)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Max copies owned");
			return;
		}
		if (this->session_->save.crafting_shards < cost)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Need " + std::to_string(cost) + " Crafting Shards");
			return;
		}
		const std::optional<int> spent =
			world::craft_single_card(this->session_->save, pack, cid);
		if (!spent.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Cannot craft card");
			return;
		}
		this->session_->persist_save();
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Crafted " + card->name + " (-" + std::to_string(*spent) + " SH)", 2.2f);
	}

	void DeckBuilderState::request_salvage_inspected_card()
	{
		if (!this->inspected_card_id_.has_value())
		{
			return;
		}
		const world::PackData& pack = this->session_->pack;
		const std::string& cid = *this->inspected_card_id_;
		const rules::CardDef* card = world::find_card(pack, cid);
		if (card == nullptr || card->is_token || world::is_unlimited_land(*card))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Cannot salvage this card");
			return;
		}
		const int owned = world::owned_card_count(this->session_->save, pack, cid);
		if (!world::can_salvage_card(this->session_->save, pack, cid))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(
				owned == 1 ? "Keep at least 1 copy" : "No owned copies to salvage");
			return;
		}
		const int coins = salvage_coin_refund(pack, card->rarity);
		const int shards = world::shard_refund_for_rarity(pack, card->rarity);
		const int used = this->count_in_deck(cid) + this->count_in_sideboard(cid);

		this->pending_salvage_card_id_ = cid;
		this->confirm_action_ = ConfirmAction::salvage_card;
		this->confirm_focus_ = 1; // default CANCEL
		this->confirm_title_ = "SALVAGE 1 COPY?";
		std::string body = card->name + "\nOwned: " + std::to_string(owned) +
			" -> " + std::to_string(owned - 1);
		body += "\nGain: +" + std::to_string(coins) + " " + pack.currency_name;
		if (shards > 0)
		{
			body += " +" + std::to_string(shards) + " Crafting Shards";
		}
		if (used >= owned)
		{
			body += "\nWarning: current deck uses " + std::to_string(used) + "!";
		}
		this->confirm_body_ = std::move(body);
		this->confirm_ok_label_ = "SALVAGE";
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(this->confirm_title_, true);
	}

	void DeckBuilderState::execute_salvage_card()
	{
		if (!this->pending_salvage_card_id_.has_value())
		{
			return;
		}
		const std::string cid = *this->pending_salvage_card_id_;
		this->pending_salvage_card_id_.reset();
		const world::PackData& pack = this->session_->pack;
		const rules::CardDef* card = world::find_card(pack, cid);
		const std::string name = card != nullptr ? card->name : cid;
		if (!world::can_salvage_card(this->session_->save, pack, cid))
		{
			const int owned = world::owned_card_count(this->session_->save, pack, cid);
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(
				(card != nullptr && !card->is_token && !world::is_unlimited_land(*card) && owned == 1)
					? "Keep at least 1 copy"
					: "Cannot salvage card");
			return;
		}
		const world::SalvageResult res =
			world::salvage_card_copies(this->session_->save, pack, cid, 1);
		if (!res.ok || res.cards_salvaged <= 0)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Cannot salvage card");
			return;
		}
		this->session_->persist_save();
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		std::string msg = "Salvaged " + name + ":";
		if (res.currency_earned > 0)
		{
			msg += " +" + std::to_string(res.currency_earned) + " " + pack.currency_name;
		}
		if (res.shards_earned > 0)
		{
			msg += " +" + std::to_string(res.shards_earned) + " SH";
		}
		this->show_toast(msg, 2.4f);
	}

	void DeckBuilderState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
		if (!text.empty() && this->session_ != nullptr)
		{
			this->session_->announce_accessibility(text, false);
		}
	}

	std::string DeckBuilderState::card_id_at(const labrador::Vector2F& pos) const
	{
		for (const LandTileLayout& tile : this->land_tiles_)
		{
			if (contains(tile.tile_rect, pos))
			{
				return tile.card_id;
			}
		}

		if (!contains(list_clip_world, pos))
		{
			return {};
		}

		const std::size_t start = this->page_ * rows_per_page;
		const std::size_t end = std::min(start + rows_per_page, this->filtered_card_ids_.size());
		for (std::size_t i = start; i < end; ++i)
		{
			const labrador::RectangleF row = list_row_rect(i - start);
			if (contains(row, pos))
			{
				return this->filtered_card_ids_[i];
			}
		}
		return {};
	}

	void DeckBuilderState::handle_long_press(const labrador::Vector2F& pos)
	{
		if (this->inspected_card_id_.has_value() || this->rename_open_ ||
			this->stats_modal_open_ || this->confirm_action_ != ConfirmAction::none ||
			this->filter_sheet_.is_open())
		{
			return;
		}
		const std::string card_id = this->card_id_at(pos);
		if (!card_id.empty())
		{
			this->open_inspector(card_id);
		}
	}

	void DeckBuilderState::apply_auto_lands()
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		const int added = world::auto_fill_lands(*deck, this->session_->save, this->session_->pack);
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		if (added > 0)
		{
			this->sync_goldfish_after_deck_change();
		}
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (added > 0)
		{
			this->show_toast("Added " + std::to_string(added) + " land(s) (" + std::to_string(this->total_count_) + ")");
		}
		else
		{
			this->show_toast("Lands already balanced (" + std::to_string(this->total_count_) + ")");
		}
	}

	void DeckBuilderState::request_auto_build()
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		if (deck->entries.empty() && deck->sideboard.empty())
		{
			this->execute_auto_build();
			return;
		}
		this->confirm_action_ = ConfirmAction::auto_build;
		this->confirm_focus_ = 1; // default CANCEL
		this->confirm_title_ = !deck->sideboard.empty()
			? "AUTO-BUILD (CLR SB)?"
			: "AUTO-BUILD DECK?";
		const std::vector<rules::ManaColor> pref = preferred_colors_from_stats(this->deck_stats_);
		if (!pref.empty())
		{
			std::string colors;
			for (std::size_t i = 0; i < pref.size(); ++i)
			{
				if (i > 0) colors.push_back('/');
				colors.push_back(rules::to_char(pref[i]));
			}
			this->confirm_body_ = "Rebuild slot using owned " + colors +
				" cards (falls back if scarce)?";
		}
		else
		{
			this->confirm_body_ = "Rebuild this slot from your strongest owned cards?";
		}
		if (!deck->sideboard.empty())
		{
			this->confirm_body_ += "\nSideboard (" + std::to_string(this->sideboard_count_) +
				") will be cleared.";
		}
		this->confirm_ok_label_ = "BUILD";
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(this->confirm_title_, true);
	}

	void DeckBuilderState::execute_auto_build()
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		const std::vector<rules::ManaColor> pref = preferred_colors_from_stats(this->deck_stats_);
		world::CustomDeck built = world::auto_build_constructed_deck(
			this->session_->save,
			this->session_->pack,
			pref,
			deck->name);
		if (built.entries.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No owned cards to auto-build", 2.2f);
			return;
		}
		deck->entries = std::move(built.entries);
		deck->sideboard.clear();
		this->page_ = 0;
		this->list_focus_ = 0;
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->sync_goldfish_after_deck_change();
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Auto-built " + std::to_string(this->total_count_) + " cards!", 2.2f);
	}

	void DeckBuilderState::request_reset_starter()
	{
		const world::CustomDeck* deck = this->current_deck();
		const world::DeckDef* starter =
			resolve_starter_deck_def(this->session_->save, this->session_->pack);
		if (deck == nullptr || starter == nullptr)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No starter deck available", 2.2f);
			return;
		}
		this->confirm_action_ = ConfirmAction::reset_starter;
		this->confirm_focus_ = 1; // default CANCEL
		this->confirm_title_ = "RESET TO STARTER?";
		this->confirm_body_ = "Replace current slot with '" + starter->name +
			"' (clamped to owned copies)?";
		if (!deck->sideboard.empty())
		{
			this->confirm_body_ += "\nSideboard (" + std::to_string(this->sideboard_count_) +
				") will be cleared.";
		}
		this->confirm_ok_label_ = "RESET";
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(this->confirm_title_, true);
	}

	void DeckBuilderState::execute_reset_starter()
	{
		world::CustomDeck* deck = this->current_deck();
		const world::DeckDef* starter =
			resolve_starter_deck_def(this->session_->save, this->session_->pack);
		if (deck == nullptr || starter == nullptr)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No starter deck available", 2.2f);
			return;
		}
		std::map<std::string, int> desired;
		std::vector<std::string> order;
		for (const world::DeckEntry& entry : starter->entries)
		{
			if (entry.count <= 0)
			{
				continue;
			}
			const rules::CardDef* card = world::find_card(this->session_->pack, entry.card_id);
			if (card == nullptr || card->is_token)
			{
				continue;
			}
			if (desired.find(entry.card_id) == desired.end())
			{
				order.push_back(entry.card_id);
			}
			desired[entry.card_id] += entry.count;
		}
		const int max_copies = std::max(1, this->session_->pack.max_copies_per_card);
		std::vector<world::DeckEntry> entries;
		int clamped = 0;
		for (const std::string& cid : order)
		{
			const rules::CardDef* card = world::find_card(this->session_->pack, cid);
			if (card == nullptr)
			{
				continue;
			}
			const int req = desired[cid];
			const int take = world::is_unlimited_land(*card)
				? std::min(req, max_basic_land_copies)
				: std::min(req, std::min(max_copies,
					world::owned_card_count(this->session_->save, this->session_->pack, cid)));
			if (take > 0)
			{
				entries.push_back(world::DeckEntry{ cid, take });
			}
			if (take < req)
			{
				clamped += (req - take);
			}
		}
		deck->name = truncate_utf8_code_points(starter->name, max_deck_name_chars);
		deck->entries = std::move(entries);
		deck->sideboard.clear();
		this->page_ = 0;
		this->list_focus_ = 0;
		this->rebuild_deck_stats();
		this->rebuild_filtered_cards();
		this->sync_goldfish_after_deck_change();
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		std::string msg = "Reset to " + deck->name;
		if (clamped > 0)
		{
			msg += " (" + std::to_string(clamped) + " clamped)";
		}
		this->show_toast(msg, 2.4f);
	}

	void DeckBuilderState::export_deck_code()
	{
		const world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		if (deck->entries.empty() && deck->sideboard.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Deck has no exportable cards", 2.2f);
			return;
		}
		const std::string code = world::encode_deck_code(this->session_->pack, *deck);
		if (code.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Deck has no exportable cards", 2.2f);
			return;
		}
		std::string status;
		if (copy_text_to_clipboard(code, &status))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("MC2 deck code copied!", 2.4f);
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(status.empty() ? "Could not copy deck code" : status, 2.8f);
		}
	}

	void DeckBuilderState::request_import_deck_code()
	{
		if (this->current_deck() == nullptr)
		{
			return;
		}
		std::string status;
		if (!request_paste_text("Import Deck Code", "", &status))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(status.empty() ? "Import unavailable" : status, 2.8f);
			return;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		if (supports_async_modal_transfer())
		{
			this->show_toast("Paste MC1/MC2 code in dialog", 2.2f);
		}
	}

	void DeckBuilderState::apply_imported_deck_code(const std::string& raw_text)
	{
		world::CustomDeck* deck = this->current_deck();
		if (deck == nullptr)
		{
			return;
		}
		const std::string trimmed = trim_utf8(raw_text);
		if (trimmed.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No deck code pasted", 2.4f);
			return;
		}
		const world::DeckCodeImportSummary summary =
			world::import_deck_code_clamped(trimmed, this->session_->save, this->session_->pack);
		if (!summary.ok)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(
				summary.error.empty() ? "Invalid deck code" : summary.error,
				3.0f);
			return;
		}
		this->pending_import_summary_ = summary;
		this->confirm_action_ = ConfirmAction::import_deck;
		this->confirm_focus_ = 1; // default CANCEL
		this->confirm_title_ = "IMPORT DECK?";
		std::string info = "Replace slot with " +
			std::to_string(summary.total_imported) + " card(s)";
		if (summary.sideboard_imported > 0)
		{
			info += " + " + std::to_string(summary.sideboard_imported) + " SB";
		}
		info += "?";
		const std::string meta_name = trim_utf8(summary.metadata.name);
		if (!meta_name.empty())
		{
			info += "\nName: " + truncate_utf8_code_points(meta_name, max_deck_name_chars);
		}
		if (summary.clamped_copies > 0)
		{
			info += "\nClamped: " + std::to_string(summary.clamped_copies);
		}
		if (summary.missing_cards > 0)
		{
			info += "\nMissing: " + std::to_string(summary.missing_cards);
		}
		this->confirm_body_ = std::move(info);
		this->confirm_ok_label_ = "IMPORT";
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility(this->confirm_title_, true);
	}

	void DeckBuilderState::confirm_pending_action()
	{
		const ConfirmAction action = this->confirm_action_;
		this->confirm_action_ = ConfirmAction::none;
		if (action == ConfirmAction::import_deck)
		{
			world::CustomDeck* deck = this->current_deck();
			if (deck == nullptr || !this->pending_import_summary_.has_value())
			{
				this->pending_import_summary_.reset();
				return;
			}
			const world::DeckCodeImportSummary summary = std::move(*this->pending_import_summary_);
			this->pending_import_summary_.reset();

			deck->entries = summary.entries;
			deck->sideboard = summary.sideboard;
			const std::string meta_name = trim_utf8(summary.metadata.name);
			if (!meta_name.empty())
			{
				deck->name = truncate_utf8_code_points(meta_name, max_deck_name_chars);
			}
			this->page_ = 0;
			this->list_focus_ = 0;
			this->rebuild_deck_stats();
			this->rebuild_filtered_cards();
			this->sync_goldfish_after_deck_change();
			this->session_->persist_save();
			this->session_->audio.play_sfx(SfxId::ui_tap);

			std::string msg = "Imported " + std::to_string(summary.total_imported);
			if (summary.sideboard_imported > 0)
			{
				msg += " +" + std::to_string(summary.sideboard_imported) + " SB";
			}
			if (summary.clamped_copies > 0)
			{
				msg += ", " + std::to_string(summary.clamped_copies) + " clamped";
			}
			if (summary.missing_cards > 0)
			{
				msg += ", " + std::to_string(summary.missing_cards) + " missing";
			}
			this->show_toast(msg, 3.2f);
		}
		else if (action == ConfirmAction::reset_starter)
		{
			this->execute_reset_starter();
		}
		else if (action == ConfirmAction::auto_build)
		{
			this->execute_auto_build();
		}
		else if (action == ConfirmAction::salvage_card)
		{
			this->execute_salvage_card();
		}
	}

	void DeckBuilderState::cancel_pending_action()
	{
		const ConfirmAction action = this->confirm_action_;
		this->confirm_action_ = ConfirmAction::none;
		this->pending_import_summary_.reset();
		this->pending_salvage_card_id_.reset();
		this->session_->audio.play_sfx(SfxId::ui_back);
		if (action == ConfirmAction::import_deck)
		{
			this->show_toast("Deck import cancelled", 2.0f);
		}
	}

	void DeckBuilderState::draw_confirm_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		if (this->confirm_action_ == ConfirmAction::none)
		{
			return;
		}
		const PaletteColours pal = this->session_->effective_palette();
		const ConfirmModalLayout layout = confirm_modal_layout(this->view_height_);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.68f));
		draw_panel(list, layout.panel, pal.accent, pal.panel, 2.0f);
		draw_centered_text(list, resources, this->session_->mono_font,
			labrador::RectangleF(
				layout.panel.x + 8.0f, layout.panel.y + 10.0f,
				layout.panel.width - 16.0f, 20.0f),
			this->confirm_title_, pal.accent);
		const labrador::FontHandle body_font = route_accessible_font(this->session_->small_font);
		const std::string wrapped = wrap_utf8_text(
			resources, body_font,
			this->confirm_body_, layout.panel.width - 24.0f, list.camera().scale);
		draw_ui_text(list, body_font, wrapped,
			labrador::Vector2F(layout.panel.x + 12.0f, layout.panel.y + 36.0f), pal.text);
		const bool yes_enabled = this->confirm_action_ != ConfirmAction::salvage_card ||
			(this->pending_salvage_card_id_.has_value() &&
			world::can_salvage_card(
				this->session_->save, this->session_->pack, *this->pending_salvage_card_id_));
		draw_button(list, resources, this->session_->mono_font,
			layout.yes_btn, this->confirm_ok_label_, pal,
			yes_enabled, false, this->confirm_action_ == ConfirmAction::reset_starter);
		draw_button(list, resources, this->session_->mono_font,
			layout.cancel_btn, "CANCEL", pal, true, false, true);
		if (this->session_->last_ui_input().show_focus_ring())
		{
			draw_focus_ring(
				list,
				this->confirm_focus_ == 0 ? layout.yes_btn : layout.cancel_btn,
				pal,
				this->session_->save.reduce_motion ? 0.0f : this->focus_pulse_);
		}
	}

	void DeckBuilderState::handle_tap(const labrador::Vector2F& pos)
	{
		if (this->confirm_action_ != ConfirmAction::none)
		{
			const ConfirmModalLayout layout = confirm_modal_layout(this->view_height_);
			if (contains(layout.yes_btn, pos))
			{
				this->confirm_pending_action();
			}
			else if (contains(layout.cancel_btn, pos) || !contains(layout.panel, pos))
			{
				this->cancel_pending_action();
			}
			return;
		}
		if (this->inspected_card_id_.has_value())
		{
			const rules::CardDef* card =
				world::find_card(this->session_->pack, *this->inspected_card_id_);
			if (card != nullptr && !card->is_token && !world::is_unlimited_land(*card))
			{
				const InspectorActionBar bar = deck_inspector_action_bar(this->view_height_);
				if (contains(bar.craft_btn, pos))
				{
					this->craft_inspected_card();
					return;
				}
				if (contains(bar.salvage_btn, pos))
				{
					this->request_salvage_inspected_card();
					return;
				}
			}
			this->close_inspector();
			return;
		}
		if (this->filter_sheet_.is_open())
		{
			const FilterSheetAction action = this->filter_sheet_.handle_tap(
				pos, this->view_height_, this->filter_, this->filter_sheet_options());
			if (action == FilterSheetAction::changed)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.75f);
				this->on_filter_changed();
			}
			else if (action == FilterSheetAction::closed)
			{
				this->session_->audio.play_sfx(SfxId::ui_back, 0.75f);
			}
			return;
		}
		if (this->stats_modal_open_)
		{
			const float mid_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
			if (contains(offset_rect_y(stats_tab_stats_btn, mid_eh), pos))
			{
				this->stats_modal_tab_ = 0;
				this->stats_modal_focus_ = 3;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
			if (contains(offset_rect_y(stats_tab_goldfish_btn, mid_eh), pos))
			{
				this->stats_modal_tab_ = 1;
				this->stats_modal_focus_ = 3;
				this->rebuild_goldfish_odds();
				if (this->total_count_ >= 7 && this->goldfish_hand_.empty())
				{
					this->goldfish_deal_new_hand(false);
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->session_->announce_accessibility("Goldfish lab", false);
				return;
			}
			if (this->stats_modal_tab_ == 0)
			{
				for (std::size_t i = 0; i < 7; ++i)
				{
					if (contains(offset_rect_y(stats_curve_bar_hit_rect(i), mid_eh), pos))
					{
						this->toggle_mv_bucket(static_cast<int>(i));
						return;
					}
				}
				for (std::size_t i = 0; i < k_deck_format_flags.size(); ++i)
				{
					if (contains(offset_rect_y(stats_mod_chip_rect(i), mid_eh), pos))
					{
						this->toggle_modifier_flag(k_deck_format_flags[i]);
						return;
					}
				}
				if (contains(offset_rect_y(stats_auto_btn, mid_eh), pos))
				{
					this->apply_auto_lands();
				}
				else if (contains(offset_rect_y(stats_auto_build_btn, mid_eh), pos))
				{
					this->request_auto_build();
				}
				else if (contains(offset_rect_y(stats_reset_btn, mid_eh), pos))
				{
					this->request_reset_starter();
				}
				else if (contains(offset_rect_y(stats_close_btn, mid_eh), pos) ||
					!contains(offset_rect_y(stats_modal_rect, mid_eh), pos))
				{
					this->stats_modal_open_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
			}
			else
			{
				if (contains(offset_rect_y(gf_play_draw_btn, mid_eh), pos))
				{
					this->goldfish_on_draw_ = !this->goldfish_on_draw_;
					this->rebuild_goldfish_odds();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					return;
				}
				if (!this->goldfish_kept_ && this->goldfish_mulligans_ > 0)
				{
					const std::size_t vis = std::min<std::size_t>(7u, this->goldfish_hand_.size());
					for (std::size_t i = 0; i < vis; ++i)
					{
						if (contains(offset_rect_y(gf_hand_row_rect(i), mid_eh), pos))
						{
							this->goldfish_toggle_bottom_index(i);
							return;
						}
					}
				}
				if (contains(offset_rect_y(stats_auto_btn, mid_eh), pos))
				{
					if (this->total_count_ >= 7)
					{
						this->goldfish_deal_new_hand(true);
						this->session_->audio.play_sfx(SfxId::card_flip);
					}
				}
				else if (contains(offset_rect_y(stats_auto_build_btn, mid_eh), pos))
				{
					if (this->total_count_ >= 7 &&
						(this->goldfish_kept_ || this->goldfish_mulligans_ < 6))
					{
						this->goldfish_mulligan();
					}
				}
				else if (contains(offset_rect_y(stats_reset_btn, mid_eh), pos))
				{
					if (this->total_count_ >= 7)
					{
						this->goldfish_step_turn();
					}
				}
				else if (contains(offset_rect_y(stats_close_btn, mid_eh), pos) ||
					!contains(offset_rect_y(stats_modal_rect, mid_eh), pos))
				{
					this->stats_modal_open_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
			}
			return;
		}
		if (this->rename_open_)
		{
			this->handle_rename_tap(pos);
			return;
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		// Top paged slot switcher & back button.
		if (contains(top_back_btn, pos) || contains(offset_rect_y(bottom_back_btn, eh), pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(slot_prev_btn, pos))
		{
			this->step_slot(-1);
			return;
		}
		if (contains(slot_next_btn, pos))
		{
			this->step_slot(1);
			return;
		}

		// Header actions.
		if (contains(rename_btn, pos))
		{
			this->open_rename_modal();
			return;
		}
		if (contains(use_deck_btn, pos))
		{
			if (this->session_->save.active_deck_slot != static_cast<int>(this->selected_slot_))
			{
				this->try_activate_selected_slot();
			}
			return;
		}
		if (contains(export_code_btn, pos))
		{
			this->export_deck_code();
			return;
		}
		if (contains(import_code_btn, pos))
		{
			this->request_import_deck_code();
			return;
		}
		if (this->validation_.valid)
		{
			for (std::size_t i = 0; i < k_deck_format_flags.size(); ++i)
			{
				if (contains(header_mod_chip_rect(i), pos))
				{
					this->toggle_modifier_flag(k_deck_format_flags[i]);
					return;
				}
			}
		}

		// Curve panel bars (clickable MV 0..6+ filters) + buttons (STATS / AUTO-LANDS).
		for (std::size_t i = 0; i < 7; ++i)
		{
			if (contains(curve_bar_hit_rect(i), pos))
			{
				this->toggle_mv_bucket(static_cast<int>(i));
				return;
			}
		}
		if (contains(stats_open_btn, pos))
		{
			this->open_stats_modal(this->stats_modal_tab_);
			return;
		}
		if (contains(auto_lands_btn, pos))
		{
			this->apply_auto_lands();
			return;
		}
		if (contains(auto_build_btn, pos))
		{
			this->request_auto_build();
			return;
		}

		// Quick basic land strip (edits sideboard when on SIDEBOARD tab).
		for (const LandTileLayout& tile : this->land_tiles_)
		{
			if (!contains(tile.tile_rect, pos))
			{
				continue;
			}
			if (contains(tile.minus_rect, pos))
			{
				if (this->mode_ == ListMode::sideboard)
				{
					this->remove_sideboard_card(tile.card_id);
				}
				else
				{
					this->remove_card(tile.card_id);
				}
				return;
			}
			if (contains(tile.plus_rect, pos))
			{
				if (this->mode_ == ListMode::sideboard)
				{
					this->add_sideboard_card(tile.card_id);
				}
				else
				{
					this->add_card(tile.card_id);
				}
				return;
			}
			this->open_inspector(tile.card_id);
			return;
		}

		// Mode tabs & filters.
		if (contains(deck_tab_btn, pos))
		{
			this->set_mode(ListMode::deck);
			return;
		}
		if (contains(collection_tab_btn, pos))
		{
			this->set_mode(ListMode::collection);
			return;
		}
		if (contains(sideboard_tab_btn, pos))
		{
			this->set_mode(ListMode::sideboard);
			return;
		}
		if (contains(color_filter_rect(0), pos))
		{
			this->clear_color_filter();
			return;
		}
		for (std::size_t c = 0; c < 7; ++c)
		{
			if (contains(color_filter_rect(c + 1), pos))
			{
				this->toggle_color_bit(static_cast<std::uint8_t>(1u << c));
				return;
			}
		}
		if (contains(upgrade_sort_btn, pos))
		{
			this->toggle_upgrade_sort();
			return;
		}
		if (contains(filter_sheet_btn, pos))
		{
			this->open_filter_sheet();
			return;
		}

		// Paged card list rows.
		if (contains(expand_rect_h(list_clip_world, eh), pos))
		{
			const std::size_t start = this->page_ * rows_per_page;
			const std::size_t end = std::min(start + rows_per_page, this->filtered_card_ids_.size());
			for (std::size_t i = start; i < end; ++i)
			{
				const labrador::RectangleF row = list_row_rect(i - start);
				if (!contains(row, pos))
				{
					continue;
				}
				const std::string card_id = this->filtered_card_ids_[i];
				const rules::CardDef* def = world::find_card(this->session_->pack, card_id);
				const bool sb_mode = (this->mode_ == ListMode::sideboard);
				const int shown_count = sb_mode
					? this->count_in_sideboard(card_id)
					: this->count_in_deck(card_id);
				const bool unowned = def != nullptr &&
					!world::is_unlimited_land(*def) &&
					world::owned_card_count(this->session_->save, this->session_->pack, card_id) == 0;
				if (!(unowned && shown_count == 0))
				{
					if (contains(row_minus_rect(row), pos))
					{
						if (sb_mode)
						{
							this->remove_sideboard_card(card_id);
						}
						else
						{
							this->remove_card(card_id);
						}
						return;
					}
					if (contains(row_plus_rect(row), pos))
					{
						if (sb_mode)
						{
							this->add_sideboard_card(card_id);
						}
						else
						{
							this->add_card(card_id);
						}
						return;
					}
				}
				this->open_inspector(card_id);
				return;
			}
		}

		// Bottom paging bar.
		if (contains(offset_rect_y(bottom_prev_btn, eh), pos))
		{
			this->step_page(-1);
			return;
		}
		if (contains(offset_rect_y(bottom_next_btn, eh), pos))
		{
			this->step_page(1);
			return;
		}
	}

	void DeckBuilderState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->focus_pulse_ += dt;
		if (this->session_->reload_generation() != this->seen_reload_generation_)
		{
			this->seen_reload_generation_ = this->session_->reload_generation();
			this->on_pack_reloaded();
		}

		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}
		if (const std::optional<std::string> pasted = poll_pasted_text())
		{
			this->apply_imported_deck_code(*pasted);
		}
		if (this->rename_open_)
		{
			this->cursor_timer_ += dt;
		}

		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		const bool tap_only_mode = this->session_->save.tap_only_mode;
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released || ptr.right_pressed;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);
		struct FocusAnnounceGuard
		{
			DeckBuilderState* self;
			bool show_ring;
			bool active = true;
			~FocusAnnounceGuard()
			{
				if (this->active)
				{
					this->self->announce_focus_if_changed(this->show_ring);
				}
			}
		} announce_guard{ this, ui.show_focus_ring() };

		if (this->confirm_action_ != ConfirmAction::none)
		{
			if (ui.is_pressed(UiNavAction::cancel) || ptr.right_pressed)
			{
				this->cancel_pending_action();
			}
			else if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
				ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				this->confirm_focus_ = 1 - this->confirm_focus_;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (ui.is_pressed(UiNavAction::confirm) || ui.is_pressed(UiNavAction::start))
			{
				if (this->confirm_focus_ == 0)
				{
					this->confirm_pending_action();
				}
				else
				{
					this->cancel_pending_action();
				}
			}
			else if (effective_tap_released(ptr, tap_only_mode))
			{
				this->handle_tap(effective_tap_pos(ptr, tap_only_mode));
			}
			return;
		}

		if (this->inspected_card_id_.has_value())
		{
			const rules::CardDef* card =
				world::find_card(this->session_->pack, *this->inspected_card_id_);
			const bool has_actions =
				card != nullptr && !card->is_token && !world::is_unlimited_land(*card);
			if (ui.is_pressed(UiNavAction::cancel) || ptr.right_pressed)
			{
				this->close_inspector();
				return;
			}
			if (has_actions && ui.is_pressed(UiNavAction::left))
			{
				this->inspector_action_focus_ = (this->inspector_action_focus_ + 2) % 3;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (has_actions && ui.is_pressed(UiNavAction::right))
			{
				this->inspector_action_focus_ = (this->inspector_action_focus_ + 1) % 3;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (has_actions && this->inspector_action_focus_ == 0)
				{
					this->craft_inspected_card();
				}
				else if (has_actions && this->inspector_action_focus_ == 1)
				{
					this->request_salvage_inspected_card();
				}
				else
				{
					this->close_inspector();
				}
				return;
			}
			if (effective_tap_released(ptr, tap_only_mode))
			{
				this->handle_tap(effective_tap_pos(ptr, tap_only_mode));
			}
			return;
		}

		if (this->filter_sheet_.is_open())
		{
			if (ptr.right_pressed)
			{
				this->filter_sheet_.close();
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (ptr.wheel_delta != 0.0f)
			{
				this->filter_sheet_.handle_wheel(ptr.wheel_delta);
			}
			const FilterSheetAction nav_action = this->filter_sheet_.handle_nav(
				ui, this->filter_, this->filter_sheet_options());
			if (nav_action == FilterSheetAction::changed)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.75f);
				this->on_filter_changed();
				return;
			}
			if (nav_action == FilterSheetAction::closed)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (effective_tap_released(ptr, tap_only_mode))
			{
				this->handle_tap(effective_tap_pos(ptr, tap_only_mode));
			}
			return;
		}

		if (ui.is_pressed(UiNavAction::cancel))
		{
			if (this->stats_modal_open_)
			{
				this->stats_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (this->rename_open_)
			{
				this->close_rename_modal();
			}
			else
			{
				announce_guard.active = false;
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			return;
		}

		if (this->stats_modal_open_)
		{
			if (ptr.right_pressed || ui.is_pressed(UiNavAction::alt_x))
			{
				this->stats_modal_open_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (ui.is_pressed(UiNavAction::tab_prev) || ui.is_pressed(UiNavAction::tab_next))
			{
				this->stats_modal_tab_ = 1 - this->stats_modal_tab_;
				if (this->stats_modal_tab_ == 1)
				{
					this->rebuild_goldfish_odds();
					if (this->total_count_ >= 7 && this->goldfish_hand_.empty())
					{
						this->goldfish_deal_new_hand(false);
					}
				}
				this->stats_modal_focus_ = 3;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.6f);
				return;
			}
			if (this->stats_modal_tab_ == 0)
			{
				if (ui.is_pressed(UiNavAction::alt_y))
				{
					this->apply_auto_lands();
					return;
				}
				// Focus: 0=AUTO-LANDS, 1=AUTO-BUILD, 2=RESET STARTER, 3=CLOSE,
				//        4..10=MV 0..6+, 11..14=format chips, 15=STATS tab, 16=GOLDFISH tab
				if (ui.is_pressed(UiNavAction::up))
				{
					if (this->stats_modal_focus_ >= 15) this->stats_modal_focus_ = 2;
					else if (this->stats_modal_focus_ >= 13) this->stats_modal_focus_ -= 2;
					else if (this->stats_modal_focus_ >= 11) this->stats_modal_focus_ = 4;
					else if (this->stats_modal_focus_ >= 4) this->stats_modal_focus_ = 15;
					else if (this->stats_modal_focus_ >= 2) this->stats_modal_focus_ -= 2;
					else this->stats_modal_focus_ = 13;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					return;
				}
				if (ui.is_pressed(UiNavAction::down))
				{
					if (this->stats_modal_focus_ >= 15) this->stats_modal_focus_ = 4;
					else if (this->stats_modal_focus_ >= 4 && this->stats_modal_focus_ <= 10) this->stats_modal_focus_ = 11;
					else if (this->stats_modal_focus_ == 11 || this->stats_modal_focus_ == 12) this->stats_modal_focus_ += 2;
					else if (this->stats_modal_focus_ == 13 || this->stats_modal_focus_ == 14) this->stats_modal_focus_ = 0;
					else if (this->stats_modal_focus_ < 2) this->stats_modal_focus_ += 2;
					else this->stats_modal_focus_ = 15;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					return;
				}
				if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
				{
					const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
					if (this->stats_modal_focus_ < 2)
					{
						this->stats_modal_focus_ = 1 - this->stats_modal_focus_;
					}
					else if (this->stats_modal_focus_ < 4)
					{
						this->stats_modal_focus_ = 2 + (1 - (this->stats_modal_focus_ - 2));
					}
					else if (this->stats_modal_focus_ <= 10)
					{
						const int idx = ((this->stats_modal_focus_ - 4) + lr + 7) % 7;
						this->stats_modal_focus_ = 4 + idx;
					}
					else if (this->stats_modal_focus_ <= 12)
					{
						this->stats_modal_focus_ = 11 + (1 - (this->stats_modal_focus_ - 11));
					}
					else if (this->stats_modal_focus_ <= 14)
					{
						this->stats_modal_focus_ = 13 + (1 - (this->stats_modal_focus_ - 13));
					}
					else
					{
						this->stats_modal_focus_ = 15 + (1 - (this->stats_modal_focus_ - 15));
					}
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					return;
				}
				if (ui.is_pressed(UiNavAction::confirm))
				{
					if (this->stats_modal_focus_ == 0) this->apply_auto_lands();
					else if (this->stats_modal_focus_ == 1) this->request_auto_build();
					else if (this->stats_modal_focus_ == 2) this->request_reset_starter();
					else if (this->stats_modal_focus_ == 3)
					{
						this->stats_modal_open_ = false;
						this->session_->audio.play_sfx(SfxId::ui_back);
					}
					else if (this->stats_modal_focus_ <= 10)
					{
						this->toggle_mv_bucket(this->stats_modal_focus_ - 4);
					}
					else if (this->stats_modal_focus_ <= 14)
					{
						this->toggle_modifier_flag(
							k_deck_format_flags[static_cast<std::size_t>(this->stats_modal_focus_ - 11)]);
					}
					else if (this->stats_modal_focus_ == 16)
					{
						this->stats_modal_tab_ = 1;
						this->rebuild_goldfish_odds();
						if (this->total_count_ >= 7 && this->goldfish_hand_.empty())
						{
							this->goldfish_deal_new_hand(false);
						}
						this->session_->audio.play_sfx(SfxId::ui_tap);
					}
					return;
				}
			}
			else
			{
				// Goldfish focus: 0=NEW 7, 1=MULL, 2=KEEP/SIM, 3=CLOSE,
				//                 4=PLAY/DRAW, 5..11=hand rows, 15=STATS tab, 16=GOLDFISH tab
				if (ui.is_pressed(UiNavAction::alt_y))
				{
					if (this->total_count_ >= 7)
					{
						this->goldfish_deal_new_hand(true);
						this->session_->audio.play_sfx(SfxId::card_flip);
					}
					return;
				}
				const int max_hand_focus = 5 + std::max(0, static_cast<int>(std::min<std::size_t>(7u, this->goldfish_hand_.size())) - 1);
				const bool can_pick_btm = !this->goldfish_kept_ && this->goldfish_mulligans_ > 0 && !this->goldfish_hand_.empty();
				if (ui.is_pressed(UiNavAction::up))
				{
					if (this->stats_modal_focus_ >= 15) this->stats_modal_focus_ = 2;
					else if (this->stats_modal_focus_ == 4) this->stats_modal_focus_ = 16;
					else if (this->stats_modal_focus_ >= 5 && this->stats_modal_focus_ <= 11)
					{
						this->stats_modal_focus_ = (this->stats_modal_focus_ > 5) ? (this->stats_modal_focus_ - 1) : 4;
					}
					else if (this->stats_modal_focus_ >= 2) this->stats_modal_focus_ -= 2;
					else this->stats_modal_focus_ = can_pick_btm ? max_hand_focus : 4;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					return;
				}
				if (ui.is_pressed(UiNavAction::down))
				{
					if (this->stats_modal_focus_ >= 15) this->stats_modal_focus_ = 4;
					else if (this->stats_modal_focus_ == 4) this->stats_modal_focus_ = can_pick_btm ? 5 : 0;
					else if (this->stats_modal_focus_ >= 5 && this->stats_modal_focus_ <= 11)
					{
						this->stats_modal_focus_ = (this->stats_modal_focus_ < max_hand_focus) ? (this->stats_modal_focus_ + 1) : 0;
					}
					else if (this->stats_modal_focus_ < 2) this->stats_modal_focus_ += 2;
					else this->stats_modal_focus_ = 15;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					return;
				}
				if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
				{
					if (this->stats_modal_focus_ < 2) this->stats_modal_focus_ = 1 - this->stats_modal_focus_;
					else if (this->stats_modal_focus_ < 4) this->stats_modal_focus_ = 2 + (1 - (this->stats_modal_focus_ - 2));
					else if (this->stats_modal_focus_ >= 15) this->stats_modal_focus_ = 15 + (1 - (this->stats_modal_focus_ - 15));
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					return;
				}
				if (ui.is_pressed(UiNavAction::confirm))
				{
					if (this->stats_modal_focus_ == 0)
					{
						if (this->total_count_ >= 7)
						{
							this->goldfish_deal_new_hand(true);
							this->session_->audio.play_sfx(SfxId::card_flip);
						}
					}
					else if (this->stats_modal_focus_ == 1)
					{
						if (this->total_count_ >= 7 &&
							(this->goldfish_kept_ || this->goldfish_mulligans_ < 6))
						{
							this->goldfish_mulligan();
						}
					}
					else if (this->stats_modal_focus_ == 2)
					{
						if (this->total_count_ >= 7)
						{
							this->goldfish_step_turn();
						}
					}
					else if (this->stats_modal_focus_ == 3)
					{
						this->stats_modal_open_ = false;
						this->session_->audio.play_sfx(SfxId::ui_back);
					}
					else if (this->stats_modal_focus_ == 4)
					{
						this->goldfish_on_draw_ = !this->goldfish_on_draw_;
						this->rebuild_goldfish_odds();
						this->session_->audio.play_sfx(SfxId::ui_tap);
					}
					else if (this->stats_modal_focus_ >= 5 && this->stats_modal_focus_ <= 11)
					{
						this->goldfish_toggle_bottom_index(static_cast<std::size_t>(this->stats_modal_focus_ - 5));
					}
					else if (this->stats_modal_focus_ == 15)
					{
						this->stats_modal_tab_ = 0;
						this->session_->audio.play_sfx(SfxId::ui_tap);
					}
					return;
				}
			}
			if (effective_tap_released(ptr, tap_only_mode))
			{
				this->handle_tap(effective_tap_pos(ptr, tap_only_mode));
			}
			return;
		}
		if (this->rename_open_)
		{
			if (ptr.right_pressed)
			{
				this->close_rename_modal();
				return;
			}
			const std::size_t key_count = this->rename_keys_.size();
			const std::size_t total_focus = key_count + 2u; // + CANCEL, SAVE
			if (this->rename_focus_ >= total_focus)
			{
				this->rename_focus_ = 0;
			}
			if (ui.is_pressed(UiNavAction::left))
			{
				this->rename_focus_ = (this->rename_focus_ + total_focus - 1) % total_focus;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
				return;
			}
			if (ui.is_pressed(UiNavAction::right))
			{
				this->rename_focus_ = (this->rename_focus_ + 1) % total_focus;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
				return;
			}
			if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
			{
				const int dir = ui.is_pressed(UiNavAction::down) ? 1 : -1;
				const auto rect_at = [this, key_count](std::size_t idx) noexcept -> labrador::RectangleF
				{
					if (idx < key_count)
					{
						return this->rename_keys_[idx].rect;
					}
					return (idx == key_count) ? rename_cancel_btn : rename_save_btn;
				};
				this->rename_focus_ = move_rename_focus_vertical(
					key_count, rect_at, this->rename_focus_, dir);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
				return;
			}
			if (ui.is_pressed(UiNavAction::confirm))
			{
				if (this->rename_focus_ < key_count)
				{
					const labrador::RectangleF r = this->rename_keys_[this->rename_focus_].rect;
					this->handle_rename_tap(labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f));
				}
				else if (this->rename_focus_ == key_count)
				{
					this->close_rename_modal();
				}
				else
				{
					this->confirm_rename();
				}
				return;
			}
			if (effective_tap_released(ptr, tap_only_mode))
			{
				this->handle_tap(effective_tap_pos(ptr, tap_only_mode));
			}
			return;
		}

		// Mouse wheel paging.
		if (ptr.wheel_delta > 0.0f)
		{
			this->step_page(-1);
		}
		else if (ptr.wheel_delta < 0.0f)
		{
			this->step_page(1);
		}

		// LB / RB cycles deck slots 1..12.
		if (this->session_->save.custom_decks.size() > 1)
		{
			if (ui.is_pressed(UiNavAction::tab_prev))
			{
				this->step_slot(-1);
				return;
			}
			if (ui.is_pressed(UiNavAction::tab_next))
			{
				this->step_slot(1);
				return;
			}
		}

		// Back button cycles DECK -> COLLECTION -> SIDEBOARD tab.
		if (ui.is_pressed(UiNavAction::back))
		{
			ListMode next_mode = ListMode::deck;
			if (this->mode_ == ListMode::deck) next_mode = ListMode::collection;
			else if (this->mode_ == ListMode::collection) next_mode = ListMode::sideboard;
			this->set_mode(next_mode);
			this->list_focus_ = 0;
			return;
		}

		const std::size_t start = this->page_ * rows_per_page;
		const std::size_t vis_rows = (this->filtered_card_ids_.size() > start)
			? std::min(rows_per_page, this->filtered_card_ids_.size() - start)
			: 0;
		const std::size_t nav_count = vis_rows + 1u; // last item = BACK button
		if (this->list_focus_ >= nav_count)
		{
			this->list_focus_ = 0;
		}
		if (this->focus_zone_ == 4 && this->land_tiles_.empty())
		{
			this->focus_zone_ = 1;
		}
		if (this->land_focus_ >= this->land_tiles_.size())
		{
			this->land_focus_ = 0;
		}

		// Z / gamepad X inspects a focused card row or basic land tile, and
		// opens the Stats modal elsewhere. Y runs Auto-Lands, Start activates slot.
		if (ui.is_pressed(UiNavAction::alt_x))
		{
			if (this->focus_zone_ == 2 && this->list_focus_ < vis_rows)
			{
				this->open_inspector(this->filtered_card_ids_[start + this->list_focus_]);
			}
			else if (this->focus_zone_ == 4 && this->land_focus_ < this->land_tiles_.size())
			{
				this->open_inspector(this->land_tiles_[this->land_focus_].card_id);
			}
			else
			{
				this->open_stats_modal(this->stats_modal_tab_);
			}
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_y))
		{
			this->apply_auto_lands();
			return;
		}
		if (ui.is_pressed(UiNavAction::start))
		{
			this->try_activate_selected_slot();
			return;
		}

		if (ui.is_pressed(UiNavAction::up))
		{
			if (this->focus_zone_ == 3)
			{
				this->focus_zone_ = 2;
				this->list_focus_ = nav_count - 1;
			}
			else if (this->focus_zone_ == 0)
			{
				this->focus_zone_ = 3;
			}
			else if (this->focus_zone_ == 4)
			{
				this->focus_zone_ = 0;
			}
			else if (this->focus_zone_ == 1)
			{
				this->focus_zone_ = this->land_tiles_.empty() ? 0 : 4;
			}
			else if (this->list_focus_ > 0)
			{
				this->list_focus_ -= 1;
			}
			else if (this->page_ > 0)
			{
				this->step_page(-1);
				this->list_focus_ = rows_per_page - 1;
			}
			else
			{
				this->focus_zone_ = 1;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			if (this->focus_zone_ == 3)
			{
				this->focus_zone_ = 0;
			}
			else if (this->focus_zone_ == 0)
			{
				this->focus_zone_ = this->land_tiles_.empty() ? 1 : 4;
			}
			else if (this->focus_zone_ == 4)
			{
				this->focus_zone_ = 1;
			}
			else if (this->focus_zone_ == 1)
			{
				this->focus_zone_ = 2;
				this->list_focus_ = 0;
			}
			else if (this->list_focus_ + 1 < nav_count)
			{
				this->list_focus_ += 1;
			}
			else if (this->page_ + 1 < this->total_pages())
			{
				this->step_page(1);
				this->list_focus_ = 0;
			}
			else
			{
				this->focus_zone_ = 3;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
			return;
		}

		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (this->focus_zone_ == 3)
			{
				this->header_focus_ = static_cast<std::size_t>(
					(static_cast<int>(this->header_focus_) + lr + 4) % 4);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
			}
			else if (this->focus_zone_ == 0)
			{
				this->curve_focus_ = static_cast<std::size_t>(
					(static_cast<int>(this->curve_focus_) + lr + 10) % 10);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
			}
			else if (this->focus_zone_ == 4 && !this->land_tiles_.empty())
			{
				const int land_count = static_cast<int>(this->land_tiles_.size());
				this->land_focus_ = static_cast<std::size_t>(
					(static_cast<int>(this->land_focus_) + lr + land_count) % land_count);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
			}
			else if (this->focus_zone_ == 1)
			{
				this->bar_focus_ = 1u - std::min<std::size_t>(this->bar_focus_, 1u);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.4f);
			}
			else if (this->list_focus_ < vis_rows)
			{
				const std::string card_id = this->filtered_card_ids_[start + this->list_focus_];
				if (this->mode_ == ListMode::sideboard)
				{
					if (lr < 0) this->remove_sideboard_card(card_id);
					else this->add_sideboard_card(card_id);
				}
				else
				{
					if (lr < 0) this->remove_card(card_id);
					else this->add_card(card_id);
				}
			}
			else
			{
				this->step_page(lr);
			}
			return;
		}

		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->focus_zone_ == 3)
			{
				if (this->header_focus_ == 0)
				{
					this->open_rename_modal();
				}
				else if (this->header_focus_ == 1)
				{
					this->try_activate_selected_slot();
				}
				else if (this->header_focus_ == 2)
				{
					this->export_deck_code();
				}
				else
				{
					this->request_import_deck_code();
				}
			}
			else if (this->focus_zone_ == 0)
			{
				if (this->curve_focus_ < 7)
				{
					this->toggle_mv_bucket(static_cast<int>(this->curve_focus_));
				}
				else if (this->curve_focus_ == 7)
				{
					this->open_stats_modal(this->stats_modal_tab_);
				}
				else if (this->curve_focus_ == 8)
				{
					this->apply_auto_lands();
				}
				else
				{
					this->request_auto_build();
				}
			}
			else if (this->focus_zone_ == 4)
			{
				if (this->land_focus_ < this->land_tiles_.size())
				{
					this->open_inspector(this->land_tiles_[this->land_focus_].card_id);
				}
			}
			else if (this->focus_zone_ == 1)
			{
				if (this->bar_focus_ == 0)
				{
					this->toggle_upgrade_sort();
				}
				else
				{
					this->open_filter_sheet();
				}
			}
			else if (this->list_focus_ < vis_rows)
			{
				const std::string card_id = this->filtered_card_ids_[start + this->list_focus_];
				const rules::CardDef* def = world::find_card(this->session_->pack, card_id);
				const bool sb_mode = (this->mode_ == ListMode::sideboard);
				const int shown_count = sb_mode
					? this->count_in_sideboard(card_id)
					: this->count_in_deck(card_id);
				const bool unowned = def != nullptr &&
					!world::is_unlimited_land(*def) &&
					world::owned_card_count(this->session_->save, this->session_->pack, card_id) == 0;
				if (unowned && shown_count == 0)
				{
					this->open_inspector(card_id);
				}
				else if (sb_mode)
				{
					if (unowned && shown_count > 0)
					{
						this->remove_sideboard_card(card_id);
					}
					else
					{
						this->add_sideboard_card(card_id);
					}
				}
				else if (this->mode_ == ListMode::collection)
				{
					if (unowned && shown_count > 0)
					{
						this->remove_card(card_id);
					}
					else
					{
						this->add_card(card_id);
					}
				}
				else
				{
					this->remove_card(card_id);
				}
			}
			else
			{
				announce_guard.active = false;
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			return;
		}

		if (ptr.long_pressed)
		{
			this->handle_long_press(ptr.pos);
			return;
		}
		if (effective_tap_released(ptr, tap_only_mode))
		{
			this->handle_tap(effective_tap_pos(ptr, tap_only_mode));
		}
	}

	void DeckBuilderState::on_window_size_changed(int, int)
	{
		this->refresh_view();
		this->session_->sync_post_fx();
	}

	std::string DeckBuilderState::describe_current_focus() const
	{
		if (this->session_ == nullptr)
		{
			return {};
		}
		if (this->confirm_action_ != ConfirmAction::none)
		{
			return this->confirm_focus_ == 0 ? this->confirm_ok_label_ : "CANCEL";
		}
		if (this->inspected_card_id_.has_value())
		{
			const rules::CardDef* card =
				world::find_card(this->session_->pack, *this->inspected_card_id_);
			const bool has_actions =
				card != nullptr && !card->is_token && !world::is_unlimited_land(*card);
			if (!has_actions)
			{
				return "Close inspector";
			}
			if (this->inspector_action_focus_ == 0) return "CRAFT";
			if (this->inspector_action_focus_ == 1) return "SALVAGE";
			return "CLOSE";
		}
		if (this->filter_sheet_.is_open())
		{
			return "Filter cards sheet";
		}
		if (this->stats_modal_open_)
		{
			if (this->stats_modal_focus_ == 15) return "STATS tab";
			if (this->stats_modal_focus_ == 16) return "GOLDFISH tab";
			if (this->stats_modal_tab_ == 0)
			{
				if (this->stats_modal_focus_ == 0) return "AUTO-LANDS";
				if (this->stats_modal_focus_ == 1) return "AUTO-BUILD";
				if (this->stats_modal_focus_ == 2) return "RESET STARTER";
				if (this->stats_modal_focus_ == 3) return "CLOSE";
				if (this->stats_modal_focus_ >= 4 && this->stats_modal_focus_ <= 10)
				{
					const int bucket = this->stats_modal_focus_ - 4;
					return bucket == 6 ? "Mana value 6 plus" : ("Mana value " + std::to_string(bucket));
				}
				if (this->stats_modal_focus_ >= 11 && this->stats_modal_focus_ <= 14)
				{
					return world::modifier_flag_info(
						k_deck_format_flags[static_cast<std::size_t>(this->stats_modal_focus_ - 11)]).label;
				}
			}
			else
			{
				if (this->stats_modal_focus_ == 0) return "NEW 7";
				if (this->stats_modal_focus_ == 1) return "MULLIGAN";
				if (this->stats_modal_focus_ == 2) return this->goldfish_kept_ ? "SIM TURN" : "KEEP";
				if (this->stats_modal_focus_ == 3) return "CLOSE";
				if (this->stats_modal_focus_ == 4) return this->goldfish_on_draw_ ? "ON DRAW" : "ON PLAY";
				if (this->stats_modal_focus_ >= 5 && this->stats_modal_focus_ <= 11)
				{
					const std::size_t hi = static_cast<std::size_t>(this->stats_modal_focus_ - 5);
					if (hi < this->goldfish_hand_.size())
					{
						if (const rules::CardDef* def =
							world::find_card(this->session_->pack, this->goldfish_hand_[hi]))
						{
							return def->name;
						}
					}
				}
			}
			return {};
		}
		if (this->rename_open_)
		{
			const std::size_t key_count = this->rename_keys_.size();
			if (this->rename_focus_ < key_count)
			{
				return this->rename_keys_[this->rename_focus_].label;
			}
			return (this->rename_focus_ == key_count) ? "CANCEL" : "SAVE";
		}
		if (this->focus_zone_ == 3)
		{
			if (this->header_focus_ == 0) return "RENAME";
			if (this->header_focus_ == 1)
			{
				return (static_cast<int>(this->selected_slot_) == this->session_->save.active_deck_slot)
					? "ACTIVE DECK"
					: "USE DECK";
			}
			if (this->header_focus_ == 2) return "EXPORT CODE";
			return "IMPORT CODE";
		}
		if (this->focus_zone_ == 0)
		{
			if (this->curve_focus_ < 6) return "Mana curve " + std::to_string(this->curve_focus_);
			if (this->curve_focus_ == 6) return "Mana curve 6 plus";
			if (this->curve_focus_ == 7) return "STATS";
			if (this->curve_focus_ == 8) return "AUTO-LANDS";
			return "AUTO-BUILD";
		}
		if (this->focus_zone_ == 4 && this->land_focus_ < this->land_tiles_.size())
		{
			const LandTileLayout& tile = this->land_tiles_[this->land_focus_];
			if (const rules::CardDef* def = world::find_card(this->session_->pack, tile.card_id))
			{
				const bool sb_mode = (this->mode_ == ListMode::sideboard);
				const int shown = sb_mode
					? this->count_in_sideboard(tile.card_id)
					: this->count_in_deck(tile.card_id);
				return def->name + ", " + std::to_string(shown) +
					"/INF, basic land, Z or X to inspect";
			}
			return "Basic land";
		}
		if (this->focus_zone_ == 1)
		{
			return this->bar_focus_ == 0
				? (this->upgrade_sort_ ? "UPG sort on" : "UPG sort off")
				: "FILTER";
		}
		const std::size_t start = this->page_ * rows_per_page;
		const std::size_t vis_rows = (this->filtered_card_ids_.size() > start)
			? std::min(rows_per_page, this->filtered_card_ids_.size() - start)
			: 0;
		if (this->list_focus_ < vis_rows)
		{
			const std::string& cid = this->filtered_card_ids_[start + this->list_focus_];
			const rules::CardDef* def = world::find_card(this->session_->pack, cid);
			if (def != nullptr)
			{
				const bool sb_mode = (this->mode_ == ListMode::sideboard);
				const int shown = sb_mode ? this->count_in_sideboard(cid) : this->count_in_deck(cid);
				const bool is_land = world::is_unlimited_land(*def);
				const int owned = world::owned_card_count(this->session_->save, this->session_->pack, cid);
				std::string msg = def->name + ", " + std::to_string(shown) + "/" +
					(is_land ? std::string("INF") : std::to_string(owned));
				if (!is_land && owned == 0)
				{
					msg += ", unowned";
				}
				msg += ", Z or X to inspect";
				return msg;
			}
		}
		return "BACK";
	}

	void DeckBuilderState::announce_focus_if_changed(bool show_focus_ring) noexcept
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		try
		{
			if (!show_focus_ring)
			{
				this->last_aria_focus_.clear();
				return;
			}
			std::string desc = this->describe_current_focus();
			if (!desc.empty() && desc != this->last_aria_focus_)
			{
				this->last_aria_focus_ = desc;
				this->session_->announce_accessibility(desc, false);
			}
		}
		catch (...)
		{
		}
	}

	void DeckBuilderState::draw_top_slot_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const std::size_t slot_count = this->session_->save.custom_decks.size();
		const bool can_cycle = slot_count > 1;
		const bool is_active =
			(static_cast<int>(this->selected_slot_) == this->session_->save.active_deck_slot);

		draw_button(list, resources, this->session_->mono_font,
			slot_prev_btn, "<", pal, can_cycle);
		draw_panel(list, slot_label_box,
			is_active ? pal.success : pal.accent,
			pal.panel, 1.5f);
		const std::string label = slot_count > 0
			? ("Slot " + std::to_string(this->selected_slot_ + 1) + "/" + std::to_string(slot_count))
			: std::string("Slot -/-");
		draw_centered_text(list, resources, this->session_->mono_font,
			slot_label_box, label, is_active ? pal.success : pal.text);
		if (is_active)
		{
			list.draw_rect(
				labrador::RectangleF(slot_label_box.x + slot_label_box.width - 9.0f,
					slot_label_box.y + 4.0f, 5.0f, 5.0f),
				pal.success);
		}
		draw_button(list, resources, this->session_->mono_font,
			slot_next_btn, ">", pal, can_cycle);

		draw_button(
			list,
			resources,
			this->session_->mono_font,
			top_back_btn,
			"BACK",
			pal);
	}

	void DeckBuilderState::draw_deck_header(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		draw_panel(list, header_panel, pal.border, pal.panel, 1.5f);

		const world::CustomDeck* deck = this->current_deck();
		const std::string name_text = deck != nullptr ? deck->name : "Deck";
		const std::string clipped_name = truncate_text(
			resources, this->session_->mono_font, name_text, 120.0f);
		draw_ui_text(
			list,
			this->session_->mono_font,
			clipped_name,
			labrador::Vector2F(12.0f, 44.0f),
			pal.text);

		draw_button(
			list,
			resources,
			this->session_->small_font,
			rename_btn,
			"RENAME",
			pal);

		const bool is_active =
			(static_cast<int>(this->selected_slot_) == this->session_->save.active_deck_slot);
		if (is_active)
		{
			draw_panel(list, use_deck_btn, pal.success, pal.panel_alt, 1.5f);
			draw_centered_text(
				list, resources, this->session_->small_font,
				use_deck_btn, "ACTIVE", pal.success);
		}
		else
		{
			draw_button(
				list,
				resources,
				this->session_->small_font,
				use_deck_btn,
				"USE DECK",
				pal,
				true,
				false,
				this->validation_.valid);
		}

		draw_button(
			list,
			resources,
			this->session_->small_font,
			export_code_btn,
			"EXPORT CODE",
			pal);
		draw_button(
			list,
			resources,
			this->session_->small_font,
			import_code_btn,
			"IMPORT CODE",
			pal);

		// Live legality line + dynamic combinable modifier legality chips.
		const labrador::RectangleF status_area(10.0f, 65.0f, 122.0f, 14.0f);
		if (this->validation_.valid)
		{
			const std::string legal_line =
				std::to_string(this->validation_.total_cards) + " OK";
			draw_ui_text(
				list,
				this->session_->small_font,
				legal_line,
				labrador::Vector2F(status_area.x, status_area.y + 1.0f),
				pal.success);

			for (std::size_t i = 0; i < k_deck_format_flags.size(); ++i)
			{
				const bool ok = this->format_legalities_[i].legal;
				const bool active = this->active_modifier_flags_.has(k_deck_format_flags[i]);
				const labrador::RectangleF chip = header_mod_chip_rect(i);
				const labrador::Colour border = active
					? (ok ? pal.success : pal.danger)
					: (ok ? pal.success : pal.border);
				const labrador::Colour fill = active
					? (ok ? pal.success : pal.danger)
					: (ok ? pal.panel_alt : pal.bg);
				const labrador::Colour ink = active
					? contrasting_ink(fill)
					: (ok ? pal.success : pal.text_muted);
				draw_panel(list, chip, border, fill, active ? 1.5f : 1.0f);
				draw_centered_text(list, resources, this->session_->small_font,
					chip, k_deck_format_short[i], ink);
			}
		}
		else
		{
			const std::string err_line = truncate_text(
				resources, this->session_->small_font,
				this->validation_.error, status_area.width);
			draw_ui_text(
				list,
				this->session_->small_font,
				err_line,
				labrador::Vector2F(status_area.x, status_area.y + 1.0f),
				pal.danger);
		}
	}

	void DeckBuilderState::draw_mana_curve(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		draw_panel(list, curve_panel, pal.border, pal.panel_alt, 1.5f);

		int max_bucket = 1;
		for (const int count : this->deck_stats_.mana_curve)
		{
			max_bucket = std::max(max_bucket, count);
		}

		constexpr std::array<const char*, 7> labels = {{ "0", "1", "2", "3", "4", "5", "6+" }};
		constexpr float bar_bottom = 107.0f;
		constexpr float bar_max_h = 11.0f;

		for (std::size_t i = 0; i < this->deck_stats_.mana_curve.size(); ++i)
		{
			const labrador::RectangleF hit = curve_bar_hit_rect(i);
			const bool active = this->filter_.has_mv(static_cast<int>(i));
			if (active)
			{
				draw_panel(
					list,
					labrador::RectangleF(hit.x, hit.y + 2.0f, hit.width, hit.height - 4.0f),
					pal.accent,
					pal.panel,
					1.0f);
			}
			const int count = this->deck_stats_.mana_curve[i];
			const labrador::RectangleF count_box(hit.x, 87.0f, hit.width, 9.0f);
			draw_centered_text(
				list,
				resources,
				this->session_->small_font,
				count_box,
				std::to_string(count),
				active ? pal.accent : (count > 0 ? pal.text : pal.text_muted));

			list.draw_rect(
				labrador::RectangleF(hit.x + 2.0f, bar_bottom - 1.0f, hit.width - 4.0f, 1.0f),
				active ? pal.accent : pal.border);
			if (count > 0)
			{
				const float h = std::max(
					2.0f,
					std::round((static_cast<float>(count) / static_cast<float>(max_bucket)) * bar_max_h));
				list.draw_rect(
					labrador::RectangleF(hit.x + 3.0f, bar_bottom - h, hit.width - 6.0f, h),
					active ? pal.success : pal.accent);
			}

			const labrador::RectangleF lbl_box(hit.x, 108.0f, hit.width, 9.0f);
			draw_centered_text(
				list, resources, this->session_->small_font,
				lbl_box, labels[i], active ? pal.accent : pal.text_muted);
		}

		draw_button(list, resources, this->session_->small_font,
			stats_open_btn, "STATS", pal);
		draw_button(list, resources, this->session_->small_font,
			auto_lands_btn, "AUTO-L", pal, true, false, true);
		draw_button(list, resources, this->session_->small_font,
			auto_build_btn, "AUTO-B", pal, true, false, false);
	}

	void DeckBuilderState::draw_land_strip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const int max_deck_cards = world::max_total_deck_cards(this->session_->pack);
		const bool sb_mode = (this->mode_ == ListMode::sideboard);
		for (const LandTileLayout& tile : this->land_tiles_)
		{
			const rules::CardDef* card =
				world::find_card(this->session_->pack, tile.card_id);
			if (card == nullptr)
			{
				continue;
			}
			const int count = sb_mode
				? this->count_in_sideboard(tile.card_id)
				: this->count_in_deck(tile.card_id);
			const bool can_add = sb_mode
				? (this->sideboard_count_ < static_cast<int>(world::max_sideboard_cards) &&
					count < max_basic_land_copies)
				: (this->total_count_ < max_deck_cards && count < max_basic_land_copies);
			const labrador::Colour accent = card_accent_colour(*card, pal);
			draw_panel(list, tile.tile_rect, sb_mode ? pal.accent : pal.border, pal.panel, 1.5f);

			draw_button(
				list, resources, this->session_->small_font,
				tile.minus_rect, "-", pal, count > 0);
			draw_button(
				list, resources, this->session_->small_font,
				tile.plus_rect, "+", pal, can_add);

			const float cx = tile.tile_rect.x + tile.tile_rect.width * 0.5f;
			const std::string sym = card->produces.has_value()
				? std::string(1, rules::to_char(*card->produces))
				: "L";
			draw_mana_pip(
				list, resources, this->session_->small_font,
				labrador::Vector2F(cx, tile.tile_rect.y + 8.5f),
				accent, sym, 4.5f);
			draw_centered_text(
				list,
				resources,
				this->session_->small_font,
				labrador::RectangleF(cx - 10.0f, tile.tile_rect.y + 15.0f, 20.0f, 12.0f),
				std::to_string(count),
				count > 0 ? pal.text : pal.text_muted);
		}
	}

	void DeckBuilderState::draw_filter_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const std::string deck_label = "DECK (" + std::to_string(this->total_count_) + ")";
		const std::string sb_label = "SIDE (" + std::to_string(this->sideboard_count_) + "/" +
			std::to_string(world::max_sideboard_cards) + ")";
		draw_button(
			list, resources, this->session_->small_font,
			deck_tab_btn, deck_label, pal,
			true, this->mode_ == ListMode::deck);
		draw_button(
			list, resources, this->session_->small_font,
			collection_tab_btn, "COLLECTION", pal,
			true, this->mode_ == ListMode::collection);
		draw_button(
			list, resources, this->session_->small_font,
			sideboard_tab_btn, sb_label, pal,
			true, this->mode_ == ListMode::sideboard);

		draw_button(
			list, resources, this->session_->small_font,
			color_filter_rect(0), "ALL", pal,
			true, this->filter_.color_mask == 0u);

		constexpr std::array<const char*, 7> chip_chars = {{ "W", "U", "B", "R", "G", "C", "M" }};
		for (std::size_t c = 0; c < chip_chars.size(); ++c)
		{
			const labrador::RectangleF rect = color_filter_rect(c + 1);
			const std::uint8_t bit = static_cast<std::uint8_t>(1u << c);
			const bool selected = (this->filter_.color_mask & bit) != 0u;
			labrador::Colour swatch = pal.accent;
			if (c < rules::mana_color_count)
			{
				swatch = pal.mana_colors[c];
			}
			else if (c == 5)
			{
				swatch = pal.mana_generic;
			}
			draw_panel(
				list,
				rect,
				selected ? pal.text : pal.border,
				selected ? swatch : pal.panel,
				selected ? 2.0f : 1.0f);
			draw_centered_text(
				list,
				resources,
				this->session_->small_font,
				rect,
				chip_chars[c],
				selected ? contrasting_ink(swatch) : swatch);
		}

		draw_button(
			list,
			resources,
			this->session_->small_font,
			upgrade_sort_btn,
			"UPG",
			pal,
			true,
			this->upgrade_sort_,
			!this->upgrade_suggestions_.empty());
		if (!this->upgrade_suggestions_.empty() && !this->upgrade_sort_)
		{
			list.draw_rect(
				labrador::RectangleF(upgrade_sort_btn.x + upgrade_sort_btn.width - 5.0f,
					upgrade_sort_btn.y + 2.0f, 3.0f, 3.0f),
				pal.success);
		}

		const int active_filters = this->filter_.active_count(OwnershipFilter::owned, true);
		draw_button(
			list,
			resources,
			this->session_->small_font,
			filter_sheet_btn,
			filter_button_label(active_filters),
			pal,
			true,
			active_filters > 0);
	}

	void DeckBuilderState::draw_card_list(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const labrador::RectangleF panel_rect = expand_rect_h(list_panel, eh);
		const labrador::RectangleF clip_world = expand_rect_h(list_clip_world, eh);
		draw_panel(list, panel_rect, pal.border, pal.panel_alt, 1.5f);

		const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
		labrador::RectangleI new_clip =
			world_rect_to_clip(clip_world, list.camera(), list.viewport());
		if (prev_clip.has_value())
		{
			const int cx0 = std::max(prev_clip->x, new_clip.x);
			const int cy0 = std::max(prev_clip->y, new_clip.y);
			const int cx1 = std::min(prev_clip->x + prev_clip->width, new_clip.x + new_clip.width);
			const int cy1 = std::min(prev_clip->y + prev_clip->height, new_clip.y + new_clip.height);
			new_clip = labrador::RectangleI(
				cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
		}
		list.set_clip_rect(new_clip);

		if (this->filtered_card_ids_.empty())
		{
			const int active_filters = this->filter_.active_count(OwnershipFilter::owned, true);
			const std::string empty_msg = (active_filters > 0)
				? "No cards match filters"
				: (this->mode_ == ListMode::deck
					? "No matching cards in deck"
					: "No matching cards owned");
			draw_centered_text(
				list, resources, route_accessible_font(this->session_->small_font),
				clip_world, empty_msg, pal.text_muted);
		}
		else
		{
			const std::size_t start = this->page_ * rows_per_page;
			const std::size_t end = std::min(start + rows_per_page, this->filtered_card_ids_.size());
			const int max_copies = std::max(1, this->session_->pack.max_copies_per_card);
			const int max_deck_cards = world::max_total_deck_cards(this->session_->pack);

			for (std::size_t i = start; i < end; ++i)
			{
				const std::string& card_id = this->filtered_card_ids_[i];
				const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
				if (card == nullptr)
				{
					continue;
				}
				const int in_deck = this->count_in_deck(card_id);
				const int in_sb = this->count_in_sideboard(card_id);
				const bool sb_mode = (this->mode_ == ListMode::sideboard);
				const bool is_land = world::is_unlimited_land(*card);
				const int owned = world::owned_card_count(
					this->session_->save, this->session_->pack, card_id);
				const bool unowned = (!is_land && owned == 0);
				const bool show_upgrade_badge =
					(this->mode_ != ListMode::deck) &&
					(this->find_upgrade_suggestion(card_id) != nullptr);
				const bool foiled = world::is_card_foiled(this->session_->save, card_id);

				const labrador::RectangleF row = list_row_rect(i - start);
				draw_panel(
					list,
					row,
					foiled ? pal.accent : ((sb_mode && in_sb > 0) ? pal.accent : pal.border),
					unowned ? pal.panel_alt : pal.panel,
					(foiled || (sb_mode && in_sb > 0)) ? 1.5f : 1.0f);
				if (foiled)
				{
					draw_foil_shimmer(
						list, row,
						this->focus_pulse_ + static_cast<float>(i - start) * 0.35f,
						this->session_->save.reduce_motion);
				}

				// Left color + rarity pip bar.
				const labrador::Colour accent = card_accent_colour(*card, pal);
				list.draw_rect(
					labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 5.0f, 24.0f),
					unowned ? accent.premultiplied(0.55f) : accent);
				list.draw_rect(
					labrador::RectangleF(row.x + 2.0f, row.y + 26.0f, 5.0f, 11.0f),
					rarity_colour(card->rarity, pal));

				// Name + optional UPGRADE / FOIL badges + compact type/P/T + mana pips.
				const float badge_reserve = (show_upgrade_badge ? 31.0f : 0.0f) + (foiled ? 31.0f : 0.0f);
				const float name_max_w = 160.0f - badge_reserve;
				const std::string name_text = truncate_text(
					resources, this->session_->mono_font, card->name, name_max_w);
				draw_ui_text(
					list,
					this->session_->mono_font,
					name_text,
					labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 4.0f)),
					unowned ? pal.text_muted : pal.text);
				float badge_right = row.x + 171.0f;
				if (show_upgrade_badge)
				{
					badge_right -= 28.0f;
					const labrador::RectangleF upg_pill(badge_right, row.y + 4.0f, 28.0f, 13.0f);
					draw_panel(list, upg_pill, pal.success, pal.panel_alt, 1.0f);
					draw_centered_text(list, resources, this->session_->small_font,
						upg_pill, "UPG", pal.success);
					badge_right -= 3.0f;
				}
				if (foiled)
				{
					badge_right -= 28.0f;
					const labrador::RectangleF foil_pill(badge_right, row.y + 4.0f, 28.0f, 13.0f);
					draw_panel(list, foil_pill, pal.text, pal.accent, 1.0f);
					draw_centered_text(list, resources, this->session_->small_font,
						foil_pill, "FOIL", contrasting_ink(pal.accent));
				}

				std::string meta_text = compact_card_meta_text(*card);
				if (sb_mode && in_deck > 0)
				{
					meta_text += " M" + std::to_string(in_deck);
				}
				else if (!sb_mode && in_sb > 0)
				{
					meta_text += " S" + std::to_string(in_sb);
				}
				draw_ui_text(
					list,
					this->session_->small_font,
					meta_text,
					labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 23.0f)),
					pal.text_muted);

				if (card->type != rules::CardType::land)
				{
					const float meta_w = measure_ui_text(
						resources, this->session_->small_font, meta_text, list.camera().scale).x;
					const float mana_max_w = std::max(12.0f, 156.0f - meta_w);
					draw_mana_cost(
						list, resources, this->session_->small_font,
						row.x + 171.0f, row.y + 28.0f,
						card->cost, pal, 4.0f, mana_max_w, card->has_x_cost);
				}
				else
				{
					const std::vector<rules::ManaColor> colors = rules::card_mana_colors(*card);
					float px = row.x + 166.0f;
					for (auto it = colors.rbegin(); it != colors.rend(); ++it)
					{
						draw_mana_pip(
							list, resources, this->session_->small_font,
							labrador::Vector2F(px, row.y + 28.0f),
							pal.mana_colors[rules::color_index(*it)],
							std::string(1, rules::to_char(*it)),
							4.0f);
						px -= 9.5f;
					}
				}

				const int shown_count = sb_mode ? in_sb : in_deck;
				if (unowned && shown_count == 0)
				{
					const labrador::RectangleF price_box = row_unowned_price_rect(row);
					const int price = world::single_card_price(this->session_->pack, *card);
					draw_panel(list, price_box,
						price > 0 ? pal.accent.premultiplied(0.75f) : pal.border,
						pal.bg, 1.0f);
					draw_centered_text(list, resources, this->session_->small_font,
						labrador::RectangleF(price_box.x + 2.0f, price_box.y + 2.0f, price_box.width - 4.0f, 11.0f),
						"UNOWNED", pal.text_muted);
					const std::string price_label = (price > 0)
						? truncate_text(
							resources, this->session_->small_font,
							std::to_string(price) + " " + this->session_->pack.currency_name,
							price_box.width - 6.0f)
						: std::string("NOT SOLD");
					draw_centered_text(list, resources, this->session_->small_font,
						labrador::RectangleF(price_box.x + 2.0f, price_box.y + 13.0f, price_box.width - 4.0f, 12.0f),
						price_label, price > 0 ? pal.accent : pal.text_muted);
				}
				else
				{
					const bool deck_space = sb_mode
						? (this->sideboard_count_ < static_cast<int>(world::max_sideboard_cards))
						: (this->total_count_ < max_deck_cards);
					const bool can_add = is_land
						? (deck_space && shown_count < max_basic_land_copies)
						: (!unowned && deck_space && (in_deck + in_sb) < std::min(owned, max_copies));
					const std::string count_label = is_land
						? (std::to_string(shown_count) + "/INF")
						: (std::to_string(shown_count) + "/" + std::to_string(owned));

					draw_button(
						list, resources, this->session_->mono_font,
						row_minus_rect(row), "-", pal, shown_count > 0);
					draw_centered_text(
						list, resources, this->session_->small_font,
						row_count_rect(row), count_label,
						unowned ? pal.danger : (shown_count > 0 ? pal.accent : pal.text_muted));
					draw_button(
						list, resources, this->session_->mono_font,
						row_plus_rect(row), "+", pal, can_add);
				}
			}
		}

		if (prev_clip.has_value())
		{
			list.set_clip_rect(*prev_clip);
		}
		else
		{
			list.clear_clip_rect();
		}
	}

	void DeckBuilderState::draw_bottom_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const std::size_t pages = this->total_pages();
		const labrador::RectangleF page_box = offset_rect_y(bottom_page_box, eh);
		draw_button(
			list, resources, this->session_->small_font,
			offset_rect_y(bottom_prev_btn, eh), "< PREV", pal, this->page_ > 0);
		draw_panel(list, page_box, pal.border, pal.panel_alt, 1.5f);
		const std::size_t start = this->page_ * rows_per_page;
		const std::size_t vis_rows = (this->filtered_card_ids_.size() > start)
			? std::min(rows_per_page, this->filtered_card_ids_.size() - start)
			: 0;
		const bool can_inspect_focus =
			this->session_->last_ui_input().show_focus_ring() &&
			((this->focus_zone_ == 2 && this->list_focus_ < vis_rows) ||
				(this->focus_zone_ == 4 && this->land_focus_ < this->land_tiles_.size()));
		if (can_inspect_focus)
		{
			draw_centered_text(
				list,
				resources,
				this->session_->mono_font,
				labrador::RectangleF(page_box.x, page_box.y + 3.0f, page_box.width, 20.0f),
				std::to_string(this->page_ + 1) + "/" + std::to_string(pages),
				pal.accent);
			draw_centered_text(
				list,
				resources,
				this->session_->small_font,
				labrador::RectangleF(page_box.x, page_box.y + 23.0f, page_box.width, 15.0f),
				truncate_text(resources, this->session_->small_font, "Z/X:INFO", page_box.width - 4.0f),
				pal.text_muted);
		}
		else
		{
			draw_centered_text(
				list,
				resources,
				this->session_->mono_font,
				page_box,
				std::to_string(this->page_ + 1) + "/" + std::to_string(pages),
				pal.accent);
		}
		draw_button(
			list, resources, this->session_->small_font,
			offset_rect_y(bottom_next_btn, eh), "NEXT >", pal, this->page_ + 1 < pages);
		draw_button(
			list, resources, this->session_->mono_font,
			offset_rect_y(bottom_back_btn, eh), "BACK", pal, true, true);
	}

	void DeckBuilderState::draw_rename_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.76f));

		draw_panel(list, rename_modal_rect, pal.accent, pal.panel, 2.0f);
		draw_centered_text(
			list, resources, this->session_->mono_font,
			labrador::RectangleF(16.0f, 40.0f, 256.0f, 20.0f),
			"RENAME DECK", pal.accent);

		// Name preview box with blinking cursor.
		draw_panel(list, rename_preview_rect, pal.border, pal.bg, 1.5f);
		const bool show_cursor = this->session_->save.reduce_motion ||
			((static_cast<int>(this->cursor_timer_ * 2.0f) % 2) == 0);
		const std::string preview = truncate_text(
			resources,
			this->session_->mono_font,
			this->rename_draft_ + (show_cursor ? "_" : ""),
			rename_preview_rect.width - 52.0f);
		draw_ui_text(
			list,
			this->session_->mono_font,
			preview,
			labrador::Vector2F(24.0f, 72.0f),
			pal.text);
		const std::string len_label =
			std::to_string(utf8_code_point_count(this->rename_draft_)) + "/" +
			std::to_string(max_deck_name_chars);
		draw_centered_text(
			list, resources, this->session_->small_font,
			labrador::RectangleF(228.0f, 70.0f, 40.0f, 20.0f),
			len_label, pal.text_muted);

		// Preset name pills.
		for (std::size_t i = 0; i < name_presets.size(); ++i)
		{
			const bool matches = (this->rename_draft_ == name_presets[i]);
			draw_button(
				list, resources, this->session_->small_font,
				preset_pill_rect(i), name_presets[i], pal, true, matches);
		}

		// Retro key grid.
		for (const RenameKey& key : this->rename_keys_)
		{
			const bool is_util = (key.token == "CLR" || key.token == "DEL");
			draw_button(
				list,
				resources,
				this->session_->mono_font,
				key.rect,
				key.label,
				pal,
				true,
				false,
				false);
			if (is_util)
			{
				list.draw_rect(
					labrador::RectangleF(key.rect.x + 3.0f, key.rect.y + key.rect.height - 4.0f,
						key.rect.width - 6.0f, 2.0f),
					key.token == "CLR" ? pal.danger : pal.accent);
			}
		}

		draw_button(
			list, resources, this->session_->mono_font,
			rename_cancel_btn, "CANCEL", pal);
		const bool can_save = !trim_utf8(this->rename_draft_).empty();
		draw_button(
			list, resources, this->session_->mono_font,
			rename_save_btn, "SAVE", pal, true, false, can_save);
	}

	void DeckBuilderState::draw_stats_modal(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		const PaletteColours pal = this->session_->effective_palette();
		const labrador::FontHandle mono = this->session_->mono_font;
		const labrador::FontHandle small = this->session_->small_font;
		const float mid_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			labrador::Colour::black.premultiplied(0.76f));
		draw_panel(list, offset_rect_y(stats_modal_rect, mid_eh), pal.accent, pal.panel, 2.0f);
		draw_centered_text(list, resources, mono,
			labrador::RectangleF(stats_modal_rect.x, 28.0f + mid_eh, stats_modal_rect.width, 17.0f),
			"DECK STATS & LAB", pal.accent);

		// Tab bar: STATS | GOLDFISH
		draw_button(list, resources, small, offset_rect_y(stats_tab_stats_btn, mid_eh),
			"STATS", pal, true, this->stats_modal_tab_ == 0, this->stats_modal_tab_ == 0);
		draw_button(list, resources, small, offset_rect_y(stats_tab_goldfish_btn, mid_eh),
			"GOLDFISH", pal, true, this->stats_modal_tab_ == 1, this->stats_modal_tab_ == 1);

		if (this->stats_modal_tab_ == 1)
		{
			// Play/Draw toggle + status pill
			draw_button(list, resources, small, offset_rect_y(gf_play_draw_btn, mid_eh),
				this->goldfish_on_draw_ ? "ON DRAW" : "ON PLAY", pal, true, this->goldfish_on_draw_, false);
			const labrador::RectangleF status_box(96.0f, 70.0f + mid_eh, 174.0f, 20.0f);
			draw_panel(list, status_box, pal.border, pal.panel_alt, 1.0f);
			const std::string st_txt = this->goldfish_hand_num_ == 0
				? "NEED 7+ CARDS"
				: ("H#" + std::to_string(this->goldfish_hand_num_) +
					" | M" + std::to_string(this->goldfish_mulligans_) +
					" | T" + std::to_string(this->goldfish_turn_) +
					(this->goldfish_kept_ ? " KEPT" : " OPEN"));
			draw_centered_text(list, resources, small, status_box, st_txt, pal.accent);

			// 100-hand Monte Carlo odds summary
			const labrador::RectangleF odds_box(18.0f, 94.0f + mid_eh, 252.0f, 28.0f);
			draw_panel(list, odds_box, pal.border, pal.panel_alt, 1.0f);
			if (this->total_count_ < 7)
			{
				draw_centered_text(list, resources, small, odds_box,
					"Add at least 7 cards to goldfish.", pal.text_muted);
			}
			else
			{
				const std::string odds_line1 =
					"Keep: " + std::to_string(this->goldfish_odds_keep_pct_) +
					"% | Screw: " + std::to_string(this->goldfish_odds_screw_pct_) +
					"% | Flood: " + std::to_string(this->goldfish_odds_flood_pct_) + "%";
				const std::string odds_line2 =
					"T3 avg L: " + std::to_string(this->goldfish_odds_t3_lands_tenths_ / 10) +
					"." + std::to_string(this->goldfish_odds_t3_lands_tenths_ % 10) +
					" | 3+ lands: " + std::to_string(this->goldfish_odds_t3_3lands_pct_) + "%";
				draw_centered_text(list, resources, small,
					labrador::RectangleF(odds_box.x + 4.0f, odds_box.y + 2.0f, odds_box.width - 8.0f, 12.0f),
					odds_line1, pal.text);
				draw_centered_text(list, resources, small,
					labrador::RectangleF(odds_box.x + 4.0f, odds_box.y + 14.0f, odds_box.width - 8.0f, 12.0f),
					odds_line2, pal.accent);
			}

			// Hand list (7 slots max, tap to toggle bottom marks during London Mulligan)
			const labrador::RectangleF hand_box(18.0f, 125.0f + mid_eh, 252.0f, 185.0f);
			draw_panel(list, hand_box, pal.border, pal.panel_alt, 1.0f);
			int marked_btm = 0;
			for (const bool b : this->goldfish_bottom_marks_) if (b) ++marked_btm;
			std::string hand_hdr;
			if (!this->goldfish_kept_ && this->goldfish_mulligans_ > 0)
			{
				hand_hdr = "LONDON MULL: tap " + std::to_string(marked_btm) + "/" +
					std::to_string(this->goldfish_mulligans_) + " to bottom";
			}
			else if (this->goldfish_kept_)
			{
				hand_hdr = "HAND (" + std::to_string(this->goldfish_hand_.size()) +
					") | LIB: " + std::to_string(this->goldfish_library_.size());
			}
			else
			{
				hand_hdr = "OPENING 7 | LIB: " + std::to_string(this->goldfish_library_.size());
			}
			draw_ui_text(list, small, hand_hdr,
				labrador::Vector2F(24.0f, 129.0f + mid_eh),
				(!this->goldfish_kept_ && this->goldfish_mulligans_ > 0) ? pal.accent : pal.text_muted);

			const std::size_t vis = std::min<std::size_t>(7u, this->goldfish_hand_.size());
			for (std::size_t i = 0; i < vis; ++i)
			{
				const std::string& cid = this->goldfish_hand_[i];
				const rules::CardDef* def = world::find_card(this->session_->pack, cid);
				const bool btm = (i < this->goldfish_bottom_marks_.size() && this->goldfish_bottom_marks_[i]);
				const labrador::RectangleF row = offset_rect_y(gf_hand_row_rect(i), mid_eh);
				draw_panel(list, row, btm ? pal.danger : pal.border,
					btm ? pal.bg : pal.panel, btm ? 1.5f : 1.0f);
				if (def != nullptr)
				{
					list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 4.0f, row.height - 4.0f),
						card_accent_colour(*def, pal));
					draw_ui_text(list, small,
						truncate_text(resources, small, def->name, btm ? 142.0f : 162.0f),
						labrador::Vector2F(row.x + 9.0f, row.y + 5.0f),
						btm ? pal.text_muted : pal.text);
					if (btm)
					{
						draw_ui_text(list, small, "BTM",
							labrador::Vector2F(row.x + row.width - 28.0f, row.y + 5.0f), pal.danger);
					}
					else if (def->type == rules::CardType::land)
					{
						draw_ui_text(list, small, "LAND",
							labrador::Vector2F(row.x + row.width - 34.0f, row.y + 5.0f), pal.success);
					}
					else
					{
						draw_mana_cost(list, resources, small,
							row.x + row.width - 4.0f, row.y + row.height * 0.5f,
							def->cost, pal, 4.0f, 64.0f, def->has_x_cost);
					}
				}
				else
				{
					draw_ui_text(list, small, cid,
						labrador::Vector2F(row.x + 8.0f, row.y + 5.0f), pal.text_muted);
				}
			}

			// Turn 1-3 Log box
			const labrador::RectangleF log_box(18.0f, 314.0f + mid_eh, 252.0f, 94.0f);
			draw_panel(list, log_box, pal.border, pal.panel_alt, 1.0f);
			draw_ui_text(list, small, "TURN 1-3 SIM LOG",
				labrador::Vector2F(24.0f, 318.0f + mid_eh), pal.accent);
			const std::string totals = "L:" + std::to_string(this->goldfish_lands_in_play_) +
				" C:" + std::to_string(this->goldfish_creatures_played_) +
				" S:" + std::to_string(this->goldfish_spells_played_);
			draw_ui_text(list, small, totals,
				labrador::Vector2F(186.0f, 318.0f + mid_eh), pal.text_muted);
			for (std::size_t t = 0; t < 3u; ++t)
			{
				const labrador::RectangleF lrow(24.0f, 334.0f + mid_eh + static_cast<float>(t) * 23.0f, 240.0f, 20.0f);
				draw_panel(list, lrow, pal.border, pal.bg, 1.0f);
				const std::string& line = this->goldfish_turn_logs_[t];
				const std::string fallback = "T" + std::to_string(t + 1) + ": -";
				draw_ui_text(list, small,
					truncate_text(resources, small, line.empty() ? fallback : line, lrow.width - 10.0f),
					labrador::Vector2F(lrow.x + 5.0f, lrow.y + 4.0f),
					line.empty() ? pal.text_muted : pal.text);
			}

			// 2x2 Goldfish actions
			const bool can_gf = (this->total_count_ >= 7);
			std::string step_label = "RESET T0";
			if (!this->goldfish_kept_)
			{
				const int keep_n = std::max(1, 7 - this->goldfish_mulligans_);
				step_label = "KEEP (" + std::to_string(keep_n) + ")";
			}
			else if (this->goldfish_turn_ < 3)
			{
				step_label = "SIM T" + std::to_string(this->goldfish_turn_ + 1);
			}
			draw_button(list, resources, small, offset_rect_y(stats_auto_btn, mid_eh),
				"NEW 7", pal, can_gf, false, false);
			draw_button(list, resources, small, offset_rect_y(stats_auto_build_btn, mid_eh),
				"MULLIGAN", pal, can_gf && (this->goldfish_kept_ || this->goldfish_mulligans_ < 6), false, false);
			draw_button(list, resources, small, offset_rect_y(stats_reset_btn, mid_eh),
				step_label, pal, can_gf, false, true);
			draw_button(list, resources, mono, offset_rect_y(stats_close_btn, mid_eh),
				"CLOSE", pal);
			return;
		}

		// Card type breakdown row
		const labrador::RectangleF type_box(18.0f, 70.0f + mid_eh, 252.0f, 20.0f);
		draw_panel(list, type_box, pal.border, pal.panel_alt, 1.0f);
		const std::string type_line =
			"TOT:" + std::to_string(this->deck_stats_.total_cards) +
			" LND:" + std::to_string(this->deck_stats_.lands) +
			" CRT:" + std::to_string(this->deck_stats_.creatures) +
			" SPL:" + std::to_string(this->deck_stats_.spells) +
			" SUP:" + std::to_string(this->deck_stats_.supports) +
			" SB:" + std::to_string(this->deck_stats_.sideboard_cards);
		draw_centered_text(list, resources, small, type_box, type_line, pal.text);

		// Mana curve bar chart (0..6+, clickable MV filters)
		const labrador::RectangleF curve_box(18.0f, 93.0f + mid_eh, 252.0f, 90.0f);
		draw_panel(list, curve_box, pal.border, pal.panel_alt, 1.0f);
		int nonland = 0;
		int mv_sum = 0;
		int max_bucket = 1;
		for (std::size_t i = 0; i < this->deck_stats_.mana_curve.size(); ++i)
		{
			const int c = this->deck_stats_.mana_curve[i];
			nonland += c;
			mv_sum += static_cast<int>(i) * c;
			max_bucket = std::max(max_bucket, c);
		}
		const int avg_tenths = nonland > 0 ? ((mv_sum * 10) / nonland) : 0;
		const std::string avg_str = "AVG MV: " + std::to_string(avg_tenths / 10) + "." + std::to_string(avg_tenths % 10);
		draw_ui_text(list, small, "MANA CURVE",
			labrador::Vector2F(26.0f, 97.0f + mid_eh), pal.text_muted);
		draw_ui_text(list, small, avg_str,
			labrador::Vector2F(188.0f, 97.0f + mid_eh), pal.accent);

		constexpr std::array<const char*, 7> mv_labels = {{ "0", "1", "2", "3", "4", "5", "6+" }};
		const float bar_base = 165.0f + mid_eh;
		const float bar_max_h = 38.0f;
		for (std::size_t i = 0; i < this->deck_stats_.mana_curve.size(); ++i)
		{
			const int c = this->deck_stats_.mana_curve[i];
			const float bx = 30.0f + static_cast<float>(i) * 33.0f;
			const bool active = this->filter_.has_mv(static_cast<int>(i));
			if (active)
			{
				draw_panel(list, offset_rect_y(stats_curve_bar_hit_rect(i), mid_eh),
					pal.accent, pal.panel, 1.0f);
			}
			draw_centered_text(list, resources, small,
				labrador::RectangleF(bx, 111.0f + mid_eh, 24.0f, 12.0f),
				std::to_string(c), active ? pal.accent : (c > 0 ? pal.text : pal.text_muted));
			list.draw_rect(labrador::RectangleF(bx + 1.0f, bar_base, 22.0f, 1.0f),
				active ? pal.accent : pal.border);
			if (c > 0)
			{
				const float h = std::max(3.0f, std::round((static_cast<float>(c) / static_cast<float>(max_bucket)) * bar_max_h));
				list.draw_rect(labrador::RectangleF(bx + 3.0f, bar_base - h, 18.0f, h),
					active ? pal.success : pal.accent);
			}
			draw_centered_text(list, resources, small,
				labrador::RectangleF(bx, 167.0f + mid_eh, 24.0f, 12.0f),
				mv_labels[i], active ? pal.accent : pal.text_muted);
		}

		// Color pip breakdown bars
		const labrador::RectangleF pip_box(18.0f, 186.0f + mid_eh, 252.0f, 82.0f);
		draw_panel(list, pip_box, pal.border, pal.panel_alt, 1.0f);
		draw_ui_text(list, small, "COLOR PIP BREAKDOWN",
			labrador::Vector2F(26.0f, 189.0f + mid_eh), pal.text_muted);
		int max_pip = 1;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			max_pip = std::max(max_pip, this->deck_stats_.color_pips[c]);
		}
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			const auto mc = static_cast<rules::ManaColor>(c);
			const int pips = this->deck_stats_.color_pips[c];
			const float py = 200.0f + mid_eh + static_cast<float>(c) * 13.0f;
			draw_mana_pip(list, resources, small,
				labrador::Vector2F(34.0f, py + 5.0f),
				pal.mana_colors[c], std::string(1, rules::to_char(mc)), 4.5f);
			const labrador::RectangleF track(48.0f, py + 1.0f, 178.0f, 8.0f);
			draw_panel(list, track, pal.border, pal.bg, 1.0f);
			if (pips > 0)
			{
				const float fw = std::max(3.0f, std::round((static_cast<float>(pips) / static_cast<float>(max_pip)) * (track.width - 4.0f)));
				list.draw_rect(labrador::RectangleF(track.x + 2.0f, track.y + 2.0f, fw, track.height - 4.0f),
					pal.mana_colors[c]);
			}
			draw_ui_text(list, small, std::to_string(pips),
				labrador::Vector2F(234.0f, py - 1.0f), pips > 0 ? pal.text : pal.text_muted);
		}

		// Plain-language deck health diagnostics
		const labrador::RectangleF health_box(18.0f, 271.0f + mid_eh, 252.0f, 60.0f);
		draw_panel(list, health_box, pal.border, pal.panel_alt, 1.0f);
		const std::string health_hdr = this->active_modifier_flags_.empty()
			? "DECK HEALTH"
			: ("HEALTH [" + world::format_modifiers_short(this->active_modifier_flags_) + "]");
		draw_ui_text(list, small, health_hdr,
			labrador::Vector2F(26.0f, 274.0f + mid_eh), pal.accent);

		struct HealthTip
		{
			std::string text;
			labrador::Colour colour;
		};
		std::vector<HealthTip> tips;
		const int total = this->deck_stats_.total_cards;
		const int lands = this->deck_stats_.lands;
		const int creatures = this->deck_stats_.creatures;
		const int early = this->deck_stats_.mana_curve[0] +
			this->deck_stats_.mana_curve[1] + this->deck_stats_.mana_curve[2];

		if (!this->validation_.valid && !this->validation_.error.empty())
		{
			tips.push_back(HealthTip{ this->validation_.error, pal.danger });
		}
		if (!this->active_modifier_flags_.empty() && !this->combined_modifier_legality_.legal)
		{
			tips.push_back(HealthTip{ this->combined_modifier_legality_.error, pal.danger });
		}
		if (total == 0)
		{
			tips.push_back(HealthTip{ "Deck empty. Try AUTO-BUILD or add cards.", pal.danger });
		}
		else
		{
			const int land_pct = (lands * 100) / std::max(1, total);
			if (lands == 0)
			{
				tips.push_back(HealthTip{ "Lands: None! Tap AUTO-LANDS.", pal.danger });
			}
			else if (land_pct < 33)
			{
				tips.push_back(HealthTip{
					"Lands: Low (" + std::to_string(land_pct) + "%). Risk of mana screw.",
					pal.danger });
			}
			else if (land_pct > 48)
			{
				tips.push_back(HealthTip{
					"Lands: High (" + std::to_string(land_pct) + "%). May flood often.",
					pal.accent });
			}
			else
			{
				tips.push_back(HealthTip{
					"Lands: Good (" + std::to_string(lands) + "/" + std::to_string(total) +
					", " + std::to_string(land_pct) + "%).",
					pal.success });
			}
			if (nonland > 0 && creatures < std::max(6, nonland / 3))
			{
				tips.push_back(HealthTip{
					"Creatures: Light (" + std::to_string(creatures) + "). Add blockers.",
					pal.accent });
			}
			else
			{
				tips.push_back(HealthTip{
					"Curve: " + std::to_string(early) + " early plays (0-2 MV).",
					pal.success });
			}
		}
		for (std::size_t i = 0; i < std::min<std::size_t>(tips.size(), 3u); ++i)
		{
			draw_ui_text(list, small,
				truncate_text(resources, small, tips[i].text, health_box.width - 14.0f),
				labrador::Vector2F(25.0f, 289.0f + mid_eh + static_cast<float>(i) * 13.0f),
				tips[i].colour);
		}

		// Combinable 2x2 ModifierFlags legality chips (PAUPER / SINGLETON / PEASANT / TRIBAL)
		for (std::size_t i = 0; i < k_deck_format_flags.size(); ++i)
		{
			const rules::ModifierFlag flag = k_deck_format_flags[i];
			const world::ModifierInfo& info = world::modifier_flag_info(flag);
			const world::ModifierLegalityResult& res = this->format_legalities_[i];
			const bool ok = this->validation_.valid && res.legal;
			const bool active = this->active_modifier_flags_.has(flag);
			const labrador::RectangleF chip = offset_rect_y(stats_mod_chip_rect(i), mid_eh);

			const labrador::Colour border = active
				? (ok ? pal.success : pal.danger)
				: (ok ? pal.success : pal.border);
			const labrador::Colour fill = active
				? pal.panel_alt
				: pal.bg;
			draw_panel(list, chip, border, fill, active ? 2.0f : 1.0f);

			std::string title = std::string(info.label);
			for (char& ch : title)
			{
				if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
			}
			title += ok ? ": OK" : ": NO";
			if (active) title = "* " + title;
			draw_centered_text(list, resources, small,
				labrador::RectangleF(chip.x + 3.0f, chip.y + 3.0f, chip.width - 6.0f, 13.0f),
				truncate_text(resources, small, title, chip.width - 6.0f),
				ok ? pal.success : pal.danger);

			std::string note;
			if (!this->validation_.valid)
			{
				note = "Fix deck caps";
			}
			else if (ok)
			{
				note = k_deck_format_desc[i];
			}
			else if (flag == rules::ModifierFlag::tribal)
			{
				note = "Needs 12+ / 50%";
			}
			else if (res.offending_count > 0)
			{
				note = std::to_string(res.offending_count) + " issue(s)";
			}
			else
			{
				note = k_deck_format_desc[i];
			}
			draw_centered_text(list, resources, small,
				labrador::RectangleF(chip.x + 3.0f, chip.y + 17.0f, chip.width - 6.0f, 12.0f),
				truncate_text(resources, small, note, chip.width - 6.0f),
				ok ? pal.text_muted : pal.text);
		}

		// 2x2 Action buttons
		draw_button(list, resources, small, offset_rect_y(stats_auto_btn, mid_eh),
			"AUTO-LANDS", pal, true, false, true);
		draw_button(list, resources, small, offset_rect_y(stats_auto_build_btn, mid_eh),
			"AUTO-BUILD", pal, true, false, false);
		draw_button(list, resources, small, offset_rect_y(stats_reset_btn, mid_eh),
			"RESET STARTER", pal, true, false, false);
		draw_button(list, resources, mono, offset_rect_y(stats_close_btn, mid_eh),
			"CLOSE", pal);
	}

	void DeckBuilderState::draw_toast(
		labrador::DrawList& list,
		const labrador::RenderResources& resources) const
	{
		if (this->toast_timer_ <= 0.0f || this->toast_text_.empty())
		{
			return;
		}
		const PaletteColours pal = this->session_->effective_palette();
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float y = this->rename_open_ ? 393.0f : (422.0f + eh);
		const labrador::RectangleF rect(18.0f, y, 252.0f, 20.0f);
		const labrador::FontHandle toast_font = route_accessible_font(this->session_->small_font);
		draw_panel(list, rect, pal.accent, pal.bg, 1.5f);
		const std::string msg = truncate_text(
			resources, toast_font, this->toast_text_, rect.width - 12.0f, list.camera().scale);
		draw_centered_text(list, resources, toast_font, rect, msg, pal.accent);
	}

	void DeckBuilderState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid() || this->session_ == nullptr)
		{
			return;
		}
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours pal = this->session_->effective_palette();
		const float ring_pulse = this->session_->save.reduce_motion ? 0.0f : this->focus_pulse_;

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			pal.bg);

		this->draw_top_slot_bar(list, resources);
		this->draw_deck_header(list, resources);
		this->draw_mana_curve(list, resources);
		this->draw_land_strip(list, resources);
		this->draw_filter_bar(list, resources);
		this->draw_card_list(list, resources);
		this->draw_bottom_bar(list, resources);

		if (this->rename_open_)
		{
			this->draw_rename_modal(list, resources);
			if (this->session_->last_ui_input().show_focus_ring())
			{
				const std::size_t key_count = this->rename_keys_.size();
				labrador::RectangleF target = rename_save_btn;
				if (this->rename_focus_ < key_count)
				{
					target = this->rename_keys_[this->rename_focus_].rect;
				}
				else if (this->rename_focus_ == key_count)
				{
					target = rename_cancel_btn;
				}
				draw_focus_ring(list, target, pal, ring_pulse);
			}
		}
		if (this->stats_modal_open_)
		{
			const float mid_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
			this->draw_stats_modal(list, resources);
			if (this->confirm_action_ == ConfirmAction::none &&
				this->session_->last_ui_input().show_focus_ring())
			{
				labrador::RectangleF target = stats_close_btn;
				if (this->stats_modal_focus_ == 0) target = stats_auto_btn;
				else if (this->stats_modal_focus_ == 1) target = stats_auto_build_btn;
				else if (this->stats_modal_focus_ == 2) target = stats_reset_btn;
				else if (this->stats_modal_tab_ == 0 && this->stats_modal_focus_ >= 4 && this->stats_modal_focus_ <= 10)
				{
					target = stats_curve_bar_hit_rect(
						static_cast<std::size_t>(this->stats_modal_focus_ - 4));
				}
				else if (this->stats_modal_tab_ == 0 && this->stats_modal_focus_ >= 11 && this->stats_modal_focus_ <= 14)
				{
					target = stats_mod_chip_rect(
						static_cast<std::size_t>(this->stats_modal_focus_ - 11));
				}
				else if (this->stats_modal_tab_ == 1 && this->stats_modal_focus_ == 4)
				{
					target = gf_play_draw_btn;
				}
				else if (this->stats_modal_tab_ == 1 && this->stats_modal_focus_ >= 5 && this->stats_modal_focus_ <= 11)
				{
					target = gf_hand_row_rect(static_cast<std::size_t>(this->stats_modal_focus_ - 5));
				}
				else if (this->stats_modal_focus_ == 15)
				{
					target = stats_tab_stats_btn;
				}
				else if (this->stats_modal_focus_ == 16)
				{
					target = stats_tab_goldfish_btn;
				}
				draw_focus_ring(
					list,
					offset_rect_y(target, mid_eh),
					pal,
					ring_pulse);
			}
		}
		if (this->filter_sheet_.is_open())
		{
			this->filter_sheet_.draw(
				list,
				resources,
				this->session_->mono_font,
				this->session_->small_font,
				pal,
				this->filter_,
				this->filter_sheet_options(),
				static_cast<int>(this->filtered_card_ids_.size()),
				this->view_height_,
				this->session_->last_ui_input().show_focus_ring(),
				ring_pulse);
		}
		if (!this->rename_open_ && !this->stats_modal_open_ &&
			this->confirm_action_ == ConfirmAction::none &&
			!this->filter_sheet_.is_open() &&
			!this->inspected_card_id_.has_value() &&
			this->session_->last_ui_input().show_focus_ring())
		{
			const float eh = std::max(0.0f, this->view_height_ - logical_height);
			const std::size_t start = this->page_ * rows_per_page;
			const std::size_t vis_rows = (this->filtered_card_ids_.size() > start)
				? std::min(rows_per_page, this->filtered_card_ids_.size() - start)
				: 0;
			labrador::RectangleF target = offset_rect_y(bottom_back_btn, eh);
			if (this->focus_zone_ == 3)
			{
				if (this->header_focus_ == 0) target = rename_btn;
				else if (this->header_focus_ == 1) target = use_deck_btn;
				else if (this->header_focus_ == 2) target = export_code_btn;
				else target = import_code_btn;
			}
			else if (this->focus_zone_ == 0)
			{
				if (this->curve_focus_ < 7) target = curve_bar_hit_rect(this->curve_focus_);
				else if (this->curve_focus_ == 7) target = stats_open_btn;
				else if (this->curve_focus_ == 8) target = auto_lands_btn;
				else target = auto_build_btn;
			}
			else if (this->focus_zone_ == 4 && this->land_focus_ < this->land_tiles_.size())
			{
				target = this->land_tiles_[this->land_focus_].tile_rect;
			}
			else if (this->focus_zone_ == 1)
			{
				target = (this->bar_focus_ == 0) ? upgrade_sort_btn : filter_sheet_btn;
			}
			else if (this->list_focus_ < vis_rows)
			{
				target = list_row_rect(this->list_focus_);
			}
			draw_focus_ring(list, target, pal, ring_pulse);
		}
		if (this->inspected_card_id_.has_value())
		{
			if (const rules::CardDef* card =
				world::find_card(this->session_->pack, *this->inspected_card_id_))
			{
				const bool is_special = card->is_token || world::is_unlimited_land(*card);
				const int owned = world::owned_card_count(
					this->session_->save, this->session_->pack, card->id);
				const bool unowned = !is_special && owned == 0;
				const bool foiled = world::is_card_foiled(this->session_->save, card->id);
				std::string footer;
				if (!is_special)
				{
					footer = "Own " + std::to_string(owned) + " | " +
						std::to_string(this->session_->save.crafting_shards) + " SH";
					if (const world::DeckUpgradeSuggestion* upg =
						this->find_upgrade_suggestion(card->id))
					{
						footer += " | UPG";
						if (!upg->remove_card_id.empty())
						{
							if (const rules::CardDef* rem =
								world::find_card(this->session_->pack, upg->remove_card_id))
							{
								footer += " cut " + rem->name;
							}
						}
					}
					else if (unowned)
					{
						footer = unowned_inspector_footer(this->session_->pack, *card);
					}
					else if (owned == 1)
					{
						footer += " | Keep at least 1 copy";
					}
					footer = truncate_text(
						resources,
						route_accessible_font(this->session_->small_font),
						footer,
						244.0f,
						list.camera().scale);
				}
				else
				{
					footer = "Tap anywhere / Esc to close";
				}
				draw_card_inspector_overlay(
					list,
					resources,
					this->session_->title_font,
					this->session_->mono_font,
					this->session_->small_font,
					*card,
					nullptr,
					this->inspected_wrapped_rules_,
					this->inspected_wrapped_flavor_,
					pal,
					true,
					footer,
					&this->session_->assets,
					{},
					nullptr,
					nullptr,
					{},
					this->view_height_,
					0.0f,
					true,
					foiled,
					this->focus_pulse_,
					this->session_->save.reduce_motion);

				if (!is_special)
				{
					const InspectorActionBar bar = deck_inspector_action_bar(this->view_height_);
					const int craft_cost = world::single_card_craft_cost(this->session_->pack, *card);
					const bool can_craft = world::can_craft_single_card(
						this->session_->save, this->session_->pack, card->id);
					const bool can_salvage = world::can_salvage_card(
						this->session_->save, this->session_->pack, card->id);
					const std::string craft_lbl = craft_cost > 0
						? ("CRAFT " + std::to_string(craft_cost))
						: "CRAFT";
					const int slvg_shards = world::shard_refund_for_rarity(this->session_->pack, card->rarity);
					const int slvg_coins = salvage_coin_refund(this->session_->pack, card->rarity);
					const std::string slvg_lbl = can_salvage
						? (slvg_shards > 0
							? ("SLVG +" + std::to_string(slvg_shards) + "S")
							: ("SLVG +" + std::to_string(slvg_coins)))
						: "SALVAGE";
					draw_button(list, resources, this->session_->small_font, bar.craft_btn,
						truncate_text(resources, this->session_->small_font, craft_lbl, bar.craft_btn.width - 4.0f),
						pal, can_craft, false, can_craft);
					draw_button(list, resources, this->session_->small_font, bar.salvage_btn,
						truncate_text(resources, this->session_->small_font, slvg_lbl, bar.salvage_btn.width - 4.0f),
						pal, can_salvage, false, false);
					draw_button(list, resources, this->session_->small_font, bar.close_btn,
						"CLOSE", pal, true, false, false);
					if (this->confirm_action_ == ConfirmAction::none &&
						this->session_->last_ui_input().show_focus_ring())
					{
						labrador::RectangleF target = bar.close_btn;
						if (this->inspector_action_focus_ == 0) target = bar.craft_btn;
						else if (this->inspector_action_focus_ == 1) target = bar.salvage_btn;
						draw_focus_ring(list, target, pal, ring_pulse);
					}
				}
			}
		}
		if (this->confirm_action_ != ConfirmAction::none)
		{
			this->draw_confirm_modal(list, resources);
		}

		this->draw_toast(list, resources);
		this->session_->draw_status_banner(list, resources, this->view_height_);
	}
}
