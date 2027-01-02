#include "game/states/profile_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/states/replay_state.h"
#include "world/achievements.h"
#include "world/campaign.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::game
{
namespace
{
	constexpr std::size_t badges_per_page = 6;
	constexpr std::size_t ach_per_page = 5;
	constexpr std::size_t style_per_page = 5;

	const labrador::RectangleF header_rect(12.0f, 8.0f, 264.0f, 36.0f);
	const labrador::RectangleF tab_stats_btn(12.0f, 48.0f, 84.0f, 24.0f);
	const labrador::RectangleF tab_ach_btn(100.0f, 48.0f, 88.0f, 24.0f);
	const labrador::RectangleF tab_style_btn(192.0f, 48.0f, 84.0f, 24.0f);

	const labrador::RectangleF stats_box(12.0f, 78.0f, 264.0f, 232.0f);
	const labrador::RectangleF col_box(12.0f, 316.0f, 264.0f, 38.0f);
	const labrador::RectangleF badge_box(12.0f, 360.0f, 264.0f, 88.0f);
	const labrador::RectangleF badge_prev_btn(badge_box.x + badge_box.width - 78.0f,
											  badge_box.y + 2.0f, 18.0f, 16.0f);
	const labrador::RectangleF badge_page_rect(badge_box.x + badge_box.width - 58.0f,
											   badge_box.y + 2.0f, 34.0f, 16.0f);
	const labrador::RectangleF badge_next_btn(badge_box.x + badge_box.width - 22.0f,
											  badge_box.y + 2.0f, 18.0f, 16.0f);

	const labrador::RectangleF ach_header_rect(12.0f, 78.0f, 264.0f, 24.0f);
	const labrador::RectangleF ach_prev_btn(12.0f, 414.0f, 62.0f, 34.0f);
	const labrador::RectangleF ach_page_rect(82.0f, 414.0f, 124.0f, 34.0f);
	const labrador::RectangleF ach_next_btn(214.0f, 414.0f, 62.0f, 34.0f);

	const labrador::RectangleF style_preview_panel(12.0f, 104.0f, 264.0f, 96.0f);
	const labrador::RectangleF style_preview_art_rect(20.0f, 112.0f, 86.0f, 80.0f);
	const labrador::RectangleF style_action_btn(114.0f, 173.0f, 154.0f, 21.0f);
	const labrador::RectangleF style_list_panel(12.0f, 204.0f, 264.0f, 204.0f);

	const labrador::RectangleF back_btn(12.0f, 456.0f, 128.0f, 42.0f);
	const labrador::RectangleF replays_btn(148.0f, 456.0f, 128.0f, 42.0f);
	const labrador::RectangleF inspector_rem_btn(174.0f, 10.0f, 102.0f, 20.0f);

	labrador::RectangleF ach_card_rect(std::size_t slot) noexcept
	{
		return labrador::RectangleF(12.0f, 108.0f + static_cast<float>(slot) * 60.0f, 264.0f,
									54.0f);
	}

	labrador::RectangleF style_subtab_rect(std::size_t index) noexcept
	{
		return labrador::RectangleF(12.0f + static_cast<float>(index) * 67.0f, 78.0f, 63.0f, 22.0f);
	}

	labrador::RectangleF style_row_rect(std::size_t slot) noexcept
	{
		return labrador::RectangleF(18.0f, 210.0f + static_cast<float>(slot) * 39.0f, 252.0f,
									36.0f);
	}

	bool is_achievement_unlocked(const world::CampaignSave& save, const std::string& id) noexcept
	{
		return std::find(save.unlocked_achievement_ids.begin(), save.unlocked_achievement_ids.end(),
						 id) != save.unlocked_achievement_ids.end();
	}

	labrador::Colour parse_optional_hex(std::string_view hex,
										const labrador::Colour& fallback) noexcept
	{
		return colour_from_hex_or(hex, fallback);
	}

	labrador::RectangleI intersect_clip(const std::optional<labrador::RectangleI>& prev,
										const labrador::RectangleI& next) noexcept
	{
		if (!prev.has_value())
		{
			return next;
		}
		const int x0 = std::max(prev->x, next.x);
		const int y0 = std::max(prev->y, next.y);
		const int x1 = std::min(prev->x + prev->width, next.x + next.width);
		const int y1 = std::min(prev->y + prev->height, next.y + next.height);
		return labrador::RectangleI(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
	}

	std::string clamp_wrapped_lines(const labrador::RenderResources& resources,
									labrador::FontHandle font, std::string_view wrapped,
									float max_width, float max_height, float camera_scale)
	{
		if (wrapped.empty() || max_width <= 0.0f || max_height <= 0.0f)
		{
			return {};
		}
		std::vector<std::string_view> lines;
		std::size_t start = 0;
		while (start <= wrapped.size())
		{
			const std::size_t nl = wrapped.find('\n', start);
			const std::size_t end = (nl == std::string_view::npos) ? wrapped.size() : nl;
			lines.push_back(wrapped.substr(start, end - start));
			if (nl == std::string_view::npos)
			{
				break;
			}
			start = nl + 1u;
		}
		std::string candidate;
		std::size_t fit_count = 0;
		for (std::size_t i = 0; i < lines.size(); ++i)
		{
			std::string trial = candidate;
			if (i > 0u)
			{
				trial.push_back('\n');
			}
			trial.append(lines[i]);
			if (measure_ui_text(resources, font, trial, camera_scale).y <= max_height)
			{
				candidate = std::move(trial);
				fit_count = i + 1u;
			}
			else
			{
				break;
			}
		}
		if (fit_count == 0u)
		{
			return truncate_text(resources, font, lines.front(), max_width, camera_scale);
		}
		if (fit_count < lines.size())
		{
			const std::string last = trim_utf8(lines[fit_count - 1u]);
			const std::string with_dots = last + "..";
			const std::string ellipsized =
				(measure_ui_text(resources, font, with_dots, camera_scale).x <= max_width)
					? with_dots
					: truncate_text(resources, font, with_dots, max_width, camera_scale);
			const std::size_t last_nl = candidate.rfind('\n');
			if (last_nl == std::string::npos)
			{
				candidate = ellipsized;
			}
			else
			{
				candidate.replace(last_nl + 1u, std::string::npos, ellipsized);
			}
		}
		return candidate;
	}

	void draw_checkmark(labrador::DrawList& list, const labrador::Vector2F& origin,
						const labrador::Colour& colour)
	{
		const float x = std::floor(origin.x);
		const float y = std::floor(origin.y);
		list.draw_rect(labrador::RectangleF(x + 0.0f, y + 3.0f, 1.0f, 2.0f), colour);
		list.draw_rect(labrador::RectangleF(x + 1.0f, y + 4.0f, 1.0f, 2.0f), colour);
		list.draw_rect(labrador::RectangleF(x + 2.0f, y + 4.0f, 1.0f, 2.0f), colour);
		list.draw_rect(labrador::RectangleF(x + 3.0f, y + 3.0f, 1.0f, 2.0f), colour);
		list.draw_rect(labrador::RectangleF(x + 4.0f, y + 2.0f, 1.0f, 2.0f), colour);
		list.draw_rect(labrador::RectangleF(x + 5.0f, y + 1.0f, 1.0f, 2.0f), colour);
		list.draw_rect(labrador::RectangleF(x + 6.0f, y + 0.0f, 1.0f, 2.0f), colour);
	}

	void draw_playmat_swatch(labrador::DrawList& list, const labrador::RectangleF& rect,
							 const labrador::Colour& primary, const labrador::Colour& secondary,
							 const labrador::Colour& accent)
	{
		draw_panel(list, rect, accent, secondary, 1.5f);
		const float inset = std::max(2.0f, std::min(rect.width, rect.height) * 0.12f);
		const labrador::RectangleF felt(rect.x + inset, rect.y + inset, rect.width - inset * 2.0f,
										rect.height - inset * 2.0f);
		list.draw_rect(felt, primary);
		if (rect.width >= 40.0f)
		{
			const float mid_y = std::floor(felt.y + felt.height * 0.5f);
			list.draw_rect(labrador::RectangleF(felt.x + 2.0f, mid_y, felt.width - 4.0f, 1.0f),
						   accent);
			// Miniature card zone markers.
			for (int i = 0; i < 3; ++i)
			{
				const float zx = felt.x + 6.0f + static_cast<float>(i) * 18.0f;
				draw_panel(list, labrador::RectangleF(zx, felt.y + 6.0f, 12.0f, 16.0f), accent,
						   secondary, 1.0f);
				draw_panel(list, labrador::RectangleF(zx, mid_y + 6.0f, 12.0f, 16.0f), accent,
						   secondary, 1.0f);
			}
		}
	}

	void draw_custom_card_back_swatch(labrador::DrawList& list, const labrador::RectangleF& rect,
									  const labrador::Colour& primary,
									  const labrador::Colour& secondary,
									  const labrador::Colour& accent)
	{
		draw_panel(list, rect, accent, secondary, 1.5f);
		const float inset = std::max(2.0f, std::min(rect.width, rect.height) * 0.12f);
		const labrador::RectangleF inner(rect.x + inset, rect.y + inset, rect.width - inset * 2.0f,
										 rect.height - inset * 2.0f);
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

ProfileState::ProfileState(std::shared_ptr<GameSession> session) : session_(std::move(session))
{
	if (this->session_ == nullptr)
	{
		throw std::invalid_argument("ProfileState requires a non-null GameSession.");
	}
}

void ProfileState::init()
{
	this->active_tab_ = Tab::stats;
	this->badge_page_ = 0;
	this->ach_page_ = 0;
	this->style_category_ = StyleCategory::playmats;
	this->style_page_ = 0;
	this->style_preview_id_.clear();
	this->played_ach_fanfare_ = false;
	this->inspected_card_id_.reset();
	this->inspector_scroll_ = 0.0f;
	this->inspector_show_reminders_ = true;
	this->focus_index_ = 0;
	this->last_reload_gen_ = this->session_->reload_generation();
	this->last_large_text_mode_ = large_text_mode();
	this->session_->stop_rumble();
	this->sync_style_preview_selection(true);
	this->refresh_view();
	this->session_->announce_accessibility("Duelist Profile, Stats tab", false);
}

void ProfileState::on_resume()
{
	this->refresh_view();
	if (this->session_ != nullptr)
	{
		this->session_->sync_post_fx();
	}
}

void ProfileState::on_activated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(false);
	}
}

void ProfileState::on_deactivated()
{
	if (this->session_ != nullptr)
	{
		this->session_->stop_rumble();
		this->session_->set_focus_muted(true);
	}
}

void ProfileState::refresh_view()
{
	const PortraitView view = this->session_->portrait_view();
	this->viewport_ = view.viewport;
	this->camera_ = view.camera;
	this->view_height_ = view.logical_h;
}

std::size_t ProfileState::badge_total_pages() const noexcept
{
	const std::size_t count = this->session_->pack.clubs.size();
	if (count == 0)
	{
		return 1;
	}
	return (count + badges_per_page - 1) / badges_per_page;
}

std::size_t ProfileState::ach_total_pages() const noexcept
{
	const std::size_t count =
		world::merged_achievements(this->session_->pack.pack_achievements).size();
	if (count == 0)
	{
		return 1;
	}
	return (count + ach_per_page - 1) / ach_per_page;
}

std::size_t ProfileState::style_total_pages(std::size_t item_count) const noexcept
{
	if (item_count == 0)
	{
		return 1;
	}
	return (item_count + style_per_page - 1) / style_per_page;
}

std::vector<ProfileState::StyleItem> ProfileState::build_style_items() const
{
	std::vector<StyleItem> items;
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;

	if (this->style_category_ == StyleCategory::foils)
	{
		items.reserve(save.foil_card_ids.size());
		for (const std::string& card_id : save.foil_card_ids)
		{
			const rules::CardDef* card = world::find_card(pack, card_id);
			if (card == nullptr)
			{
				continue;
			}
			items.push_back(StyleItem{
				card->id,
				card->name,
				std::string(rules::to_string(card->type)) + " foil upgrade",
				card->art,
				{},
				{},
				{},
				false,
				false,
				true,
			});
		}
		return items;
	}

	world::CosmeticKind kind = world::CosmeticKind::playmat;
	const std::string* equipped_id = &save.equipped_playmat_id;
	const char* default_name = "Default Playmat";
	const char* default_desc = "Classic club tabletop felt.";
	if (this->style_category_ == StyleCategory::card_backs)
	{
		kind = world::CosmeticKind::card_back;
		equipped_id = &save.equipped_card_back_id;
		default_name = "Default Card Back";
		default_desc = "Standard club sleeve design.";
	}
	else if (this->style_category_ == StyleCategory::avatars)
	{
		kind = world::CosmeticKind::avatar;
		equipped_id = &save.equipped_avatar_id;
		default_name = "Default Avatar";
		default_desc = "Standard duelist silhouette.";
	}

	items.push_back(StyleItem{
		{},
		default_name,
		default_desc,
		{},
		{},
		{},
		{},
		true,
		equipped_id->empty(),
		false,
	});

	for (const world::CosmeticDef& def : pack.cosmetics)
	{
		if (def.kind != kind)
		{
			continue;
		}
		if (!world::is_cosmetic_unlocked(save, pack, def.id))
		{
			continue;
		}
		items.push_back(StyleItem{
			def.id,
			def.name,
			def.description,
			def.art_key,
			def.primary_hex,
			def.secondary_hex,
			def.accent_hex,
			false,
			(*equipped_id == def.id),
			false,
		});
	}
	return items;
}

void ProfileState::sync_style_preview_selection(bool reset_to_equipped)
{
	const std::vector<StyleItem> items = this->build_style_items();
	if (items.empty())
	{
		this->style_preview_id_.clear();
		this->style_page_ = 0;
		return;
	}

	std::size_t selected = 0;
	bool found = false;
	if (!reset_to_equipped)
	{
		for (std::size_t i = 0; i < items.size(); ++i)
		{
			if (items[i].id == this->style_preview_id_)
			{
				selected = i;
				found = true;
				break;
			}
		}
	}
	if (!found)
	{
		for (std::size_t i = 0; i < items.size(); ++i)
		{
			if (items[i].is_equipped)
			{
				selected = i;
				found = true;
				break;
			}
		}
	}
	if (!found)
	{
		selected = 0;
	}

	this->style_preview_id_ = items[selected].id;
	const std::size_t pages = this->style_total_pages(items.size());
	this->style_page_ = std::min(selected / style_per_page, pages - 1);
}

void ProfileState::set_tab(Tab tab)
{
	if (this->active_tab_ == tab)
	{
		return;
	}
	this->active_tab_ = tab;
	this->inspected_card_id_.reset();
	if (tab == Tab::style)
	{
		this->sync_style_preview_selection(true);
	}
	if (tab == Tab::achievements && !this->played_ach_fanfare_ &&
		!this->session_->save.unlocked_achievement_ids.empty())
	{
		this->played_ach_fanfare_ = true;
		this->session_->audio.play_sfx(SfxId::achievement_fanfare);
	}
	else
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}
	const char* tab_label =
		(tab == Tab::stats) ? "Stats tab" : (tab == Tab::achievements ? "Medals tab" : "Style tab");
	this->session_->announce_accessibility(tab_label, false);
}

void ProfileState::step_tab(int delta)
{
	int next = (static_cast<int>(this->active_tab_) + delta) % 3;
	if (next < 0)
	{
		next += 3;
	}
	this->set_tab(static_cast<Tab>(next));
	this->focus_index_ = static_cast<std::size_t>(next);
}

void ProfileState::set_style_category(StyleCategory category)
{
	if (this->style_category_ == category)
	{
		return;
	}
	this->style_category_ = category;
	this->style_page_ = 0;
	this->sync_style_preview_selection(true);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	constexpr std::array<const char*, 4> cat_labels = {{
		"Playmats category",
		"Card backs category",
		"Avatars category",
		"Foils category",
	}};
	this->session_->announce_accessibility(cat_labels[static_cast<std::size_t>(category)], false);
}

void ProfileState::step_style_category(int delta)
{
	const int base = (this->focus_index_ >= 3 && this->focus_index_ <= 6)
						 ? static_cast<int>(this->focus_index_ - 3)
						 : static_cast<int>(this->style_category_);
	int next = (base + delta) % 4;
	if (next < 0)
	{
		next += 4;
	}
	const auto target = static_cast<StyleCategory>(next);
	const bool changed = (this->style_category_ != target);
	this->focus_index_ = 3u + static_cast<std::size_t>(next);
	this->set_style_category(target);
	if (!changed)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		this->announce_focus();
	}
}

void ProfileState::step_badge_page(int delta)
{
	const std::size_t pages = this->badge_total_pages();
	if (pages <= 1 || delta == 0)
	{
		return;
	}
	const int n = static_cast<int>(pages);
	int next = (static_cast<int>(this->badge_page_) + delta) % n;
	if (next < 0)
	{
		next += n;
	}
	this->badge_page_ = static_cast<std::size_t>(next);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Badges page " + std::to_string(this->badge_page_ + 1) +
											   " of " + std::to_string(pages),
										   false);
}

void ProfileState::step_ach_page(int delta)
{
	const std::size_t pages = this->ach_total_pages();
	if (pages <= 1 || delta == 0)
	{
		return;
	}
	const int n = static_cast<int>(pages);
	int next = (static_cast<int>(this->ach_page_) + delta) % n;
	if (next < 0)
	{
		next += n;
	}
	this->ach_page_ = static_cast<std::size_t>(next);
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Medals page " + std::to_string(this->ach_page_ + 1) +
											   " of " + std::to_string(pages),
										   false);
}

void ProfileState::step_style_page(int delta)
{
	const std::vector<StyleItem> items = this->build_style_items();
	const std::size_t pages = this->style_total_pages(items.size());
	if (pages <= 1 || delta == 0)
	{
		return;
	}
	constexpr std::size_t row_start_idx = 8;
	const std::size_t old_page = std::min(this->style_page_, pages - 1);
	const std::size_t old_start = old_page * style_per_page;
	const std::size_t old_visible = std::min(
		style_per_page, items.size() > old_start ? (items.size() - old_start) : std::size_t{0});
	const std::size_t old_prev_idx = row_start_idx + old_visible;
	const std::size_t old_next_idx = old_prev_idx + 1;
	const std::size_t old_back_idx = old_next_idx + 1;

	const int n = static_cast<int>(pages);
	int next = (static_cast<int>(old_page) + delta) % n;
	if (next < 0)
	{
		next += n;
	}
	this->style_page_ = static_cast<std::size_t>(next);

	const std::size_t new_start = this->style_page_ * style_per_page;
	const std::size_t new_visible = std::min(
		style_per_page, items.size() > new_start ? (items.size() - new_start) : std::size_t{0});
	const std::size_t new_prev_idx = row_start_idx + new_visible;
	const std::size_t new_next_idx = new_prev_idx + 1;
	const std::size_t new_back_idx = new_next_idx + 1;

	std::size_t preview_offset = 0;
	if (this->focus_index_ == old_prev_idx)
	{
		this->focus_index_ = new_prev_idx;
	}
	else if (this->focus_index_ == old_next_idx)
	{
		this->focus_index_ = new_next_idx;
	}
	else if (this->focus_index_ == old_back_idx)
	{
		this->focus_index_ = new_back_idx;
	}
	else if (this->focus_index_ >= row_start_idx &&
			 this->focus_index_ < row_start_idx + old_visible)
	{
		if (new_visible > 0)
		{
			const std::size_t old_slot = this->focus_index_ - row_start_idx;
			preview_offset = std::min(old_slot, new_visible - 1);
			this->focus_index_ = row_start_idx + preview_offset;
		}
		else
		{
			this->focus_index_ = new_prev_idx;
		}
	}

	const std::size_t preview_idx = new_start + preview_offset;
	if (preview_idx < items.size())
	{
		this->style_preview_id_ = items[preview_idx].id;
	}
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility("Style page " + std::to_string(this->style_page_ + 1) +
											   " of " + std::to_string(pages) + ", " +
											   this->describe_focus(),
										   false);
}

void ProfileState::equip_style_item(const StyleItem& item)
{
	if (item.is_foil)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->open_foil_inspector(item.id);
		return;
	}
	if (item.is_equipped)
	{
		return;
	}
	if (item.is_default)
	{
		world::CosmeticKind kind = world::CosmeticKind::playmat;
		if (this->style_category_ == StyleCategory::card_backs)
		{
			kind = world::CosmeticKind::card_back;
		}
		else if (this->style_category_ == StyleCategory::avatars)
		{
			kind = world::CosmeticKind::avatar;
		}
		world::unequip_cosmetic(this->session_->save, kind);
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility("Equipped " + item.name, false);
		return;
	}
	if (world::equip_cosmetic(this->session_->save, this->session_->pack, item.id))
	{
		this->session_->persist_save();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->session_->announce_accessibility("Equipped " + item.name, false);
	}
}

void ProfileState::activate_style_preview_action()
{
	const std::vector<StyleItem> items = this->build_style_items();
	if (items.empty())
	{
		return;
	}
	for (const StyleItem& item : items)
	{
		if (item.id == this->style_preview_id_)
		{
			this->equip_style_item(item);
			return;
		}
	}
	this->equip_style_item(items.front());
}

void ProfileState::open_foil_inspector(const std::string& card_id)
{
	const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
	if (card == nullptr)
	{
		return;
	}
	this->inspected_card_id_ = card_id;
	this->inspector_scroll_ = 0.0f;
	this->inspector_showing_back_ = false;
	this->inspector_show_reminders_ = true;
	this->rewrap_inspector_text();
	this->session_->announce_accessibility("Inspecting foil " + card->name, false);
}

void ProfileState::rewrap_inspector_text()
{
	if (!this->inspected_card_id_.has_value())
	{
		this->wrapped_rules_.clear();
		this->wrapped_flavor_.clear();
		this->inspector_scroll_ = 0.0f;
		return;
	}
	const rules::CardDef* card = world::find_card(this->session_->pack, *this->inspected_card_id_);
	if (card == nullptr)
	{
		this->inspected_card_id_.reset();
		this->wrapped_rules_.clear();
		this->wrapped_flavor_.clear();
		this->inspector_scroll_ = 0.0f;
		return;
	}
	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	this->wrapped_rules_ =
		wrap_utf8_text(resources, route_accessible_font(this->session_->mono_font),
					   card->rules_text, 218.0f, this->camera_.scale);
	this->wrapped_flavor_ =
		wrap_utf8_text(resources, route_accessible_font(this->session_->small_font),
					   card->flavor_text, 218.0f, this->camera_.scale);
	this->clamp_inspector_scroll();
}

std::string ProfileState::describe_focus() const
{
	if (this->inspected_card_id_.has_value())
	{
		const rules::CardDef* card =
			world::find_card(this->session_->pack, *this->inspected_card_id_);
		if (card != nullptr)
		{
			return "Inspecting foil " + card->name;
		}
	}
	if (this->focus_index_ == 0)
	{
		return "Stats tab";
	}
	if (this->focus_index_ == 1)
	{
		return "Medals tab";
	}
	if (this->focus_index_ == 2)
	{
		return "Style tab";
	}
	if (this->active_tab_ == Tab::style)
	{
		constexpr std::array<const char*, 4> subtab_names = {{
			"Playmats",
			"Card backs",
			"Avatars",
			"Foils",
		}};
		if (this->focus_index_ >= 3 && this->focus_index_ <= 6)
		{
			return subtab_names[this->focus_index_ - 3];
		}
		const std::vector<StyleItem> items = this->build_style_items();
		const std::size_t pages = this->style_total_pages(items.size());
		const std::size_t safe_page = std::min(this->style_page_, pages - 1);
		const std::size_t start = safe_page * style_per_page;
		const std::size_t visible = std::min(
			style_per_page, items.size() > start ? (items.size() - start) : std::size_t{0});
		const bool has_pages = pages > 1;
		const std::size_t row_start_idx = 8;
		const std::size_t prev_idx = row_start_idx + visible;
		const std::size_t next_idx = prev_idx + 1;
		if (this->focus_index_ == 7)
		{
			for (const StyleItem& item : items)
			{
				if (item.id == this->style_preview_id_)
				{
					return item.is_foil
							   ? ("Inspect " + item.name)
							   : (item.is_default ? "Use default" : ("Equip " + item.name));
				}
			}
			return "Style action";
		}
		if (this->focus_index_ >= row_start_idx && this->focus_index_ < row_start_idx + visible)
		{
			const std::size_t item_idx = start + (this->focus_index_ - row_start_idx);
			if (item_idx < items.size())
			{
				const StyleItem& item = items[item_idx];
				std::string text = item.name;
				if (item.is_equipped)
				{
					text += ", equipped";
				}
				else if (item.is_foil)
				{
					text += ", foil";
				}
				return text;
			}
		}
		if (has_pages && this->focus_index_ == prev_idx)
		{
			return "Previous page";
		}
		if (has_pages && this->focus_index_ == next_idx)
		{
			return "Next page";
		}
		const std::size_t back_idx = has_pages ? (next_idx + 1) : (row_start_idx + visible);
		if (this->focus_index_ == back_idx + 1)
		{
			return "Replays";
		}
		return "Back";
	}

	const bool has_pages = (this->active_tab_ == Tab::stats) ? (this->badge_total_pages() > 1)
															 : (this->ach_total_pages() > 1);
	if (has_pages && this->focus_index_ == 3)
	{
		return "Previous page";
	}
	if (has_pages && this->focus_index_ == 4)
	{
		return "Next page";
	}
	const std::size_t back_idx = has_pages ? 5 : 3;
	if (this->focus_index_ == back_idx + 1)
	{
		return "Replays";
	}
	return "Back";
}

void ProfileState::announce_focus() const
{
	this->session_->announce_accessibility(this->describe_focus(), false);
}

void ProfileState::clamp_inspector_scroll()
{
	if (!this->inspected_card_id_.has_value())
	{
		this->inspector_scroll_ = 0.0f;
		return;
	}
	const rules::CardDef* card = world::find_card(this->session_->pack, *this->inspected_card_id_);
	if (card == nullptr)
	{
		this->inspector_scroll_ = 0.0f;
		return;
	}
	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	const float max_scroll = compute_inspector_rules_max_scroll(
		resources, this->session_->mono_font, this->session_->small_font, *card, nullptr,
		this->wrapped_rules_, this->wrapped_flavor_, nullptr, nullptr,
		this->inspector_show_reminders_, this->camera_.scale, this->view_height_);
	this->inspector_scroll_ = std::clamp(this->inspector_scroll_, 0.0f, max_scroll);
}

void ProfileState::update(float dt)
{
	this->session_->poll_audio(dt);
	const std::uint64_t reload_gen = this->session_->reload_generation();
	const bool cur_large_text = large_text_mode();
	if (reload_gen != this->last_reload_gen_ || cur_large_text != this->last_large_text_mode_)
	{
		this->last_reload_gen_ = reload_gen;
		this->last_large_text_mode_ = cur_large_text;
		this->refresh_view();
		this->badge_page_ = std::min(this->badge_page_, this->badge_total_pages() - 1);
		this->ach_page_ = std::min(this->ach_page_, this->ach_total_pages() - 1);
		this->sync_style_preview_selection(false);
		if (this->inspected_card_id_.has_value())
		{
			this->rewrap_inspector_text();
		}
	}
	this->anim_time_ += dt;
	const PointerSnapshot ptr =
		this->pointer_.update(dt, *this->session_->app->mouse(), *this->session_->app->touch(),
							  this->camera_, this->viewport_);
	const bool tap_rel = effective_tap_released(ptr, this->session_->save.tap_only_mode);
	const labrador::Vector2F tap_pos = effective_tap_pos(ptr, this->session_->save.tap_only_mode);
	const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
	const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);
	const labrador::Keyboard& kb = *this->session_->app->keyboard();

	auto step_focused_tab = [&](int delta)
	{
		int next = (static_cast<int>(this->focus_index_) + delta) % 3;
		if (next < 0)
		{
			next += 3;
		}
		const auto target = static_cast<Tab>(next);
		const bool changed = (this->active_tab_ != target);
		this->focus_index_ = static_cast<std::size_t>(next);
		this->set_tab(target);
		if (!changed)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus();
		}
	};

	if (this->inspected_card_id_.has_value())
	{
		if (world::find_card(this->session_->pack, *this->inspected_card_id_) == nullptr)
		{
			this->inspected_card_id_.reset();
			this->inspector_scroll_ = 0.0f;
			return;
		}
		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->inspected_card_id_.reset();
			this->announce_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_y) || kb.pressed(labrador::Key::r))
		{
			this->inspector_show_reminders_ = !this->inspector_show_reminders_;
			this->clamp_inspector_scroll();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->session_->announce_accessibility(
				this->inspector_show_reminders_ ? "Reminder tips on" : "Reminder tips off", false);
			return;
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
		if (std::abs(ptr.wheel_delta) > 0.001f)
		{
			this->inspector_scroll_ -= ptr.wheel_delta * 20.0f;
			this->clamp_inspector_scroll();
			return;
		}
		if (!this->session_->save.tap_only_mode && ptr.dragging &&
			std::abs(ptr.drag_step.y) > 0.001f)
		{
			this->inspector_scroll_ -= ptr.drag_step.y;
			this->clamp_inspector_scroll();
			return;
		}
		if (tap_rel && contains(inspector_rem_btn, tap_pos))
		{
			this->inspector_show_reminders_ = !this->inspector_show_reminders_;
			this->clamp_inspector_scroll();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->session_->announce_accessibility(
				this->inspector_show_reminders_ ? "Reminder tips on" : "Reminder tips off", false);
			return;
		}
		if (tap_rel)
		{
			const rules::CardDef* insp_card =
				world::find_card(this->session_->pack, *this->inspected_card_id_);
			bool next_back = false;
			if (insp_card != nullptr && insp_card->back_face.has_value() &&
				hit_test_card_face_tab(tap_pos, this->view_height_, next_back))
			{
				if (this->inspector_showing_back_ != next_back)
				{
					this->inspector_showing_back_ = next_back;
					this->inspector_scroll_ = 0.0f;
					this->session_->audio.play_sfx(SfxId::card_flip, 0.7f);
				}
				return;
			}
		}
		if (ui.is_pressed(UiNavAction::confirm) || tap_rel)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->inspected_card_id_.reset();
			this->inspector_showing_back_ = false;
			this->announce_focus();
		}
		return;
	}

	if (ui.is_pressed(UiNavAction::cancel))
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}
	if (kb.pressed(labrador::Key::digit_1))
	{
		this->set_tab(Tab::stats);
		this->focus_index_ = 0;
		return;
	}
	if (kb.pressed(labrador::Key::digit_2))
	{
		this->set_tab(Tab::achievements);
		this->focus_index_ = 1;
		return;
	}
	if (kb.pressed(labrador::Key::digit_3))
	{
		this->set_tab(Tab::style);
		this->focus_index_ = 2;
		return;
	}
	if (ui.is_pressed(UiNavAction::tab_prev))
	{
		this->step_tab(-1);
		return;
	}
	if (ui.is_pressed(UiNavAction::tab_next))
	{
		this->step_tab(1);
		return;
	}

	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	if (this->active_tab_ == Tab::style)
	{
		const std::vector<StyleItem> items = this->build_style_items();
		const StyleItem* preview = nullptr;
		for (const StyleItem& item : items)
		{
			if (item.id == this->style_preview_id_)
			{
				preview = &item;
				break;
			}
		}
		if (preview == nullptr && !items.empty())
		{
			preview = &items.front();
		}
		const bool action_enabled =
			(preview != nullptr) && (preview->is_foil || !preview->is_equipped);

		const std::size_t pages = this->style_total_pages(items.size());
		const std::size_t safe_page = std::min(this->style_page_, pages - 1);
		const std::size_t start = safe_page * style_per_page;
		const std::size_t visible = std::min(
			style_per_page, items.size() > start ? (items.size() - start) : std::size_t{0});
		const bool has_pages = pages > 1;
		// Focus order:
		// 0..2 = main tabs, 3..6 = subtabs, 7 = preview action (skipped when disabled),
		// 8..8+visible-1 = list rows, optional prev/next, last = BACK.
		const std::size_t action_idx = 7;
		const std::size_t row_start_idx = 8;
		const std::size_t prev_idx = row_start_idx + visible;
		const std::size_t next_idx = prev_idx + 1;
		const std::size_t back_idx = has_pages ? (next_idx + 1) : (row_start_idx + visible);
		const std::size_t replays_idx = back_idx + 1;
		const std::size_t item_count = replays_idx + 1;
		if (this->focus_index_ >= item_count)
		{
			this->focus_index_ = back_idx;
		}
		if (!action_enabled && this->focus_index_ == action_idx)
		{
			std::size_t target_focus = (visible > 0) ? row_start_idx : back_idx;
			if (preview != nullptr)
			{
				for (std::size_t slot = 0; slot < visible; ++slot)
				{
					if (items[start + slot].id == preview->id)
					{
						target_focus = row_start_idx + slot;
						break;
					}
				}
			}
			this->focus_index_ = target_focus;
		}

		auto sync_row_preview = [&]()
		{
			if (this->focus_index_ >= row_start_idx && this->focus_index_ < row_start_idx + visible)
			{
				const std::size_t item_idx = start + (this->focus_index_ - row_start_idx);
				if (item_idx < items.size())
				{
					this->style_preview_id_ = items[item_idx].id;
				}
			}
		};

		auto step_focus = [&](int dir)
		{
			for (std::size_t tries = 0; tries < item_count; ++tries)
			{
				this->focus_index_ = (dir > 0)
										 ? ((this->focus_index_ + 1) % item_count)
										 : ((this->focus_index_ + item_count - 1) % item_count);
				if (!action_enabled && this->focus_index_ == action_idx)
				{
					continue;
				}
				break;
			}
		};

		if (ui.is_pressed(UiNavAction::up))
		{
			step_focus(-1);
			sync_row_preview();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			step_focus(1);
			sync_row_preview();
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus();
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (this->focus_index_ <= 2)
			{
				step_focused_tab(lr);
				return;
			}
			if (this->focus_index_ >= 3 && this->focus_index_ <= 6)
			{
				this->step_style_category(lr);
				return;
			}
			if (has_pages && ((this->focus_index_ >= row_start_idx &&
							   this->focus_index_ < row_start_idx + visible) ||
							  this->focus_index_ == prev_idx || this->focus_index_ == next_idx))
			{
				this->step_style_page(lr);
				return;
			}
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->focus_index_ == 0)
			{
				this->set_tab(Tab::stats);
			}
			else if (this->focus_index_ == 1)
			{
				this->set_tab(Tab::achievements);
			}
			else if (this->focus_index_ == 2)
			{
				this->set_tab(Tab::style);
			}
			else if (this->focus_index_ >= 3 && this->focus_index_ <= 6)
			{
				this->set_style_category(static_cast<StyleCategory>(this->focus_index_ - 3));
			}
			else if (this->focus_index_ == action_idx)
			{
				if (action_enabled)
				{
					this->activate_style_preview_action();
					if (preview != nullptr && !preview->is_foil &&
						!this->inspected_card_id_.has_value())
					{
						std::size_t target_focus = (visible > 0) ? row_start_idx : back_idx;
						for (std::size_t slot = 0; slot < visible; ++slot)
						{
							if (items[start + slot].id == preview->id)
							{
								target_focus = row_start_idx + slot;
								break;
							}
						}
						this->focus_index_ = target_focus;
					}
				}
			}
			else if (this->focus_index_ >= row_start_idx &&
					 this->focus_index_ < row_start_idx + visible)
			{
				const StyleItem& item = items[start + (this->focus_index_ - row_start_idx)];
				this->style_preview_id_ = item.id;
				this->equip_style_item(item);
			}
			else if (has_pages && this->focus_index_ == prev_idx)
			{
				this->step_style_page(-1);
			}
			else if (has_pages && this->focus_index_ == next_idx)
			{
				this->step_style_page(1);
			}
			else if (this->focus_index_ == replays_idx)
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->context()->push(std::make_unique<ReplayState>(this->session_));
			}
			else
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->pop();
			}
			return;
		}

		if (!tap_rel)
		{
			return;
		}
		if (contains(offset_rect_y(replays_btn, eh), tap_pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<ReplayState>(this->session_));
			return;
		}
		if (contains(offset_rect_y(back_btn, eh), tap_pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (contains(tab_stats_btn, tap_pos))
		{
			this->set_tab(Tab::stats);
			this->focus_index_ = 0;
			return;
		}
		if (contains(tab_ach_btn, tap_pos))
		{
			this->set_tab(Tab::achievements);
			this->focus_index_ = 1;
			return;
		}
		if (contains(tab_style_btn, tap_pos))
		{
			this->set_tab(Tab::style);
			this->focus_index_ = 2;
			return;
		}
		for (std::size_t i = 0; i < 4; ++i)
		{
			if (contains(style_subtab_rect(i), tap_pos))
			{
				this->focus_index_ = 3 + i;
				this->set_style_category(static_cast<StyleCategory>(i));
				return;
			}
		}
		if (action_enabled && contains(style_action_btn, tap_pos))
		{
			this->activate_style_preview_action();
			return;
		}
		if (this->style_category_ == StyleCategory::foils && !items.empty() &&
			contains(style_preview_art_rect, tap_pos))
		{
			this->activate_style_preview_action();
			return;
		}
		for (std::size_t slot = 0; slot < visible; ++slot)
		{
			if (contains(style_row_rect(slot), tap_pos))
			{
				const StyleItem& item = items[start + slot];
				this->focus_index_ = row_start_idx + slot;
				if (this->style_preview_id_ == item.id)
				{
					this->equip_style_item(item);
				}
				else
				{
					this->style_preview_id_ = item.id;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->announce_focus();
				}
				return;
			}
		}
		if (has_pages)
		{
			if (contains(offset_rect_y(ach_prev_btn, eh), tap_pos))
			{
				this->focus_index_ = prev_idx;
				this->step_style_page(-1);
				return;
			}
			if (contains(offset_rect_y(ach_next_btn, eh), tap_pos))
			{
				this->focus_index_ = next_idx;
				this->step_style_page(1);
				return;
			}
		}
		return;
	}

	// STATS / ACHIEVEMENTS tabs
	const bool has_badge_pages =
		(this->active_tab_ == Tab::stats) && (this->badge_total_pages() > 1);
	const bool has_ach_pages =
		(this->active_tab_ == Tab::achievements) && (this->ach_total_pages() > 1);
	const bool has_pages = has_badge_pages || has_ach_pages;
	const std::size_t prev_idx = 3;
	const std::size_t next_idx = 4;
	const std::size_t back_idx = has_pages ? 5 : 3;
	const std::size_t replays_idx = back_idx + 1;
	const std::size_t item_count = replays_idx + 1;
	if (this->focus_index_ >= item_count)
	{
		this->focus_index_ = back_idx;
	}

	if (ui.is_pressed(UiNavAction::up))
	{
		this->focus_index_ = (this->focus_index_ + item_count - 1) % item_count;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		this->announce_focus();
		return;
	}
	if (ui.is_pressed(UiNavAction::down))
	{
		this->focus_index_ = (this->focus_index_ + 1) % item_count;
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		this->announce_focus();
		return;
	}
	if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
	{
		const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
		if (this->focus_index_ <= 2)
		{
			step_focused_tab(lr);
			return;
		}
		if (has_badge_pages && (this->focus_index_ == prev_idx || this->focus_index_ == next_idx))
		{
			this->step_badge_page(lr);
			return;
		}
		if (has_ach_pages && (this->focus_index_ == prev_idx || this->focus_index_ == next_idx))
		{
			this->step_ach_page(lr);
			return;
		}
	}
	if (ui.is_pressed(UiNavAction::confirm))
	{
		if (this->focus_index_ == 0)
		{
			this->set_tab(Tab::stats);
		}
		else if (this->focus_index_ == 1)
		{
			this->set_tab(Tab::achievements);
		}
		else if (this->focus_index_ == 2)
		{
			this->set_tab(Tab::style);
		}
		else if (has_badge_pages && this->focus_index_ == prev_idx)
		{
			this->step_badge_page(-1);
		}
		else if (has_badge_pages && this->focus_index_ == next_idx)
		{
			this->step_badge_page(1);
		}
		else if (has_ach_pages && this->focus_index_ == prev_idx)
		{
			this->step_ach_page(-1);
		}
		else if (has_ach_pages && this->focus_index_ == next_idx)
		{
			this->step_ach_page(1);
		}
		else if (this->focus_index_ == replays_idx)
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<ReplayState>(this->session_));
		}
		else
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
		}
		return;
	}

	if (!tap_rel)
	{
		return;
	}
	if (contains(offset_rect_y(replays_btn, eh), tap_pos))
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->context()->push(std::make_unique<ReplayState>(this->session_));
		return;
	}
	if (contains(offset_rect_y(back_btn, eh), tap_pos))
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}
	if (contains(tab_stats_btn, tap_pos))
	{
		this->set_tab(Tab::stats);
		this->focus_index_ = 0;
		return;
	}
	if (contains(tab_ach_btn, tap_pos))
	{
		this->set_tab(Tab::achievements);
		this->focus_index_ = 1;
		return;
	}
	if (contains(tab_style_btn, tap_pos))
	{
		this->set_tab(Tab::style);
		this->focus_index_ = 2;
		return;
	}
	if (has_badge_pages)
	{
		if (contains(badge_prev_btn, tap_pos))
		{
			this->focus_index_ = prev_idx;
			this->step_badge_page(-1);
			return;
		}
		if (contains(badge_next_btn, tap_pos))
		{
			this->focus_index_ = next_idx;
			this->step_badge_page(1);
			return;
		}
	}
	if (has_ach_pages)
	{
		if (contains(offset_rect_y(ach_prev_btn, eh), tap_pos))
		{
			this->focus_index_ = prev_idx;
			this->step_ach_page(-1);
			return;
		}
		if (contains(offset_rect_y(ach_next_btn, eh), tap_pos))
		{
			this->focus_index_ = next_idx;
			this->step_ach_page(1);
			return;
		}
	}
}

void ProfileState::on_window_size_changed(int width, int height)
{
	if (this->session_ != nullptr)
	{
		this->session_->on_window_size_changed(width, height);
	}
	this->refresh_view();
	if (this->inspected_card_id_.has_value())
	{
		this->rewrap_inspector_text();
	}
}

void ProfileState::draw_style_tab(labrador::DrawList& list,
								  const labrador::RenderResources& resources, float eh) const
{
	const PaletteColours pal = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const labrador::FontHandle eff_mono = route_accessible_font(mono_font);
	const labrador::FontHandle eff_small = route_accessible_font(small_font);

	constexpr std::array<const char*, 4> subtab_labels = {{"MATS", "BACKS", "AVATAR", "FOILS"}};
	for (std::size_t i = 0; i < subtab_labels.size(); ++i)
	{
		draw_button(list, resources, small_font, style_subtab_rect(i), subtab_labels[i], pal, true,
					static_cast<std::size_t>(this->style_category_) == i, false);
	}

	const std::vector<StyleItem> items = this->build_style_items();
	const StyleItem* preview = nullptr;
	for (const StyleItem& item : items)
	{
		if (item.id == this->style_preview_id_)
		{
			preview = &item;
			break;
		}
	}
	if (preview == nullptr && !items.empty())
	{
		preview = &items.front();
	}

	// Preview panel
	draw_panel(list, style_preview_panel, pal.accent, pal.panel, 1.5f);
	if (preview == nullptr)
	{
		draw_centered_text(list, resources, eff_mono,
						   labrador::RectangleF(20.0f, 114.0f, 248.0f, 26.0f), "NO FOIL UPGRADES",
						   pal.text_muted);
		draw_centered_text(list, resources, eff_small,
						   labrador::RectangleF(20.0f, 142.0f, 248.0f, 28.0f),
						   "Unlock foil upgrades in the Shop.", pal.text_muted);
		draw_button(list, resources, small_font, style_action_btn, "NONE UNLOCKED", pal, false,
					false, false);
	}
	else
	{
		const labrador::Colour primary = parse_optional_hex(preview->primary_hex, pal.panel_alt);
		const labrador::Colour secondary = parse_optional_hex(preview->secondary_hex, pal.bg);
		const labrador::Colour accent = parse_optional_hex(preview->accent_hex, pal.accent);

		if (this->style_category_ == StyleCategory::playmats)
		{
			draw_panel(list, style_preview_art_rect, accent, pal.bg, 1.5f);
			const labrador::RectangleF art_inner(
				style_preview_art_rect.x + 2.0f, style_preview_art_rect.y + 2.0f,
				style_preview_art_rect.width - 4.0f, style_preview_art_rect.height - 4.0f);
			const bool drew_art =
				(!preview->art_key.empty() && this->session_->assets.draw_overworld_sprite(
												  list, resources, preview->art_key, art_inner));
			if (!drew_art)
			{
				draw_playmat_swatch(list, style_preview_art_rect, primary, secondary, accent);
			}
		}
		else if (this->style_category_ == StyleCategory::card_backs)
		{
			const labrador::RectangleF card_rect(35.0f, 112.0f, 56.0f, 80.0f);
			const bool has_custom_sheet =
				(!preview->art_key.empty() &&
				 this->session_->assets.has_card_back(preview->art_key)) ||
				(!preview->id.empty() && this->session_->assets.has_card_back(preview->id));
			if (has_custom_sheet || preview->is_default)
			{
				draw_card_back(list, resources, card_rect, pal,
							   preview->is_default ? std::string_view("default")
												   : std::string_view(preview->id),
							   &this->session_->assets);
			}
			else
			{
				draw_custom_card_back_swatch(list, card_rect, primary, secondary, accent);
			}
		}
		else if (this->style_category_ == StyleCategory::avatars)
		{
			const labrador::RectangleF portrait_rect(27.0f, 116.0f, 72.0f, 72.0f);
			const labrador::RectangleF outer_frame(portrait_rect.x - 2.0f, portrait_rect.y - 2.0f,
												   portrait_rect.width + 4.0f,
												   portrait_rect.height + 4.0f);
			draw_panel(list, outer_frame, preview->is_equipped ? pal.success : pal.accent, pal.bg,
					   1.5f);
			PaletteColours avatar_pal = pal;
			avatar_pal.bg = primary;
			avatar_pal.text = contrasting_ink(avatar_pal.bg);
			draw_portrait_box(list, resources, small_font, &this->session_->assets,
							  preview->art_key, preview->name, portrait_rect, avatar_pal, accent);
		}
		else
		{
			const rules::CardDef* card = world::find_card(pack, preview->id);
			if (card != nullptr)
			{
				const labrador::RectangleF foil_rect(28.0f, 112.0f, 70.0f, 80.0f);
				draw_hand_card_tile(list, resources, small_font, foil_rect, *card, pal, true, false,
									&this->session_->assets);
				draw_foil_shimmer(list, foil_rect, this->anim_time_, save.reduce_motion);
			}
		}

		draw_ui_text(
			list, mono_font,
			truncate_text(resources, mono_font, preview->name, 152.0f, this->camera_.scale),
			labrador::Vector2F(114.0f, 111.0f), preview->is_equipped ? pal.success : pal.accent);

		const char* status_text =
			preview->is_foil
				? "FOIL UNLOCKED"
				: (preview->is_equipped ? "EQUIPPED"
										: (preview->is_default ? "DEFAULT" : "UNLOCKED"));
		const labrador::Colour status_col =
			preview->is_foil ? pal.accent : (preview->is_equipped ? pal.success : pal.text_muted);
		draw_ui_text(list, eff_small, status_text, labrador::Vector2F(114.0f, 128.0f), status_col);

		const labrador::RectangleF desc_rect(114.0f, 141.0f, 154.0f, 30.0f);
		const std::string wrapped_desc =
			wrap_utf8_text(resources, eff_small, preview->description, 152.0f, this->camera_.scale);
		const std::string clamped_desc = clamp_wrapped_lines(
			resources, eff_small, wrapped_desc, 152.0f, desc_rect.height, this->camera_.scale);
		const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
		const labrador::RectangleI desc_clip = intersect_clip(
			prev_clip, world_rect_to_clip(desc_rect, list.camera(), list.viewport()));
		if (desc_clip.width > 0 && desc_clip.height > 0)
		{
			list.set_clip_rect(desc_clip);
			draw_ui_text(list, eff_small, clamped_desc,
						 labrador::Vector2F(desc_rect.x, desc_rect.y), pal.text);
		}
		if (prev_clip.has_value())
		{
			list.set_clip_rect(*prev_clip);
		}
		else
		{
			list.clear_clip_rect();
		}

		const char* action_label = "EQUIP";
		bool action_enabled = true;
		bool action_active = false;
		if (preview->is_foil)
		{
			action_label = "INSPECT CARD";
		}
		else if (preview->is_equipped)
		{
			action_label = "EQUIPPED";
			action_enabled = false;
			action_active = true;
		}
		else if (preview->is_default)
		{
			action_label = "USE DEFAULT";
		}
		draw_button(list, resources, small_font, style_action_btn, action_label, pal,
					action_enabled, action_active, action_enabled && !preview->is_equipped);
	}

	// Unlocked item list
	draw_panel(list, style_list_panel, pal.border, pal.panel_alt, 1.5f);
	const std::size_t pages = this->style_total_pages(items.size());
	const std::size_t safe_page = std::min(this->style_page_, pages - 1);
	const std::size_t start = safe_page * style_per_page;
	const std::size_t visible =
		std::min(style_per_page, items.size() > start ? (items.size() - start) : std::size_t{0});

	if (items.empty())
	{
		draw_centered_text(list, resources, eff_small, style_list_panel,
						   "No items in this category yet.", pal.text_muted);
	}
	else
	{
		for (std::size_t slot = 0; slot < visible; ++slot)
		{
			const StyleItem& item = items[start + slot];
			const labrador::RectangleF row = style_row_rect(slot);
			const bool selected = (preview != nullptr && item.id == preview->id);
			const labrador::Colour border =
				item.is_equipped ? pal.success : (selected ? pal.accent : pal.border);
			const labrador::Colour fill = selected ? pal.panel : pal.bg;
			draw_panel(list, row, border, fill, selected ? 1.5f : 1.0f);

			const labrador::RectangleF chip(row.x + 6.0f, row.y + 6.0f, 24.0f, 24.0f);
			const labrador::Colour c1 = parse_optional_hex(item.primary_hex, pal.panel_alt);
			const labrador::Colour c2 = parse_optional_hex(item.secondary_hex, pal.bg);
			const labrador::Colour ca = parse_optional_hex(item.accent_hex, pal.accent);
			if (this->style_category_ == StyleCategory::playmats)
			{
				draw_playmat_swatch(list, chip, c1, c2, ca);
			}
			else if (this->style_category_ == StyleCategory::card_backs)
			{
				draw_custom_card_back_swatch(list, chip, c1, c2, ca);
			}
			else if (this->style_category_ == StyleCategory::avatars)
			{
				if (item.is_equipped || selected)
				{
					const labrador::RectangleF outer_frame(chip.x - 2.0f, chip.y - 2.0f,
														   chip.width + 4.0f, chip.height + 4.0f);
					draw_panel(list, outer_frame, item.is_equipped ? pal.success : pal.accent,
							   pal.bg, 1.0f);
				}
				PaletteColours avatar_pal = pal;
				avatar_pal.bg = c1;
				avatar_pal.text = contrasting_ink(avatar_pal.bg);
				draw_portrait_box(list, resources, small_font, &this->session_->assets,
								  item.art_key, item.name, chip, avatar_pal, ca);
			}
			else
			{
				const rules::CardDef* card = world::find_card(pack, item.id);
				const labrador::Colour fc =
					(card != nullptr) ? card_accent_colour(*card, pal) : pal.accent;
				draw_panel(list, chip, pal.accent, fc.premultiplied(0.55f), 1.0f);
				draw_foil_shimmer(list, chip, this->anim_time_, save.reduce_motion);
			}

			draw_ui_text(
				list, eff_small,
				truncate_text(resources, eff_small, item.name, 162.0f, this->camera_.scale),
				labrador::Vector2F(row.x + 36.0f, row.y + 6.0f),
				item.is_equipped ? pal.success : (selected ? pal.accent : pal.text));

			const char* sub_label = item.is_foil
										? (selected ? "Tap again to inspect" : "Tap to preview")
										: (selected ? "Tap again to equip" : "Tap to preview");
			if (item.is_equipped)
			{
				sub_label = "Active loadout";
			}
			draw_ui_text(list, eff_small, sub_label,
						 labrador::Vector2F(row.x + 36.0f, row.y + 19.0f), pal.text_muted);

			const labrador::RectangleF badge(row.x + row.width - 42.0f, row.y + 10.0f, 36.0f,
											 16.0f);
			if (item.is_equipped)
			{
				draw_panel(list, badge, pal.success, pal.bg, 1.0f);
				draw_centered_text(list, resources, small_font, badge, "EQP", pal.success);
			}
			else if (item.is_foil)
			{
				draw_panel(list, badge, pal.accent, pal.bg, 1.0f);
				draw_centered_text(list, resources, small_font, badge, "FOIL", pal.accent);
			}
			else if (selected)
			{
				draw_panel(list, badge, pal.accent, pal.bg, 1.0f);
				draw_centered_text(list, resources, small_font, badge, "USE", pal.accent);
			}
		}
	}

	const bool multi = pages > 1;
	draw_button(list, resources, mono_font, offset_rect_y(ach_prev_btn, eh), "<", pal, multi);
	draw_centered_text(list, resources, eff_small, offset_rect_y(ach_page_rect, eh),
					   "PAGE " + std::to_string(safe_page + 1) + " / " + std::to_string(pages),
					   pal.text);
	draw_button(list, resources, mono_font, offset_rect_y(ach_next_btn, eh), ">", pal, multi);
}

void ProfileState::draw(labrador::Renderer& renderer) const
{
	renderer.set_view_count(1);
	labrador::DrawList list = renderer.view(0);
	if (!list.valid())
	{
		return;
	}
	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	const PaletteColours pal = this->session_->effective_palette();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const labrador::FontHandle eff_small = route_accessible_font(small_font);
	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	list.set_viewport(this->viewport_);
	list.set_camera(this->camera_);
	list.set_filter(labrador::TextureFilter::point);
	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), pal.bg);

	draw_panel(list, header_rect, pal.accent, pal.panel, 2.0f);
	draw_foil_shimmer(list, header_rect, this->anim_time_, save.reduce_motion);
	draw_centered_text(list, resources, title_font,
					   labrador::RectangleF(16.0f, 11.0f, 256.0f, 30.0f), "DUELIST PROFILE",
					   pal.accent);

	// Tab bar: STATS / MEDALS / STYLE
	draw_button(list, resources, small_font, tab_stats_btn, "STATS", pal, true,
				this->active_tab_ == Tab::stats, false);
	draw_button(list, resources, small_font, tab_ach_btn, "MEDALS", pal, true,
				this->active_tab_ == Tab::achievements, false);
	draw_button(list, resources, small_font, tab_style_btn, "STYLE", pal, true,
				this->active_tab_ == Tab::style, false);

	if (this->active_tab_ == Tab::stats)
	{
		// Stats card (14 rows x 16px)
		draw_panel(list, stats_box, pal.border, pal.panel, 1.5f);

		const int total_games = save.wins + save.losses + save.draws;
		const int win_pct =
			total_games > 0 ? static_cast<int>(std::lround(100.0 * static_cast<double>(save.wins) /
														   static_cast<double>(total_games)))
							: 0;
		const int owned_u = world::collection_unique_owned(save, pack);
		const int total_u = std::max(1, world::collection_total_unique(pack));
		int solved_puzzles = 0;
		for (const auto& p : pack.puzzles)
		{
			if (world::is_puzzle_solved(save, p.id))
			{
				++solved_puzzles;
			}
		}

		auto draw_row = [&](int row, const std::string& label, const std::string& val,
							const labrador::Colour& col)
		{
			const float y = stats_box.y + 5.0f + static_cast<float>(row) * 16.0f;
			const labrador::Vector2F sz =
				measure_ui_text(resources, eff_small, val, this->camera_.scale);
			const float max_label_w = std::max(0.0f, stats_box.width - 28.0f - sz.x);
			draw_ui_text(
				list, eff_small,
				truncate_text(resources, eff_small, label, max_label_w, this->camera_.scale),
				labrador::Vector2F(stats_box.x + 12.0f, y), pal.text_muted);
			draw_ui_text(
				list, eff_small, val,
				labrador::Vector2F(std::floor(stats_box.x + stats_box.width - 12.0f - sz.x), y),
				col);
		};

		draw_row(0, "Record",
				 std::to_string(save.wins) + "W " + std::to_string(save.losses) + "L " +
					 std::to_string(save.draws) + "D",
				 pal.text);
		draw_row(1, "Win Rate", std::to_string(win_pct) + "%", pal.success);
		draw_row(2, "Streak / Best",
				 std::to_string(save.current_win_streak) + " / " +
					 std::to_string(save.best_win_streak),
				 pal.accent);
		draw_row(3, "Cup Trophies",
				 std::to_string(save.tournaments_won) + " (Best R" +
					 std::to_string(save.best_tournament_round) + ")",
				 pal.accent);
		draw_row(4, "Modifier Cups Won", std::to_string(save.modifier_cups_won), pal.accent);
		draw_row(5, "Rematch * Wins", std::to_string(save.rematch_defeated_npc_ids.size()),
				 pal.accent);
		draw_row(
			6, "Puzzles Solved",
			std::to_string(solved_puzzles) + " / " + std::to_string(pack.puzzles.size()),
			(pack.puzzles.size() > 0 && solved_puzzles == static_cast<int>(pack.puzzles.size()))
				? pal.accent
				: pal.success);
		draw_row(7, "Limited Runs", std::to_string(save.limited_runs_completed), pal.text);
		draw_row(8, "Limited Trophies", std::to_string(save.limited_trophies), pal.accent);
		draw_row(9, "Best Limited Wins", std::to_string(save.best_limited_wins), pal.success);
		draw_row(10, "Bounties Completed", std::to_string(save.bounties_completed), pal.success);
		draw_row(11, "Skirmishes Played", std::to_string(save.skirmishes_played), pal.text);
		draw_row(12, "Total Damage", std::to_string(save.total_damage_dealt), pal.danger);
		draw_row(13, "Spells / Summons",
				 std::to_string(save.total_spells_cast) + " / " +
					 std::to_string(save.total_creatures_summoned),
				 pal.mana_colors[1]);

		// Collection progress bar
		draw_panel(list, col_box, pal.border, pal.panel, 1.5f);
		const std::string col_label = "COLLECTION: " + std::to_string(owned_u) + " / " +
									  std::to_string(total_u) + " (" +
									  std::to_string((owned_u * 100) / total_u) + "%)";
		draw_ui_text(list, eff_small,
					 truncate_text(resources, eff_small, col_label, col_box.width - 24.0f,
								   this->camera_.scale),
					 labrador::Vector2F(col_box.x + 12.0f, col_box.y + 5.0f), pal.text);
		const labrador::RectangleF bar_bg(col_box.x + 12.0f, col_box.y + 20.0f,
										  col_box.width - 24.0f, 12.0f);
		draw_panel(list, bar_bg, pal.border, pal.bg, 1.0f);
		const float fill_w =
			(bar_bg.width - 4.0f) *
			std::clamp(static_cast<float>(owned_u) / static_cast<float>(total_u), 0.0f, 1.0f);
		if (fill_w > 0.0f)
		{
			list.draw_rect(labrador::RectangleF(bar_bg.x + 2.0f, bar_bg.y + 2.0f, fill_w,
												bar_bg.height - 4.0f),
						   pal.success);
		}

		// Badge showcase
		draw_panel(list, badge_box, pal.border, pal.panel, 1.5f);
		draw_ui_text(list, eff_small, "BADGE CASE",
					 labrador::Vector2F(badge_box.x + 12.0f, badge_box.y + 4.0f), pal.accent);
		const std::size_t badge_pages = this->badge_total_pages();
		const std::size_t safe_badge_page = std::min(this->badge_page_, badge_pages - 1);
		if (badge_pages > 1)
		{
			draw_button(list, resources, small_font, badge_prev_btn, "<", pal, true);
			draw_centered_text(
				list, resources, small_font, badge_page_rect,
				std::to_string(safe_badge_page + 1) + "/" + std::to_string(badge_pages), pal.text);
			draw_button(list, resources, small_font, badge_next_btn, ">", pal, true);
		}
		if (pack.clubs.empty())
		{
			draw_centered_text(list, resources, eff_small,
							   labrador::RectangleF(badge_box.x + 12.0f, badge_box.y + 20.0f,
													badge_box.width - 24.0f, 60.0f),
							   "No clubs in this pack.", pal.text_muted);
		}
		else
		{
			const int cols = 3;
			const std::size_t badge_start = safe_badge_page * badges_per_page;
			const std::size_t badge_end =
				std::min(pack.clubs.size(), badge_start + badges_per_page);
			for (std::size_t i = badge_start; i < badge_end; ++i)
			{
				const auto& club = pack.clubs[i];
				const std::size_t slot = i - badge_start;
				const int col = static_cast<int>(slot) % cols;
				const int row = static_cast<int>(slot) / cols;
				const labrador::RectangleF br(badge_box.x + 14.0f + static_cast<float>(col) * 82.0f,
											  badge_box.y + 20.0f + static_cast<float>(row) * 32.0f,
											  28.0f, 28.0f);
				const bool earned = world::has_club_badge(save, club.id);
				const bool unlocked = world::is_club_unlocked(save, pack, club.id);
				const bool locked = !earned && !unlocked;
				const std::string_view badge_key = !club.badge_art.empty()
													   ? std::string_view(club.badge_art)
													   : std::string_view(club.id);
				draw_badge_box(list, resources, small_font, &this->session_->assets, badge_key, br,
							   pal, earned, locked);
				draw_ui_text(list, eff_small,
							 truncate_text(resources, eff_small, club.badge_name, 48.0f,
										   this->camera_.scale),
							 labrador::Vector2F(br.x + 31.0f, br.y + 8.0f),
							 earned ? pal.success : pal.text_muted);
			}
		}
	}
	else if (this->active_tab_ == Tab::achievements)
	{
		const std::vector<world::AchievementDef> catalog =
			world::merged_achievements(pack.pack_achievements);
		int unlocked_count = 0;
		for (const world::AchievementDef& def : catalog)
		{
			if (is_achievement_unlocked(save, def.id))
			{
				++unlocked_count;
			}
		}

		draw_panel(list, ach_header_rect, pal.accent, pal.panel_alt, 1.5f);
		const std::string header_str =
			std::to_string(unlocked_count) + " / " + std::to_string(catalog.size()) + " UNLOCKED";
		draw_centered_text(list, resources, eff_small, ach_header_rect, header_str,
						   unlocked_count == static_cast<int>(catalog.size()) && !catalog.empty()
							   ? pal.success
							   : pal.accent);

		const std::size_t pages = this->ach_total_pages();
		const std::size_t safe_page = std::min(this->ach_page_, pages - 1);
		const std::size_t start = safe_page * ach_per_page;

		for (std::size_t slot = 0; slot < ach_per_page; ++slot)
		{
			const std::size_t idx = start + slot;
			if (idx >= catalog.size())
			{
				break;
			}
			const world::AchievementDef& def = catalog[idx];
			const bool unlocked = is_achievement_unlocked(save, def.id);
			const labrador::RectangleF card = ach_card_rect(slot);
			const labrador::Colour border = unlocked ? pal.success : pal.border;
			const labrador::Colour fill = unlocked ? pal.panel_alt : pal.panel;

			draw_panel(list, card, border, fill, unlocked ? 1.5f : 1.0f);
			list.draw_rect(
				labrador::RectangleF(card.x + 2.0f, card.y + 2.0f, 3.0f, card.height - 4.0f),
				unlocked ? pal.success : pal.border);

			// Row 1: status badge + achievement name
			const labrador::RectangleF status_badge(card.x + 9.0f, card.y + 6.0f, 44.0f, 15.0f);
			draw_panel(list, status_badge, unlocked ? pal.success : pal.border, pal.bg, 1.0f);
			if (unlocked)
			{
				draw_checkmark(list,
							   labrador::Vector2F(status_badge.x + 4.0f, status_badge.y + 4.0f),
							   pal.success);
				draw_centered_text(list, resources, small_font,
								   labrador::RectangleF(status_badge.x + 12.0f, status_badge.y,
														status_badge.width - 14.0f,
														status_badge.height),
								   "DONE", pal.success);
			}
			else
			{
				draw_centered_text(list, resources, small_font, status_badge, "LOCK",
								   pal.text_muted);
			}

			draw_ui_text(list, eff_small,
						 truncate_text(resources, eff_small, def.name, 146.0f, this->camera_.scale),
						 labrador::Vector2F(card.x + 58.0f, card.y + 7.0f),
						 unlocked ? pal.accent : pal.text);

			// Reward pill top-right
			const std::string reward_text = "+" + std::to_string(std::max(0, def.reward_currency));
			const labrador::RectangleF reward_pill(card.x + card.width - 54.0f, card.y + 6.0f,
												   46.0f, 15.0f);
			draw_panel(list, reward_pill, unlocked ? pal.success : pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, reward_pill,
							   truncate_text(resources, small_font, reward_text,
											 reward_pill.width - 6.0f, this->camera_.scale),
							   unlocked ? pal.success : pal.accent);

			// Row 2: wrapped description (up to 2 lines)
			const std::string wrapped = wrap_utf8_text(resources, eff_small, def.description,
													   card.width - 20.0f, this->camera_.scale);
			draw_ui_text(list, eff_small, wrapped,
						 labrador::Vector2F(card.x + 10.0f, card.y + 25.0f),
						 unlocked ? pal.text : pal.text_muted);
		}

		const bool multi = pages > 1;
		draw_button(list, resources, mono_font, offset_rect_y(ach_prev_btn, eh), "<", pal, multi);
		draw_centered_text(list, resources, eff_small, offset_rect_y(ach_page_rect, eh),
						   "PAGE " + std::to_string(safe_page + 1) + " / " + std::to_string(pages),
						   pal.text);
		draw_button(list, resources, mono_font, offset_rect_y(ach_next_btn, eh), ">", pal, multi);
	}
	else
	{
		this->draw_style_tab(list, resources, eh);
	}

	draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", pal);
	draw_button(list, resources, mono_font, offset_rect_y(replays_btn, eh), "REPLAYS", pal, true,
				false, true);

	if (this->session_->last_ui_input().show_focus_ring() && !this->inspected_card_id_.has_value())
	{
		labrador::RectangleF target = offset_rect_y(back_btn, eh);
		if (this->focus_index_ == 0)
		{
			target = tab_stats_btn;
		}
		else if (this->focus_index_ == 1)
		{
			target = tab_ach_btn;
		}
		else if (this->focus_index_ == 2)
		{
			target = tab_style_btn;
		}
		else if (this->active_tab_ == Tab::style)
		{
			const std::vector<StyleItem> items = this->build_style_items();
			const std::size_t pages = this->style_total_pages(items.size());
			const std::size_t safe_page = std::min(this->style_page_, pages - 1);
			const std::size_t start = safe_page * style_per_page;
			const std::size_t visible = std::min(
				style_per_page, items.size() > start ? (items.size() - start) : std::size_t{0});
			const bool has_pages = pages > 1;
			const std::size_t row_start_idx = 8;
			const std::size_t prev_idx = row_start_idx + visible;
			const std::size_t next_idx = prev_idx + 1;
			const std::size_t back_idx = has_pages ? (next_idx + 1) : (row_start_idx + visible);

			if (this->focus_index_ >= 3 && this->focus_index_ <= 6)
			{
				target = style_subtab_rect(this->focus_index_ - 3);
			}
			else if (this->focus_index_ == 7)
			{
				target = style_action_btn;
			}
			else if (this->focus_index_ >= row_start_idx &&
					 this->focus_index_ < row_start_idx + visible)
			{
				target = style_row_rect(this->focus_index_ - row_start_idx);
			}
			else if (has_pages && this->focus_index_ == prev_idx)
			{
				target = offset_rect_y(ach_prev_btn, eh);
			}
			else if (has_pages && this->focus_index_ == next_idx)
			{
				target = offset_rect_y(ach_next_btn, eh);
			}
			else if (this->focus_index_ == back_idx)
			{
				target = offset_rect_y(back_btn, eh);
			}
			else if (this->focus_index_ > back_idx)
			{
				target = offset_rect_y(replays_btn, eh);
			}
		}
		else if (this->active_tab_ == Tab::stats)
		{
			const bool has_badge_pages = this->badge_total_pages() > 1;
			const std::size_t back_idx = has_badge_pages ? 5 : 3;
			if (has_badge_pages && this->focus_index_ == 3)
			{
				target = badge_prev_btn;
			}
			else if (has_badge_pages && this->focus_index_ == 4)
			{
				target = badge_next_btn;
			}
			else if (this->focus_index_ == back_idx)
			{
				target = offset_rect_y(back_btn, eh);
			}
			else if (this->focus_index_ > back_idx)
			{
				target = offset_rect_y(replays_btn, eh);
			}
		}
		else
		{
			const bool has_ach_pages = this->ach_total_pages() > 1;
			const std::size_t back_idx = has_ach_pages ? 5 : 3;
			if (has_ach_pages && this->focus_index_ == 3)
			{
				target = offset_rect_y(ach_prev_btn, eh);
			}
			else if (has_ach_pages && this->focus_index_ == 4)
			{
				target = offset_rect_y(ach_next_btn, eh);
			}
			else if (this->focus_index_ == back_idx)
			{
				target = offset_rect_y(back_btn, eh);
			}
			else if (this->focus_index_ > back_idx)
			{
				target = offset_rect_y(replays_btn, eh);
			}
		}
		const float focus_pulse = save.reduce_motion ? 0.0f : this->anim_time_;
		draw_focus_ring(list, target, pal, focus_pulse);
	}

	// Foil card inspector overlay
	if (this->inspected_card_id_.has_value())
	{
		const rules::CardDef* card = world::find_card(pack, *this->inspected_card_id_);
		if (card != nullptr)
		{
			draw_card_inspector_overlay(list, resources, title_font, mono_font, small_font, *card,
										nullptr, this->wrapped_rules_, this->wrapped_flavor_, pal,
										true, "Drag/Up-Down scroll | R/Y tips | Tap close",
										&this->session_->assets, {}, nullptr, nullptr, {},
										this->view_height_, this->inspector_scroll_,
										this->inspector_show_reminders_, false, 0.0f,
										save.reduce_motion, labrador::Vector2F::zero,
										this->inspector_showing_back_);
			const float frame_y = 76.0f + std::floor(eh * 0.5f);
			draw_foil_shimmer(list, labrador::RectangleF(16.0f, frame_y, 256.0f, 326.0f),
							  this->anim_time_, save.reduce_motion);
			draw_button(list, resources, small_font, inspector_rem_btn,
						this->inspector_show_reminders_ ? "TIPS: ON" : "TIPS: OFF", pal, true,
						this->inspector_show_reminders_, false);
		}
	}
}
} // namespace manaclub::game
