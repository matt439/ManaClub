#include "game/states/shop_state.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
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
		constexpr std::size_t cards_per_page_no_banner = 3;
		constexpr std::size_t cards_per_page_with_banner = 2;

		const labrador::RectangleF header_rect(12.0f, 10.0f, 264.0f, 52.0f);
		const labrador::RectangleF bonus_banner_rect(12.0f, 68.0f, 264.0f, 58.0f);
		const labrador::RectangleF open_free_btn(170.0f, 77.0f, 98.0f, 40.0f);
		const labrador::RectangleF toast_rect(16.0f, 386.0f, 256.0f, 19.0f);
		const labrador::RectangleF prev_page_btn(12.0f, 410.0f, 56.0f, 38.0f);
		const labrador::RectangleF page_label_rect(76.0f, 410.0f, 136.0f, 38.0f);
		const labrador::RectangleF next_page_btn(220.0f, 410.0f, 56.0f, 38.0f);
		const labrador::RectangleF back_btn(12.0f, 458.0f, 264.0f, 42.0f);

		labrador::RectangleF booster_card_rect(std::size_t slot, bool has_banner) noexcept
		{
			const float start_y = has_banner ? 136.0f : 70.0f;
			return labrador::RectangleF(
				12.0f,
				start_y + static_cast<float>(slot) * 106.0f,
				264.0f,
				98.0f);
		}

		labrador::RectangleF buy_button_rect(const labrador::RectangleF& card_rect) noexcept
		{
			return labrador::RectangleF(
				card_rect.x + card_rect.width - 84.0f,
				card_rect.y + 50.0f,
				76.0f,
				38.0f);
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
		this->page_ = 0;
		this->pulse_time_ = 0.0f;
		this->toast_text_.clear();
		this->toast_timer_ = 0.0f;
		this->refresh_view();
	}

	void ShopState::on_resume()
	{
		this->clamp_page();
		this->refresh_view();
	}

	void ShopState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->session_->app->resolution_manager()->resolution_vec();
		this->viewport_ = labrador::Viewport(
			labrador::RectangleF(labrador::Vector2F::zero, resolution));
		this->camera_ = labrador::Camera::frame(
			labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
			this->viewport_);
	}

	std::size_t ShopState::items_per_page() const noexcept
	{
		return this->session_->save.pending_bonus_boosters.empty()
			? cards_per_page_no_banner
			: cards_per_page_with_banner;
	}

	std::size_t ShopState::total_pages() const noexcept
	{
		const std::size_t count = this->session_->pack.boosters.size();
		if (count == 0)
		{
			return 1;
		}
		const std::size_t per_page = this->items_per_page();
		return (count + per_page - 1) / per_page;
	}

	void ShopState::clamp_page() noexcept
	{
		const std::size_t pages = this->total_pages();
		if (this->page_ >= pages)
		{
			this->page_ = pages - 1;
		}
	}

	void ShopState::step_page(int delta)
	{
		const std::size_t pages = this->total_pages();
		if (pages <= 1 || delta == 0)
		{
			return;
		}
		const int count = static_cast<int>(pages);
		int next = (static_cast<int>(this->page_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->page_ = static_cast<std::size_t>(next);
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void ShopState::show_toast(std::string message)
	{
		this->toast_text_ = std::move(message);
		this->toast_timer_ = toast_duration_sec;
	}

	void ShopState::open_free_bonus_booster()
	{
		auto& pending = this->session_->save.pending_bonus_boosters;
		if (pending.empty())
		{
			return;
		}

		const std::string booster_id = pending.front();
		pending.erase(pending.begin());

		std::optional<world::BoosterOpenResult> result = world::open_booster(
			this->session_->save,
			this->session_->pack,
			booster_id,
			this->session_->next_rng_seed(),
			false);
		this->session_->persist_save();
		this->clamp_page();

		if (!result.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Bonus booster unavailable.");
			return;
		}

		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(
			std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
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
		if (this->session_->save.currency < booster.price)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Not enough " + this->session_->pack.currency_name + ".");
			return;
		}

		std::optional<world::BoosterOpenResult> result = world::open_booster(
			this->session_->save,
			this->session_->pack,
			booster.id,
			this->session_->next_rng_seed(),
			true);
		if (!result.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Cannot open booster.");
			return;
		}

		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(
			std::make_unique<BoosterOpenState>(this->session_, std::move(*result)));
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
			}
		}

		this->clamp_page();

		const labrador::Keyboard& keyboard = *this->session_->app->keyboard();
		const labrador::Gamepads& pads = *this->session_->app->gamepads();
		const PointerSnapshot ptr = this->pointer_.update(
			dt,
			*this->session_->app->mouse(),
			*this->session_->app->touch(),
			this->camera_,
			this->viewport_);

		bool back_requested = keyboard.pressed(labrador::Key::escape);
		int page_delta = 0;
		if (keyboard.pressed(labrador::Key::left) || keyboard.pressed(labrador::Key::a))
		{
			page_delta -= 1;
		}
		if (keyboard.pressed(labrador::Key::right) || keyboard.pressed(labrador::Key::d))
		{
			page_delta += 1;
		}

		for (int slot = 0; slot < labrador::Gamepads::max_count; ++slot)
		{
			if (pads.pressed(slot, labrador::GamepadButton::b))
			{
				back_requested = true;
			}
			if (pads.pressed(slot, labrador::GamepadButton::dpad_left))
			{
				page_delta -= 1;
			}
			if (pads.pressed(slot, labrador::GamepadButton::dpad_right))
			{
				page_delta += 1;
			}
		}

		if (ptr.tap_released)
		{
			if (contains(back_btn, ptr.pos))
			{
				back_requested = true;
			}
			else if (!this->session_->save.pending_bonus_boosters.empty() &&
				contains(open_free_btn, ptr.pos))
			{
				this->open_free_bonus_booster();
				return;
			}
			else if (this->total_pages() > 1 && contains(prev_page_btn, ptr.pos))
			{
				page_delta -= 1;
			}
			else if (this->total_pages() > 1 && contains(next_page_btn, ptr.pos))
			{
				page_delta += 1;
			}
			else
			{
				const bool has_banner = !this->session_->save.pending_bonus_boosters.empty();
				const std::size_t per_page = this->items_per_page();
				const std::size_t start_idx = this->page_ * per_page;
				const std::size_t total = this->session_->pack.boosters.size();
				for (std::size_t slot = 0; slot < per_page; ++slot)
				{
					const std::size_t idx = start_idx + slot;
					if (idx >= total)
					{
						break;
					}
					const labrador::RectangleF card = booster_card_rect(slot, has_banner);
					if (contains(buy_button_rect(card), ptr.pos))
					{
						this->buy_booster(idx);
						return;
					}
				}
			}
		}

		if (back_requested)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (page_delta != 0)
		{
			this->step_page(page_delta);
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

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
			palette.bg);

		// Header panel: title, currency balance, badge count.
		draw_panel(list, header_rect, palette.border, palette.panel, 2.0f);
		draw_centered_text(
			list, resources, title_font,
			labrador::RectangleF(header_rect.x, header_rect.y + 4.0f, header_rect.width, 22.0f),
			"BOOSTER SHOP",
			palette.accent);

		const std::string currency_line = truncate_text(
			resources, mono_font,
			std::to_string(save.currency) + " " + pack.currency_name,
			150.0f);
		list.draw_text(
			mono_font,
			currency_line,
			labrador::Vector2F(std::floor(header_rect.x + 10.0f), std::floor(header_rect.y + 32.0f)),
			palette.text);

		const int earned_badges = world::earned_regular_badge_count(save, pack);
		const int total_badges = total_regular_badge_count(pack);
		const std::string badge_line =
			std::to_string(earned_badges) + "/" + std::to_string(total_badges) + " Badges";
		const float badge_w = resources.measure_text(small_font, badge_line).x;
		list.draw_text(
			small_font,
			badge_line,
			labrador::Vector2F(
				std::floor(header_rect.x + header_rect.width - 10.0f - badge_w),
				std::floor(header_rect.y + 34.0f)),
			(total_badges > 0 && earned_badges >= total_badges) ? palette.success : palette.text_muted);

		// Free Bonus Booster banner.
		const bool has_banner = !save.pending_bonus_boosters.empty();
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
			const std::size_t bonus_count = save.pending_bonus_boosters.size();
			const std::string bonus_header =
				"FREE BONUS (" + std::to_string(bonus_count) + ")";

			list.draw_text(
				small_font,
				bonus_header,
				labrador::Vector2F(
					std::floor(bonus_banner_rect.x + 10.0f),
					std::floor(bonus_banner_rect.y + 8.0f)),
				palette.accent);
			list.draw_text(
				mono_font,
				truncate_text(resources, mono_font, next_name, 146.0f),
				labrador::Vector2F(
					std::floor(bonus_banner_rect.x + 10.0f),
					std::floor(bonus_banner_rect.y + 22.0f)),
				palette.text);
			list.draw_text(
				small_font,
				"Tap to claim!",
				labrador::Vector2F(
					std::floor(bonus_banner_rect.x + 10.0f),
					std::floor(bonus_banner_rect.y + 40.0f)),
				palette.text_muted);

			draw_button(
				list, resources, mono_font,
				open_free_btn, "OPEN FREE!", palette,
				true, false, true);
		}

		// Booster storefront.
		if (pack.boosters.empty())
		{
			const float empty_y = has_banner ? 156.0f : 120.0f;
			const labrador::RectangleF empty_panel(24.0f, empty_y, 240.0f, 88.0f);
			draw_panel(list, empty_panel, palette.border, palette.panel, 1.5f);
			draw_centered_text(
				list, resources, mono_font,
				empty_panel, "No boosters available.", palette.text_muted);
		}
		else
		{
			const std::size_t per_page = this->items_per_page();
			const std::size_t pages = this->total_pages();
			const std::size_t safe_page = std::min(this->page_, pages - 1);
			const std::size_t start_idx = safe_page * per_page;

			for (std::size_t slot = 0; slot < per_page; ++slot)
			{
				const std::size_t idx = start_idx + slot;
				if (idx >= pack.boosters.size())
				{
					break;
				}
				const world::BoosterDef& booster = pack.boosters[idx];
				const bool unlocked = world::is_booster_unlocked(save, pack, booster);
				const bool can_afford = save.currency >= booster.price;
				const bool can_buy = unlocked && can_afford;
				const std::vector<rules::ManaColor> colors = collect_booster_colors(booster);
				const labrador::Colour crest_colour = colors.empty()
					? palette.accent
					: palette.mana_colors[rules::color_index(colors.front())];

				const labrador::RectangleF card = booster_card_rect(slot, has_banner);
				const labrador::Colour card_border = unlocked
					? (can_afford ? palette.border : palette.panel_alt)
					: palette.panel_alt;
				draw_panel(list, card, card_border, palette.panel, 2.0f);

				// Pack icon / crest.
				draw_pack_crest(
					list, resources, small_font,
					labrador::RectangleF(card.x + 8.0f, card.y + 10.0f, 54.0f, 78.0f),
					crest_colour,
					count_booster_cards(booster),
					palette,
					!unlocked);

				// Name + summary.
				const float info_x = card.x + 70.0f;
				const std::string title = truncate_text(resources, mono_font, booster.name, 184.0f);
				list.draw_text(
					mono_font,
					title,
					labrador::Vector2F(std::floor(info_x), std::floor(card.y + 8.0f)),
					unlocked ? palette.text : palette.text_muted);

				const std::string summary = truncate_text(
					resources, small_font, format_booster_summary(booster), 184.0f);
				list.draw_text(
					small_font,
					summary,
					labrador::Vector2F(std::floor(info_x), std::floor(card.y + 26.0f)),
					palette.text_muted);

				// Unique color pips.
				const float pip_cy = card.y + 46.0f;
				if (colors.empty())
				{
					list.draw_text(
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

				// Price + lock hint.
				const std::string price_text = truncate_text(
					resources, mono_font,
					std::to_string(booster.price) + " " + pack.currency_name,
					108.0f);
				const labrador::Colour price_colour = unlocked
					? (can_afford ? palette.accent : palette.danger)
					: palette.text_muted;
				list.draw_text(
					mono_font,
					price_text,
					labrador::Vector2F(std::floor(info_x), std::floor(card.y + 62.0f)),
					price_colour);

				if (!unlocked)
				{
					list.draw_text(
						small_font,
						format_badge_requirement(booster.required_badges),
						labrador::Vector2F(std::floor(info_x), std::floor(card.y + 80.0f)),
						palette.danger);
				}

				draw_button(
					list, resources, mono_font,
					buy_button_rect(card),
					"BUY",
					palette,
					can_buy,
					false,
					can_buy);
			}

			// Pagination controls when more than one page.
			if (pages > 1)
			{
				draw_button(
					list, resources, mono_font,
					prev_page_btn, "<", palette, true);
				draw_centered_text(
					list, resources, mono_font,
					page_label_rect,
					std::to_string(safe_page + 1) + " / " + std::to_string(pages),
					palette.text);
				draw_button(
					list, resources, mono_font,
					next_page_btn, ">", palette, true);
			}
		}

		// Brief status toast.
		if (!this->toast_text_.empty() && this->toast_timer_ > 0.0f)
		{
			const float alpha = std::min(1.0f, this->toast_timer_ / 0.35f);
			draw_panel(
				list, toast_rect,
				palette.danger.premultiplied(alpha),
				palette.panel.premultiplied(0.92f * alpha),
				1.0f);
			draw_centered_text(
				list, resources, small_font,
				toast_rect,
				truncate_text(resources, small_font, this->toast_text_, toast_rect.width - 12.0f),
				palette.text.premultiplied(alpha));
		}

		// Bottom BACK button.
		draw_button(list, resources, mono_font, back_btn, "BACK", palette, true);
	}
}
