#include "game/states/card_gallery_state.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/audio_manager.h"
#include "game/card_renderer.h"
#include "world/campaign.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		const labrador::RectangleF header_panel(12.0f, 6.0f, 264.0f, 42.0f);
		const labrador::RectangleF header_title_rect(12.0f, 9.0f, 264.0f, 18.0f);
		const labrador::RectangleF header_sub_rect(18.0f, 29.0f, 252.0f, 13.0f);

		const labrador::RectangleF filter_all_btn(16.0f, 52.0f, 82.0f, 20.0f);
		const labrador::RectangleF filter_owned_btn(103.0f, 52.0f, 82.0f, 20.0f);
		const labrador::RectangleF filter_missing_btn(190.0f, 52.0f, 82.0f, 20.0f);

		const labrador::RectangleF card_frame_rect(16.0f, 76.0f, 256.0f, 326.0f);
		const labrador::RectangleF owned_badge_rect(24.0f, 408.0f, 240.0f, 22.0f);
		const labrador::RectangleF counter_rect(12.0f, 434.0f, 264.0f, 18.0f);

		const labrador::RectangleF prev_btn(16.0f, 458.0f, 78.0f, 38.0f);
		const labrador::RectangleF back_btn(105.0f, 458.0f, 78.0f, 38.0f);
		const labrador::RectangleF next_btn(194.0f, 458.0f, 78.0f, 38.0f);
	}

	CardGalleryState::CardGalleryState(std::shared_ptr<GameSession> session)
		: session_(std::move(session))
	{
	}

	void CardGalleryState::init()
	{
		if (this->session_ == nullptr || this->session_->app == nullptr)
		{
			return;
		}
		this->filter_ = GalleryFilter::all;
		this->filtered_pos_ = 0;
		this->focus_zone_ = 1;
		this->focus_col_ = 2;
		this->focus_pulse_ = 0.0f;
		this->session_->stop_rumble();
		this->refresh_collection_summary();
		this->rebuild_filtered_list();
		this->refresh_view();
	}

	void CardGalleryState::refresh_view()
	{
		if (this->session_ == nullptr || this->session_->app == nullptr)
		{
			return;
		}
		const labrador::Vector2F resolution =
			this->session_->app->resolution_manager()->resolution_vec();
		const PortraitView view = compute_portrait_view(resolution);
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void CardGalleryState::refresh_collection_summary()
	{
		if (this->session_ == nullptr || this->session_->app == nullptr)
		{
			return;
		}
		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		const int unique_owned = world::collection_unique_owned(save, pack);
		const int total_unique = world::collection_total_unique(pack);
		const int pct = (total_unique > 0)
			? (unique_owned * 100) / total_unique
			: 0;

		this->collection_complete_ = (total_unique > 0 && unique_owned >= total_unique);
		this->collection_line_ =
			"Owned: " + std::to_string(unique_owned) +
			"/" + std::to_string(total_unique) +
			" (" + std::to_string(pct) + "%)";

		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const float stats_w = resources.measure_text(
			this->session_->small_font, this->collection_line_).x;
		const float max_name_w = std::max(40.0f, header_sub_rect.width - stats_w - 8.0f);
		this->pack_name_line_ = truncate_text(
			resources, this->session_->small_font, pack.display_name, max_name_w);
	}

	void CardGalleryState::set_filter(GalleryFilter filter)
	{
		if (this->filter_ == filter)
		{
			return;
		}
		this->filter_ = filter;
		if (this->session_ != nullptr)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		this->refresh_collection_summary();
		this->rebuild_filtered_list();
	}

	void CardGalleryState::rebuild_filtered_list()
	{
		this->filtered_indices_.clear();
		this->filtered_pos_ = 0;

		if (this->session_ == nullptr)
		{
			this->update_cached_card_text();
			return;
		}

		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		this->filtered_indices_.reserve(pack.cards.size());

		for (std::size_t i = 0; i < pack.cards.size(); ++i)
		{
			const rules::CardDef& card = pack.cards[i];
			if (card.is_token)
			{
				continue;
			}
			if (this->filter_ == GalleryFilter::all)
			{
				this->filtered_indices_.push_back(i);
				continue;
			}
			if (world::is_unlimited_land(card))
			{
				continue;
			}
			const int owned = world::owned_card_count(save, pack, card.id);
			if (this->filter_ == GalleryFilter::owned && owned > 0)
			{
				this->filtered_indices_.push_back(i);
			}
			else if (this->filter_ == GalleryFilter::missing && owned == 0)
			{
				this->filtered_indices_.push_back(i);
			}
		}

		this->update_cached_card_text();
	}

	void CardGalleryState::step_card(int delta)
	{
		if (this->filtered_indices_.size() <= 1 || delta == 0)
		{
			return;
		}
		const int count = static_cast<int>(this->filtered_indices_.size());
		int next = (static_cast<int>(this->filtered_pos_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->filtered_pos_ = static_cast<std::size_t>(next);
		if (this->session_ != nullptr)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		this->update_cached_card_text();
	}

	void CardGalleryState::update_cached_card_text()
	{
		if (this->session_ == nullptr ||
			this->session_->app == nullptr ||
			this->filtered_indices_.empty())
		{
			this->counter_line_ = "0 / 0";
			this->owned_badge_text_.clear();
			this->current_is_land_ = false;
			this->current_owned_count_ = 0;
			this->wrapped_rules_.clear();
			this->wrapped_flavor_.clear();
			return;
		}

		const world::PackData& pack = this->session_->pack;
		const world::CampaignSave& save = this->session_->save;
		const std::size_t card_idx = this->filtered_indices_[this->filtered_pos_];
		const rules::CardDef& card = pack.cards[card_idx];

		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->wrapped_rules_ = resources->wrap_text(
			this->session_->mono_font, card.rules_text, 218.0f);
		this->wrapped_flavor_ = resources->wrap_text(
			this->session_->small_font, card.flavor_text, 218.0f);

		this->counter_line_ =
			"Card " + std::to_string(this->filtered_pos_ + 1) +
			" / " + std::to_string(this->filtered_indices_.size());

		this->current_is_land_ = world::is_unlimited_land(card);
		if (this->current_is_land_)
		{
			this->current_owned_count_ = 0;
			this->owned_badge_text_ = "Basic Land (Unlimited)";
		}
		else
		{
			this->current_owned_count_ = world::owned_card_count(save, pack, card.id);
			if (this->current_owned_count_ > 0)
			{
				const int max_copies = std::max(1, pack.max_copies_per_card);
				this->owned_badge_text_ =
					"Owned: " + std::to_string(this->current_owned_count_) +
					" / " + std::to_string(max_copies);
			}
			else
			{
				this->owned_badge_text_ = "Unowned";
			}
		}
	}

	void CardGalleryState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->focus_pulse_ += dt;

		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->session_->app->mouse(), *this->session_->app->touch(),
			this->camera_, this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		bool back_requested = ui.is_pressed(UiNavAction::cancel);
		int delta = 0;

		if (ui.is_pressed(UiNavAction::tab_prev) || ui.is_pressed(UiNavAction::tab_next))
		{
			const int step = ui.is_pressed(UiNavAction::tab_next) ? 1 : -1;
			const int next_f = (static_cast<int>(this->filter_) + step + 3) % 3;
			this->set_filter(static_cast<GalleryFilter>(next_f));
			return;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_zone_ = (this->focus_zone_ + 2) % 3;
			if (this->focus_zone_ == 0) this->focus_col_ = static_cast<std::size_t>(this->filter_);
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_zone_ = (this->focus_zone_ + 1) % 3;
			if (this->focus_zone_ == 0) this->focus_col_ = static_cast<std::size_t>(this->filter_);
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (this->focus_zone_ == 0)
			{
				const int next_f = (static_cast<int>(this->focus_col_) + lr + 3) % 3;
				this->focus_col_ = static_cast<std::size_t>(next_f);
				this->set_filter(static_cast<GalleryFilter>(next_f));
				return;
			}
			else if (this->focus_zone_ == 2)
			{
				this->focus_col_ = static_cast<std::size_t>((static_cast<int>(this->focus_col_) + lr + 3) % 3);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			else
			{
				delta += lr;
			}
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->focus_zone_ == 0)
			{
				this->set_filter(static_cast<GalleryFilter>(std::min<std::size_t>(this->focus_col_, 2)));
			}
			else if (this->focus_zone_ == 2)
			{
				if (this->focus_col_ == 0) delta -= 1;
				else if (this->focus_col_ == 1) back_requested = true;
				else delta += 1;
			}
			else
			{
				delta += 1;
			}
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float mid_eh = std::floor(eh * 0.5f);
		if (ptr.tap_released)
		{
			if (contains(offset_rect_y(back_btn, eh), ptr.pos))
			{
				back_requested = true;
			}
			else if (contains(filter_all_btn, ptr.pos))
			{
				this->set_filter(GalleryFilter::all);
			}
			else if (contains(filter_owned_btn, ptr.pos))
			{
				this->set_filter(GalleryFilter::owned);
			}
			else if (contains(filter_missing_btn, ptr.pos))
			{
				this->set_filter(GalleryFilter::missing);
			}
			else if (contains(offset_rect_y(prev_btn, eh), ptr.pos))
			{
				delta -= 1;
			}
			else if (contains(offset_rect_y(next_btn, eh), ptr.pos))
			{
				delta += 1;
			}
			else if (!this->filtered_indices_.empty() && contains(offset_rect_y(card_frame_rect, mid_eh), ptr.pos))
			{
				delta += (ptr.pos.x < logical_width * 0.5f) ? -1 : 1;
			}
		}

		if (back_requested)
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (delta != 0)
		{
			this->step_card(delta);
		}
	}

	void CardGalleryState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void CardGalleryState::draw(labrador::Renderer& renderer) const
	{
		if (this->session_ == nullptr || this->session_->app == nullptr)
		{
			return;
		}
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours& palette = this->session_->palette;
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float mid_eh = std::floor(eh * 0.5f);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);

		// Header: title, active pack name, and collection completion.
		draw_panel(list, header_panel, palette.border, palette.panel);
		draw_centered_text(list, resources, title_font, header_title_rect,
			"CARD GALLERY", palette.accent);

		draw_ui_text(
			list,
			small_font,
			this->pack_name_line_,
			labrador::Vector2F(std::floor(header_sub_rect.x), std::floor(header_sub_rect.y + 2.0f)),
			palette.text_muted);

		const float stats_w = resources.measure_text(small_font, this->collection_line_).x;
		draw_ui_text(
			list,
			small_font,
			this->collection_line_,
			labrador::Vector2F(
				std::floor(header_sub_rect.x + header_sub_rect.width - stats_w),
				std::floor(header_sub_rect.y + 2.0f)),
			this->collection_complete_ ? palette.success : palette.accent);

		// Filter pill row.
		draw_button(list, resources, mono_font, filter_all_btn, "ALL", palette,
			true, this->filter_ == GalleryFilter::all);
		draw_button(list, resources, mono_font, filter_owned_btn, "OWNED", palette,
			true, this->filter_ == GalleryFilter::owned);
		draw_button(list, resources, mono_font, filter_missing_btn, "MISSING", palette,
			true, this->filter_ == GalleryFilter::missing);

		// Active card or friendly empty state.
		if (!this->filtered_indices_.empty())
		{
			const rules::CardDef& card =
				this->session_->pack.cards[this->filtered_indices_[this->filtered_pos_]];
			draw_card_inspector_overlay(
				list,
				resources,
				title_font,
				mono_font,
				small_font,
				card,
				nullptr,
				this->wrapped_rules_,
				this->wrapped_flavor_,
				palette,
				false,
				"Tap card sides to browse",
				&this->session_->assets,
				{},
				nullptr,
				nullptr,
				{},
				this->view_height_);

			// Prominent owned status badge pill.
			const labrador::RectangleF badge_rect = offset_rect_y(owned_badge_rect, eh);
			if (this->current_is_land_)
			{
				draw_panel(list, badge_rect, palette.accent, palette.panel_alt, 1.5f);
				draw_centered_text(list, resources, mono_font, badge_rect,
					this->owned_badge_text_, palette.accent);
			}
			else if (this->current_owned_count_ > 0)
			{
				draw_panel(list, badge_rect, palette.success, palette.success, 1.5f);
				draw_centered_text(list, resources, mono_font, badge_rect,
					this->owned_badge_text_, contrasting_ink(palette.success));
			}
			else
			{
				draw_panel(list, badge_rect, palette.panel_alt, palette.bg, 1.5f);
				draw_centered_text(list, resources, mono_font, badge_rect,
					this->owned_badge_text_, palette.text_muted);
			}
		}
		else
		{
			const labrador::RectangleF empty_frame = offset_rect_y(card_frame_rect, mid_eh);
			draw_panel(list, empty_frame, palette.border, palette.panel, 2.0f);

			const char* empty_title = "No cards found.";
			const char* empty_sub = "Try switching filters above.";
			if (this->session_->pack.cards.empty())
			{
				empty_title = "No cards in pack.";
				empty_sub = "Add cards to this pack.";
			}
			else if (this->filter_ == GalleryFilter::owned)
			{
				empty_title = "No owned cards yet!";
				empty_sub = "Open boosters or win duels.";
			}
			else if (this->filter_ == GalleryFilter::missing)
			{
				empty_title = "No missing cards!";
				empty_sub = "Every card is collected!";
			}

			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(empty_frame.x + 12.0f, empty_frame.y + 132.0f,
					empty_frame.width - 24.0f, 24.0f),
				empty_title,
				this->filter_ == GalleryFilter::missing ? palette.success : palette.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(empty_frame.x + 12.0f, empty_frame.y + 162.0f,
					empty_frame.width - 24.0f, 18.0f),
				empty_sub, palette.text_muted);
		}

		// Filtered counter line.
		draw_centered_text(list, resources, mono_font, offset_rect_y(counter_rect, eh),
			this->counter_line_, palette.accent);

		// Generous bottom navigation buttons (>= 36px tall).
		const bool can_step = this->filtered_indices_.size() > 1;
		draw_button(list, resources, mono_font, offset_rect_y(prev_btn, eh), "PREV", palette, can_step);
		draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", palette, true, true);
		draw_button(list, resources, mono_font, offset_rect_y(next_btn, eh), "NEXT", palette, can_step);

		if (this->session_->last_ui_input().show_focus_ring())
		{
			labrador::RectangleF target = offset_rect_y(card_frame_rect, mid_eh);
			if (this->focus_zone_ == 0)
			{
				if (this->focus_col_ == 0) target = filter_all_btn;
				else if (this->focus_col_ == 1) target = filter_owned_btn;
				else target = filter_missing_btn;
			}
			else if (this->focus_zone_ == 2)
			{
				if (this->focus_col_ == 0) target = offset_rect_y(prev_btn, eh);
				else if (this->focus_col_ == 1) target = offset_rect_y(back_btn, eh);
				else target = offset_rect_y(next_btn, eh);
			}
			draw_focus_ring(list, target, palette, this->focus_pulse_);
		}
	}
}
