#include "game/states/shop_state.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/states/booster_open_state.h"
#include "world/campaign.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace manaclub::game
{
	namespace
	{
		constexpr float toast_duration_sec = 2.4f;
		constexpr std::size_t packs_per_page_no_banner = 3;
		constexpr std::size_t packs_per_page_with_banner = 2;
		constexpr std::size_t singles_per_page = 5;
		constexpr int max_open_all_batch = 100;
		constexpr std::array<int, 3> booster_qty_options = { 1, 3, 5 };

		const labrador::RectangleF header_rect(12.0f, 10.0f, 264.0f, 48.0f);
		const labrador::RectangleF packs_tab_btn(12.0f, 62.0f, 130.0f, 24.0f);
		const labrador::RectangleF singles_tab_btn(146.0f, 62.0f, 130.0f, 24.0f);

		const labrador::RectangleF qty_bar_label_rect(12.0f, 90.0f, 114.0f, 22.0f);
		const labrador::RectangleF bonus_banner_rect(12.0f, 116.0f, 264.0f, 58.0f);
		const labrador::RectangleF open_free_btn(166.0f, 125.0f, 102.0f, 40.0f);
		const labrador::RectangleF open_free_btn_compact(168.0f, 121.0f, 100.0f, 22.0f);
		const labrador::RectangleF open_all_bonus_btn(168.0f, 147.0f, 100.0f, 22.0f);

		const labrador::RectangleF toast_rect(16.0f, 388.0f, 256.0f, 18.0f);
		const labrador::RectangleF prev_page_btn(12.0f, 410.0f, 56.0f, 38.0f);
		const labrador::RectangleF page_label_rect(76.0f, 410.0f, 136.0f, 38.0f);
		const labrador::RectangleF next_page_btn(220.0f, 410.0f, 56.0f, 38.0f);
		const labrador::RectangleF back_btn(12.0f, 458.0f, 264.0f, 42.0f);

		labrador::RectangleF qty_button_rect(std::size_t index) noexcept
		{
			return labrador::RectangleF(
				132.0f + static_cast<float>(index) * 50.0f,
				90.0f,
				44.0f,
				22.0f);
		}

		labrador::RectangleF booster_card_rect(std::size_t slot, bool has_banner) noexcept
		{
			if (has_banner)
			{
				return labrador::RectangleF(
					12.0f,
					180.0f + static_cast<float>(slot) * 104.0f,
					264.0f,
					98.0f);
			}
			return labrador::RectangleF(
				12.0f,
				118.0f + static_cast<float>(slot) * 90.0f,
				264.0f,
				84.0f);
		}

		labrador::RectangleF booster_buy_button_rect(const labrador::RectangleF& card_rect) noexcept
		{
			const float btn_h = card_rect.height >= 92.0f ? 38.0f : 34.0f;
			return labrador::RectangleF(
				card_rect.x + card_rect.width - 84.0f,
				card_rect.y + card_rect.height - (btn_h + 6.0f),
				76.0f,
				btn_h);
		}

		labrador::RectangleF filter_pill_rect(std::size_t index) noexcept
		{
			if (index == 0)
			{
				return labrador::RectangleF(12.0f, 92.0f, 48.0f, 24.0f);
			}
			return labrador::RectangleF(
				64.0f + static_cast<float>(index - 1) * 43.0f,
				92.0f,
				40.0f,
				24.0f);
		}

		labrador::RectangleF single_row_rect(std::size_t slot) noexcept
		{
			return labrador::RectangleF(
				12.0f,
				122.0f + static_cast<float>(slot) * 53.0f,
				264.0f,
				50.0f);
		}

		labrador::RectangleF single_inspect_rect(const labrador::RectangleF& row) noexcept
		{
			return labrador::RectangleF(row.x, row.y, 184.0f, row.height);
		}

		labrador::RectangleF single_buy_button_rect(const labrador::RectangleF& row) noexcept
		{
			return labrador::RectangleF(row.x + 188.0f, row.y + 17.0f, 72.0f, 29.0f);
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
				case rules::CardRarity::common: common += count; break;
				case rules::CardRarity::uncommon: uncommon += count; break;
				case rules::CardRarity::rare: rare += count; break;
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
				if (!breakdown.empty()) breakdown += " ";
				breakdown += std::to_string(uncommon) + "U";
			}
			if (rare > 0)
			{
				if (!breakdown.empty()) breakdown += " ";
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

		bool card_matches_color_filter(
			const rules::CardDef& card,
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
			case rules::CardRarity::common: return "C";
			case rules::CardRarity::uncommon: return "U";
			case rules::CardRarity::rare: return "R";
			}
			return "C";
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
			}
			tag += " ";
			tag += rules::format_mana_cost(card.cost);
			return tag;
		}

		std::string format_single_price(
			const labrador::RenderResources& resources,
			labrador::FontHandle font,
			int price,
			const std::string& currency_name,
			float max_width)
		{
			const std::string with_name = std::to_string(price) + " " + currency_name;
			if (resources.measure_text(font, with_name).x <= max_width)
			{
				return with_name;
			}
			return std::to_string(price);
		}

		void draw_pack_crest(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			const labrador::RectangleF& rect,
			const labrador::Colour& tint,
			int card_count,
			const PaletteColours& palette,
			bool locked)
		{
			const labrador::Colour body = locked ? palette.panel_alt : tint;
			const labrador::Colour border = locked ? palette.panel_alt : palette.text;
			const labrador::Colour crimp = locked ? palette.bg : palette.accent;

			// Drop shadow.
			list.draw_rect(
				labrador::RectangleF(rect.x + 2.0f, rect.y + 3.0f, rect.width, rect.height),
				labrador::Colour::black.premultiplied(0.45f));

			// Outer foil body.
			draw_panel(list, rect, border, body, 1.5f);

			// Top and bottom foil crimp bands.
			list.draw_rect(
				labrador::RectangleF(rect.x + 2.0f, rect.y + 2.0f, rect.width - 4.0f, 7.0f),
				crimp);
			list.draw_rect(
				labrador::RectangleF(rect.x + 2.0f, rect.y + rect.height - 9.0f, rect.width - 4.0f, 7.0f),
				crimp);

			// Vertical crimp tooth marks.
			for (float tx = rect.x + 5.0f; tx < rect.x + rect.width - 5.0f; tx += 6.0f)
			{
				list.draw_rect(labrador::RectangleF(tx, rect.y + 2.0f, 2.0f, 5.0f), palette.bg);
				list.draw_rect(
					labrador::RectangleF(tx, rect.y + rect.height - 7.0f, 2.0f, 5.0f),
					palette.bg);
			}

			// Subtle vertical metallic highlight.
			if (!locked)
			{
				list.draw_rect(
					labrador::RectangleF(rect.x + 6.0f, rect.y + 11.0f, 6.0f, rect.height - 22.0f),
					labrador::Colour::white.premultiplied(0.18f));
			}

			// Central diamond emblem.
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
	}

	ShopState::ShopState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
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
		this->packs_page_ = 0;
		this->singles_page_ = 0;
		this->close_inspector();
		this->pulse_time_ = 0.0f;
		this->focus_index_ = 0;
		this->toast_text_.clear();
		this->toast_timer_ = 0.0f;
		this->toast_is_success_ = false;
		this->session_->stop_rumble();
		this->rebuild_filtered_singles();
		this->refresh_view();
	}

	void ShopState::on_resume()
	{
		this->session_->stop_rumble();
		this->rebuild_filtered_singles();
		this->clamp_page();
		this->refresh_view();
	}

	void ShopState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->session_->app->resolution_manager()->resolution_vec();
		const PortraitView view = compute_portrait_view(resolution);
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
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
		this->clamp_page();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void ShopState::set_booster_qty(int qty)
	{
		if (std::find(booster_qty_options.begin(), booster_qty_options.end(), qty) == booster_qty_options.end())
		{
			return;
		}
		if (this->booster_qty_ == qty)
		{
			return;
		}
		this->booster_qty_ = qty;
		this->session_->audio.play_sfx(SfxId::ui_tap);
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
	}

	void ShopState::rebuild_filtered_singles()
	{
		this->filtered_singles_.clear();
		const world::PackData& pack = this->session_->pack;
		this->filtered_singles_.reserve(pack.cards.size());
		for (std::size_t i = 0; i < pack.cards.size(); ++i)
		{
			const rules::CardDef& card = pack.cards[i];
			if (card.is_token || world::is_unlimited_land(card) ||
				!card.purchasable_single || world::single_card_price(pack, card) <= 0)
			{
				continue;
			}
			if (card_matches_color_filter(card, this->color_filter_))
			{
				this->filtered_singles_.push_back(i);
			}
		}

		std::sort(this->filtered_singles_.begin(), this->filtered_singles_.end(),
			[&pack](std::size_t a_idx, std::size_t b_idx)
			{
				const rules::CardDef& a = pack.cards[a_idx];
				const rules::CardDef& b = pack.cards[b_idx];
				const int ca = card_primary_color_sort(a);
				const int cb = card_primary_color_sort(b);
				if (ca != cb) return ca < cb;
				const int cmc_a = a.cost.total();
				const int cmc_b = b.cost.total();
				if (cmc_a != cmc_b) return cmc_a < cmc_b;
				if (a.rarity != b.rarity)
				{
					return static_cast<int>(a.rarity) < static_cast<int>(b.rarity);
				}
				return a.name < b.name;
			});

		this->clamp_page();
	}

	std::size_t ShopState::items_per_page() const noexcept
	{
		if (this->tab_ == ShopTab::singles)
		{
			return singles_per_page;
		}
		return this->session_->save.pending_bonus_boosters.empty()
			? packs_per_page_no_banner
			: packs_per_page_with_banner;
	}

	std::size_t ShopState::total_pages() const noexcept
	{
		const std::size_t count = (this->tab_ == ShopTab::singles)
			? this->filtered_singles_.size()
			: this->session_->pack.boosters.size();
		if (count == 0)
		{
			return 1;
		}
		const std::size_t per_page = this->items_per_page();
		return (count + per_page - 1) / per_page;
	}

	std::size_t& ShopState::active_page_ref() noexcept
	{
		return (this->tab_ == ShopTab::singles) ? this->singles_page_ : this->packs_page_;
	}

	std::size_t ShopState::active_page() const noexcept
	{
		return (this->tab_ == ShopTab::singles) ? this->singles_page_ : this->packs_page_;
	}

	void ShopState::clamp_page() noexcept
	{
		const std::size_t pages = this->total_pages();
		std::size_t& page = this->active_page_ref();
		if (page >= pages)
		{
			page = pages - 1;
		}
	}

	void ShopState::step_page(int delta)
	{
		const std::size_t pages = this->total_pages();
		if (pages <= 1 || delta == 0)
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
	}

	void ShopState::show_toast(std::string message, bool is_success)
	{
		this->toast_text_ = std::move(message);
		this->toast_timer_ = toast_duration_sec;
		this->toast_is_success_ = is_success;
	}

	void ShopState::open_inspector(std::size_t pack_card_index)
	{
		if (pack_card_index >= this->session_->pack.cards.size())
		{
			return;
		}
		const rules::CardDef& card = this->session_->pack.cards[pack_card_index];
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->inspected_card_index_ = pack_card_index;
		this->inspected_wrapped_rules_ = resources->wrap_text(
			this->session_->mono_font, card.rules_text, 218.0f);
		this->inspected_wrapped_flavor_ = resources->wrap_text(
			this->session_->small_font, card.flavor_text, 218.0f);
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void ShopState::close_inspector() noexcept
	{
		this->inspected_card_index_.reset();
		this->inspected_wrapped_rules_.clear();
		this->inspected_wrapped_flavor_.clear();
	}

	void ShopState::open_free_bonus_booster()
	{
		auto& pending = this->session_->save.pending_bonus_boosters;
		if (pending.empty())
		{
			return;
		}

		const std::string booster_id = pending.front();
		std::optional<world::BoosterOpenResult> result = world::open_booster(
			this->session_->save,
			this->session_->pack,
			booster_id,
			this->session_->next_rng_seed(),
			false);
		if (!result.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Bonus booster unavailable.");
			return;
		}

		pending.erase(pending.begin());
		this->session_->persist_save();
		this->clamp_page();

		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(
			std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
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
			std::optional<world::BoosterOpenResult> one = world::open_booster(
				this->session_->save,
				this->session_->pack,
				booster_id,
				this->session_->next_rng_seed(),
				false);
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
		this->clamp_page();

		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(
			std::make_unique<BoosterOpenState>(this->session_, std::move(combined)));
	}

	void ShopState::buy_booster(std::size_t booster_index)
	{
		const auto& boosters = this->session_->pack.boosters;
		if (booster_index >= boosters.size())
		{
			return;
		}
		const world::BoosterDef& booster = boosters[booster_index];
		const bool unlocked = world::is_booster_unlocked(
			this->session_->save, this->session_->pack, booster);
		if (!unlocked)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(format_badge_requirement(booster.required_badges));
			return;
		}
		const int total_price = world::booster_bulk_price(booster, this->booster_qty_);
		if (this->session_->save.currency < total_price)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Not enough " + this->session_->pack.currency_name + ".");
			return;
		}

		std::optional<world::BoosterOpenResult> result = world::open_boosters_bulk(
			this->session_->save,
			this->session_->pack,
			booster.id,
			this->booster_qty_,
			this->session_->next_rng_seed(),
			true);
		if (!result.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Cannot open booster.");
			return;
		}

		this->session_->persist_save();
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(
			std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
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

		const std::optional<int> paid = world::buy_single_card(
			this->session_->save, pack, card.id);
		if (!paid.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Cannot buy card.");
			return;
		}

		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast(
			"Bought " + card.name + " (-" + std::to_string(*paid) + ")",
			true);
	}

	void ShopState::update(float dt)
	{
		this->session_->poll_audio(dt);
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

		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		bool back_requested = ui.is_pressed(UiNavAction::cancel);

		// Inspector overlay intercepts taps and Escape/B.
		if (this->inspected_card_index_.has_value())
		{
			if (back_requested || ui.is_pressed(UiNavAction::confirm) || ptr.tap_released)
			{
				this->close_inspector();
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return;
		}

		// LB / RB switches Boosters / Singles tabs.
		if (ui.is_pressed(UiNavAction::tab_prev) || ui.is_pressed(UiNavAction::tab_next))
		{
			this->set_tab(this->tab_ == ShopTab::packs ? ShopTab::singles : ShopTab::packs);
			return;
		}

		int page_delta = 0;
		const std::size_t bonus_count = this->session_->save.pending_bonus_boosters.size();
		const bool has_banner = (this->tab_ == ShopTab::packs) && (bonus_count > 0);
		const std::size_t bonus_nav_slots = has_banner ? (bonus_count > 1 ? 2u : 1u) : 0u;
		const std::size_t per_page = this->items_per_page();
		const std::size_t total_items = (this->tab_ == ShopTab::packs)
			? this->session_->pack.boosters.size()
			: this->filtered_singles_.size();
		const std::size_t start_idx = this->active_page() * per_page;
		const std::size_t vis_count = (total_items > start_idx)
			? std::min(per_page, total_items - start_idx)
			: 0;
		const std::size_t nav_slots = bonus_nav_slots + vis_count + 1u; // +1 for BACK
		if (this->focus_index_ >= nav_slots)
		{
			this->focus_index_ = 0;
		}

		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_index_ = (this->focus_index_ + nav_slots - 1) % nav_slots;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_index_ = (this->focus_index_ + 1) % nav_slots;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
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
		if (ui.is_pressed(UiNavAction::alt_x) && this->tab_ == ShopTab::singles)
		{
			if (this->focus_index_ < vis_count)
			{
				this->open_inspector(this->filtered_singles_[start_idx + this->focus_index_]);
				return;
			}
		}
		if (ui.is_pressed(UiNavAction::alt_y))
		{
			if (this->tab_ == ShopTab::packs)
			{
				const auto it = std::find(
					booster_qty_options.begin(),
					booster_qty_options.end(),
					this->booster_qty_);
				const std::size_t next_idx = (it == booster_qty_options.end())
					? 0u
					: ((static_cast<std::size_t>(it - booster_qty_options.begin()) + 1u) %
						booster_qty_options.size());
				this->set_booster_qty(booster_qty_options[next_idx]);
				return;
			}
			// Cycle color filter quickly with Y.
			if (!this->color_filter_.has_value())
			{
				this->set_color_filter(rules::ManaColor::white);
			}
			else
			{
				const std::size_t next_c = rules::color_index(*this->color_filter_) + 1;
				if (next_c >= rules::mana_color_count) this->set_color_filter(std::nullopt);
				else this->set_color_filter(static_cast<rules::ManaColor>(next_c));
			}
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->tab_ == ShopTab::packs)
			{
				if (has_banner && this->focus_index_ == 0)
				{
					this->open_free_bonus_booster();
					return;
				}
				if (has_banner && bonus_count > 1 && this->focus_index_ == 1)
				{
					this->open_all_bonus_boosters();
					return;
				}
				const std::size_t item_i = this->focus_index_ - bonus_nav_slots;
				if (item_i < vis_count)
				{
					this->buy_booster(start_idx + item_i);
					return;
				}
				back_requested = true;
			}
			else
			{
				if (this->focus_index_ < vis_count)
				{
					this->buy_single(this->filtered_singles_[start_idx + this->focus_index_]);
					return;
				}
				back_requested = true;
			}
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		if (ptr.tap_released)
		{
			if (contains(offset_rect_y(back_btn, eh), ptr.pos))
			{
				back_requested = true;
			}
			else if (contains(packs_tab_btn, ptr.pos))
			{
				this->set_tab(ShopTab::packs);
				return;
			}
			else if (contains(singles_tab_btn, ptr.pos))
			{
				this->set_tab(ShopTab::singles);
				return;
			}
			else if (this->total_pages() > 1 && contains(offset_rect_y(prev_page_btn, eh), ptr.pos))
			{
				page_delta -= 1;
			}
			else if (this->total_pages() > 1 && contains(offset_rect_y(next_page_btn, eh), ptr.pos))
			{
				page_delta += 1;
			}
			else if (this->tab_ == ShopTab::packs)
			{
				for (std::size_t i = 0; i < booster_qty_options.size(); ++i)
				{
					if (contains(qty_button_rect(i), ptr.pos))
					{
						this->set_booster_qty(booster_qty_options[i]);
						return;
					}
				}
				if (bonus_count > 1)
				{
					if (contains(open_free_btn_compact, ptr.pos))
					{
						this->open_free_bonus_booster();
						return;
					}
					if (contains(open_all_bonus_btn, ptr.pos))
					{
						this->open_all_bonus_boosters();
						return;
					}
				}
				else if (bonus_count == 1 && contains(open_free_btn, ptr.pos))
				{
					this->open_free_bonus_booster();
					return;
				}
				const bool banner_vis = bonus_count > 0;
				const std::size_t total = this->session_->pack.boosters.size();
				for (std::size_t slot = 0; slot < per_page; ++slot)
				{
					const std::size_t idx = start_idx + slot;
					if (idx >= total)
					{
						break;
					}
					const labrador::RectangleF card = booster_card_rect(slot, banner_vis);
					if (contains(booster_buy_button_rect(card), ptr.pos))
					{
						this->buy_booster(idx);
						return;
					}
				}
			}
			else
			{
				// Color filter pills (ALL, W, U, B, R, G).
				for (std::size_t i = 0; i <= rules::mana_color_count; ++i)
				{
					if (contains(filter_pill_rect(i), ptr.pos))
					{
						if (i == 0)
						{
							this->set_color_filter(std::nullopt);
						}
						else
						{
							this->set_color_filter(static_cast<rules::ManaColor>(i - 1));
						}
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
					if (contains(single_buy_button_rect(row), ptr.pos))
					{
						this->buy_single(card_idx);
						return;
					}
					if (contains(single_inspect_rect(row), ptr.pos))
					{
						this->open_inspector(card_idx);
						return;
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

	void ShopState::on_window_size_changed(int, int)
	{
		this->refresh_view();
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
		const PaletteColours& palette = this->session_->palette;
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);

		// Header panel: title, currency balance, badge count.
		draw_panel(list, header_rect, palette.border, palette.panel, 2.0f);
		draw_centered_text(
			list, resources, title_font,
			labrador::RectangleF(header_rect.x, header_rect.y + 3.0f, header_rect.width, 20.0f),
			this->tab_ == ShopTab::packs ? "BOOSTER SHOP" : "SINGLES SHOP",
			palette.accent);

		const std::string currency_line = truncate_text(
			resources, mono_font,
			std::to_string(save.currency) + " " + pack.currency_name,
			154.0f);
		draw_ui_text(
			list,
			mono_font,
			currency_line,
			labrador::Vector2F(std::floor(header_rect.x + 10.0f), std::floor(header_rect.y + 29.0f)),
			palette.text);

		const int earned_badges = world::earned_regular_badge_count(save, pack);
		const int total_badges = total_regular_badge_count(pack);
		const std::string badge_line =
			std::to_string(earned_badges) + "/" + std::to_string(total_badges) + " Badges";
		const float badge_w = resources.measure_text(small_font, badge_line).x;
		draw_ui_text(
			list,
			small_font,
			badge_line,
			labrador::Vector2F(
				std::floor(header_rect.x + header_rect.width - 10.0f - badge_w),
				std::floor(header_rect.y + 31.0f)),
			(total_badges > 0 && earned_badges >= total_badges) ? palette.success : palette.text_muted);

		// Top tab toggle: PACKS | SINGLES.
		const std::size_t bonus_count = save.pending_bonus_boosters.size();
		const std::string packs_label = bonus_count > 0
			? "PACKS (" + std::to_string(bonus_count) + ")"
			: "PACKS";
		draw_button(
			list, resources, mono_font,
			packs_tab_btn, packs_label, palette,
			true, this->tab_ == ShopTab::packs, this->tab_ == ShopTab::packs);
		draw_button(
			list, resources, mono_font,
			singles_tab_btn, "SINGLES", palette,
			true, this->tab_ == ShopTab::singles, this->tab_ == ShopTab::singles);

		const std::size_t pages = this->total_pages();
		const std::size_t safe_page = std::min(this->active_page(), pages - 1);

		if (this->tab_ == ShopTab::packs)
		{
			// Bulk quantity selector (1x / 3x / 5x) with 5x discount label.
			const std::string qty_hint =
				"QTY (" + std::to_string(world::bulk_booster_discount_count) +
				"x -" + std::to_string(world::bulk_booster_discount_percent) + "%)";
			draw_ui_text(
				list,
				small_font,
				truncate_text(resources, small_font, qty_hint, qty_bar_label_rect.width),
				labrador::Vector2F(
					std::floor(qty_bar_label_rect.x + 2.0f),
					std::floor(qty_bar_label_rect.y + 7.0f)),
				this->booster_qty_ >= world::bulk_booster_discount_count
					? palette.success
					: palette.text_muted);

			for (std::size_t i = 0; i < booster_qty_options.size(); ++i)
			{
				const int qty = booster_qty_options[i];
				const bool active = (this->booster_qty_ == qty);
				const bool discounted = (qty >= world::bulk_booster_discount_count);
				draw_button(
					list,
					resources,
					small_font,
					qty_button_rect(i),
					std::to_string(qty) + "x",
					palette,
					true,
					active,
					active && discounted);
			}

			// Free Bonus Booster banner.
			const bool has_banner = bonus_count > 0;
			if (has_banner)
			{
				const float glow = 0.08f + 0.05f * std::sin(this->pulse_time_ * 4.0f);
				draw_panel(list, bonus_banner_rect, palette.accent, palette.panel_alt, 2.0f);
				list.draw_rect(
					labrador::RectangleF(
						bonus_banner_rect.x + 2.0f,
						bonus_banner_rect.y + 2.0f,
						bonus_banner_rect.width - 4.0f,
						bonus_banner_rect.height - 4.0f),
					palette.accent.premultiplied(glow));

				const std::string& next_id = save.pending_bonus_boosters.front();
				const world::BoosterDef* next_booster = world::find_booster(pack, next_id);
				const std::string next_name = next_booster != nullptr ? next_booster->name : next_id;
				const std::string bonus_header =
					"FREE BONUS (" + std::to_string(bonus_count) + ")";

				draw_ui_text(
					list,
					small_font,
					bonus_header,
					labrador::Vector2F(
						std::floor(bonus_banner_rect.x + 10.0f),
						std::floor(bonus_banner_rect.y + 7.0f)),
					palette.accent);
				draw_ui_text(
					list,
					mono_font,
					truncate_text(resources, mono_font, next_name, 140.0f),
					labrador::Vector2F(
						std::floor(bonus_banner_rect.x + 10.0f),
						std::floor(bonus_banner_rect.y + 22.0f)),
					palette.text);
				draw_ui_text(
					list,
					small_font,
					bonus_count > 1 ? "Open 1 or open all!" : "Tap to claim!",
					labrador::Vector2F(
						std::floor(bonus_banner_rect.x + 10.0f),
						std::floor(bonus_banner_rect.y + 40.0f)),
					palette.text_muted);

				if (bonus_count > 1)
				{
					draw_button(
						list, resources, small_font,
						open_free_btn_compact, "OPEN 1", palette,
						true, false, false);
					draw_button(
						list, resources, small_font,
						open_all_bonus_btn, "OPEN ALL", palette,
						true, false, true);
				}
				else
				{
					draw_button(
						list, resources, mono_font,
						open_free_btn, "OPEN FREE!", palette,
						true, false, true);
				}
			}

			// Booster storefront.
			if (pack.boosters.empty())
			{
				const float empty_y = has_banner ? 196.0f : 156.0f;
				const labrador::RectangleF empty_panel(24.0f, empty_y, 240.0f, 88.0f);
				draw_panel(list, empty_panel, palette.border, palette.panel, 1.5f);
				draw_centered_text(
					list, resources, mono_font,
					empty_panel, "No boosters available.", palette.text_muted);
			}
			else
			{
				const std::size_t per_page = this->items_per_page();
				const std::size_t start_idx = safe_page * per_page;
				const std::string buy_label = (this->booster_qty_ == 1)
					? "BUY"
					: ("BUY " + std::to_string(this->booster_qty_) + "x");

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
					const std::int64_t full_price =
						static_cast<std::int64_t>(std::max(0, booster.price)) *
						static_cast<std::int64_t>(this->booster_qty_);
					const std::int64_t savings = full_price - static_cast<std::int64_t>(total_price);
					const bool can_afford = save.currency >= total_price;
					const bool can_buy = unlocked && can_afford;
					const std::vector<rules::ManaColor> colors = collect_booster_colors(booster);
					const labrador::Colour crest_colour = colors.empty()
						? palette.accent
						: palette.mana_colors[rules::color_index(colors.front())];

					const labrador::RectangleF card = booster_card_rect(slot, has_banner);
					const float crest_h = card.height - 14.0f;
					const labrador::Colour card_border = unlocked
						? (can_afford ? palette.border : palette.panel_alt)
						: palette.panel_alt;
					draw_panel(list, card, card_border, palette.panel, 2.0f);

					// Pack icon / crest.
					draw_pack_crest(
						list, resources, small_font,
						labrador::RectangleF(card.x + 8.0f, card.y + 7.0f, 54.0f, crest_h),
						crest_colour,
						count_booster_cards(booster),
						palette,
						!unlocked);

					// Name + summary.
					const float info_x = card.x + 70.0f;
					const std::string title = truncate_text(resources, mono_font, booster.name, 184.0f);
					draw_ui_text(
						list,
						mono_font,
						title,
						labrador::Vector2F(std::floor(info_x), std::floor(card.y + 5.0f)),
						unlocked ? palette.text : palette.text_muted);

					const std::string summary = truncate_text(
						resources, small_font, format_booster_summary(booster), 184.0f);
					draw_ui_text(
						list,
						small_font,
						summary,
						labrador::Vector2F(std::floor(info_x), std::floor(card.y + 20.0f)),
						palette.text_muted);

					// Unique color pips.
					const float pip_cy = card.y + 37.0f;
					if (colors.empty())
					{
						draw_ui_text(
							list,
							small_font,
							"All colors",
							labrador::Vector2F(std::floor(info_x), std::floor(pip_cy - 5.0f)),
							palette.text_muted);
					}
					else
					{
						float pip_cx = info_x + 5.5f;
						for (const rules::ManaColor color : colors)
						{
							const std::string letter(1, rules::to_char(color));
							draw_mana_pip(
								list, resources, small_font,
								labrador::Vector2F(pip_cx, pip_cy),
								palette.mana_colors[rules::color_index(color)],
								letter,
								5.0f);
							pip_cx += 14.0f;
						}
					}

					// Price + lock or bulk-discount hint.
					const std::string price_text = truncate_text(
						resources, mono_font,
						std::to_string(total_price) + " " + pack.currency_name,
						108.0f);
					const labrador::Colour price_colour = unlocked
						? (can_afford ? palette.accent : palette.danger)
						: palette.text_muted;
					draw_ui_text(
						list,
						mono_font,
						price_text,
						labrador::Vector2F(std::floor(info_x), std::floor(card.y + 52.0f)),
						price_colour);

					if (!unlocked)
					{
						draw_ui_text(
							list,
							small_font,
							format_badge_requirement(booster.required_badges),
							labrador::Vector2F(std::floor(info_x), std::floor(card.y + 68.0f)),
							palette.danger);
					}
					else if (this->booster_qty_ >= world::bulk_booster_discount_count && savings > 0)
					{
						const std::string save_text =
							"-" + std::to_string(world::bulk_booster_discount_percent) +
							"% (save " + std::to_string(savings) + ")";
						draw_ui_text(
							list,
							small_font,
							truncate_text(resources, small_font, save_text, 108.0f),
							labrador::Vector2F(std::floor(info_x), std::floor(card.y + 68.0f)),
							palette.success);
					}

					draw_button(
						list, resources, this->booster_qty_ > 1 ? small_font : mono_font,
						booster_buy_button_rect(card),
						buy_label,
						palette,
						can_buy,
						false,
						can_buy);
				}
			}
		}
		else
		{
			// Singles tab: color filter pills (ALL, W, U, B, R, G).
			draw_button(
				list, resources, small_font,
				filter_pill_rect(0), "ALL", palette,
				true, !this->color_filter_.has_value(), !this->color_filter_.has_value());
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				const auto color = static_cast<rules::ManaColor>(i);
				const bool selected = this->color_filter_.has_value() && *this->color_filter_ == color;
				const labrador::RectangleF pill = filter_pill_rect(i + 1);
				const labrador::Colour swatch = palette.mana_colors[i];
				draw_panel(
					list,
					pill,
					selected ? palette.accent : palette.border,
					selected ? swatch : palette.panel_alt,
					selected ? 2.0f : 1.0f);
				draw_centered_text(
					list, resources, small_font, pill,
					std::string(1, rules::to_char(color)),
					selected ? contrasting_ink(swatch) : swatch);
			}

			if (this->filtered_singles_.empty())
			{
				const labrador::RectangleF empty_panel(24.0f, 176.0f, 240.0f, 88.0f);
				draw_panel(list, empty_panel, palette.border, palette.panel, 1.5f);
				draw_centered_text(
					list, resources, mono_font,
					empty_panel, "No cards match filter.", palette.text_muted);
			}
			else
			{
				const int max_copies = std::max(1, pack.max_copies_per_card);
				const std::size_t start_idx = safe_page * singles_per_page;
				for (std::size_t slot = 0; slot < singles_per_page; ++slot)
				{
					const std::size_t list_idx = start_idx + slot;
					if (list_idx >= this->filtered_singles_.size())
					{
						break;
					}
					const rules::CardDef& card = pack.cards[this->filtered_singles_[list_idx]];
					const int owned = world::owned_card_count(save, pack, card.id);
					const bool maxed = owned >= max_copies;
					const int price = world::single_card_price(pack, card);
					const bool purchasable = card.purchasable_single && price > 0;
					const bool can_afford = save.currency >= price;
					const bool can_buy = purchasable && !maxed && can_afford;

					const labrador::RectangleF row = single_row_rect(slot);
					draw_panel(
						list, row,
						maxed ? palette.panel_alt : palette.border,
						palette.panel, 1.5f);

					// Left color stripe.
					list.draw_rect(
						labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 5.0f, row.height - 4.0f),
						card_accent_colour(card, palette));

					// Name (top line).
					const std::string name_text = truncate_text(
						resources, mono_font, card.name, 168.0f);
					draw_ui_text(
						list,
						mono_font,
						name_text,
						labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 4.0f)),
						maxed ? palette.text_muted : palette.text);

					// Rarity badge + short type/cost tag (middle line).
					const labrador::Colour r_col = rarity_colour(card.rarity, palette);
					const labrador::RectangleF rarity_box(row.x + 11.0f, row.y + 21.0f, 13.0f, 12.0f);
					list.draw_rect(rarity_box, r_col);
					draw_centered_text(
						list, resources, small_font, rarity_box,
						rarity_short_label(card.rarity), contrasting_ink(r_col));

					const std::string meta = truncate_text(
						resources, small_font, compact_type_and_cost(card), 152.0f);
					draw_ui_text(
						list,
						small_font,
						meta,
						labrador::Vector2F(std::floor(row.x + 28.0f), std::floor(row.y + 22.0f)),
						palette.text_muted);

					// Owned/max count (bottom line).
					const std::string owned_text = maxed
						? "MAX " + std::to_string(owned) + "/" + std::to_string(max_copies)
						: "OWN " + std::to_string(owned) + "/" + std::to_string(max_copies);
					const labrador::Colour owned_colour = maxed
						? palette.success
						: (owned > 0 ? palette.text : palette.text_muted);
					draw_ui_text(
						list,
						small_font,
						owned_text,
						labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 35.0f)),
						owned_colour);

					// Divider separating inspect area from buy controls.
					list.draw_rect(
						labrador::RectangleF(row.x + 184.0f, row.y + 5.0f, 1.0f, row.height - 10.0f),
						palette.panel_alt);

					// Price above BUY button.
					const labrador::RectangleF price_rect(row.x + 188.0f, row.y + 3.0f, 72.0f, 13.0f);
					const std::string price_label = maxed
						? "OWNED"
						: format_single_price(resources, small_font, price, pack.currency_name, 72.0f);
					const labrador::Colour price_colour = maxed
						? palette.success
						: (can_afford ? palette.accent : palette.danger);
					draw_centered_text(list, resources, small_font, price_rect, price_label, price_colour);

					// Buy / Max button.
					const char* btn_label = maxed ? "MAX" : "BUY";
					draw_button(
						list, resources, mono_font,
						single_buy_button_rect(row),
						btn_label,
						palette,
						can_buy,
						false,
						can_buy);
				}
			}
		}

		// Pagination controls when more than one page.
		if (pages > 1)
		{
			draw_button(
				list, resources, mono_font,
				offset_rect_y(prev_page_btn, eh), "<", palette, true);
			draw_centered_text(
				list, resources, mono_font,
				offset_rect_y(page_label_rect, eh),
				std::to_string(safe_page + 1) + " / " + std::to_string(pages),
				palette.text);
			draw_button(
				list, resources, mono_font,
				offset_rect_y(next_page_btn, eh), ">", palette, true);
		}

		// Brief status toast.
		if (!this->toast_text_.empty() && this->toast_timer_ > 0.0f)
		{
			const float alpha = std::min(1.0f, this->toast_timer_ / 0.35f);
			const labrador::Colour border = this->toast_is_success_ ? palette.success : palette.danger;
			const labrador::RectangleF t_rect = offset_rect_y(toast_rect, eh);
			draw_panel(
				list, t_rect,
				border.premultiplied(alpha),
				palette.panel.premultiplied(0.92f * alpha),
				1.0f);
			draw_centered_text(
				list, resources, small_font,
				t_rect,
				truncate_text(resources, small_font, this->toast_text_, t_rect.width - 12.0f),
				palette.text.premultiplied(alpha));
		}

		// Bottom BACK button.
		draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", palette, true);

		if (this->session_->last_ui_input().show_focus_ring() &&
			!this->inspected_card_index_.has_value())
		{
			const bool has_banner = (this->tab_ == ShopTab::packs) && (bonus_count > 0);
			const std::size_t bonus_nav_slots = has_banner ? (bonus_count > 1 ? 2u : 1u) : 0u;
			const std::size_t per_page = this->items_per_page();
			const std::size_t total_items = (this->tab_ == ShopTab::packs)
				? pack.boosters.size()
				: this->filtered_singles_.size();
			const std::size_t start_idx = safe_page * per_page;
			const std::size_t vis_count = (total_items > start_idx)
				? std::min(per_page, total_items - start_idx)
				: 0;
			labrador::RectangleF target = offset_rect_y(back_btn, eh);
			if (this->tab_ == ShopTab::packs)
			{
				if (has_banner && this->focus_index_ == 0)
				{
					target = bonus_count > 1 ? open_free_btn_compact : open_free_btn;
				}
				else if (has_banner && bonus_count > 1 && this->focus_index_ == 1)
				{
					target = open_all_bonus_btn;
				}
				else
				{
					const std::size_t item_i = this->focus_index_ - bonus_nav_slots;
					if (item_i < vis_count)
					{
						target = booster_card_rect(item_i, has_banner);
					}
				}
			}
			else if (this->focus_index_ < vis_count)
			{
				target = single_row_rect(this->focus_index_);
			}
			draw_focus_ring(list, target, palette, this->pulse_time_);
		}

		// Card inspector overlay on top of everything.
		if (this->inspected_card_index_.has_value() &&
			*this->inspected_card_index_ < pack.cards.size())
		{
			const rules::CardDef& card = pack.cards[*this->inspected_card_index_];
			draw_card_inspector_overlay(
				list, resources,
				title_font, mono_font, small_font,
				card, nullptr,
				this->inspected_wrapped_rules_,
				this->inspected_wrapped_flavor_,
				palette,
				true,
				"Tap anywhere / Esc to close",
				&this->session_->assets,
				{},
				nullptr,
				nullptr,
				{},
				this->view_height_);
		}
	}
}
