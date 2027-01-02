#include "game/states/shop_state.h"
#include "rules/compact_sort.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/colour.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/states/booster_open_state.h"
#include "world/campaign.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace manaclub::game
{
namespace
{
	constexpr float toast_duration_sec = 2.4f;
	constexpr std::size_t deals_per_row = 3;
	constexpr std::size_t packs_per_page_full = 3;
	constexpr std::size_t packs_per_page_compact = 2;
	constexpr std::size_t singles_per_page = 5;
	constexpr std::size_t cosmetics_per_page = 5;
	constexpr int max_open_all_batch = 100;
	constexpr std::array<int, 3> booster_qty_options = {1, 3, 5};

	const labrador::RectangleF header_rect(12.0f, 10.0f, 264.0f, 48.0f);
	const labrador::RectangleF packs_tab_btn(12.0f, 62.0f, 85.0f, 24.0f);
	const labrador::RectangleF singles_tab_btn(101.0f, 62.0f, 86.0f, 24.0f);
	const labrador::RectangleF cosmetics_tab_btn(191.0f, 62.0f, 85.0f, 24.0f);

	// Packs tab controls.
	const labrador::RectangleF qty_bar_label_rect(12.0f, 90.0f, 114.0f, 20.0f);
	const labrador::RectangleF deals_panel_rect(12.0f, 113.0f, 264.0f, 76.0f);
	const labrador::RectangleF deals_prev_btn(138.0f, 116.0f, 18.0f, 16.0f);
	const labrador::RectangleF deals_next_btn(158.0f, 116.0f, 18.0f, 16.0f);
	const labrador::RectangleF deals_reroll_btn(184.0f, 116.0f, 88.0f, 16.0f);

	// Singles tab controls.
	const labrador::RectangleF missing_filter_btn(192.0f, 90.0f, 84.0f, 22.0f);
	const labrador::RectangleF salvage_bar_rect(12.0f, 115.0f, 264.0f, 22.0f);
	const labrador::RectangleF salvage_btn(186.0f, 117.0f, 86.0f, 18.0f);

	// Shared footer controls.
	const labrador::RectangleF toast_rect(16.0f, 388.0f, 256.0f, 18.0f);
	const labrador::RectangleF prev_page_btn(12.0f, 410.0f, 56.0f, 38.0f);
	const labrador::RectangleF page_label_rect(76.0f, 410.0f, 136.0f, 38.0f);
	const labrador::RectangleF next_page_btn(220.0f, 410.0f, 56.0f, 38.0f);
	const labrador::RectangleF back_btn(12.0f, 458.0f, 264.0f, 42.0f);

	labrador::RectangleF qty_button_rect(std::size_t index) noexcept
	{
		return labrador::RectangleF(132.0f + static_cast<float>(index) * 50.0f, 90.0f, 44.0f,
									20.0f);
	}

	labrador::RectangleF deal_card_rect(std::size_t vis_index, std::size_t vis_count) noexcept
	{
		const float inner_x = deals_panel_rect.x + 4.0f;
		const float inner_w = deals_panel_rect.width - 8.0f;
		const float gap = 4.0f;
		const std::size_t count = std::max<std::size_t>(1u, vis_count);
		const float w = std::floor((inner_w - static_cast<float>(count - 1u) * gap) /
								   static_cast<float>(count));
		return labrador::RectangleF(inner_x + static_cast<float>(vis_index) * (w + gap),
									deals_panel_rect.y + 22.0f, w, 50.0f);
	}

	labrador::RectangleF bonus_banner_rect(bool has_deals) noexcept
	{
		if (has_deals)
		{
			return labrador::RectangleF(12.0f, 192.0f, 264.0f, 46.0f);
		}
		return labrador::RectangleF(12.0f, 116.0f, 264.0f, 58.0f);
	}

	labrador::RectangleF open_free_button_rect(bool has_deals, bool multi) noexcept
	{
		const labrador::RectangleF banner = bonus_banner_rect(has_deals);
		if (multi)
		{
			const float h = has_deals ? 18.0f : 22.0f;
			return labrador::RectangleF(banner.x + 156.0f, banner.y + 4.0f, 100.0f, h);
		}
		return labrador::RectangleF(banner.x + 154.0f, banner.y + (has_deals ? 7.0f : 9.0f), 102.0f,
									has_deals ? 32.0f : 40.0f);
	}

	labrador::RectangleF open_all_bonus_button_rect(bool has_deals) noexcept
	{
		const labrador::RectangleF banner = bonus_banner_rect(has_deals);
		const float h = has_deals ? 18.0f : 22.0f;
		return labrador::RectangleF(banner.x + 156.0f, banner.y + banner.height - h - 4.0f, 100.0f,
									h);
	}

	labrador::RectangleF booster_card_rect(std::size_t slot, bool has_deals,
										   bool has_banner) noexcept
	{
		if (has_deals && has_banner)
		{
			return labrador::RectangleF(12.0f, 242.0f + static_cast<float>(slot) * 74.0f, 264.0f,
										69.0f);
		}
		if (has_deals)
		{
			return labrador::RectangleF(12.0f, 196.0f + static_cast<float>(slot) * 94.0f, 264.0f,
										88.0f);
		}
		if (has_banner)
		{
			return labrador::RectangleF(12.0f, 180.0f + static_cast<float>(slot) * 104.0f, 264.0f,
										98.0f);
		}
		return labrador::RectangleF(12.0f, 118.0f + static_cast<float>(slot) * 90.0f, 264.0f,
									84.0f);
	}

	labrador::RectangleF booster_buy_button_rect(const labrador::RectangleF& card_rect) noexcept
	{
		const float btn_h =
			card_rect.height >= 92.0f ? 38.0f : (card_rect.height >= 80.0f ? 34.0f : 28.0f);
		const float btn_w = card_rect.height >= 80.0f ? 76.0f : 72.0f;
		return labrador::RectangleF(card_rect.x + card_rect.width - (btn_w + 8.0f),
									card_rect.y + card_rect.height - (btn_h + 6.0f), btn_w, btn_h);
	}

	labrador::RectangleF color_filter_pill_rect(std::size_t index) noexcept
	{
		if (index == 0)
		{
			return labrador::RectangleF(12.0f, 90.0f, 34.0f, 22.0f);
		}
		return labrador::RectangleF(49.0f + static_cast<float>(index - 1) * 28.0f, 90.0f, 25.0f,
									22.0f);
	}

	labrador::RectangleF single_row_rect(std::size_t slot) noexcept
	{
		return labrador::RectangleF(12.0f, 141.0f + static_cast<float>(slot) * 53.0f, 264.0f,
									50.0f);
	}

	int salvage_coin_refund(const world::PackData& pack, rules::CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return std::max(0, pack.duplicate_refund.common);
		case rules::CardRarity::uncommon:
			return std::max(0, pack.duplicate_refund.uncommon);
		case rules::CardRarity::rare:
			return std::max(0, pack.duplicate_refund.rare);
		}
		return 0;
	}

	labrador::RectangleF single_inspect_rect(const labrador::RectangleF& row) noexcept
	{
		return labrador::RectangleF(row.x, row.y, 128.0f, row.height);
	}

	labrador::RectangleF single_buy_button_rect(const labrador::RectangleF& row) noexcept
	{
		return labrador::RectangleF(row.x + 131.0f, row.y + 17.0f, 41.0f, 29.0f);
	}

	labrador::RectangleF single_craft_button_rect(const labrador::RectangleF& row) noexcept
	{
		return labrador::RectangleF(row.x + 174.0f, row.y + 17.0f, 43.0f, 29.0f);
	}

	labrador::RectangleF single_salvage_button_rect(const labrador::RectangleF& row) noexcept
	{
		return labrador::RectangleF(row.x + 219.0f, row.y + 17.0f, 41.0f, 29.0f);
	}

	struct SalvageModalLayout
	{
		labrador::RectangleF panel;
		labrador::RectangleF confirm_btn;
		labrador::RectangleF cancel_btn;
	};

	SalvageModalLayout salvage_modal_layout(float view_height) noexcept
	{
		const float mid_eh = std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
		return SalvageModalLayout{
			labrador::RectangleF(20.0f, 174.0f + mid_eh, 248.0f, 152.0f),
			labrador::RectangleF(30.0f, 278.0f + mid_eh, 110.0f, 38.0f),
			labrador::RectangleF(148.0f, 278.0f + mid_eh, 110.0f, 38.0f),
		};
	}

	struct InspectorBarLayout
	{
		labrador::RectangleF buy_btn;
		labrador::RectangleF craft_btn;
		labrador::RectangleF salvage_btn;
		labrador::RectangleF close_btn;
	};

	InspectorBarLayout shop_inspector_bar_layout(float view_height) noexcept
	{
		const float frame_y =
			76.0f + std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
		const float y = frame_y + 332.0f;
		return InspectorBarLayout{
			labrador::RectangleF(16.0f, y, 62.0f, 34.0f),
			labrador::RectangleF(82.0f, y, 62.0f, 34.0f),
			labrador::RectangleF(148.0f, y, 62.0f, 34.0f),
			labrador::RectangleF(214.0f, y, 58.0f, 34.0f),
		};
	}

	labrador::RectangleF cosmetic_filter_pill_rect(std::size_t index) noexcept
	{
		constexpr std::array<float, 6> xs = {{12.0f, 51.0f, 94.0f, 139.0f, 180.0f, 225.0f}};
		constexpr std::array<float, 6> ws = {{36.0f, 40.0f, 42.0f, 38.0f, 42.0f, 51.0f}};
		const std::size_t idx = std::min(index, xs.size() - 1u);
		return labrador::RectangleF(xs[idx], 90.0f, ws[idx], 22.0f);
	}

	labrador::RectangleF cosmetic_row_rect(std::size_t slot) noexcept
	{
		return labrador::RectangleF(12.0f, 118.0f + static_cast<float>(slot) * 57.0f, 264.0f,
									53.0f);
	}

	labrador::RectangleF cosmetic_inspect_rect(const labrador::RectangleF& row) noexcept
	{
		return labrador::RectangleF(row.x, row.y, 180.0f, row.height);
	}

	labrador::RectangleF cosmetic_action_button_rect(const labrador::RectangleF& row) noexcept
	{
		return labrador::RectangleF(row.x + 184.0f, row.y + 19.0f, 76.0f, 28.0f);
	}

	int total_regular_badge_count(const world::PackData& pack) noexcept
	{
		int count = 0;
		for (const world::ClubDef& club : pack.clubs)
		{
			if (!club.is_champion)
			{
				++count;
			}
		}
		return count;
	}

	bool is_late_game_booster(const world::PackData& pack,
							  const world::BoosterDef& booster) noexcept
	{
		if (booster.required_badges <= 0)
		{
			return false;
		}
		const int total_badges = total_regular_badge_count(pack);
		if (total_badges <= 0)
		{
			return booster.required_badges >= 3;
		}
		const int threshold = (total_badges >= 4) ? (total_badges - 1) : std::max(1, total_badges);
		return booster.required_badges >= threshold;
	}

	int count_surplus_copies(const world::CampaignSave& save, const world::PackData& pack) noexcept
	{
		const int max_copies = std::max(1, pack.max_copies_per_card);
		int surplus = 0;
		for (const auto& [card_id, count] : save.collection)
		{
			if (count <= max_copies)
			{
				continue;
			}
			const rules::CardDef* card = world::find_card(pack, card_id);
			if (card == nullptr || card->is_token || world::is_unlimited_land(*card))
			{
				continue;
			}
			surplus += (count - max_copies);
		}
		return surplus;
	}

	std::vector<rules::ManaColor> collect_booster_colors(const world::BoosterDef& booster)
	{
		std::array<bool, rules::mana_color_count> seen{};
		for (const world::BoosterSlot& slot : booster.slots)
		{
			for (const rules::ManaColor color : slot.colors)
			{
				seen[rules::color_index(color)] = true;
			}
		}
		std::vector<rules::ManaColor> colors;
		for (std::size_t i = 0; i < rules::mana_color_count; ++i)
		{
			if (seen[i])
			{
				colors.push_back(static_cast<rules::ManaColor>(i));
			}
		}
		return colors;
	}

	int count_booster_cards(const world::BoosterDef& booster) noexcept
	{
		int total = 0;
		for (const world::BoosterSlot& slot : booster.slots)
		{
			total += std::max(0, slot.count);
		}
		return total;
	}

	std::string format_booster_summary(const world::BoosterDef& booster)
	{
		int common = 0;
		int uncommon = 0;
		int rare = 0;
		for (const world::BoosterSlot& slot : booster.slots)
		{
			const int count = std::max(0, slot.count);
			switch (slot.rarity)
			{
			case rules::CardRarity::common:
				common += count;
				break;
			case rules::CardRarity::uncommon:
				uncommon += count;
				break;
			case rules::CardRarity::rare:
				rare += count;
				break;
			}
		}
		const int total = common + uncommon + rare;
		std::string out = std::to_string(total) + (total == 1 ? " card" : " cards");
		std::string breakdown;
		if (common > 0)
		{
			breakdown += std::to_string(common) + "C";
		}
		if (uncommon > 0)
		{
			if (!breakdown.empty())
				breakdown += " ";
			breakdown += std::to_string(uncommon) + "U";
		}
		if (rare > 0)
		{
			if (!breakdown.empty())
				breakdown += " ";
			breakdown += std::to_string(rare) + "R";
		}
		if (!breakdown.empty())
		{
			out += " (" + breakdown + ")";
		}
		return out;
	}

	std::string format_badge_requirement(int required_badges)
	{
		return "Need " + std::to_string(required_badges) +
			   (required_badges == 1 ? " Badge" : " Badges");
	}

	int card_primary_color_sort(const rules::CardDef& card) noexcept
	{
		for (std::size_t i = 0; i < rules::mana_color_count; ++i)
		{
			if (card.cost.colored[i] > 0)
			{
				return static_cast<int>(i);
			}
		}
		if (card.color.has_value())
		{
			return static_cast<int>(rules::color_index(*card.color));
		}
		return static_cast<int>(rules::mana_color_count);
	}

	bool card_matches_color_filter(const rules::CardDef& card,
								   const std::optional<rules::ManaColor>& filter) noexcept
	{
		if (!filter.has_value())
		{
			return true;
		}
		if (card.type == rules::CardType::land && rules::card_produces_color(card, *filter))
		{
			return true;
		}
		if (card.cost.colored[rules::color_index(*filter)] > 0)
		{
			return true;
		}
		return card.color.has_value() && *card.color == *filter;
	}

	std::string rarity_short_label(rules::CardRarity rarity)
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return "C";
		case rules::CardRarity::uncommon:
			return "U";
		case rules::CardRarity::rare:
			return "R";
		}
		return "C";
	}

	const char* cosmetic_kind_label(world::CosmeticKind kind) noexcept
	{
		switch (kind)
		{
		case world::CosmeticKind::playmat:
			return "Playmat";
		case world::CosmeticKind::card_back:
			return "Card Back";
		case world::CosmeticKind::avatar:
			return "Avatar";
		case world::CosmeticKind::foil_upgrade:
			return "Foil Upgrade";
		}
		return "Cosmetic";
	}

	std::string compact_type_and_cost(const rules::CardDef& card)
	{
		std::string tag;
		switch (card.type)
		{
		case rules::CardType::creature:
			tag = "CRT " + std::to_string(card.power) + "/" + std::to_string(card.toughness);
			break;
		case rules::CardType::sorcery:
			tag = "SORC";
			break;
		case rules::CardType::instant:
			tag = "INST";
			break;
		case rules::CardType::land:
			tag = "LAND";
			break;
		case rules::CardType::artifact:
			tag = card.is_equipment ? "EQP" : "ART";
			break;
		case rules::CardType::enchantment:
			tag = card.is_aura ? "AURA" : "ENCH";
			break;
		case rules::CardType::ally:
			tag = "ALLY " + std::to_string(card.starting_loyalty);
			break;
		}
		tag += " ";
		tag += rules::format_mana_cost(card.cost);
		return tag;
	}

	std::string format_single_price(const labrador::RenderResources& resources,
									labrador::FontHandle font, int price,
									const std::string& currency_name, float max_width,
									float camera_scale = 1.0f)
	{
		const std::string with_name = std::to_string(price) + " " + currency_name;
		if (measure_ui_text(resources, font, with_name, camera_scale).x <= max_width)
		{
			return with_name;
		}
		return std::to_string(price);
	}

	std::optional<std::size_t>
	find_cosmetic_foil_card_index(const world::PackData& pack, world::CosmeticKind kind,
								  std::string_view target_card_id) noexcept
	{
		if (kind != world::CosmeticKind::foil_upgrade || target_card_id.empty())
		{
			return std::nullopt;
		}
		for (std::size_t ci = 0; ci < pack.cards.size(); ++ci)
		{
			if (pack.cards[ci].id == target_card_id)
			{
				return ci;
			}
		}
		return std::nullopt;
	}

	struct ShopNavLayout
	{
		bool has_deals = false;
		bool has_deal_pager = false;
		std::size_t deal_start = 0;
		std::size_t vis_deals = 0;
		std::size_t deal_pager_slots = 0;
		std::size_t deal_nav_slots = 0;
		bool has_banner = false;
		std::size_t bonus_count = 0;
		std::size_t bonus_nav_slots = 0;
		std::size_t singles_top_slots = 0;
		std::size_t start_idx = 0;
		std::size_t vis_count = 0;
		std::size_t nav_slots = 1;
	};

	ShopNavLayout build_shop_nav_layout(bool is_packs_tab, bool is_singles_tab,
										std::size_t deal_count, std::size_t deal_page,
										std::size_t deal_pages, std::size_t bonus_count,
										std::size_t total_items, std::size_t active_page,
										std::size_t per_page) noexcept
	{
		ShopNavLayout layout;
		layout.has_deals = is_packs_tab && (deal_count > 0u);
		layout.has_deal_pager = layout.has_deals && (deal_pages > 1u);
		layout.deal_start = deal_page * deals_per_row;
		layout.vis_deals = (layout.has_deals && deal_count > layout.deal_start)
							   ? std::min(deals_per_row, deal_count - layout.deal_start)
							   : 0u;
		layout.deal_pager_slots = layout.has_deal_pager ? 2u : 0u;
		layout.deal_nav_slots =
			layout.has_deals ? (layout.deal_pager_slots + 1u + layout.vis_deals) : 0u;
		layout.bonus_count = bonus_count;
		layout.has_banner = is_packs_tab && (bonus_count > 0u);
		layout.bonus_nav_slots = layout.has_banner ? (bonus_count > 1u ? 2u : 1u) : 0u;
		layout.singles_top_slots = is_singles_tab ? 2u : 0u;
		layout.start_idx = active_page * per_page;
		layout.vis_count = (total_items > layout.start_idx)
							   ? std::min(per_page, total_items - layout.start_idx)
							   : 0u;
		layout.nav_slots = layout.deal_nav_slots + layout.bonus_nav_slots +
						   layout.singles_top_slots + layout.vis_count + 1u;
		return layout;
	}

	labrador::Colour parse_cosmetic_hex(std::string_view hex,
										const labrador::Colour& fallback) noexcept
	{
		if (hex.empty())
		{
			return fallback;
		}
		if (hex.front() == '#')
		{
			hex.remove_prefix(1);
		}
		return labrador::colour_from_hex(hex).value_or(fallback);
	}

	void draw_shard_diamond(labrador::DrawList& list, const labrador::Vector2F& center,
							float radius, const labrador::Colour& fill)
	{
		const std::array<labrador::Vector2F, 4> pts = {{
			labrador::Vector2F(center.x, center.y - radius),
			labrador::Vector2F(center.x + radius * 0.8f, center.y),
			labrador::Vector2F(center.x, center.y + radius),
			labrador::Vector2F(center.x - radius * 0.8f, center.y),
		}};
		list.draw_polygon(pts, fill);
	}

	void draw_pack_crest(labrador::DrawList& list, const labrador::RenderResources& resources,
						 labrador::FontHandle small_font, const labrador::RectangleF& rect,
						 const labrador::Colour& tint, int card_count,
						 const PaletteColours& palette, bool locked)
	{
		const labrador::Colour body = locked ? palette.panel_alt : tint;
		const labrador::Colour border = locked ? palette.panel_alt : palette.text;
		const labrador::Colour crimp = locked ? palette.bg : palette.accent;

		list.draw_rect(labrador::RectangleF(rect.x + 2.0f, rect.y + 3.0f, rect.width, rect.height),
					   labrador::Colour::black.premultiplied(0.45f));

		draw_panel(list, rect, border, body, 1.5f);

		const float crimp_h = rect.height >= 50.0f ? 7.0f : 5.0f;
		list.draw_rect(
			labrador::RectangleF(rect.x + 2.0f, rect.y + 2.0f, rect.width - 4.0f, crimp_h), crimp);
		list.draw_rect(labrador::RectangleF(rect.x + 2.0f, rect.y + rect.height - crimp_h - 2.0f,
											rect.width - 4.0f, crimp_h),
					   crimp);

		for (float tx = rect.x + 5.0f; tx < rect.x + rect.width - 5.0f; tx += 6.0f)
		{
			list.draw_rect(labrador::RectangleF(tx, rect.y + 2.0f, 2.0f, crimp_h - 2.0f),
						   palette.bg);
			list.draw_rect(
				labrador::RectangleF(tx, rect.y + rect.height - crimp_h, 2.0f, crimp_h - 2.0f),
				palette.bg);
		}

		if (!locked)
		{
			list.draw_rect(labrador::RectangleF(rect.x + 6.0f, rect.y + crimp_h + 4.0f, 6.0f,
												rect.height - (crimp_h + 4.0f) * 2.0f),
						   labrador::Colour::white.premultiplied(0.18f));
		}

		const float cx = rect.x + rect.width * 0.5f;
		const float cy = rect.y + rect.height * 0.5f;
		const float rx = rect.width * 0.34f;
		const float ry = rect.height * 0.24f;
		const std::array<labrador::Vector2F, 4> diamond = {{
			labrador::Vector2F(cx, cy - ry),
			labrador::Vector2F(cx + rx, cy),
			labrador::Vector2F(cx, cy + ry),
			labrador::Vector2F(cx - rx, cy),
		}};
		list.draw_polygon(diamond, palette.bg);

		const labrador::Colour ink = locked ? palette.text_muted : palette.accent;
		const std::string label = locked ? "LOCK" : std::to_string(card_count);
		draw_centered_text(list, resources, small_font, rect, label, ink);

		if (locked)
		{
			list.draw_rect(rect, labrador::Colour::black.premultiplied(0.38f));
		}
	}

	void draw_playmat_swatch(labrador::DrawList& list, const labrador::RectangleF& rect,
							 const labrador::Colour& primary, const labrador::Colour& secondary,
							 const labrador::Colour& accent)
	{
		draw_panel(list, rect, accent, secondary, 1.5f);
		const float inset = 3.0f;
		const labrador::RectangleF felt(rect.x + inset, rect.y + inset, rect.width - inset * 2.0f,
										rect.height - inset * 2.0f);
		list.draw_rect(felt, primary);
		const float mid_y = std::floor(felt.y + felt.height * 0.5f);
		list.draw_rect(labrador::RectangleF(felt.x + 2.0f, mid_y, felt.width - 4.0f, 1.0f), accent);
		for (int i = 0; i < 2; ++i)
		{
			const float zx = felt.x + 4.0f + static_cast<float>(i) * 14.0f;
			draw_panel(list, labrador::RectangleF(zx, felt.y + 4.0f, 10.0f, 10.0f), accent,
					   secondary, 1.0f);
			draw_panel(list, labrador::RectangleF(zx, mid_y + 4.0f, 10.0f, 10.0f), accent,
					   secondary, 1.0f);
		}
	}

	void draw_card_back_swatch(labrador::DrawList& list, const labrador::RectangleF& rect,
							   const labrador::Colour& primary, const labrador::Colour& secondary,
							   const labrador::Colour& accent)
	{
		draw_panel(list, rect, accent, secondary, 1.5f);
		const labrador::RectangleF inner(rect.x + 3.0f, rect.y + 3.0f, rect.width - 6.0f,
										 rect.height - 6.0f);
		draw_panel(list, inner, accent, primary, 1.0f);
		const float cx = inner.x + inner.width * 0.5f;
		const float cy = inner.y + inner.height * 0.5f;
		const float rx = std::max(2.0f, inner.width * 0.30f);
		const float ry = std::max(2.0f, inner.height * 0.28f);
		const std::array<labrador::Vector2F, 4> diamond = {{
			labrador::Vector2F(cx, cy - ry),
			labrador::Vector2F(cx + rx, cy),
			labrador::Vector2F(cx, cy + ry),
			labrador::Vector2F(cx - rx, cy),
		}};
		list.draw_polygon(diamond, accent);
		const std::array<labrador::Vector2F, 4> core = {{
			labrador::Vector2F(cx, cy - ry * 0.5f),
			labrador::Vector2F(cx + rx * 0.5f, cy),
			labrador::Vector2F(cx, cy + ry * 0.5f),
			labrador::Vector2F(cx - rx * 0.5f, cy),
		}};
		list.draw_polygon(core, secondary);
	}
} // namespace

ShopState::ShopState(std::shared_ptr<GameSession> session) : session_(std::move(session))
{
	if (this->session_ == nullptr || this->session_->app == nullptr)
	{
		throw std::invalid_argument("ShopState requires an initialized GameSession.");
	}
}

void ShopState::init()
{
	this->tab_ = ShopTab::packs;
	this->booster_qty_ = 1;
	this->color_filter_.reset();
	this->missing_only_ = false;
	this->cosmetic_filter_ = CosmeticFilter::all;
	this->deal_page_ = 0;
	this->packs_page_ = 0;
	this->singles_page_ = 0;
	this->cosmetics_page_ = 0;
	this->close_inspector();
	this->pending_salvage_card_index_.reset();
	this->salvage_confirm_focus_ = 1;
	this->pulse_time_ = 0.0f;
	this->focus_index_ = 0;
	this->toast_text_.clear();
	this->toast_timer_ = 0.0f;
	this->toast_is_success_ = false;
	this->seen_reload_generation_ = this->session_->reload_generation();
	this->session_->stop_rumble();
	this->rebuild_deals();
	this->rebuild_filtered_singles();
	this->rebuild_cosmetic_items();
	this->clamp_all_pages();
	this->refresh_view();
	this->session_->announce_accessibility(
		"Booster shop. " + std::to_string(this->session_->save.currency) + " " +
			this->session_->pack.currency_name + ", " +
			std::to_string(this->session_->save.crafting_shards) +
			" Crafting Shards. Focus: " + this->describe_focus_item(),
		false);
}

void ShopState::on_activated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(false);
	}
}

void ShopState::on_deactivated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(true);
	}
}

void ShopState::on_resume()
{
	this->session_->stop_rumble();
	this->sync_hot_reload();
	this->session_->announce_accessibility("Shop resumed. Focus: " + this->describe_focus_item(),
										   false);
}

void ShopState::refresh_view()
{
	const PortraitView view = this->session_->portrait_view();
	this->viewport_ = view.viewport;
	this->camera_ = view.camera;
	this->view_height_ = view.logical_h;
}

void ShopState::sync_hot_reload()
{
	this->seen_reload_generation_ = this->session_->reload_generation();
	this->rebuild_deals();
	this->rebuild_filtered_singles();
	this->rebuild_cosmetic_items();
	this->clamp_all_pages();
	this->refresh_view();
	const world::PackData& pack = this->session_->pack;
	if (this->inspected_card_index_.has_value())
	{
		if (*this->inspected_card_index_ >= pack.cards.size())
		{
			this->close_inspector();
		}
		else if (const labrador::RenderResources* resources =
					 this->session_->app->render_resources())
		{
			const rules::CardDef& card = pack.cards[*this->inspected_card_index_];
			this->inspected_wrapped_rules_ =
				wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font),
							   card.rules_text, 218.0f, this->camera_.scale);
			this->inspected_wrapped_flavor_ =
				wrap_utf8_text(*resources, route_accessible_font(this->session_->small_font),
							   card.flavor_text, 218.0f, this->camera_.scale);
		}
	}
	if (this->pending_salvage_card_index_.has_value() &&
		(*this->pending_salvage_card_index_ >= pack.cards.size() ||
		 !world::can_salvage_card(this->session_->save, pack,
								  pack.cards[*this->pending_salvage_card_index_].id)))
	{
		this->cancel_salvage_single();
	}
}

void ShopState::clamp_all_pages() noexcept
{
	this->clamp_deal_page();
	const std::size_t pack_per_page =
		(this->deals_.empty() && this->session_->save.pending_bonus_boosters.empty())
			? packs_per_page_full
			: packs_per_page_compact;
	const std::size_t pack_pages =
		this->session_->pack.boosters.empty()
			? 1u
			: (this->session_->pack.boosters.size() + pack_per_page - 1u) / pack_per_page;
	if (this->packs_page_ >= pack_pages)
	{
		this->packs_page_ = pack_pages - 1u;
	}
	const std::size_t single_pages =
		this->filtered_singles_.empty()
			? 1u
			: (this->filtered_singles_.size() + singles_per_page - 1u) / singles_per_page;
	if (this->singles_page_ >= single_pages)
	{
		this->singles_page_ = single_pages - 1u;
	}
	const std::size_t cosmetic_pages =
		this->cosmetic_items_.empty()
			? 1u
			: (this->cosmetic_items_.size() + cosmetics_per_page - 1u) / cosmetics_per_page;
	if (this->cosmetics_page_ >= cosmetic_pages)
	{
		this->cosmetics_page_ = cosmetic_pages - 1u;
	}
}

std::string ShopState::describe_focus_item() const
{
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	std::size_t total_items = 0;
	switch (this->tab_)
	{
	case ShopTab::packs:
		total_items = pack.boosters.size();
		break;
	case ShopTab::singles:
		total_items = this->filtered_singles_.size();
		break;
	case ShopTab::cosmetics:
		total_items = this->cosmetic_items_.size();
		break;
	}
	const ShopNavLayout nav = build_shop_nav_layout(
		this->tab_ == ShopTab::packs, this->tab_ == ShopTab::singles, this->deals_.size(),
		this->deal_page_, this->deal_page_count(), save.pending_bonus_boosters.size(), total_items,
		this->active_page(), this->items_per_page());

	if (this->tab_ == ShopTab::packs)
	{
		if (nav.has_deals && nav.has_deal_pager && this->focus_index_ == 0u)
		{
			return "Previous deals page (" + std::to_string(this->deal_page_ + 1u) + " of " +
				   std::to_string(this->deal_page_count()) + ")";
		}
		if (nav.has_deals && nav.has_deal_pager && this->focus_index_ == 1u)
		{
			return "Next deals page (" + std::to_string(this->deal_page_ + 1u) + " of " +
				   std::to_string(this->deal_page_count()) + ")";
		}
		if (nav.has_deals && this->focus_index_ == nav.deal_pager_slots)
		{
			const int fee = std::max(0, pack.shop_deals.reroll_cost);
			return fee > 0 ? ("Reroll deals, " + std::to_string(fee) + " " + pack.currency_name)
						   : "Reroll deals, free";
		}
		if (nav.has_deals && this->focus_index_ < nav.deal_nav_slots)
		{
			const std::size_t deal_idx =
				nav.deal_start + (this->focus_index_ - nav.deal_pager_slots - 1u);
			if (deal_idx < this->deals_.size())
			{
				const world::ShopDeal& deal = this->deals_[deal_idx];
				const bool sold_out = deal.sold_out || world::is_shop_deal_purchased(save, deal);
				return sold_out ? (deal.label + ", sold out")
								: (deal.label + ", " + std::to_string(deal.discount_percent) +
								   "% off, " + std::to_string(deal.sale_price) + " " +
								   pack.currency_name);
			}
		}
		const std::size_t after_deals = (this->focus_index_ >= nav.deal_nav_slots)
											? (this->focus_index_ - nav.deal_nav_slots)
											: 0u;
		if (nav.has_banner && after_deals == 0u)
		{
			return nav.bonus_count > 1u ? "Open 1 free bonus booster" : "Open free bonus booster";
		}
		if (nav.has_banner && nav.bonus_count > 1u && after_deals == 1u)
		{
			return "Open all " + std::to_string(nav.bonus_count) + " bonus boosters";
		}
		if (after_deals >= nav.bonus_nav_slots)
		{
			const std::size_t item_i = after_deals - nav.bonus_nav_slots;
			if (item_i < nav.vis_count && (nav.start_idx + item_i) < pack.boosters.size())
			{
				const world::BoosterDef& booster = pack.boosters[nav.start_idx + item_i];
				if (!world::is_booster_unlocked(save, pack, booster))
				{
					return booster.name + ", locked, " +
						   format_badge_requirement(booster.required_badges);
				}
				const int price = world::booster_bulk_price(booster, this->booster_qty_);
				return booster.name + ", " + std::to_string(this->booster_qty_) + "x, " +
					   std::to_string(price) + " " + pack.currency_name;
			}
		}
		return "Back";
	}

	if (this->tab_ == ShopTab::singles)
	{
		if (this->focus_index_ == 0u)
		{
			return this->missing_only_ ? "Missing filter on" : "Missing filter off";
		}
		if (this->focus_index_ == 1u)
		{
			const int surplus = count_surplus_copies(save, pack);
			return surplus > 0 ? ("Salvage " + std::to_string(surplus) + " extra copies")
							   : "No extra copies to salvage";
		}
		const std::size_t row_i = this->focus_index_ - nav.singles_top_slots;
		if (row_i < nav.vis_count && (nav.start_idx + row_i) < this->filtered_singles_.size())
		{
			const std::size_t card_idx = this->filtered_singles_[nav.start_idx + row_i];
			if (card_idx < pack.cards.size())
			{
				const rules::CardDef& card = pack.cards[card_idx];
				const int owned = world::owned_card_count(save, pack, card.id);
				const int max_copies = std::max(1, pack.max_copies_per_card);
				const int price = world::single_card_price(pack, card);
				const int craft_cost = world::single_card_craft_cost(pack, card);
				return card.name + ", owned " + std::to_string(owned) + " of " +
					   std::to_string(max_copies) + ", buy " + std::to_string(price) + " " +
					   pack.currency_name + ", craft " + std::to_string(craft_cost) +
					   " Crafting Shards";
			}
		}
		return "Back";
	}

	if (this->focus_index_ < nav.vis_count &&
		(nav.start_idx + this->focus_index_) < this->cosmetic_items_.size())
	{
		const CosmeticShopItem item = this->cosmetic_items_[nav.start_idx + this->focus_index_];
		if (item.kind == CosmeticShopItemKind::late_booster &&
			item.source_index < pack.boosters.size())
		{
			const world::BoosterDef& booster = pack.boosters[item.source_index];
			if (!world::is_booster_unlocked(save, pack, booster))
			{
				return booster.name + ", locked, " +
					   format_badge_requirement(booster.required_badges);
			}
			return booster.name + ", " + std::to_string(booster.price) + " " + pack.currency_name;
		}
		if (item.kind == CosmeticShopItemKind::foil_upgrade &&
			item.source_index < pack.cards.size())
		{
			const rules::CardDef& card = pack.cards[item.source_index];
			const bool foiled = world::is_card_foiled(save, card.id);
			return foiled ? (card.name + ", foil owned")
						  : (card.name + ", foil upgrade, " +
							 std::to_string(world::foil_upgrade_price(pack, card)) + " " +
							 pack.currency_name);
		}
		if (item.kind == CosmeticShopItemKind::cosmetic_def &&
			item.source_index < pack.cosmetics.size())
		{
			const world::CosmeticDef& def = pack.cosmetics[item.source_index];
			const bool unlocked = world::is_cosmetic_unlocked(save, pack, def.id);
			const bool equipped =
				(def.kind == world::CosmeticKind::playmat && save.equipped_playmat_id == def.id) ||
				(def.kind == world::CosmeticKind::card_back &&
				 save.equipped_card_back_id == def.id) ||
				(def.kind == world::CosmeticKind::avatar && save.equipped_avatar_id == def.id);
			std::string desc = def.name + ", " + cosmetic_kind_label(def.kind);
			if (equipped)
			{
				desc += ", equipped";
			}
			else if (unlocked)
			{
				desc += ", unlocked";
			}
			else if (world::earned_regular_badge_count(save, pack) < def.required_badges)
			{
				desc += ", locked, " + format_badge_requirement(def.required_badges);
			}
			else
			{
				desc += ", " + std::to_string(def.price) + " " + pack.currency_name;
			}
			return desc;
		}
	}
	return "Back";
}

void ShopState::announce_focus() const
{
	this->session_->announce_accessibility(this->describe_focus_item(), false);
}

void ShopState::set_tab(ShopTab tab)
{
	if (this->tab_ == tab)
	{
		return;
	}
	this->tab_ = tab;
	this->focus_index_ = 0;
	this->close_inspector();
	this->pending_salvage_card_index_.reset();
	if (tab == ShopTab::packs)
	{
		this->rebuild_deals();
	}
	else if (tab == ShopTab::singles)
	{
		this->rebuild_filtered_singles();
	}
	else
	{
		this->rebuild_cosmetic_items();
	}
	this->clamp_page();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	const char* tab_name = (tab == ShopTab::packs)
							   ? "Packs tab"
							   : ((tab == ShopTab::singles) ? "Singles tab" : "Cosmetics tab");
	this->session_->announce_accessibility(
		std::string(tab_name) + ". Focus: " + this->describe_focus_item(), false);
}

void ShopState::cycle_tab(int delta)
{
	constexpr std::array<ShopTab, 3> order = {{
		ShopTab::packs,
		ShopTab::singles,
		ShopTab::cosmetics,
	}};
	int idx = 0;
	for (std::size_t i = 0; i < order.size(); ++i)
	{
		if (order[i] == this->tab_)
		{
			idx = static_cast<int>(i);
			break;
		}
	}
	const int count = static_cast<int>(order.size());
	idx = (idx + delta) % count;
	if (idx < 0)
	{
		idx += count;
	}
	this->set_tab(order[static_cast<std::size_t>(idx)]);
}

void ShopState::set_booster_qty(int qty)
{
	if (std::find(booster_qty_options.begin(), booster_qty_options.end(), qty) ==
		booster_qty_options.end())
	{
		return;
	}
	if (this->booster_qty_ == qty)
	{
		return;
	}
	this->booster_qty_ = qty;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Booster quantity " + std::to_string(qty) + "x", false);
}

void ShopState::set_color_filter(std::optional<rules::ManaColor> color)
{
	if (this->color_filter_ == color)
	{
		return;
	}
	this->color_filter_ = color;
	this->singles_page_ = 0;
	this->close_inspector();
	this->rebuild_filtered_singles();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility(
		color.has_value() ? ("Color filter " + std::string(1, rules::to_char(*color)))
						  : "Color filter all",
		false);
}

void ShopState::toggle_missing_filter()
{
	this->missing_only_ = !this->missing_only_;
	this->singles_page_ = 0;
	this->close_inspector();
	this->rebuild_filtered_singles();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility(
		this->missing_only_ ? "Missing filter on" : "Missing filter off", false);
}

void ShopState::set_cosmetic_filter(CosmeticFilter filter)
{
	if (this->cosmetic_filter_ == filter)
	{
		return;
	}
	this->cosmetic_filter_ = filter;
	this->cosmetics_page_ = 0;
	this->focus_index_ = 0;
	this->close_inspector();
	this->rebuild_cosmetic_items();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	constexpr std::array<const char*, 6> names = {{
		"All cosmetics",
		"Playmats",
		"Card backs",
		"Avatars",
		"Foils",
		"Late boosters",
	}};
	const std::size_t idx =
		std::min<std::size_t>(static_cast<std::size_t>(filter), names.size() - 1u);
	this->session_->announce_accessibility(names[idx], false);
}

void ShopState::rebuild_deals()
{
	this->deals_ = world::current_shop_deals(this->session_->save, this->session_->pack);
	this->clamp_deal_page();
}

std::size_t ShopState::deal_page_count() const noexcept
{
	if (this->deals_.empty())
	{
		return 1u;
	}
	return (this->deals_.size() + deals_per_row - 1u) / deals_per_row;
}

void ShopState::clamp_deal_page() noexcept
{
	const std::size_t pages = this->deal_page_count();
	if (this->deal_page_ >= pages)
	{
		this->deal_page_ = pages - 1u;
	}
}

void ShopState::step_deal_page(int delta)
{
	const std::size_t pages = this->deal_page_count();
	if (pages <= 1u || delta == 0)
	{
		return;
	}
	const int count = static_cast<int>(pages);
	int next = (static_cast<int>(this->deal_page_) + delta) % count;
	if (next < 0)
	{
		next += count;
	}
	this->deal_page_ = static_cast<std::size_t>(next);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Deals page " + std::to_string(this->deal_page_ + 1u) +
											   " of " + std::to_string(pages),
										   false);
}

void ShopState::rebuild_filtered_singles()
{
	this->filtered_singles_.clear();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	this->filtered_singles_.reserve(pack.cards.size());
	for (std::size_t i = 0; i < pack.cards.size(); ++i)
	{
		const rules::CardDef& card = pack.cards[i];
		if (card.is_token || world::is_unlimited_land(card) || !card.purchasable_single ||
			world::single_card_price(pack, card) <= 0)
		{
			continue;
		}
		if (this->missing_only_ && world::owned_card_count(save, pack, card.id) > 0)
		{
			continue;
		}
		if (card_matches_color_filter(card, this->color_filter_))
		{
			this->filtered_singles_.push_back(i);
		}
	}

	rules::compact_sort(this->filtered_singles_.begin(), this->filtered_singles_.end(),
						[&pack](std::size_t a_idx, std::size_t b_idx)
						{
							const rules::CardDef& a = pack.cards[a_idx];
							const rules::CardDef& b = pack.cards[b_idx];
							const int ca = card_primary_color_sort(a);
							const int cb = card_primary_color_sort(b);
							if (ca != cb)
								return ca < cb;
							const int cmc_a = a.cost.total();
							const int cmc_b = b.cost.total();
							if (cmc_a != cmc_b)
								return cmc_a < cmc_b;
							if (a.rarity != b.rarity)
							{
								return static_cast<int>(a.rarity) < static_cast<int>(b.rarity);
							}
							return a.name < b.name;
						});

	this->clamp_page();
}

void ShopState::rebuild_cosmetic_items()
{
	this->cosmetic_items_.clear();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;

	const auto wants_kind = [this](world::CosmeticKind kind) noexcept
	{
		switch (this->cosmetic_filter_)
		{
		case CosmeticFilter::all:
			return true;
		case CosmeticFilter::playmat:
			return kind == world::CosmeticKind::playmat;
		case CosmeticFilter::card_back:
			return kind == world::CosmeticKind::card_back;
		case CosmeticFilter::avatar:
			return kind == world::CosmeticKind::avatar;
		case CosmeticFilter::foil:
			return kind == world::CosmeticKind::foil_upgrade;
		case CosmeticFilter::booster:
			return false;
		}
		return false;
	};

	// 1. Pack-defined CosmeticDef catalog items (playmats, card backs, avatars, foil upgrades).
	std::unordered_set<std::string> catalog_foil_card_ids;
	for (std::size_t i = 0; i < pack.cosmetics.size(); ++i)
	{
		if (pack.cosmetics[i].quest_only)
		{
			continue;
		}
		if (pack.cosmetics[i].kind == world::CosmeticKind::foil_upgrade &&
			!pack.cosmetics[i].target_card_id.empty())
		{
			catalog_foil_card_ids.insert(pack.cosmetics[i].target_card_id);
		}
		if (wants_kind(pack.cosmetics[i].kind))
		{
			this->cosmetic_items_.push_back(CosmeticShopItem{
				CosmeticShopItemKind::cosmetic_def,
				i,
			});
		}
	}

	// 2. High-badge-gated late-game boosters.
	if (this->cosmetic_filter_ == CosmeticFilter::all ||
		this->cosmetic_filter_ == CosmeticFilter::booster)
	{
		for (std::size_t i = 0; i < pack.boosters.size(); ++i)
		{
			if (is_late_game_booster(pack, pack.boosters[i]))
			{
				this->cosmetic_items_.push_back(CosmeticShopItem{
					CosmeticShopItemKind::late_booster,
					i,
				});
			}
		}
	}

	// 3. Individual owned cards eligible for foil upgrades.
	if (this->cosmetic_filter_ == CosmeticFilter::all ||
		this->cosmetic_filter_ == CosmeticFilter::foil)
	{
		std::vector<std::size_t> foil_cards;
		for (std::size_t i = 0; i < pack.cards.size(); ++i)
		{
			const rules::CardDef& card = pack.cards[i];
			if (card.is_token || world::is_unlimited_land(card))
			{
				continue;
			}
			if (world::owned_card_count(save, pack, card.id) <= 0)
			{
				continue;
			}
			if (world::foil_upgrade_price(pack, card) <= 0)
			{
				continue;
			}
			if (catalog_foil_card_ids.contains(card.id))
			{
				continue;
			}
			foil_cards.push_back(i);
		}
		rules::compact_sort(foil_cards.begin(), foil_cards.end(),
							[&pack, &save](std::size_t a_idx, std::size_t b_idx)
							{
								const rules::CardDef& a = pack.cards[a_idx];
								const rules::CardDef& b = pack.cards[b_idx];
								const bool af = world::is_card_foiled(save, a.id);
								const bool bf = world::is_card_foiled(save, b.id);
								if (af != bf)
									return !af; // Unfoiled first.
								if (a.rarity != b.rarity)
								{
									return static_cast<int>(a.rarity) >
										   static_cast<int>(b.rarity); // Rares first.
								}
								return a.name < b.name;
							});
		for (const std::size_t idx : foil_cards)
		{
			this->cosmetic_items_.push_back(CosmeticShopItem{
				CosmeticShopItemKind::foil_upgrade,
				idx,
			});
		}
	}

	this->clamp_page();
}

std::size_t ShopState::items_per_page() const noexcept
{
	switch (this->tab_)
	{
	case ShopTab::packs:
		return (this->deals_.empty() && this->session_->save.pending_bonus_boosters.empty())
				   ? packs_per_page_full
				   : packs_per_page_compact;
	case ShopTab::singles:
		return singles_per_page;
	case ShopTab::cosmetics:
		return cosmetics_per_page;
	}
	return packs_per_page_compact;
}

std::size_t ShopState::total_pages() const noexcept
{
	std::size_t count = 0;
	switch (this->tab_)
	{
	case ShopTab::packs:
		count = this->session_->pack.boosters.size();
		break;
	case ShopTab::singles:
		count = this->filtered_singles_.size();
		break;
	case ShopTab::cosmetics:
		count = this->cosmetic_items_.size();
		break;
	}
	if (count == 0)
	{
		return 1u;
	}
	const std::size_t per_page = this->items_per_page();
	return (count + per_page - 1u) / per_page;
}

std::size_t& ShopState::active_page_ref() noexcept
{
	switch (this->tab_)
	{
	case ShopTab::packs:
		return this->packs_page_;
	case ShopTab::singles:
		return this->singles_page_;
	case ShopTab::cosmetics:
		return this->cosmetics_page_;
	}
	return this->packs_page_;
}

std::size_t ShopState::active_page() const noexcept
{
	switch (this->tab_)
	{
	case ShopTab::packs:
		return this->packs_page_;
	case ShopTab::singles:
		return this->singles_page_;
	case ShopTab::cosmetics:
		return this->cosmetics_page_;
	}
	return this->packs_page_;
}

void ShopState::clamp_page() noexcept
{
	const std::size_t pages = this->total_pages();
	std::size_t& page = this->active_page_ref();
	if (page >= pages)
	{
		page = pages - 1u;
	}
}

void ShopState::step_page(int delta)
{
	const std::size_t pages = this->total_pages();
	if (pages <= 1u || delta == 0)
	{
		return;
	}
	std::size_t& page = this->active_page_ref();
	const int count = static_cast<int>(pages);
	int next = (static_cast<int>(page) + delta) % count;
	if (next < 0)
	{
		next += count;
	}
	page = static_cast<std::size_t>(next);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility(
		"Page " + std::to_string(page + 1u) + " of " + std::to_string(pages), false);
}

void ShopState::show_toast(std::string message, bool is_success)
{
	this->toast_text_ = std::move(message);
	this->toast_timer_ = toast_duration_sec;
	this->toast_is_success_ = is_success;
	this->session_->announce_accessibility(this->toast_text_, !is_success);
}

void ShopState::open_inspector(std::size_t pack_card_index)
{
	if (pack_card_index >= this->session_->pack.cards.size())
	{
		return;
	}
	const rules::CardDef& card = this->session_->pack.cards[pack_card_index];
	this->inspected_card_index_ = pack_card_index;
	this->inspector_action_focus_ = 3;
	this->inspector_scroll_ = 0.0f;
	this->inspector_dragging_ = false;
	this->inspected_showing_back_ = false;
	this->last_large_text_mode_ = large_text_mode();
	this->rewrap_inspector_text();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Inspecting " + card.name + ". Focus: Close.", false);
}

void ShopState::rewrap_inspector_text()
{
	if (!this->inspected_card_index_.has_value())
	{
		return;
	}
	const world::PackData& pack = this->session_->pack;
	if (*this->inspected_card_index_ >= pack.cards.size())
	{
		this->close_inspector();
		return;
	}
	const labrador::RenderResources* resources = this->session_->app->render_resources();
	if (resources == nullptr)
	{
		return;
	}
	const rules::CardDef& card = pack.cards[*this->inspected_card_index_];
	this->inspected_wrapped_rules_ =
		wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font),
					   card.rules_text, 218.0f, this->camera_.scale);
	this->inspected_wrapped_flavor_ =
		wrap_utf8_text(*resources, route_accessible_font(this->session_->small_font),
					   card.flavor_text, 218.0f, this->camera_.scale);
	this->clamp_inspector_scroll();
}

void ShopState::clamp_inspector_scroll()
{
	if (!this->inspected_card_index_.has_value() ||
		*this->inspected_card_index_ >= this->session_->pack.cards.size() ||
		this->session_->app == nullptr || this->session_->app->render_resources() == nullptr)
	{
		this->inspector_scroll_ = 0.0f;
		return;
	}
	const rules::CardDef& card = this->session_->pack.cards[*this->inspected_card_index_];
	const bool back_active = this->inspected_showing_back_ && card.back_face.has_value();
	const rules::CardDef face_def =
		back_active ? rules::make_face_card_def(card, *card.back_face) : card;
	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	std::string rules_buf;
	std::string flavor_buf;
	std::string_view active_rules = this->inspected_wrapped_rules_;
	std::string_view active_flavor = this->inspected_wrapped_flavor_;
	if (back_active)
	{
		if (!face_def.rules_text.empty())
		{
			rules_buf = wrap_utf8_text(resources, this->session_->small_font, face_def.rules_text,
									   220.0f, this->camera_.scale);
		}
		if (!face_def.flavor_text.empty())
		{
			flavor_buf = wrap_utf8_text(resources, this->session_->small_font, face_def.flavor_text,
										220.0f, this->camera_.scale);
		}
		active_rules = rules_buf;
		active_flavor = flavor_buf;
	}
	const float max_scroll = compute_inspector_rules_max_scroll(
		resources, this->session_->mono_font, this->session_->small_font, face_def, nullptr,
		active_rules, active_flavor, nullptr, nullptr, true, this->camera_.scale,
		this->view_height_);
	this->inspector_scroll_ = std::clamp(this->inspector_scroll_, 0.0f, max_scroll);
}

void ShopState::close_inspector() noexcept
{
	this->inspected_card_index_.reset();
	this->inspected_wrapped_rules_.clear();
	this->inspected_wrapped_flavor_.clear();
	this->inspector_scroll_ = 0.0f;
	this->inspector_dragging_ = false;
	this->inspected_showing_back_ = false;
}

void ShopState::open_free_bonus_booster()
{
	auto& pending = this->session_->save.pending_bonus_boosters;
	if (pending.empty())
	{
		return;
	}

	const std::string booster_id = pending.front();
	std::optional<world::BoosterOpenResult> result =
		world::open_booster(this->session_->save, this->session_->pack, booster_id,
							this->session_->next_rng_seed(), false);
	if (!result.has_value())
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Bonus booster unavailable.");
		return;
	}

	pending.erase(pending.begin());
	this->session_->persist_save();
	this->rebuild_deals();
	this->rebuild_filtered_singles();
	this->rebuild_cosmetic_items();
	this->clamp_page();

	this->session_->stop_rumble();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->context()->push(std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
}

void ShopState::open_all_bonus_boosters()
{
	auto& pending = this->session_->save.pending_bonus_boosters;
	if (pending.empty())
	{
		return;
	}

	world::BoosterOpenResult combined;
	int opened_count = 0;
	std::vector<std::string> remaining;
	for (std::size_t i = 0; i < pending.size(); ++i)
	{
		const std::string& booster_id = pending[i];
		if (opened_count >= max_open_all_batch)
		{
			remaining.push_back(booster_id);
			continue;
		}
		std::optional<world::BoosterOpenResult> one =
			world::open_booster(this->session_->save, this->session_->pack, booster_id,
								this->session_->next_rng_seed(), false);
		if (!one.has_value())
		{
			remaining.push_back(booster_id);
			continue;
		}
		if (opened_count == 0)
		{
			combined.booster_id = one->booster_id;
			combined.booster_name = one->booster_name;
		}
		for (world::BoosterPull& pull : one->pulls)
		{
			combined.pulls.push_back(std::move(pull));
		}
		combined.total_refund += one->total_refund;
		combined.total_refund_shards += one->total_refund_shards;
		++opened_count;
	}

	if (opened_count == 0)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Bonus boosters unavailable.");
		return;
	}

	pending = std::move(remaining);
	if (opened_count > 1)
	{
		combined.booster_name = "BONUS PACKS x" + std::to_string(opened_count);
	}
	this->session_->persist_save();
	this->rebuild_deals();
	this->rebuild_filtered_singles();
	this->rebuild_cosmetic_items();
	this->clamp_page();

	this->session_->stop_rumble();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->context()->push(std::make_unique<BoosterOpenState>(this->session_, std::move(combined)));
}

void ShopState::buy_deal(std::size_t slot_index)
{
	if (slot_index >= this->deals_.size())
	{
		return;
	}
	const world::ShopDeal& preview = this->deals_[slot_index];
	if (preview.sold_out || world::is_shop_deal_purchased(this->session_->save, preview))
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Deal sold out.");
		return;
	}
	if (this->session_->save.currency < preview.sale_price)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Not enough " + this->session_->pack.currency_name + ".");
		return;
	}

	world::ShopDeal bought;
	if (!world::buy_shop_deal(this->session_->save, this->session_->pack, slot_index, &bought))
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Deal unavailable.");
		return;
	}

	this->session_->persist_save();
	this->rebuild_deals();
	this->rebuild_filtered_singles();
	this->rebuild_cosmetic_items();
	this->clamp_page();
	this->session_->audio.play_sfx(SfxId::ui_tap);

	if (bought.kind == world::ShopDealKind::booster)
	{
		this->show_toast("Bought " + bought.label + "! Open in bonus!", true);
	}
	else
	{
		this->show_toast("Deal: " + bought.label + " (-" + std::to_string(bought.sale_price) + ")",
						 true);
	}
}

void ShopState::reroll_deals()
{
	const int fee = std::max(0, this->session_->pack.shop_deals.reroll_cost);
	if (this->session_->save.currency < fee)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Need " + std::to_string(fee) + " " + this->session_->pack.currency_name +
						 ".");
		return;
	}
	if (!world::reroll_shop_deals(this->session_->save, this->session_->pack, true))
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot reroll deals.");
		return;
	}

	this->deal_page_ = 0;
	this->rebuild_deals();
	this->session_->persist_save();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->show_toast(
		fee > 0 ? ("Deals refreshed (-" + std::to_string(fee) + ")") : "Deals refreshed!", true);
}

void ShopState::buy_booster(std::size_t booster_index, std::optional<int> qty_override)
{
	const auto& boosters = this->session_->pack.boosters;
	if (booster_index >= boosters.size())
	{
		return;
	}
	const world::BoosterDef& booster = boosters[booster_index];
	const bool unlocked =
		world::is_booster_unlocked(this->session_->save, this->session_->pack, booster);
	if (!unlocked)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(format_badge_requirement(booster.required_badges));
		return;
	}
	const int qty = qty_override.value_or(this->booster_qty_);
	const int total_price = world::booster_bulk_price(booster, qty);
	if (this->session_->save.currency < total_price)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Not enough " + this->session_->pack.currency_name + ".");
		return;
	}

	std::optional<world::BoosterOpenResult> result =
		world::open_boosters_bulk(this->session_->save, this->session_->pack, booster.id, qty,
								  this->session_->next_rng_seed(), true);
	if (!result.has_value())
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot open booster.");
		return;
	}

	this->session_->persist_save();
	this->session_->stop_rumble();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->context()->push(std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
}

void ShopState::buy_single(std::size_t pack_card_index)
{
	const world::PackData& pack = this->session_->pack;
	if (pack_card_index >= pack.cards.size())
	{
		return;
	}
	const rules::CardDef& card = pack.cards[pack_card_index];
	const int price = world::single_card_price(pack, card);
	if (!card.purchasable_single || price <= 0)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Not sold as a single.");
		return;
	}
	const int max_copies = std::max(1, pack.max_copies_per_card);
	const int owned = world::owned_card_count(this->session_->save, pack, card.id);
	if (owned >= max_copies)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Max copies owned.");
		return;
	}
	if (this->session_->save.currency < price)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Not enough " + pack.currency_name + ".");
		return;
	}

	const std::optional<int> paid = world::buy_single_card(this->session_->save, pack, card.id);
	if (!paid.has_value())
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot buy card.");
		return;
	}

	this->session_->persist_save();
	this->rebuild_deals();
	this->rebuild_filtered_singles();
	this->rebuild_cosmetic_items();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->show_toast("Bought " + card.name + " (-" + std::to_string(*paid) + ")", true);
}

void ShopState::craft_single(std::size_t pack_card_index)
{
	const world::PackData& pack = this->session_->pack;
	if (pack_card_index >= pack.cards.size())
	{
		return;
	}
	const rules::CardDef& card = pack.cards[pack_card_index];
	const int craft_cost = world::single_card_craft_cost(pack, card);
	if (!card.purchasable_single || craft_cost <= 0)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot craft this card.");
		return;
	}
	const int max_copies = std::max(1, pack.max_copies_per_card);
	const int owned = world::owned_card_count(this->session_->save, pack, card.id);
	if (owned >= max_copies)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Max copies owned.");
		return;
	}
	if (this->session_->save.crafting_shards < craft_cost)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Not enough Crafting Shards.");
		return;
	}

	const std::optional<int> spent = world::craft_single_card(this->session_->save, pack, card.id);
	if (!spent.has_value())
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot craft card.");
		return;
	}

	this->session_->persist_save();
	this->rebuild_deals();
	this->rebuild_filtered_singles();
	this->rebuild_cosmetic_items();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->show_toast("Crafted " + card.name + " (-" + std::to_string(*spent) + " Crafting Shards)",
					 true);
}

void ShopState::request_salvage_single(std::size_t pack_card_index)
{
	const world::PackData& pack = this->session_->pack;
	if (pack_card_index >= pack.cards.size())
	{
		return;
	}
	const rules::CardDef& card = pack.cards[pack_card_index];
	if (card.is_token || world::is_unlimited_land(card))
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot salvage this card.");
		return;
	}
	if (!world::can_salvage_card(this->session_->save, pack, card.id))
	{
		const int owned = world::owned_card_count(this->session_->save, pack, card.id);
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(owned == 1 ? "Keep at least 1 copy." : "No owned copies to salvage.");
		return;
	}
	this->pending_salvage_card_index_ = pack_card_index;
	this->salvage_confirm_focus_ = 1; // default CANCEL
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Salvage 1 copy of " + card.name + "? Focus: Cancel.",
										   true);
}

void ShopState::confirm_salvage_single()
{
	if (!this->pending_salvage_card_index_.has_value())
	{
		return;
	}
	const std::size_t card_index = *this->pending_salvage_card_index_;
	this->pending_salvage_card_index_.reset();

	const world::PackData& pack = this->session_->pack;
	if (card_index >= pack.cards.size())
	{
		return;
	}
	const rules::CardDef& card = pack.cards[card_index];
	if (!world::can_salvage_card(this->session_->save, pack, card.id))
	{
		const int owned = world::owned_card_count(this->session_->save, pack, card.id);
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(owned == 1 ? "Keep at least 1 copy." : "Cannot salvage card.");
		return;
	}
	const world::SalvageResult res =
		world::salvage_card_copies(this->session_->save, pack, card.id, 1);
	if (!res.ok || res.cards_salvaged <= 0)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot salvage card.");
		return;
	}

	this->session_->persist_save();
	this->rebuild_deals();
	this->rebuild_filtered_singles();
	this->rebuild_cosmetic_items();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	std::string msg = "Salvaged " + card.name + ":";
	if (res.currency_earned > 0)
	{
		msg += " +" + std::to_string(res.currency_earned) + " " + pack.currency_name;
	}
	if (res.shards_earned > 0)
	{
		msg += " +" + std::to_string(res.shards_earned) + " Crafting Shards";
	}
	this->show_toast(std::move(msg), true);
}

void ShopState::cancel_salvage_single() noexcept
{
	this->pending_salvage_card_index_.reset();
	this->salvage_confirm_focus_ = 1;
}

void ShopState::salvage_surplus()
{
	const world::SalvageResult res =
		world::salvage_surplus_collection(this->session_->save, this->session_->pack);
	if (!res.ok || res.cards_salvaged <= 0)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("No surplus copies to salvage.");
		return;
	}

	this->session_->persist_save();
	this->rebuild_filtered_singles();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	std::string msg = "Salvaged " + std::to_string(res.cards_salvaged) + ":";
	if (res.currency_earned > 0)
	{
		msg +=
			" +" + std::to_string(res.currency_earned) + " " + this->session_->pack.currency_name;
	}
	if (res.shards_earned > 0)
	{
		msg += " +" + std::to_string(res.shards_earned) + " Crafting Shards";
	}
	this->show_toast(std::move(msg), true);
}

void ShopState::activate_cosmetic_item(std::size_t item_index)
{
	if (item_index >= this->cosmetic_items_.size())
	{
		return;
	}
	const CosmeticShopItem item = this->cosmetic_items_[item_index];
	const world::PackData& pack = this->session_->pack;
	world::CampaignSave& save = this->session_->save;

	if (item.kind == CosmeticShopItemKind::late_booster)
	{
		this->buy_booster(item.source_index, 1);
		return;
	}

	if (item.kind == CosmeticShopItemKind::foil_upgrade)
	{
		if (item.source_index >= pack.cards.size())
		{
			return;
		}
		const rules::CardDef& card = pack.cards[item.source_index];
		if (world::is_card_foiled(save, card.id))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Already foiled.");
			return;
		}
		const int price = world::foil_upgrade_price(pack, card);
		if (save.currency < price)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Not enough " + pack.currency_name + ".");
			return;
		}
		if (!world::buy_foil_upgrade(save, pack, card.id))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Cannot upgrade card.");
			return;
		}
		this->session_->persist_save();
		this->rebuild_cosmetic_items();
		this->session_->audio.play_sfx(SfxId::rare_reveal);
		this->show_toast("Foiled " + card.name + "!", true);
		return;
	}

	if (item.source_index >= pack.cosmetics.size())
	{
		return;
	}
	const world::CosmeticDef& def = pack.cosmetics[item.source_index];
	if (!world::is_cosmetic_unlocked(save, pack, def.id))
	{
		const int badges = world::earned_regular_badge_count(save, pack);
		if (badges < def.required_badges)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(format_badge_requirement(def.required_badges));
			return;
		}
		if (save.currency < std::max(0, def.price))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Not enough " + pack.currency_name + ".");
			return;
		}
		if (!world::buy_cosmetic(save, pack, def.id))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Cannot buy cosmetic.");
			return;
		}
		// Auto-equip equippable cosmetics right after purchase for crisp UX.
		if (def.kind != world::CosmeticKind::foil_upgrade)
		{
			(void)world::equip_cosmetic(save, pack, def.id);
		}
		this->session_->persist_save();
		if (def.kind == world::CosmeticKind::foil_upgrade)
		{
			this->rebuild_cosmetic_items();
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Unlocked " + def.name + "!", true);
		return;
	}

	if (def.kind == world::CosmeticKind::foil_upgrade)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Already owned.");
		return;
	}

	const bool is_equipped =
		(def.kind == world::CosmeticKind::playmat && save.equipped_playmat_id == def.id) ||
		(def.kind == world::CosmeticKind::card_back && save.equipped_card_back_id == def.id) ||
		(def.kind == world::CosmeticKind::avatar && save.equipped_avatar_id == def.id);
	if (is_equipped)
	{
		world::unequip_cosmetic(save, def.kind);
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Unequipped " + def.name + ".", true);
	}
	else if (world::equip_cosmetic(save, pack, def.id))
	{
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Equipped " + def.name + "!", true);
	}
}

void ShopState::update(float dt)
{
	this->session_->poll_audio(dt);
	if (this->seen_reload_generation_ != this->session_->reload_generation())
	{
		this->sync_hot_reload();
	}
	if (large_text_mode() != this->last_large_text_mode_)
	{
		this->last_large_text_mode_ = large_text_mode();
		this->rewrap_inspector_text();
	}
	this->pulse_time_ += dt;
	if (this->toast_timer_ > 0.0f)
	{
		this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		if (this->toast_timer_ == 0.0f)
		{
			this->toast_text_.clear();
			this->toast_is_success_ = false;
		}
	}

	this->clamp_page();

	const PointerSnapshot ptr =
		this->pointer_.update(dt, *this->session_->app->mouse(), *this->session_->app->touch(),
							  this->camera_, this->viewport_);
	const bool tap_rel = effective_tap_released(ptr, this->session_->save.tap_only_mode);
	const labrador::Vector2F tap_pos = effective_tap_pos(ptr, this->session_->save.tap_only_mode);
	const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
	const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

	bool back_requested = ui.is_pressed(UiNavAction::cancel);

	if (this->pending_salvage_card_index_.has_value())
	{
		const SalvageModalLayout modal = salvage_modal_layout(this->view_height_);
		if (back_requested)
		{
			this->cancel_salvage_single();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->session_->announce_accessibility("Salvage cancelled", false);
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
			ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
		{
			this->salvage_confirm_focus_ = 1 - this->salvage_confirm_focus_;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->session_->announce_accessibility(
				this->salvage_confirm_focus_ == 0 ? "Salvage" : "Cancel", false);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->salvage_confirm_focus_ == 0)
			{
				this->confirm_salvage_single();
			}
			else
			{
				this->cancel_salvage_single();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->session_->announce_accessibility("Salvage cancelled", false);
			}
			return;
		}
		if (tap_rel)
		{
			if (contains(modal.confirm_btn, tap_pos))
			{
				this->confirm_salvage_single();
			}
			else if (contains(modal.cancel_btn, tap_pos) || !contains(modal.panel, tap_pos))
			{
				this->cancel_salvage_single();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->session_->announce_accessibility("Salvage cancelled", false);
			}
		}
		return;
	}

	if (this->inspected_card_index_.has_value())
	{
		const std::size_t card_idx = *this->inspected_card_index_;
		const InspectorBarLayout bar = shop_inspector_bar_layout(this->view_height_);
		auto announce_inspector_focus = [this]()
		{
			const char* lbl = "Close";
			if (this->inspector_action_focus_ == 0)
				lbl = "Buy";
			else if (this->inspector_action_focus_ == 1)
				lbl = "Craft";
			else if (this->inspector_action_focus_ == 2)
				lbl = "Salvage";
			this->session_->announce_accessibility(lbl, false);
		};
		if (back_requested)
		{
			this->close_inspector();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->session_->announce_accessibility(
				"Inspector closed. Focus: " + this->describe_focus_item(), false);
			return;
		}
		if (ui.is_pressed(UiNavAction::left))
		{
			this->inspector_action_focus_ = (this->inspector_action_focus_ + 3) % 4;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			announce_inspector_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::right))
		{
			this->inspector_action_focus_ = (this->inspector_action_focus_ + 1) % 4;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			announce_inspector_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			switch (this->inspector_action_focus_)
			{
			case 0:
				this->buy_single(card_idx);
				return;
			case 1:
				this->craft_single(card_idx);
				return;
			case 2:
				this->request_salvage_single(card_idx);
				return;
			default:
				this->close_inspector();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->session_->announce_accessibility(
					"Inspector closed. Focus: " + this->describe_focus_item(), false);
				return;
			}
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->inspector_scroll_ -= 24.0f;
			this->clamp_inspector_scroll();
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->inspector_scroll_ += 24.0f;
			this->clamp_inspector_scroll();
			return;
		}
		if (std::fabs(ptr.wheel_delta) > 0.001f)
		{
			this->inspector_scroll_ -= ptr.wheel_delta * 20.0f;
			this->clamp_inspector_scroll();
			return;
		}
		if (!this->session_->save.tap_only_mode)
		{
			if (ptr.dragging)
			{
				if (std::fabs(ptr.drag_step.y) > 0.001f)
				{
					this->inspector_scroll_ -= ptr.drag_step.y;
					this->clamp_inspector_scroll();
				}
				this->inspector_dragging_ = true;
				return;
			}
			if (ptr.drag_released && this->inspector_dragging_)
			{
				this->inspector_dragging_ = false;
				return;
			}
		}
		if (!ptr.held && !ptr.dragging)
		{
			this->inspector_dragging_ = false;
		}
		if (tap_rel)
		{
			if (card_idx < this->session_->pack.cards.size())
			{
				const rules::CardDef& insp_card = this->session_->pack.cards[card_idx];
				bool next_back = false;
				if (insp_card.back_face.has_value() &&
					hit_test_card_face_tab(tap_pos, this->view_height_, next_back))
				{
					if (this->inspected_showing_back_ != next_back)
					{
						this->inspected_showing_back_ = next_back;
						this->inspector_scroll_ = 0.0f;
						this->session_->audio.play_sfx(SfxId::card_flip, 0.7f);
					}
					return;
				}
			}
			if (contains(bar.buy_btn, tap_pos))
			{
				this->buy_single(card_idx);
				return;
			}
			if (contains(bar.craft_btn, tap_pos))
			{
				this->craft_single(card_idx);
				return;
			}
			if (contains(bar.salvage_btn, tap_pos))
			{
				this->request_salvage_single(card_idx);
				return;
			}
			this->close_inspector();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->session_->announce_accessibility(
				"Inspector closed. Focus: " + this->describe_focus_item(), false);
		}
		return;
	}

	if (ui.is_pressed(UiNavAction::tab_prev))
	{
		this->cycle_tab(-1);
		return;
	}
	if (ui.is_pressed(UiNavAction::tab_next))
	{
		this->cycle_tab(1);
		return;
	}

	int page_delta = 0;
	const std::size_t per_page = this->items_per_page();
	std::size_t total_items = 0;
	switch (this->tab_)
	{
	case ShopTab::packs:
		total_items = this->session_->pack.boosters.size();
		break;
	case ShopTab::singles:
		total_items = this->filtered_singles_.size();
		break;
	case ShopTab::cosmetics:
		total_items = this->cosmetic_items_.size();
		break;
	}
	const ShopNavLayout nav =
		build_shop_nav_layout(this->tab_ == ShopTab::packs, this->tab_ == ShopTab::singles,
							  this->deals_.size(), this->deal_page_, this->deal_page_count(),
							  this->session_->save.pending_bonus_boosters.size(), total_items,
							  this->active_page(), per_page);
	const bool has_deals = nav.has_deals;
	const bool has_banner = nav.has_banner;
	const std::size_t bonus_count = nav.bonus_count;
	const std::size_t vis_deals = nav.vis_deals;
	const std::size_t deal_start = nav.deal_start;
	const std::size_t start_idx = nav.start_idx;
	const std::size_t vis_count = nav.vis_count;
	const std::size_t nav_slots = nav.nav_slots;

	if (this->focus_index_ >= nav_slots)
	{
		this->focus_index_ = 0;
	}

	if (ui.is_pressed(UiNavAction::up))
	{
		this->focus_index_ = (this->focus_index_ + nav_slots - 1u) % nav_slots;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		this->announce_focus();
		return;
	}
	if (ui.is_pressed(UiNavAction::down))
	{
		this->focus_index_ = (this->focus_index_ + 1u) % nav_slots;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		this->announce_focus();
		return;
	}
	if (ui.is_pressed(UiNavAction::left))
	{
		page_delta -= 1;
	}
	if (ui.is_pressed(UiNavAction::right))
	{
		page_delta += 1;
	}
	if (page_delta != 0 && nav.has_deal_pager && this->focus_index_ < nav.deal_nav_slots)
	{
		this->step_deal_page(page_delta);
		const std::size_t new_deal_start = this->deal_page_ * deals_per_row;
		const std::size_t new_vis_deals =
			(this->deals_.size() > new_deal_start)
				? std::min(deals_per_row, this->deals_.size() - new_deal_start)
				: 0u;
		const std::size_t max_deal_focus = nav.deal_pager_slots + new_vis_deals;
		if (this->focus_index_ > max_deal_focus)
		{
			this->focus_index_ = max_deal_focus;
		}
		return;
	}
	if (ui.is_pressed(UiNavAction::alt_x))
	{
		if (this->tab_ == ShopTab::singles && this->focus_index_ >= nav.singles_top_slots)
		{
			const std::size_t row_i = this->focus_index_ - nav.singles_top_slots;
			if (row_i < vis_count && (start_idx + row_i) < this->filtered_singles_.size())
			{
				this->open_inspector(this->filtered_singles_[start_idx + row_i]);
				return;
			}
		}
		else if (this->tab_ == ShopTab::cosmetics && this->focus_index_ < vis_count)
		{
			const std::size_t item_idx = start_idx + this->focus_index_;
			if (item_idx < this->cosmetic_items_.size())
			{
				const CosmeticShopItem& item = this->cosmetic_items_[item_idx];
				if (item.kind == CosmeticShopItemKind::foil_upgrade &&
					item.source_index < this->session_->pack.cards.size())
				{
					this->open_inspector(item.source_index);
					return;
				}
				if (item.kind == CosmeticShopItemKind::cosmetic_def &&
					item.source_index < this->session_->pack.cosmetics.size())
				{
					const world::CosmeticDef& def =
						this->session_->pack.cosmetics[item.source_index];
					if (const auto card_idx = find_cosmetic_foil_card_index(
							this->session_->pack, def.kind, def.target_card_id);
						card_idx.has_value())
					{
						this->open_inspector(*card_idx);
						return;
					}
				}
			}
		}
	}
	if (ui.is_pressed(UiNavAction::alt_y))
	{
		if (this->tab_ == ShopTab::packs)
		{
			const auto it = std::find(booster_qty_options.begin(), booster_qty_options.end(),
									  this->booster_qty_);
			const std::size_t next_idx =
				(it == booster_qty_options.end())
					? 0u
					: ((static_cast<std::size_t>(it - booster_qty_options.begin()) + 1u) %
					   booster_qty_options.size());
			this->set_booster_qty(booster_qty_options[next_idx]);
			return;
		}
		if (this->tab_ == ShopTab::singles)
		{
			if (!this->color_filter_.has_value())
			{
				this->set_color_filter(rules::ManaColor::white);
			}
			else
			{
				const std::size_t next_c = rules::color_index(*this->color_filter_) + 1u;
				if (next_c >= rules::mana_color_count)
					this->set_color_filter(std::nullopt);
				else
					this->set_color_filter(static_cast<rules::ManaColor>(next_c));
			}
			return;
		}
		// Cycle cosmetic sub-filter with Y.
		const int next_f = (static_cast<int>(this->cosmetic_filter_) + 1) % 6;
		this->set_cosmetic_filter(static_cast<CosmeticFilter>(next_f));
		return;
	}
	if (ui.is_pressed(UiNavAction::confirm))
	{
		if (this->tab_ == ShopTab::packs)
		{
			if (has_deals && nav.has_deal_pager && this->focus_index_ == 0u)
			{
				this->step_deal_page(-1);
				return;
			}
			if (has_deals && nav.has_deal_pager && this->focus_index_ == 1u)
			{
				this->step_deal_page(1);
				return;
			}
			if (has_deals && this->focus_index_ == nav.deal_pager_slots)
			{
				this->reroll_deals();
				this->focus_index_ =
					(!this->deals_.empty() && this->deal_page_count() > 1u) ? 2u : 0u;
				return;
			}
			if (has_deals && this->focus_index_ < nav.deal_nav_slots)
			{
				this->buy_deal(deal_start + (this->focus_index_ - nav.deal_pager_slots - 1u));
				return;
			}
			const std::size_t after_deals = this->focus_index_ - nav.deal_nav_slots;
			if (has_banner && after_deals == 0u)
			{
				this->open_free_bonus_booster();
				return;
			}
			if (has_banner && bonus_count > 1u && after_deals == 1u)
			{
				this->open_all_bonus_boosters();
				return;
			}
			const std::size_t item_i = after_deals - nav.bonus_nav_slots;
			if (item_i < vis_count)
			{
				this->buy_booster(start_idx + item_i);
				return;
			}
			back_requested = true;
		}
		else if (this->tab_ == ShopTab::singles)
		{
			if (this->focus_index_ == 0u)
			{
				this->toggle_missing_filter();
				return;
			}
			if (this->focus_index_ == 1u)
			{
				this->salvage_surplus();
				return;
			}
			const std::size_t row_i = this->focus_index_ - nav.singles_top_slots;
			if (row_i < vis_count)
			{
				this->buy_single(this->filtered_singles_[start_idx + row_i]);
				return;
			}
			back_requested = true;
		}
		else
		{
			if (this->focus_index_ < vis_count)
			{
				this->activate_cosmetic_item(start_idx + this->focus_index_);
				return;
			}
			back_requested = true;
		}
	}

	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	if (tap_rel)
	{
		if (contains(offset_rect_y(back_btn, eh), tap_pos))
		{
			back_requested = true;
		}
		else if (contains(packs_tab_btn, tap_pos))
		{
			this->set_tab(ShopTab::packs);
			return;
		}
		else if (contains(singles_tab_btn, tap_pos))
		{
			this->set_tab(ShopTab::singles);
			return;
		}
		else if (contains(cosmetics_tab_btn, tap_pos))
		{
			this->set_tab(ShopTab::cosmetics);
			return;
		}
		else if (this->total_pages() > 1u && contains(offset_rect_y(prev_page_btn, eh), tap_pos))
		{
			page_delta -= 1;
		}
		else if (this->total_pages() > 1u && contains(offset_rect_y(next_page_btn, eh), tap_pos))
		{
			page_delta += 1;
		}
		else if (this->tab_ == ShopTab::packs)
		{
			for (std::size_t i = 0; i < booster_qty_options.size(); ++i)
			{
				if (contains(qty_button_rect(i), tap_pos))
				{
					this->set_booster_qty(booster_qty_options[i]);
					return;
				}
			}
			if (has_deals)
			{
				if (this->deal_page_count() > 1u && contains(deals_prev_btn, tap_pos))
				{
					this->step_deal_page(-1);
					return;
				}
				if (this->deal_page_count() > 1u && contains(deals_next_btn, tap_pos))
				{
					this->step_deal_page(1);
					return;
				}
				if (contains(deals_reroll_btn, tap_pos))
				{
					this->reroll_deals();
					return;
				}
				for (std::size_t i = 0; i < vis_deals; ++i)
				{
					if (contains(deal_card_rect(i, vis_deals), tap_pos))
					{
						this->buy_deal(deal_start + i);
						return;
					}
				}
			}
			if (bonus_count > 1u)
			{
				if (contains(open_free_button_rect(has_deals, true), tap_pos))
				{
					this->open_free_bonus_booster();
					return;
				}
				if (contains(open_all_bonus_button_rect(has_deals), tap_pos))
				{
					this->open_all_bonus_boosters();
					return;
				}
			}
			else if (bonus_count == 1u &&
					 contains(open_free_button_rect(has_deals, false), tap_pos))
			{
				this->open_free_bonus_booster();
				return;
			}
			const std::size_t total = this->session_->pack.boosters.size();
			for (std::size_t slot = 0; slot < per_page; ++slot)
			{
				const std::size_t idx = start_idx + slot;
				if (idx >= total)
				{
					break;
				}
				const labrador::RectangleF card = booster_card_rect(slot, has_deals, has_banner);
				if (contains(booster_buy_button_rect(card), tap_pos))
				{
					this->buy_booster(idx);
					return;
				}
			}
		}
		else if (this->tab_ == ShopTab::singles)
		{
			if (contains(missing_filter_btn, tap_pos))
			{
				this->toggle_missing_filter();
				return;
			}
			if (contains(salvage_btn, tap_pos))
			{
				this->salvage_surplus();
				return;
			}
			for (std::size_t i = 0; i <= rules::mana_color_count; ++i)
			{
				if (contains(color_filter_pill_rect(i), tap_pos))
				{
					if (i == 0u)
						this->set_color_filter(std::nullopt);
					else
						this->set_color_filter(static_cast<rules::ManaColor>(i - 1u));
					return;
				}
			}

			const std::size_t total = this->filtered_singles_.size();
			for (std::size_t slot = 0; slot < per_page; ++slot)
			{
				const std::size_t list_idx = start_idx + slot;
				if (list_idx >= total)
				{
					break;
				}
				const std::size_t card_idx = this->filtered_singles_[list_idx];
				const labrador::RectangleF row = single_row_rect(slot);
				if (contains(single_buy_button_rect(row), tap_pos))
				{
					this->buy_single(card_idx);
					return;
				}
				if (contains(single_craft_button_rect(row), tap_pos))
				{
					this->craft_single(card_idx);
					return;
				}
				if (contains(single_salvage_button_rect(row), tap_pos))
				{
					this->request_salvage_single(card_idx);
					return;
				}
				if (contains(single_inspect_rect(row), tap_pos))
				{
					this->open_inspector(card_idx);
					return;
				}
			}
		}
		else
		{
			for (std::size_t i = 0; i < 6u; ++i)
			{
				if (contains(cosmetic_filter_pill_rect(i), tap_pos))
				{
					this->set_cosmetic_filter(static_cast<CosmeticFilter>(i));
					return;
				}
			}
			const std::size_t total = this->cosmetic_items_.size();
			for (std::size_t slot = 0; slot < per_page; ++slot)
			{
				const std::size_t item_idx = start_idx + slot;
				if (item_idx >= total)
				{
					break;
				}
				const labrador::RectangleF row = cosmetic_row_rect(slot);
				if (contains(cosmetic_action_button_rect(row), tap_pos))
				{
					this->activate_cosmetic_item(item_idx);
					return;
				}
				if (this->cosmetic_items_[item_idx].kind == CosmeticShopItemKind::foil_upgrade &&
					this->cosmetic_items_[item_idx].source_index <
						this->session_->pack.cards.size() &&
					contains(cosmetic_inspect_rect(row), tap_pos))
				{
					this->open_inspector(this->cosmetic_items_[item_idx].source_index);
					return;
				}
				if (this->cosmetic_items_[item_idx].kind == CosmeticShopItemKind::cosmetic_def &&
					this->cosmetic_items_[item_idx].source_index <
						this->session_->pack.cosmetics.size() &&
					contains(cosmetic_inspect_rect(row), tap_pos))
				{
					const world::CosmeticDef& def =
						this->session_->pack
							.cosmetics[this->cosmetic_items_[item_idx].source_index];
					if (const auto card_idx = find_cosmetic_foil_card_index(
							this->session_->pack, def.kind, def.target_card_id);
						card_idx.has_value())
					{
						this->open_inspector(*card_idx);
						return;
					}
				}
			}
		}
	}

	if (back_requested)
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}
	if (page_delta != 0)
	{
		this->step_page(page_delta);
		this->focus_index_ = 0;
	}
}

void ShopState::on_window_size_changed(int width, int height)
{
	this->session_->on_window_size_changed(width, height);
	this->refresh_view();
	this->rewrap_inspector_text();
}

void ShopState::draw_packs_tab(labrador::DrawList& list, const labrador::RenderResources& resources,
							   const PaletteColours& palette, std::size_t safe_page) const
{
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;

	// Bulk quantity selector (1x / 3x / 5x) with 5x discount label.
	const std::string qty_hint = "QTY (" + std::to_string(world::bulk_booster_discount_count) +
								 "x -" + std::to_string(world::bulk_booster_discount_percent) +
								 "%)";
	draw_ui_text(list, small_font,
				 truncate_text(resources, small_font, qty_hint, qty_bar_label_rect.width),
				 labrador::Vector2F(std::floor(qty_bar_label_rect.x + 2.0f),
									std::floor(qty_bar_label_rect.y + 6.0f)),
				 this->booster_qty_ >= world::bulk_booster_discount_count ? palette.success
																		  : palette.text_muted);

	for (std::size_t i = 0; i < booster_qty_options.size(); ++i)
	{
		const int qty = booster_qty_options[i];
		const bool active = (this->booster_qty_ == qty);
		const bool discounted = (qty >= world::bulk_booster_discount_count);
		draw_button(list, resources, small_font, qty_button_rect(i), std::to_string(qty) + "x",
					palette, true, active, active && discounted);
	}

	// Deterministic rotating shop specials derived from save.shop_rotation_seed.
	const bool has_deals = !this->deals_.empty();
	if (has_deals)
	{
		draw_panel(list, deals_panel_rect, palette.accent, palette.panel_alt, 1.5f);
		const int interval = std::max(1, pack.shop_deals.refresh_interval_duels);
		const int left = std::max(1, interval - std::max(0, save.duels_since_shop_refresh));
		const std::string deals_title =
			"DEALS (next " + std::to_string(left) + (left == 1 ? " duel)" : " duels)");
		draw_ui_text(list, small_font, truncate_text(resources, small_font, deals_title, 120.0f),
					 labrador::Vector2F(deals_panel_rect.x + 6.0f, deals_panel_rect.y + 6.0f),
					 palette.accent);

		if (this->deal_page_count() > 1u)
		{
			draw_button(list, resources, small_font, deals_prev_btn, "<", palette, true);
			draw_button(list, resources, small_font, deals_next_btn, ">", palette, true);
		}

		const int reroll_cost = std::max(0, pack.shop_deals.reroll_cost);
		const bool can_reroll = save.currency >= reroll_cost;
		const std::string reroll_label =
			reroll_cost > 0 ? ("REROLL " + std::to_string(reroll_cost)) : "REROLL FREE";
		draw_button(
			list, resources, small_font, deals_reroll_btn,
			truncate_text(resources, small_font, reroll_label, deals_reroll_btn.width - 4.0f),
			palette, can_reroll, false, false);

		const std::size_t deal_start = this->deal_page_ * deals_per_row;
		const std::size_t vis_deals =
			(this->deals_.size() > deal_start)
				? std::min(deals_per_row, this->deals_.size() - deal_start)
				: 0u;
		for (std::size_t i = 0; i < vis_deals; ++i)
		{
			const world::ShopDeal& deal = this->deals_[deal_start + i];
			const labrador::RectangleF d_rect = deal_card_rect(i, vis_deals);
			const bool is_sold_out = deal.sold_out || world::is_shop_deal_purchased(save, deal);
			const bool can_afford = !is_sold_out && save.currency >= deal.sale_price;
			const labrador::Colour border =
				is_sold_out ? palette.panel_alt
							: (deal.kind == world::ShopDealKind::booster ? palette.accent
																		 : palette.success);
			draw_panel(list, d_rect, border, palette.panel, 1.5f);

			const std::string badge =
				is_sold_out ? "SOLD"
							: ("-" + std::to_string(deal.discount_percent) + "% " +
							   (deal.kind == world::ShopDealKind::booster ? "PACK" : "CARD"));
			draw_ui_text(list, small_font,
						 truncate_text(resources, small_font, badge, d_rect.width - 6.0f),
						 labrador::Vector2F(d_rect.x + 3.0f, d_rect.y + 4.0f),
						 is_sold_out ? palette.text_muted : border);

			draw_ui_text(list, small_font,
						 truncate_text(resources, small_font, deal.label, d_rect.width - 6.0f),
						 labrador::Vector2F(d_rect.x + 3.0f, d_rect.y + 18.0f),
						 is_sold_out ? palette.text_muted : palette.text);

			const std::string price_str =
				is_sold_out ? "SOLD OUT"
							: format_single_price(resources, small_font, deal.sale_price,
												  pack.currency_name, d_rect.width - 6.0f,
												  this->camera_.scale);
			const labrador::RectangleF price_box(d_rect.x + 2.0f, d_rect.y + 33.0f,
												 d_rect.width - 4.0f, 14.0f);
			list.draw_rect(price_box, is_sold_out ? palette.panel_alt
												  : (can_afford ? palette.bg : palette.panel_alt));
			draw_centered_text(list, resources, small_font, price_box, price_str,
							   is_sold_out ? palette.text_muted
										   : (can_afford ? palette.accent : palette.danger));
		}
	}

	// Free Bonus Booster banner.
	const std::size_t bonus_count = save.pending_bonus_boosters.size();
	const bool has_banner = bonus_count > 0;
	if (has_banner)
	{
		const labrador::RectangleF banner = bonus_banner_rect(has_deals);
		const float glow =
			save.reduce_motion ? 0.10f : (0.08f + 0.05f * std::sin(this->pulse_time_ * 4.0f));
		draw_panel(list, banner, palette.accent, palette.panel_alt, 2.0f);
		list.draw_rect(labrador::RectangleF(banner.x + 2.0f, banner.y + 2.0f, banner.width - 4.0f,
											banner.height - 4.0f),
					   palette.accent.premultiplied(glow));

		const std::string& next_id = save.pending_bonus_boosters.front();
		const world::BoosterDef* next_booster = world::find_booster(pack, next_id);
		const std::string next_name = next_booster != nullptr ? next_booster->name : next_id;
		const std::string bonus_header = "FREE BONUS (" + std::to_string(bonus_count) + ")";

		draw_ui_text(list, small_font, bonus_header,
					 labrador::Vector2F(std::floor(banner.x + 10.0f),
										std::floor(banner.y + (has_deals ? 5.0f : 7.0f))),
					 palette.accent);
		draw_ui_text(
			list, has_deals ? small_font : mono_font,
			truncate_text(resources, has_deals ? small_font : mono_font, next_name, 140.0f),
			labrador::Vector2F(std::floor(banner.x + 10.0f),
							   std::floor(banner.y + (has_deals ? 18.0f : 22.0f))),
			palette.text);
		draw_ui_text(list, small_font, bonus_count > 1u ? "Open 1 or open all!" : "Tap to claim!",
					 labrador::Vector2F(std::floor(banner.x + 10.0f),
										std::floor(banner.y + (has_deals ? 31.0f : 40.0f))),
					 palette.text_muted);

		if (bonus_count > 1u)
		{
			draw_button(list, resources, small_font, open_free_button_rect(has_deals, true),
						"OPEN 1", palette, true, false, false);
			draw_button(list, resources, small_font, open_all_bonus_button_rect(has_deals),
						"OPEN ALL", palette, true, false, true);
		}
		else
		{
			draw_button(list, resources, has_deals ? small_font : mono_font,
						open_free_button_rect(has_deals, false), "OPEN FREE!", palette, true, false,
						true);
		}
	}

	// Booster storefront.
	if (pack.boosters.empty())
	{
		const float empty_y = (has_deals && has_banner)
								  ? 256.0f
								  : (has_deals ? 204.0f : (has_banner ? 196.0f : 156.0f));
		const labrador::RectangleF empty_panel(24.0f, empty_y, 240.0f, 88.0f);
		draw_panel(list, empty_panel, palette.border, palette.panel, 1.5f);
		draw_centered_text(list, resources, mono_font, empty_panel, "No boosters available.",
						   palette.text_muted);
		return;
	}

	const std::size_t per_page = this->items_per_page();
	const std::size_t start_idx = safe_page * per_page;
	const std::string buy_label =
		(this->booster_qty_ == 1) ? "BUY" : ("BUY " + std::to_string(this->booster_qty_) + "x");

	for (std::size_t slot = 0; slot < per_page; ++slot)
	{
		const std::size_t idx = start_idx + slot;
		if (idx >= pack.boosters.size())
		{
			break;
		}
		const world::BoosterDef& booster = pack.boosters[idx];
		const bool unlocked = world::is_booster_unlocked(save, pack, booster);
		const int total_price = world::booster_bulk_price(booster, this->booster_qty_);
		const std::int64_t full_price = static_cast<std::int64_t>(std::max(0, booster.price)) *
										static_cast<std::int64_t>(this->booster_qty_);
		const std::int64_t savings = full_price - static_cast<std::int64_t>(total_price);
		const bool can_afford = save.currency >= total_price;
		const bool can_buy = unlocked && can_afford;
		const std::vector<rules::ManaColor> colors = collect_booster_colors(booster);
		const labrador::Colour crest_colour =
			colors.empty() ? palette.accent
						   : palette.mana_colors[rules::color_index(colors.front())];

		const labrador::RectangleF card = booster_card_rect(slot, has_deals, has_banner);
		const bool compact = card.height < 76.0f;
		const float crest_h = card.height - 12.0f;
		const labrador::Colour card_border =
			unlocked ? (can_afford ? palette.border : palette.panel_alt) : palette.panel_alt;
		draw_panel(list, card, card_border, palette.panel, 2.0f);

		draw_pack_crest(
			list, resources, small_font,
			labrador::RectangleF(card.x + 8.0f, card.y + 6.0f, compact ? 48.0f : 54.0f, crest_h),
			crest_colour, count_booster_cards(booster), palette, !unlocked);

		const float info_x = card.x + (compact ? 64.0f : 70.0f);
		const float info_w = compact ? 188.0f : 184.0f;
		const labrador::FontHandle name_font = compact ? small_font : mono_font;
		draw_ui_text(
			list, name_font, truncate_text(resources, name_font, booster.name, info_w),
			labrador::Vector2F(std::floor(info_x), std::floor(card.y + (compact ? 4.0f : 5.0f))),
			unlocked ? palette.text : palette.text_muted);

		draw_ui_text(
			list, small_font,
			truncate_text(resources, small_font, format_booster_summary(booster), info_w),
			labrador::Vector2F(std::floor(info_x), std::floor(card.y + (compact ? 17.0f : 20.0f))),
			palette.text_muted);

		const float pip_cy = card.y + (compact ? 31.0f : 37.0f);
		if (colors.empty())
		{
			draw_ui_text(list, small_font, "All colors",
						 labrador::Vector2F(std::floor(info_x), std::floor(pip_cy - 5.0f)),
						 palette.text_muted);
		}
		else
		{
			float pip_cx = info_x + 5.5f;
			for (const rules::ManaColor color : colors)
			{
				draw_mana_pip(list, resources, small_font, labrador::Vector2F(pip_cx, pip_cy),
							  palette.mana_colors[rules::color_index(color)],
							  std::string(1, rules::to_char(color)), compact ? 4.2f : 5.0f);
				pip_cx += compact ? 12.0f : 14.0f;
			}
		}

		const std::string price_text =
			truncate_text(resources, compact ? small_font : mono_font,
						  std::to_string(total_price) + " " + pack.currency_name, 112.0f);
		const labrador::Colour price_colour =
			unlocked ? (can_afford ? palette.accent : palette.danger) : palette.text_muted;
		draw_ui_text(
			list, compact ? small_font : mono_font, price_text,
			labrador::Vector2F(std::floor(info_x), std::floor(card.y + (compact ? 42.0f : 52.0f))),
			price_colour);

		if (!unlocked)
		{
			draw_ui_text(list, small_font, format_badge_requirement(booster.required_badges),
						 labrador::Vector2F(std::floor(info_x),
											std::floor(card.y + (compact ? 54.0f : 68.0f))),
						 palette.danger);
		}
		else if (this->booster_qty_ >= world::bulk_booster_discount_count && savings > 0)
		{
			const std::string save_text = "-" +
										  std::to_string(world::bulk_booster_discount_percent) +
										  "% (save " + std::to_string(savings) + ")";
			draw_ui_text(list, small_font, truncate_text(resources, small_font, save_text, 112.0f),
						 labrador::Vector2F(std::floor(info_x),
											std::floor(card.y + (compact ? 54.0f : 68.0f))),
						 palette.success);
		}

		draw_button(list, resources, (compact || this->booster_qty_ > 1) ? small_font : mono_font,
					booster_buy_button_rect(card), buy_label, palette, can_buy, false, can_buy);
	}
}

void ShopState::draw_singles_tab(labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 const PaletteColours& palette, std::size_t safe_page) const
{
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;

	// Color filter pills (ALL, W, U, B, R, G) + MISSING toggle.
	draw_button(list, resources, small_font, color_filter_pill_rect(0), "ALL", palette, true,
				!this->color_filter_.has_value(), !this->color_filter_.has_value());
	for (std::size_t i = 0; i < rules::mana_color_count; ++i)
	{
		const auto color = static_cast<rules::ManaColor>(i);
		const bool selected = this->color_filter_.has_value() && *this->color_filter_ == color;
		const labrador::RectangleF pill = color_filter_pill_rect(i + 1u);
		const labrador::Colour swatch = palette.mana_colors[i];
		draw_panel(list, pill, selected ? palette.accent : palette.border,
				   selected ? swatch : palette.panel_alt, selected ? 2.0f : 1.0f);
		draw_centered_text(list, resources, small_font, pill, std::string(1, rules::to_char(color)),
						   selected ? contrasting_ink(swatch) : swatch);
	}
	draw_button(list, resources, small_font, missing_filter_btn, "MISSING", palette, true,
				this->missing_only_, this->missing_only_);

	// Crafting shards balance & surplus SALVAGE bar.
	const int surplus_count = count_surplus_copies(save, pack);
	draw_panel(list, salvage_bar_rect, palette.border, palette.panel_alt, 1.0f);
	draw_shard_diamond(list,
					   labrador::Vector2F(salvage_bar_rect.x + 11.0f, salvage_bar_rect.y + 11.0f),
					   4.5f, palette.accent);
	const std::string shard_bar_text =
		surplus_count > 0 ? (std::to_string(save.crafting_shards) + " Crafting Shards (+" +
							 std::to_string(surplus_count) + ")")
						  : (std::to_string(save.crafting_shards) + " Crafting Shards");
	draw_ui_text(list, small_font, truncate_text(resources, small_font, shard_bar_text, 162.0f),
				 labrador::Vector2F(salvage_bar_rect.x + 20.0f, salvage_bar_rect.y + 6.0f),
				 surplus_count > 0 ? palette.accent : palette.text);
	draw_button(list, resources, small_font, salvage_btn,
				surplus_count > 0 ? "SLVG EXTRA" : "NO EXTRA", palette, surplus_count > 0, false,
				surplus_count > 0);

	if (this->filtered_singles_.empty())
	{
		const labrador::RectangleF empty_panel(24.0f, 186.0f, 240.0f, 88.0f);
		draw_panel(list, empty_panel, palette.border, palette.panel, 1.5f);
		draw_centered_text(list, resources, mono_font, empty_panel,
						   this->missing_only_ ? "No missing cards!" : "No cards match filter.",
						   palette.text_muted);
		return;
	}

	const int max_copies = std::max(1, pack.max_copies_per_card);
	const std::size_t start_idx = safe_page * singles_per_page;
	for (std::size_t slot = 0; slot < singles_per_page; ++slot)
	{
		const std::size_t list_idx = start_idx + slot;
		if (list_idx >= this->filtered_singles_.size())
		{
			break;
		}
		const std::size_t card_idx = this->filtered_singles_[list_idx];
		if (card_idx >= pack.cards.size())
		{
			continue;
		}
		const rules::CardDef& card = pack.cards[card_idx];
		const int owned = world::owned_card_count(save, pack, card.id);
		const bool maxed = owned >= max_copies;
		const int price = world::single_card_price(pack, card);
		const int craft_cost = world::single_card_craft_cost(pack, card);
		const int slvg_coins = salvage_coin_refund(pack, card.rarity);
		const int slvg_shards = world::shard_refund_for_rarity(pack, card.rarity);
		const bool can_buy =
			card.purchasable_single && price > 0 && !maxed && save.currency >= price;
		const bool can_craft = card.purchasable_single && craft_cost > 0 && !maxed &&
							   save.crafting_shards >= craft_cost;
		const bool can_salvage = world::can_salvage_card(save, pack, card.id);
		const bool foiled = world::is_card_foiled(save, card.id);

		const labrador::RectangleF row = single_row_rect(slot);
		draw_panel(list, row,
				   foiled ? palette.accent : (maxed ? palette.panel_alt : palette.border),
				   palette.panel, 1.5f);
		if (foiled)
		{
			draw_foil_shimmer(list, row, this->pulse_time_ + static_cast<float>(slot) * 0.35f,
							  save.reduce_motion);
		}

		list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 5.0f, row.height - 4.0f),
					   card_accent_colour(card, palette));

		draw_ui_text(list, small_font, truncate_text(resources, small_font, card.name, 114.0f),
					 labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 5.0f)),
					 maxed ? palette.text_muted : palette.text);

		const labrador::Colour r_col = rarity_colour(card.rarity, palette);
		const labrador::RectangleF rarity_box(row.x + 11.0f, row.y + 20.0f, 13.0f, 12.0f);
		list.draw_rect(rarity_box, r_col);
		draw_centered_text(list, resources, small_font, rarity_box, rarity_short_label(card.rarity),
						   contrasting_ink(r_col));

		draw_ui_text(list, small_font,
					 truncate_text(resources, small_font, compact_type_and_cost(card), 96.0f),
					 labrador::Vector2F(std::floor(row.x + 27.0f), std::floor(row.y + 21.0f)),
					 palette.text_muted);

		const std::string owned_text =
			maxed ? ("MAX " + std::to_string(owned) + "/" + std::to_string(max_copies))
				  : ("OWN " + std::to_string(owned) + "/" + std::to_string(max_copies));
		draw_ui_text(
			list, small_font, owned_text + (foiled ? " FOIL" : ""),
			labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 35.0f)),
			foiled ? palette.accent
				   : (maxed ? palette.success : (owned > 0 ? palette.text : palette.text_muted)));

		list.draw_rect(labrador::RectangleF(row.x + 128.0f, row.y + 5.0f, 1.0f, row.height - 10.0f),
					   palette.panel_alt);

		// BUY column (Coins).
		const labrador::RectangleF buy_price_rect(row.x + 131.0f, row.y + 3.0f, 41.0f, 13.0f);
		const std::string buy_price_label = maxed ? "MAX" : std::to_string(price);
		draw_centered_text(list, resources, small_font, buy_price_rect, buy_price_label,
						   maxed ? palette.success
								 : (save.currency >= price ? palette.accent : palette.danger));
		draw_button(list, resources, small_font, single_buy_button_rect(row), maxed ? "MAX" : "BUY",
					palette, can_buy, false, can_buy);

		// CRAFT column (Crafting Shards).
		const labrador::RectangleF craft_price_rect(row.x + 174.0f, row.y + 3.0f, 43.0f, 13.0f);
		const std::string craft_price_label = maxed ? "MAX" : (std::to_string(craft_cost) + "S");
		draw_centered_text(
			list, resources, small_font, craft_price_rect, craft_price_label,
			maxed ? palette.success
				  : (save.crafting_shards >= craft_cost ? palette.accent : palette.danger));
		draw_button(list, resources, small_font, single_craft_button_rect(row),
					maxed ? "MAX" : "CRAFT", palette, can_craft, false, can_craft);

		// SALVAGE column (1 copy -> Coins + Crafting Shards).
		const labrador::RectangleF slvg_price_rect(row.x + 219.0f, row.y + 3.0f, 41.0f, 13.0f);
		const bool keep_last_copy =
			!can_salvage && !card.is_token && !world::is_unlimited_land(card) && owned == 1;
		const std::string slvg_price_label =
			can_salvage ? (slvg_shards > 0 ? ("+" + std::to_string(slvg_shards) + "S")
										   : ("+" + std::to_string(slvg_coins)))
						: (keep_last_copy ? "KEEP 1" : "--");
		draw_centered_text(
			list, resources, small_font, slvg_price_rect,
			truncate_text(resources, small_font, slvg_price_label, slvg_price_rect.width - 2.0f),
			can_salvage ? palette.success : palette.text_muted);
		draw_button(list, resources, small_font, single_salvage_button_rect(row), "SLVG", palette,
					can_salvage, false, false);
	}
}

void ShopState::draw_cosmetics_tab(labrador::DrawList& list,
								   const labrador::RenderResources& resources,
								   const PaletteColours& palette, std::size_t safe_page) const
{
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;

	constexpr std::array<const char*, 6> labels = {{"ALL", "MAT", "BACK", "AVT", "FOIL", "PACK"}};
	for (std::size_t i = 0; i < labels.size(); ++i)
	{
		const bool active = (static_cast<std::size_t>(this->cosmetic_filter_) == i);
		draw_button(list, resources, small_font, cosmetic_filter_pill_rect(i), labels[i], palette,
					true, active, active);
	}

	if (this->cosmetic_items_.empty())
	{
		const labrador::RectangleF empty_panel(24.0f, 176.0f, 240.0f, 88.0f);
		draw_panel(list, empty_panel, palette.border, palette.panel, 1.5f);
		draw_centered_text(list, resources, mono_font, empty_panel, "No cosmetics here yet.",
						   palette.text_muted);
		return;
	}

	const int earned_badges = world::earned_regular_badge_count(save, pack);
	const std::size_t start_idx = safe_page * cosmetics_per_page;
	for (std::size_t slot = 0; slot < cosmetics_per_page; ++slot)
	{
		const std::size_t item_idx = start_idx + slot;
		if (item_idx >= this->cosmetic_items_.size())
		{
			break;
		}
		const CosmeticShopItem item = this->cosmetic_items_[item_idx];
		const labrador::RectangleF row = cosmetic_row_rect(slot);
		const labrador::RectangleF preview(row.x + 6.0f, row.y + 6.0f, 36.0f, 41.0f);
		const labrador::RectangleF price_rect(row.x + 184.0f, row.y + 4.0f, 76.0f, 13.0f);
		const labrador::RectangleF action_btn = cosmetic_action_button_rect(row);

		if (item.kind == CosmeticShopItemKind::late_booster)
		{
			if (item.source_index >= pack.boosters.size())
			{
				continue;
			}
			const world::BoosterDef& booster = pack.boosters[item.source_index];
			const bool unlocked = world::is_booster_unlocked(save, pack, booster);
			const bool can_buy = unlocked && save.currency >= booster.price;
			const std::vector<rules::ManaColor> colors = collect_booster_colors(booster);
			const labrador::Colour tint =
				colors.empty() ? palette.accent
							   : palette.mana_colors[rules::color_index(colors.front())];

			draw_panel(list, row, unlocked ? palette.accent : palette.panel_alt, palette.panel,
					   1.5f);
			draw_pack_crest(list, resources, small_font, preview, tint,
							count_booster_cards(booster), palette, !unlocked);

			draw_ui_text(list, small_font,
						 truncate_text(resources, small_font, booster.name, 132.0f),
						 labrador::Vector2F(row.x + 48.0f, row.y + 5.0f),
						 unlocked ? palette.text : palette.text_muted);
			draw_ui_text(list, small_font,
						 truncate_text(resources, small_font,
									   "Late Booster - " + format_booster_summary(booster), 132.0f),
						 labrador::Vector2F(row.x + 48.0f, row.y + 20.0f), palette.accent);
			draw_ui_text(list, small_font,
						 unlocked ? "Elite pack unlocked"
								  : format_badge_requirement(booster.required_badges),
						 labrador::Vector2F(row.x + 48.0f, row.y + 35.0f),
						 unlocked ? palette.success : palette.danger);

			draw_centered_text(
				list, resources, small_font, price_rect,
				format_single_price(resources, small_font, booster.price, pack.currency_name,
									price_rect.width, this->camera_.scale),
				unlocked ? (can_buy ? palette.accent : palette.danger) : palette.text_muted);
			draw_button(list, resources, small_font, action_btn, unlocked ? "BUY" : "LOCKED",
						palette, can_buy, false, can_buy);
			continue;
		}

		if (item.kind == CosmeticShopItemKind::foil_upgrade)
		{
			if (item.source_index >= pack.cards.size())
			{
				continue;
			}
			const rules::CardDef& card = pack.cards[item.source_index];
			const bool foiled = world::is_card_foiled(save, card.id);
			const int price = world::foil_upgrade_price(pack, card);
			const bool can_buy = !foiled && save.currency >= price;
			const labrador::Colour accent = card_accent_colour(card, palette);

			draw_panel(list, row, foiled ? palette.accent : palette.border, palette.panel, 1.5f);
			draw_panel(list, preview, palette.accent, accent.premultiplied(0.55f), 1.5f);
			draw_foil_shimmer(list, preview, this->pulse_time_ + static_cast<float>(slot) * 0.4f,
							  save.reduce_motion);
			draw_centered_text(list, resources, small_font, preview, foiled ? "F*" : "F",
							   palette.text);

			draw_ui_text(list, small_font, truncate_text(resources, small_font, card.name, 132.0f),
						 labrador::Vector2F(row.x + 48.0f, row.y + 5.0f),
						 foiled ? palette.accent : palette.text);
			draw_ui_text(list, small_font, "Foil Upgrade (" + rarity_short_label(card.rarity) + ")",
						 labrador::Vector2F(row.x + 48.0f, row.y + 20.0f), palette.text_muted);
			const int owned = world::owned_card_count(save, pack, card.id);
			draw_ui_text(list, small_font,
						 foiled ? "Active foil finish"
								: ("Owned x" + std::to_string(owned) + " - tap inspect"),
						 labrador::Vector2F(row.x + 48.0f, row.y + 35.0f),
						 foiled ? palette.success : palette.text_muted);

			draw_centered_text(
				list, resources, small_font, price_rect,
				foiled ? "OWNED"
					   : format_single_price(resources, small_font, price, pack.currency_name,
											 price_rect.width, this->camera_.scale),
				foiled ? palette.success : (can_buy ? palette.accent : palette.danger));
			draw_button(list, resources, small_font, action_btn, foiled ? "FOILED" : "FOIL",
						palette, can_buy, foiled, can_buy);
			continue;
		}

		// Pack CosmeticDef item.
		if (item.source_index >= pack.cosmetics.size())
		{
			continue;
		}
		const world::CosmeticDef& def = pack.cosmetics[item.source_index];
		const bool unlocked = world::is_cosmetic_unlocked(save, pack, def.id);
		const bool badges_ok = earned_badges >= def.required_badges;
		const bool equipped =
			(def.kind == world::CosmeticKind::playmat && save.equipped_playmat_id == def.id) ||
			(def.kind == world::CosmeticKind::card_back && save.equipped_card_back_id == def.id) ||
			(def.kind == world::CosmeticKind::avatar && save.equipped_avatar_id == def.id);
		const bool can_afford = save.currency >= std::max(0, def.price);

		const labrador::Colour primary = parse_cosmetic_hex(def.primary_hex, palette.panel_alt);
		const labrador::Colour secondary = parse_cosmetic_hex(def.secondary_hex, palette.bg);
		const labrador::Colour accent = parse_cosmetic_hex(def.accent_hex, palette.accent);

		draw_panel(list, row,
				   equipped ? palette.success : (unlocked ? palette.border : palette.panel_alt),
				   palette.panel, 1.5f);

		switch (def.kind)
		{
		case world::CosmeticKind::playmat:
			draw_playmat_swatch(list, preview, primary, secondary, accent);
			break;
		case world::CosmeticKind::card_back:
			if (def.art_key.empty() ||
				!this->session_->assets.draw_card_back(list, resources, def.art_key, preview))
			{
				draw_card_back_swatch(list, preview, primary, secondary, accent);
			}
			break;
		case world::CosmeticKind::avatar:
			draw_portrait_box(list, resources, small_font, &this->session_->assets, def.art_key,
							  def.name, preview, palette, accent);
			break;
		case world::CosmeticKind::foil_upgrade:
			draw_panel(list, preview, accent, primary, 1.5f);
			draw_foil_shimmer(list, preview, this->pulse_time_, save.reduce_motion);
			break;
		}

		draw_ui_text(list, small_font, truncate_text(resources, small_font, def.name, 132.0f),
					 labrador::Vector2F(row.x + 48.0f, row.y + 5.0f),
					 equipped ? palette.success : (unlocked ? palette.text : palette.text_muted));
		draw_ui_text(list, small_font, cosmetic_kind_label(def.kind),
					 labrador::Vector2F(row.x + 48.0f, row.y + 20.0f), palette.accent);

		std::string status = def.description;
		if (def.kind == world::CosmeticKind::foil_upgrade && status.empty() &&
			!def.target_card_id.empty())
		{
			if (const rules::CardDef* tcard = world::find_card(pack, def.target_card_id))
			{
				status = "Foils: " + tcard->name;
			}
		}
		labrador::Colour status_col = palette.text_muted;
		if (!unlocked && !badges_ok)
		{
			status = format_badge_requirement(def.required_badges);
			status_col = palette.danger;
		}
		else if (equipped)
		{
			status = "Equipped";
			status_col = palette.success;
		}
		else if (unlocked)
		{
			status =
				(def.kind == world::CosmeticKind::foil_upgrade) ? "Unlocked" : "Ready to equip";
		}
		draw_ui_text(list, small_font, truncate_text(resources, small_font, status, 132.0f),
					 labrador::Vector2F(row.x + 48.0f, row.y + 35.0f), status_col);

		if (!unlocked)
		{
			draw_centered_text(
				list, resources, small_font, price_rect,
				badges_ok
					? format_single_price(resources, small_font, def.price, pack.currency_name,
										  price_rect.width, this->camera_.scale)
					: "LOCKED",
				badges_ok ? (can_afford ? palette.accent : palette.danger) : palette.text_muted);
			draw_button(list, resources, small_font, action_btn, badges_ok ? "BUY" : "LOCKED",
						palette, badges_ok && can_afford, false, badges_ok && can_afford);
		}
		else if (def.kind == world::CosmeticKind::foil_upgrade)
		{
			draw_centered_text(list, resources, small_font, price_rect, "OWNED", palette.success);
			draw_button(list, resources, small_font, action_btn, "OWNED", palette, false, true,
						false);
		}
		else
		{
			draw_centered_text(list, resources, small_font, price_rect,
							   equipped ? "ACTIVE" : "OWNED",
							   equipped ? palette.success : palette.text_muted);
			draw_button(list, resources, small_font, action_btn, equipped ? "UNEQUIP" : "EQUIP",
						palette, true, equipped, !equipped);
		}
	}
}

void ShopState::draw(labrador::Renderer& renderer) const
{
	renderer.set_view_count(1);
	labrador::DrawList list = renderer.view(0);
	if (!list.valid())
	{
		return;
	}

	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	const PaletteColours palette = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;

	list.set_viewport(this->viewport_);
	list.set_camera(this->camera_);
	list.set_filter(labrador::TextureFilter::point);

	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), palette.bg);

	// Header panel: title, currency balance, crafting shards balance, badge count.
	draw_panel(list, header_rect, palette.border, palette.panel, 2.0f);
	const char* header_title = "BOOSTER SHOP";
	if (this->tab_ == ShopTab::singles)
		header_title = "SINGLES SHOP";
	else if (this->tab_ == ShopTab::cosmetics)
		header_title = "STYLE SHOP";
	draw_centered_text(
		list, resources, title_font,
		labrador::RectangleF(header_rect.x, header_rect.y + 3.0f, header_rect.width, 20.0f),
		header_title, palette.accent);

	const std::string currency_line = truncate_text(
		resources, small_font, std::to_string(save.currency) + " " + pack.currency_name, 96.0f);
	draw_ui_text(
		list, small_font, currency_line,
		labrador::Vector2F(std::floor(header_rect.x + 8.0f), std::floor(header_rect.y + 31.0f)),
		palette.text);

	const std::string shards_line = truncate_text(
		resources, small_font, std::to_string(save.crafting_shards) + " Shards", 68.0f);
	draw_shard_diamond(list, labrador::Vector2F(header_rect.x + 114.0f, header_rect.y + 35.5f),
					   3.8f, palette.accent);
	draw_ui_text(
		list, small_font, shards_line,
		labrador::Vector2F(std::floor(header_rect.x + 121.0f), std::floor(header_rect.y + 31.0f)),
		palette.accent);

	const int earned_badges = world::earned_regular_badge_count(save, pack);
	const int total_badges = total_regular_badge_count(pack);
	const std::string badge_line =
		std::to_string(earned_badges) + "/" + std::to_string(total_badges) + " Badges";
	const float badge_w = measure_ui_text(resources, small_font, badge_line, this->camera_.scale).x;
	draw_ui_text(list, small_font, badge_line,
				 labrador::Vector2F(std::floor(header_rect.x + header_rect.width - 8.0f - badge_w),
									std::floor(header_rect.y + 31.0f)),
				 (total_badges > 0 && earned_badges >= total_badges) ? palette.success
																	 : palette.text_muted);

	// Top 3-tab toggle: PACKS | SINGLES | COSMETICS.
	const std::size_t bonus_count = save.pending_bonus_boosters.size();
	const std::string packs_label =
		bonus_count > 0 ? ("PACKS (" + std::to_string(bonus_count) + ")") : "PACKS";
	draw_button(list, resources, small_font, packs_tab_btn,
				truncate_text(resources, small_font, packs_label, packs_tab_btn.width - 6.0f),
				palette, true, this->tab_ == ShopTab::packs, this->tab_ == ShopTab::packs);
	draw_button(list, resources, small_font, singles_tab_btn, "SINGLES", palette, true,
				this->tab_ == ShopTab::singles, this->tab_ == ShopTab::singles);
	draw_button(list, resources, small_font, cosmetics_tab_btn, "COSMETICS", palette, true,
				this->tab_ == ShopTab::cosmetics, this->tab_ == ShopTab::cosmetics);

	const std::size_t pages = this->total_pages();
	const std::size_t safe_page = std::min(this->active_page(), pages - 1u);

	switch (this->tab_)
	{
	case ShopTab::packs:
		this->draw_packs_tab(list, resources, palette, safe_page);
		break;
	case ShopTab::singles:
		this->draw_singles_tab(list, resources, palette, safe_page);
		break;
	case ShopTab::cosmetics:
		this->draw_cosmetics_tab(list, resources, palette, safe_page);
		break;
	}

	// Pagination controls when more than one page.
	if (pages > 1u)
	{
		draw_button(list, resources, mono_font, offset_rect_y(prev_page_btn, eh), "<", palette,
					true);
		draw_centered_text(list, resources, mono_font, offset_rect_y(page_label_rect, eh),
						   std::to_string(safe_page + 1u) + " / " + std::to_string(pages),
						   palette.text);
		draw_button(list, resources, mono_font, offset_rect_y(next_page_btn, eh), ">", palette,
					true);
	}

	// Brief status toast.
	if (!this->toast_text_.empty() && this->toast_timer_ > 0.0f)
	{
		const float alpha = std::min(1.0f, this->toast_timer_ / 0.35f);
		const labrador::Colour border = this->toast_is_success_ ? palette.success : palette.danger;
		const labrador::RectangleF t_rect = offset_rect_y(toast_rect, eh);
		draw_panel(list, t_rect, border.premultiplied(alpha),
				   palette.panel.premultiplied(0.92f * alpha), 1.0f);
		const labrador::FontHandle toast_font = route_accessible_font(small_font);
		draw_centered_text(list, resources, toast_font, t_rect,
						   truncate_text(resources, toast_font, this->toast_text_,
										 t_rect.width - 12.0f, this->camera_.scale),
						   palette.text.premultiplied(alpha));
	}

	draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", palette, true);

	const float focus_pulse = save.reduce_motion ? 0.0f : this->pulse_time_;
	if (this->session_->last_ui_input().show_focus_ring() &&
		!this->inspected_card_index_.has_value() && !this->pending_salvage_card_index_.has_value())
	{
		std::size_t total_items = 0;
		switch (this->tab_)
		{
		case ShopTab::packs:
			total_items = pack.boosters.size();
			break;
		case ShopTab::singles:
			total_items = this->filtered_singles_.size();
			break;
		case ShopTab::cosmetics:
			total_items = this->cosmetic_items_.size();
			break;
		}
		const ShopNavLayout nav =
			build_shop_nav_layout(this->tab_ == ShopTab::packs, this->tab_ == ShopTab::singles,
								  this->deals_.size(), this->deal_page_, this->deal_page_count(),
								  bonus_count, total_items, safe_page, this->items_per_page());

		labrador::RectangleF target = offset_rect_y(back_btn, eh);
		if (this->tab_ == ShopTab::packs)
		{
			if (nav.has_deals && nav.has_deal_pager && this->focus_index_ == 0u)
			{
				target = deals_prev_btn;
			}
			else if (nav.has_deals && nav.has_deal_pager && this->focus_index_ == 1u)
			{
				target = deals_next_btn;
			}
			else if (nav.has_deals && this->focus_index_ == nav.deal_pager_slots)
			{
				target = deals_reroll_btn;
			}
			else if (nav.has_deals && this->focus_index_ < nav.deal_nav_slots)
			{
				target =
					deal_card_rect(this->focus_index_ - nav.deal_pager_slots - 1u, nav.vis_deals);
			}
			else
			{
				const std::size_t after_deals = (this->focus_index_ >= nav.deal_nav_slots)
													? (this->focus_index_ - nav.deal_nav_slots)
													: 0u;
				if (nav.has_banner && after_deals == 0u)
				{
					target = open_free_button_rect(nav.has_deals, bonus_count > 1u);
				}
				else if (nav.has_banner && bonus_count > 1u && after_deals == 1u)
				{
					target = open_all_bonus_button_rect(nav.has_deals);
				}
				else if (after_deals >= nav.bonus_nav_slots)
				{
					const std::size_t item_i = after_deals - nav.bonus_nav_slots;
					if (item_i < nav.vis_count)
					{
						target = booster_card_rect(item_i, nav.has_deals, nav.has_banner);
					}
				}
			}
		}
		else if (this->tab_ == ShopTab::singles)
		{
			if (this->focus_index_ == 0u)
			{
				target = missing_filter_btn;
			}
			else if (this->focus_index_ == 1u)
			{
				target = salvage_btn;
			}
			else if (this->focus_index_ - nav.singles_top_slots < nav.vis_count)
			{
				target = single_row_rect(this->focus_index_ - nav.singles_top_slots);
			}
		}
		else if (this->focus_index_ < nav.vis_count)
		{
			target = cosmetic_row_rect(this->focus_index_);
		}
		draw_focus_ring(list, target, palette, focus_pulse);
	}

	// Card inspector overlay on top of everything.
	if (this->inspected_card_index_.has_value() && *this->inspected_card_index_ < pack.cards.size())
	{
		const rules::CardDef& card = pack.cards[*this->inspected_card_index_];
		const bool foiled = world::is_card_foiled(save, card.id);
		const int owned = world::owned_card_count(save, pack, card.id);
		const int max_copies = std::max(1, pack.max_copies_per_card);
		const int price = world::single_card_price(pack, card);
		const int craft_cost = world::single_card_craft_cost(pack, card);
		const bool can_buy =
			card.purchasable_single && price > 0 && owned < max_copies && save.currency >= price;
		const bool can_craft = world::can_craft_single_card(save, pack, card.id);
		const bool can_salvage = world::can_salvage_card(save, pack, card.id);
		std::string footer =
			(!card.is_token && !world::is_unlimited_land(card) && owned == 1)
				? ("Own 1/" + std::to_string(max_copies) + " | " +
				   std::to_string(save.crafting_shards) + " SH | Keep at least 1 copy")
				: ("Own " + std::to_string(owned) + "/" + std::to_string(max_copies) + "  |  " +
				   std::to_string(save.crafting_shards) + " Crafting Shards");
		footer = truncate_text(resources, route_accessible_font(small_font), footer, 244.0f,
							   list.camera().scale);

		draw_card_inspector_overlay(
			list, resources, title_font, mono_font, small_font, card, nullptr,
			this->inspected_wrapped_rules_, this->inspected_wrapped_flavor_, palette, true, footer,
			&this->session_->assets, {}, nullptr, nullptr, {}, this->view_height_,
			this->inspector_scroll_, true, foiled, this->pulse_time_, save.reduce_motion,
			labrador::Vector2F::zero, this->inspected_showing_back_);

		const InspectorBarLayout bar = shop_inspector_bar_layout(this->view_height_);
		const std::string buy_lbl =
			(price > 0 && owned < max_copies) ? ("BUY " + std::to_string(price)) : "BUY";
		const std::string craft_lbl = (craft_cost > 0 && owned < max_copies)
										  ? ("CRFT " + std::to_string(craft_cost))
										  : "CRAFT";
		draw_button(list, resources, small_font, bar.buy_btn,
					truncate_text(resources, small_font, buy_lbl, bar.buy_btn.width - 4.0f),
					palette, can_buy, false, can_buy);
		draw_button(list, resources, small_font, bar.craft_btn,
					truncate_text(resources, small_font, craft_lbl, bar.craft_btn.width - 4.0f),
					palette, can_craft, false, can_craft);
		draw_button(list, resources, small_font, bar.salvage_btn, "SALVAGE", palette, can_salvage,
					false, false);
		draw_button(list, resources, small_font, bar.close_btn, "CLOSE", palette, true, false,
					false);
		if (this->session_->last_ui_input().show_focus_ring() &&
			!this->pending_salvage_card_index_.has_value())
		{
			labrador::RectangleF f_rect = bar.close_btn;
			if (this->inspector_action_focus_ == 0)
				f_rect = bar.buy_btn;
			else if (this->inspector_action_focus_ == 1)
				f_rect = bar.craft_btn;
			else if (this->inspector_action_focus_ == 2)
				f_rect = bar.salvage_btn;
			draw_focus_ring(list, f_rect, palette, focus_pulse);
		}
	}

	// Salvage confirmation modal (always on top).
	if (this->pending_salvage_card_index_.has_value() &&
		*this->pending_salvage_card_index_ < pack.cards.size())
	{
		const rules::CardDef& card = pack.cards[*this->pending_salvage_card_index_];
		const int owned = world::owned_card_count(save, pack, card.id);
		const int coins = salvage_coin_refund(pack, card.rarity);
		const int shards = world::shard_refund_for_rarity(pack, card.rarity);
		const SalvageModalLayout modal = salvage_modal_layout(this->view_height_);

		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					   labrador::Colour::black.premultiplied(0.76f));
		draw_panel(list, modal.panel, palette.danger, palette.panel, 2.0f);
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(modal.panel.x + 8.0f, modal.panel.y + 10.0f,
												modal.panel.width - 16.0f, 20.0f),
						   "SALVAGE 1 COPY?", palette.danger);
		draw_centered_text(
			list, resources, small_font,
			labrador::RectangleF(modal.panel.x + 8.0f, modal.panel.y + 34.0f,
								 modal.panel.width - 16.0f, 16.0f),
			truncate_text(resources, small_font, card.name, modal.panel.width - 20.0f),
			palette.text);
		const bool can_salvage = world::can_salvage_card(save, pack, card.id);
		const std::string owned_line =
			owned <= 1 ? "Keep at least 1 copy."
					   : ("Owned: " + std::to_string(owned) + " -> " + std::to_string(owned - 1));
		draw_centered_text(list, resources, small_font,
						   labrador::RectangleF(modal.panel.x + 8.0f, modal.panel.y + 54.0f,
												modal.panel.width - 16.0f, 16.0f),
						   owned_line, owned <= 1 ? palette.danger : palette.text_muted);
		std::string refund_line = "+" + std::to_string(coins) + " " + pack.currency_name;
		if (shards > 0)
		{
			refund_line += "  +" + std::to_string(shards) + " Crafting Shards";
		}
		draw_centered_text(
			list, resources, small_font,
			labrador::RectangleF(modal.panel.x + 8.0f, modal.panel.y + 74.0f,
								 modal.panel.width - 16.0f, 16.0f),
			truncate_text(resources, small_font, refund_line, modal.panel.width - 18.0f),
			palette.success);

		draw_button(list, resources, mono_font, modal.confirm_btn, "SALVAGE", palette, can_salvage,
					false, false);
		draw_button(list, resources, mono_font, modal.cancel_btn, "CANCEL", palette, true, false,
					true);
		if (this->session_->last_ui_input().show_focus_ring())
		{
			draw_focus_ring(
				list, this->salvage_confirm_focus_ == 0 ? modal.confirm_btn : modal.cancel_btn,
				palette, focus_pulse);
		}
	}
}
} // namespace manaclub::game
