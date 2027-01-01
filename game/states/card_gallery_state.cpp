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
		constexpr std::size_t gallery_rows_per_page = 6;
		constexpr float gallery_row_h = 39.0f;
		constexpr float gallery_row_gap = 2.0f;
		constexpr float gallery_row_x = 16.0f;
		constexpr float gallery_row_w = 256.0f;
		constexpr float gallery_list_start_y = 84.0f;

		const labrador::RectangleF header_panel(12.0f, 6.0f, 264.0f, 42.0f);
		const labrador::RectangleF header_title_rect(12.0f, 9.0f, 264.0f, 18.0f);
		const labrador::RectangleF header_sub_rect(18.0f, 29.0f, 252.0f, 13.0f);

		const labrador::RectangleF filter_all_btn(12.0f, 52.0f, 42.0f, 20.0f);
		const labrador::RectangleF filter_owned_btn(56.0f, 52.0f, 42.0f, 20.0f);
		const labrador::RectangleF filter_missing_btn(100.0f, 52.0f, 44.0f, 20.0f);
		const labrador::RectangleF filter_sheet_btn(148.0f, 52.0f, 66.0f, 20.0f);
		const labrador::RectangleF view_mode_btn(218.0f, 52.0f, 58.0f, 20.0f);

		const labrador::RectangleF card_frame_rect(16.0f, 76.0f, 256.0f, 326.0f);
		const labrador::RectangleF owned_badge_rect(24.0f, 408.0f, 240.0f, 22.0f);
		const labrador::RectangleF counter_rect(12.0f, 434.0f, 264.0f, 18.0f);

		const labrador::RectangleF list_panel_rect(12.0f, 78.0f, 264.0f, 256.0f);
		const labrador::RectangleF jump_panel_rect(12.0f, 344.0f, 264.0f, 80.0f);
		const labrador::RectangleF jump_back5_btn(20.0f, 352.0f, 62.0f, 22.0f);
		const labrador::RectangleF jump_label_rect(86.0f, 352.0f, 116.0f, 22.0f);
		const labrador::RectangleF jump_fwd5_btn(206.0f, 352.0f, 62.0f, 22.0f);
		const labrador::RectangleF jump_track_rect(20.0f, 382.0f, 248.0f, 30.0f);

		const labrador::RectangleF prev_btn(16.0f, 458.0f, 78.0f, 38.0f);
		const labrador::RectangleF back_btn(105.0f, 458.0f, 78.0f, 38.0f);
		const labrador::RectangleF next_btn(194.0f, 458.0f, 78.0f, 38.0f);

		labrador::RectangleF gallery_row_rect(std::size_t visual_index) noexcept
		{
			return labrador::RectangleF(
				gallery_row_x,
				gallery_list_start_y + static_cast<float>(visual_index) * (gallery_row_h + gallery_row_gap),
				gallery_row_w,
				gallery_row_h);
		}

		std::string gallery_filter_label(int extra_active)
		{
			if (extra_active <= 0)
			{
				return "FILT";
			}
			return "FILT(" + std::to_string(extra_active) + ")";
		}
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
		this->view_mode_ = ViewMode::card;
		this->filter_.reset(OwnershipFilter::all);
		this->filter_sheet_.close();
		this->filtered_pos_ = 0;
		this->list_page_ = 0;
		this->list_focus_row_ = 0;
		this->scrubbing_jump_bar_ = false;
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

	CardFilterSheetOptions CardGalleryState::filter_sheet_options() const noexcept
	{
		return CardFilterSheetOptions{
			true,
			OwnershipFilter::all,
			"FILTER GALLERY",
		};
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

	void CardGalleryState::set_ownership_filter(OwnershipFilter ownership)
	{
		if (this->filter_.ownership == ownership)
		{
			return;
		}
		this->filter_.ownership = ownership;
		if (this->session_ != nullptr)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		this->refresh_collection_summary();
		this->rebuild_filtered_list();
	}

	void CardGalleryState::set_view_mode(ViewMode mode)
	{
		if (this->view_mode_ == mode)
		{
			return;
		}
		this->view_mode_ = mode;
		this->scrubbing_jump_bar_ = false;
		if (mode == ViewMode::list)
		{
			this->sync_list_focus_from_pos();
		}
		if (this->session_ != nullptr)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		this->update_cached_card_text();
	}

	void CardGalleryState::open_filter_sheet()
	{
		if (this->session_ == nullptr)
		{
			return;
		}
		this->scrubbing_jump_bar_ = false;
		this->filter_sheet_.open(this->session_->pack, this->filter_sheet_options());
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void CardGalleryState::rebuild_filtered_list()
	{
		this->filtered_indices_.clear();
		this->filtered_pos_ = 0;
		this->list_page_ = 0;
		this->list_focus_row_ = 0;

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
			if (this->filter_.ownership != OwnershipFilter::all)
			{
				if (world::is_unlimited_land(card))
				{
					continue;
				}
				const int owned = world::owned_card_count(save, pack, card.id);
				if (this->filter_.ownership == OwnershipFilter::owned && owned == 0)
				{
					continue;
				}
				if (this->filter_.ownership == OwnershipFilter::missing && owned > 0)
				{
					continue;
				}
			}
			if (!card_matches_facets(card, this->filter_))
			{
				continue;
			}
			this->filtered_indices_.push_back(i);
		}

		this->update_cached_card_text();
	}

	std::size_t CardGalleryState::list_page_count() const noexcept
	{
		if (this->filtered_indices_.empty())
		{
			return 1;
		}
		return (this->filtered_indices_.size() + gallery_rows_per_page - 1) / gallery_rows_per_page;
	}

	std::size_t CardGalleryState::current_list_page() const noexcept
	{
		const std::size_t pages = this->list_page_count();
		return std::min(this->list_page_, pages - 1);
	}

	void CardGalleryState::sync_list_focus_from_pos() noexcept
	{
		if (this->filtered_indices_.empty())
		{
			this->list_page_ = 0;
			this->list_focus_row_ = 0;
			return;
		}
		this->list_page_ = this->filtered_pos_ / gallery_rows_per_page;
		this->list_focus_row_ = this->filtered_pos_ % gallery_rows_per_page;
	}

	void CardGalleryState::step_list_page(int delta)
	{
		const std::size_t pages = this->list_page_count();
		if (pages <= 1 || delta == 0)
		{
			return;
		}
		const int next = std::clamp(
			static_cast<int>(this->current_list_page()) + delta,
			0,
			static_cast<int>(pages - 1));
		if (static_cast<std::size_t>(next) != this->list_page_)
		{
			this->list_page_ = static_cast<std::size_t>(next);
			const std::size_t start = this->list_page_ * gallery_rows_per_page;
			const std::size_t vis = (this->filtered_indices_.size() > start)
				? std::min(gallery_rows_per_page, this->filtered_indices_.size() - start)
				: 0;
			if (vis > 0 && this->list_focus_row_ >= vis)
			{
				this->list_focus_row_ = vis - 1;
			}
			if (this->session_ != nullptr)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.7f);
			}
			this->update_cached_card_text();
		}
	}

	void CardGalleryState::jump_list_to_page(std::size_t page)
	{
		const std::size_t pages = this->list_page_count();
		const std::size_t clamped = std::min(page, pages - 1);
		if (clamped == this->list_page_)
		{
			return;
		}
		this->list_page_ = clamped;
		const std::size_t start = this->list_page_ * gallery_rows_per_page;
		if (start < this->filtered_indices_.size())
		{
			this->list_focus_row_ = 0;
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
		this->sync_list_focus_from_pos();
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
			this->counter_line_ = (this->view_mode_ == ViewMode::list)
				? "Page 0 / 0 (0 cards)"
				: "0 / 0";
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
		this->wrapped_rules_ = wrap_utf8_text(
			*resources, route_accessible_font(this->session_->mono_font),
			card.rules_text, 218.0f, this->camera_.scale);
		this->wrapped_flavor_ = wrap_utf8_text(
			*resources, route_accessible_font(this->session_->small_font),
			card.flavor_text, 218.0f, this->camera_.scale);

		if (this->view_mode_ == ViewMode::list)
		{
			const std::size_t pages = this->list_page_count();
			const std::size_t cur_p = this->current_list_page();
			this->counter_line_ =
				"Page " + std::to_string(cur_p + 1) +
				" / " + std::to_string(pages) +
				"  (" + std::to_string(this->filtered_indices_.size()) + ")";
		}
		else
		{
			this->counter_line_ =
				"Card " + std::to_string(this->filtered_pos_ + 1) +
				" / " + std::to_string(this->filtered_indices_.size());
		}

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
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released || ptr.right_pressed;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const float mid_eh = std::floor(eh * 0.5f);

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
			const FilterSheetAction nav_act = this->filter_sheet_.handle_nav(
				ui, this->filter_, this->filter_sheet_options());
			if (nav_act == FilterSheetAction::changed)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.75f);
				this->refresh_collection_summary();
				this->rebuild_filtered_list();
				return;
			}
			if (nav_act == FilterSheetAction::closed)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			if (ptr.tap_released)
			{
				const FilterSheetAction tap_act = this->filter_sheet_.handle_tap(
					ptr.pos, this->view_height_, this->filter_, this->filter_sheet_options());
				if (tap_act == FilterSheetAction::changed)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.75f);
					this->refresh_collection_summary();
					this->rebuild_filtered_list();
				}
				else if (tap_act == FilterSheetAction::closed)
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
			}
			return;
		}

		// Live jump-bar scrubbing in LIST mode.
		if (this->view_mode_ == ViewMode::list && this->list_page_count() > 1)
		{
			const labrador::RectangleF track = offset_rect_y(jump_track_rect, eh);
			auto scrub_to = [&](float px)
			{
				const float t = std::clamp((px - track.x) / std::max(1.0f, track.width), 0.0f, 1.0f);
				const std::size_t pages = this->list_page_count();
				const std::size_t target = static_cast<std::size_t>(
					std::lround(t * static_cast<float>(pages - 1)));
				this->jump_list_to_page(target);
			};
			if (ptr.pressed && contains(track, ptr.pos))
			{
				this->scrubbing_jump_bar_ = true;
				scrub_to(ptr.pos.x);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.55f);
				return;
			}
			if (this->scrubbing_jump_bar_)
			{
				if (ptr.held || ptr.dragging)
				{
					scrub_to(ptr.pos.x);
					return;
				}
				if (ptr.released)
				{
					scrub_to(ptr.pos.x);
					this->scrubbing_jump_bar_ = false;
					return;
				}
			}
		}
		else
		{
			this->scrubbing_jump_bar_ = false;
		}

		// Mouse wheel paging / card browsing.
		if (ptr.wheel_delta > 0.0f)
		{
			if (this->view_mode_ == ViewMode::list) this->step_list_page(-1);
			else this->step_card(-1);
		}
		else if (ptr.wheel_delta < 0.0f)
		{
			if (this->view_mode_ == ViewMode::list) this->step_list_page(1);
			else this->step_card(1);
		}

		bool back_requested = ui.is_pressed(UiNavAction::cancel);
		int delta = 0;

		if (ui.is_pressed(UiNavAction::alt_x))
		{
			this->open_filter_sheet();
			return;
		}
		if (ui.is_pressed(UiNavAction::alt_y))
		{
			this->set_view_mode(this->view_mode_ == ViewMode::card ? ViewMode::list : ViewMode::card);
			return;
		}
		if (ui.is_pressed(UiNavAction::tab_prev) || ui.is_pressed(UiNavAction::tab_next))
		{
			const int step = ui.is_pressed(UiNavAction::tab_next) ? 1 : -1;
			const int next_f = (static_cast<int>(this->filter_.ownership) + step + 3) % 3;
			this->set_ownership_filter(static_cast<OwnershipFilter>(next_f));
			return;
		}

		const std::size_t list_start = this->current_list_page() * gallery_rows_per_page;
		const std::size_t list_vis = (this->filtered_indices_.size() > list_start)
			? std::min(gallery_rows_per_page, this->filtered_indices_.size() - list_start)
			: 0;
		if (this->list_focus_row_ >= list_vis)
		{
			this->list_focus_row_ = list_vis > 0 ? (list_vis - 1) : 0;
		}

		if (ui.is_pressed(UiNavAction::up))
		{
			if (this->view_mode_ == ViewMode::list && this->focus_zone_ == 1)
			{
				if (this->list_focus_row_ > 0)
				{
					--this->list_focus_row_;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					return;
				}
				if (this->current_list_page() > 0)
				{
					this->step_list_page(-1);
					this->list_focus_row_ = gallery_rows_per_page - 1;
					return;
				}
			}
			this->focus_zone_ = (this->focus_zone_ + 2) % 3;
			if (this->focus_zone_ == 0 && this->focus_col_ > 4)
			{
				this->focus_col_ = static_cast<std::size_t>(this->filter_.ownership);
			}
			if (this->focus_zone_ == 2 && this->focus_col_ > 2)
			{
				this->focus_col_ = 2;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			if (this->view_mode_ == ViewMode::list && this->focus_zone_ == 1)
			{
				if (this->list_focus_row_ + 1 < list_vis)
				{
					++this->list_focus_row_;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					return;
				}
				if (this->current_list_page() + 1 < this->list_page_count())
				{
					this->step_list_page(1);
					this->list_focus_row_ = 0;
					return;
				}
			}
			this->focus_zone_ = (this->focus_zone_ + 1) % 3;
			if (this->focus_zone_ == 0 && this->focus_col_ > 4)
			{
				this->focus_col_ = static_cast<std::size_t>(this->filter_.ownership);
			}
			if (this->focus_zone_ == 2 && this->focus_col_ > 2)
			{
				this->focus_col_ = 2;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (this->focus_zone_ == 0)
			{
				this->focus_col_ = static_cast<std::size_t>(
					(static_cast<int>(this->focus_col_) + lr + 5) % 5);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (this->focus_zone_ == 2)
			{
				this->focus_col_ = static_cast<std::size_t>(
					(static_cast<int>(this->focus_col_) + lr + 3) % 3);
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			delta += lr;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->focus_zone_ == 0)
			{
				if (this->focus_col_ <= 2)
				{
					this->set_ownership_filter(static_cast<OwnershipFilter>(this->focus_col_));
				}
				else if (this->focus_col_ == 3)
				{
					this->open_filter_sheet();
				}
				else
				{
					this->set_view_mode(this->view_mode_ == ViewMode::card ? ViewMode::list : ViewMode::card);
				}
				return;
			}
			if (this->focus_zone_ == 2)
			{
				if (this->focus_col_ == 0) delta -= 1;
				else if (this->focus_col_ == 1) back_requested = true;
				else delta += 1;
			}
			else if (this->view_mode_ == ViewMode::list)
			{
				if (this->list_focus_row_ < list_vis)
				{
					this->filtered_pos_ = list_start + this->list_focus_row_;
					this->set_view_mode(ViewMode::card);
				}
				return;
			}
			else
			{
				delta += 1;
			}
		}

		if (ptr.tap_released)
		{
			if (contains(offset_rect_y(back_btn, eh), ptr.pos))
			{
				back_requested = true;
			}
			else if (contains(filter_all_btn, ptr.pos))
			{
				this->set_ownership_filter(OwnershipFilter::all);
			}
			else if (contains(filter_owned_btn, ptr.pos))
			{
				this->set_ownership_filter(OwnershipFilter::owned);
			}
			else if (contains(filter_missing_btn, ptr.pos))
			{
				this->set_ownership_filter(OwnershipFilter::missing);
			}
			else if (contains(filter_sheet_btn, ptr.pos))
			{
				this->open_filter_sheet();
			}
			else if (contains(view_mode_btn, ptr.pos))
			{
				this->set_view_mode(this->view_mode_ == ViewMode::card ? ViewMode::list : ViewMode::card);
			}
			else if (contains(offset_rect_y(prev_btn, eh), ptr.pos))
			{
				delta -= 1;
			}
			else if (contains(offset_rect_y(next_btn, eh), ptr.pos))
			{
				delta += 1;
			}
			else if (this->view_mode_ == ViewMode::list)
			{
				if (contains(offset_rect_y(jump_back5_btn, eh), ptr.pos))
				{
					this->step_list_page(-5);
				}
				else if (contains(offset_rect_y(jump_fwd5_btn, eh), ptr.pos))
				{
					this->step_list_page(5);
				}
				else if (contains(list_panel_rect, ptr.pos))
				{
					for (std::size_t r = 0; r < list_vis; ++r)
					{
						if (contains(gallery_row_rect(r), ptr.pos))
						{
							this->filtered_pos_ = list_start + r;
							this->set_view_mode(ViewMode::card);
							return;
						}
					}
				}
			}
			else if (!this->filtered_indices_.empty() &&
				contains(offset_rect_y(card_frame_rect, mid_eh), ptr.pos))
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
			if (this->view_mode_ == ViewMode::list)
			{
				this->step_list_page(delta);
			}
			else
			{
				this->step_card(delta);
			}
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

		// Filter & LIST/CARD mode bar.
		const int extra_filters = this->filter_.active_count(OwnershipFilter::all, false);
		draw_button(list, resources, small_font, filter_all_btn, "ALL", palette,
			true, this->filter_.ownership == OwnershipFilter::all);
		draw_button(list, resources, small_font, filter_owned_btn, "OWN", palette,
			true, this->filter_.ownership == OwnershipFilter::owned);
		draw_button(list, resources, small_font, filter_missing_btn, "MISS", palette,
			true, this->filter_.ownership == OwnershipFilter::missing);
		draw_button(list, resources, small_font, filter_sheet_btn,
			gallery_filter_label(extra_filters), palette,
			true, extra_filters > 0);
		draw_button(list, resources, small_font, view_mode_btn,
			this->view_mode_ == ViewMode::list ? "CARD" : "LIST", palette,
			true, this->view_mode_ == ViewMode::list,
			this->view_mode_ == ViewMode::list);

		if (this->view_mode_ == ViewMode::list)
		{
			draw_panel(list, list_panel_rect, palette.border, palette.panel_alt, 1.5f);
			if (this->filtered_indices_.empty())
			{
				const char* msg = (extra_filters > 0)
					? "No cards match filters."
					: "No cards found.";
				draw_centered_text(list, resources, mono_font, list_panel_rect,
					msg, palette.text_muted);
			}
			else
			{
				const std::size_t cur_page = this->current_list_page();
				const std::size_t start = cur_page * gallery_rows_per_page;
				const std::size_t end = std::min(start + gallery_rows_per_page, this->filtered_indices_.size());
				for (std::size_t i = start; i < end; ++i)
				{
					const rules::CardDef& card = this->session_->pack.cards[this->filtered_indices_[i]];
					const labrador::RectangleF row = gallery_row_rect(i - start);
					const bool is_current = (i == this->filtered_pos_);
					draw_panel(list, row,
						is_current ? palette.accent : palette.border,
						is_current ? palette.panel_alt : palette.panel,
						is_current ? 1.5f : 1.0f);

					const labrador::Colour accent = card_accent_colour(card, palette);
					list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 5.0f, 24.0f), accent);
					list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 26.0f, 5.0f, 11.0f),
						rarity_colour(card.rarity, palette));

					draw_ui_text(list, mono_font,
						truncate_text(resources, mono_font, card.name, 178.0f),
						labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 4.0f)),
						is_current ? palette.accent : palette.text);
					draw_ui_text(list, small_font, compact_card_meta_text(card),
						labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 23.0f)),
						palette.text_muted);

					if (card.type != rules::CardType::land)
					{
						draw_mana_cost(list, resources, small_font,
							row.x + 188.0f, row.y + 28.0f, card.cost, palette, 4.0f);
					}
					else
					{
						const std::vector<rules::ManaColor> colors = rules::card_mana_colors(card);
						float px = row.x + 183.0f;
						for (auto it = colors.rbegin(); it != colors.rend(); ++it)
						{
							draw_mana_pip(list, resources, small_font,
								labrador::Vector2F(px, row.y + 28.0f),
								palette.mana_colors[rules::color_index(*it)],
								std::string(1, rules::to_char(*it)), 4.0f);
							px -= 9.5f;
						}
					}

					const labrador::RectangleF pill(row.x + 196.0f, row.y + 8.0f, 54.0f, 23.0f);
					const bool is_land = world::is_unlimited_land(card);
					if (is_land)
					{
						draw_panel(list, pill, palette.accent, palette.bg, 1.0f);
						draw_centered_text(list, resources, small_font, pill, "BASIC", palette.accent);
					}
					else
					{
						const int owned = world::owned_card_count(
							this->session_->save, this->session_->pack, card.id);
						if (owned > 0)
						{
							draw_panel(list, pill, palette.success, palette.success.premultiplied(0.22f), 1.0f);
							draw_centered_text(list, resources, small_font, pill,
								"x" + std::to_string(owned), palette.success);
						}
						else
						{
							draw_panel(list, pill, palette.border, palette.bg, 1.0f);
							draw_centered_text(list, resources, small_font, pill,
								"NONE", palette.text_muted);
						}
					}
				}
			}

			// Quick jump scrubber panel for instant navigation across 144+ cards.
			const std::size_t pages = this->list_page_count();
			const std::size_t cur_page = this->current_list_page();
			const std::string jump_txt = "PG " + std::to_string(cur_page + 1) + "/" + std::to_string(pages);
			draw_panel(list, offset_rect_y(jump_panel_rect, eh), palette.border, palette.panel, 1.5f);
			draw_button(list, resources, small_font, offset_rect_y(jump_back5_btn, eh),
				"-5 PG", palette, cur_page > 0);
			draw_centered_text(list, resources, mono_font, offset_rect_y(jump_label_rect, eh),
				jump_txt, palette.accent);
			draw_button(list, resources, small_font, offset_rect_y(jump_fwd5_btn, eh),
				"+5 PG", palette, cur_page + 1 < pages);

			const labrador::RectangleF track = offset_rect_y(jump_track_rect, eh);
			draw_panel(list, track, palette.border, palette.bg, 1.5f);
			const float inner_w = track.width - 6.0f;
			const float progress = (pages > 1)
				? (static_cast<float>(cur_page) / static_cast<float>(pages - 1))
				: 0.0f;
			const float fill_w = std::max(8.0f, std::round(inner_w * progress));
			const float thumb_w = std::max(18.0f, std::floor(inner_w / static_cast<float>(std::max<std::size_t>(1, pages))));
			const float thumb_x = track.x + 3.0f + std::round((inner_w - thumb_w) * progress);
			list.draw_rect(
				labrador::RectangleF(track.x + 3.0f, track.y + 3.0f,
					pages > 1 ? fill_w : inner_w, track.height - 6.0f),
				palette.panel_alt);
			if (pages > 1)
			{
				const std::size_t ticks = std::min<std::size_t>(pages, 25);
				for (std::size_t t = 0; t < ticks; ++t)
				{
					const float tf = (ticks > 1)
						? (static_cast<float>(t) / static_cast<float>(ticks - 1))
						: 0.0f;
					const float tx = track.x + 4.0f + std::round((inner_w - 2.0f) * tf);
					list.draw_rect(
						labrador::RectangleF(tx, track.y + track.height - 8.0f, 1.0f, 4.0f),
						palette.border);
				}
			}
			draw_panel(list,
				labrador::RectangleF(thumb_x, track.y + 3.0f, thumb_w, track.height - 6.0f),
				palette.text, palette.accent, 1.0f);
		}
		else if (!this->filtered_indices_.empty())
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
			else if (extra_filters > 0)
			{
				empty_title = "No cards match filters.";
				empty_sub = "Tap FILT to adjust or reset.";
			}
			else if (this->filter_.ownership == OwnershipFilter::owned)
			{
				empty_title = "No owned cards yet!";
				empty_sub = "Open boosters or win duels.";
			}
			else if (this->filter_.ownership == OwnershipFilter::missing)
			{
				empty_title = "No missing cards!";
				empty_sub = "Every card is collected!";
			}

			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(empty_frame.x + 12.0f, empty_frame.y + 132.0f,
					empty_frame.width - 24.0f, 24.0f),
				empty_title,
				(extra_filters == 0 && this->filter_.ownership == OwnershipFilter::missing)
					? palette.success
					: palette.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(empty_frame.x + 12.0f, empty_frame.y + 162.0f,
					empty_frame.width - 24.0f, 18.0f),
				empty_sub, palette.text_muted);
		}

		// Filtered counter line.
		draw_centered_text(list, resources, mono_font, offset_rect_y(counter_rect, eh),
			this->counter_line_, palette.accent);

		// Generous bottom navigation buttons (>= 36px tall).
		const bool can_step = (this->view_mode_ == ViewMode::list)
			? (this->list_page_count() > 1)
			: (this->filtered_indices_.size() > 1);
		draw_button(list, resources, mono_font, offset_rect_y(prev_btn, eh), "PREV", palette, can_step);
		draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", palette, true, true);
		draw_button(list, resources, mono_font, offset_rect_y(next_btn, eh), "NEXT", palette, can_step);

		if (this->filter_sheet_.is_open())
		{
			this->filter_sheet_.draw(
				list,
				resources,
				mono_font,
				small_font,
				palette,
				this->filter_,
				this->filter_sheet_options(),
				static_cast<int>(this->filtered_indices_.size()),
				this->view_height_,
				this->session_->last_ui_input().show_focus_ring(),
				this->focus_pulse_);
		}
		else if (this->session_->last_ui_input().show_focus_ring())
		{
			labrador::RectangleF target = (this->view_mode_ == ViewMode::list && !this->filtered_indices_.empty())
				? gallery_row_rect(this->list_focus_row_)
				: offset_rect_y(card_frame_rect, mid_eh);
			if (this->focus_zone_ == 0)
			{
				if (this->focus_col_ == 0) target = filter_all_btn;
				else if (this->focus_col_ == 1) target = filter_owned_btn;
				else if (this->focus_col_ == 2) target = filter_missing_btn;
				else if (this->focus_col_ == 3) target = filter_sheet_btn;
				else target = view_mode_btn;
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
