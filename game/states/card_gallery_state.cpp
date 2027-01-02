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

	// Kept file-local because card_gallery_state.h is outside this edit scope;
	// promote to private members on CardGalleryState when headers are editable.
	struct GalleryRuntimeState
	{
		float inspector_scroll = 0.0f;
		bool inspector_dragging = false;
	};

	std::vector<std::pair<const CardGalleryState*, GalleryRuntimeState>>& gallery_runtime_states()
	{
		static std::vector<std::pair<const CardGalleryState*, GalleryRuntimeState>> states;
		return states;
	}

	GalleryRuntimeState& runtime_state(const CardGalleryState* self)
	{
		auto& states = gallery_runtime_states();
		for (auto& entry : states)
		{
			if (entry.first == self)
			{
				return entry.second;
			}
		}
		states.emplace_back(self, GalleryRuntimeState{});
		return states.back().second;
	}

	const GalleryRuntimeState* find_runtime_state(const CardGalleryState* self) noexcept
	{
		const auto& states = gallery_runtime_states();
		for (const auto& entry : states)
		{
			if (entry.first == self)
			{
				return &entry.second;
			}
		}
		return nullptr;
	}

	void erase_runtime_state(const CardGalleryState* self) noexcept
	{
		auto& states = gallery_runtime_states();
		for (std::size_t i = 0; i < states.size(); ++i)
		{
			if (states[i].first == self)
			{
				states[i] = states.back();
				states.pop_back();
				return;
			}
		}
	}

	float compute_gallery_inspector_max_scroll(const GameSession& session,
											   const rules::CardDef* card,
											   std::string_view wrapped_rules,
											   std::string_view wrapped_flavor, float camera_scale,
											   float view_height)
	{
		if (card == nullptr || session.app == nullptr || session.app->render_resources() == nullptr)
		{
			return 0.0f;
		}
		return compute_inspector_rules_max_scroll(
			*session.app->render_resources(), session.mono_font, session.small_font, *card, nullptr,
			wrapped_rules, wrapped_flavor, nullptr, nullptr, true, camera_scale, view_height);
	}

	struct GalleryFlipPill
	{
		labrador::RectangleF full;
		labrador::RectangleF front_btn;
		labrador::RectangleF back_btn;
	};

	bool is_gallery_multi_face(const rules::CardDef& card) noexcept
	{
		return card.multi_face_kind != rules::MultiFaceKind::none && card.back_face.has_value();
	}

	GalleryFlipPill gallery_flip_pill(float view_height) noexcept
	{
		const float frame_y =
			76.0f + std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
		const float x = 174.0f;
		const float y = frame_y + 42.0f;
		return GalleryFlipPill{
			labrador::RectangleF(x, y, 82.0f, 18.0f),
			labrador::RectangleF(x, y, 41.0f, 18.0f),
			labrador::RectangleF(x + 41.0f, y, 41.0f, 18.0f),
		};
	}

	void draw_gallery_flip_pill(labrador::DrawList& list,
								const labrador::RenderResources& resources,
								labrador::FontHandle font, const GalleryFlipPill& pill,
								bool showing_back, const PaletteColours& pal)
	{
		draw_panel(list, pill.full, pal.border, pal.bg, 1.5f);
		const labrador::Colour active_fill = pal.accent;
		const labrador::Colour active_ink = contrasting_ink(active_fill);
		if (!showing_back)
		{
			list.draw_rect(labrador::RectangleF(pill.front_btn.x + 1.0f, pill.front_btn.y + 1.0f,
												pill.front_btn.width - 1.0f,
												pill.front_btn.height - 2.0f),
						   active_fill);
		}
		else
		{
			list.draw_rect(labrador::RectangleF(pill.back_btn.x, pill.back_btn.y + 1.0f,
												pill.back_btn.width - 1.0f,
												pill.back_btn.height - 2.0f),
						   active_fill);
		}
		list.draw_rect(
			labrador::RectangleF(pill.back_btn.x, pill.full.y + 1.0f, 1.0f, pill.full.height - 2.0f),
			pal.border);
		draw_centered_text(list, resources, font, pill.front_btn, "FRONT",
						   showing_back ? pal.text_muted : active_ink);
		draw_centered_text(list, resources, font, pill.back_btn, "BACK",
						   showing_back ? active_ink : pal.text_muted);
	}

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
	const labrador::RectangleF owned_compact_rect(16.0f, 407.0f, 98.0f, 24.0f);
	const labrador::RectangleF detail_craft_btn(118.0f, 407.0f, 76.0f, 24.0f);
	const labrador::RectangleF detail_salvage_btn(198.0f, 407.0f, 74.0f, 24.0f);
	const labrador::RectangleF counter_rect(12.0f, 434.0f, 264.0f, 18.0f);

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

	struct GallerySalvageLayout
	{
		labrador::RectangleF panel;
		labrador::RectangleF confirm_btn;
		labrador::RectangleF cancel_btn;
	};

	GallerySalvageLayout gallery_salvage_layout(float view_height) noexcept
	{
		const float mid_eh = std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
		return GallerySalvageLayout{
			labrador::RectangleF(20.0f, 174.0f + mid_eh, 248.0f, 152.0f),
			labrador::RectangleF(30.0f, 278.0f + mid_eh, 110.0f, 38.0f),
			labrador::RectangleF(148.0f, 278.0f + mid_eh, 110.0f, 38.0f),
		};
	}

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
		return labrador::RectangleF(gallery_row_x,
									gallery_list_start_y + static_cast<float>(visual_index) *
															   (gallery_row_h + gallery_row_gap),
									gallery_row_w, gallery_row_h);
	}

	std::string gallery_filter_label(int extra_active)
	{
		if (extra_active <= 0)
		{
			return "FILT";
		}
		return "FILT(" + std::to_string(extra_active) + ")";
	}

	labrador::Vector2F compute_foil_tilt_target(const labrador::Mouse& mouse,
												const labrador::Gamepads* gamepads,
												const PointerSnapshot& ptr,
												const labrador::RectangleF& focal_rect) noexcept
	{
		if (gamepads != nullptr)
		{
			for (int slot = 0; slot < labrador::Gamepads::max_count; ++slot)
			{
				if (!gamepads->connected(slot))
				{
					continue;
				}
				const labrador::GamepadState& st = gamepads->state(slot);
				const float rx = st.right_stick.x;
				const float ry = st.right_stick.y;
				if (std::isfinite(rx) && std::isfinite(ry) &&
					(rx * rx + ry * ry) >= (0.08f * 0.08f))
				{
					return labrador::Vector2F(std::clamp(rx, -1.0f, 1.0f),
											  std::clamp(ry, -1.0f, 1.0f));
				}
			}
		}

		const bool ptr_down = ptr.pressed || ptr.held || ptr.released;
		const labrador::Vector2I raw_mouse = mouse.position();
		if (!ptr_down &&
			((raw_mouse.x == 0 && raw_mouse.y == 0) || (ptr.pos.x == 0.0f && ptr.pos.y == 0.0f)))
		{
			return labrador::Vector2F::zero;
		}
		// PointerTracker::update() transforms both active and hover positions
		// through screen_to_world() (including post-FX pointer unwarping).
		const labrador::Vector2F world_pos = ptr.pos;
		if (!std::isfinite(world_pos.x) || !std::isfinite(world_pos.y))
		{
			return labrador::Vector2F::zero;
		}
		const float cx = focal_rect.x + focal_rect.width * 0.5f;
		const float cy = focal_rect.y + focal_rect.height * 0.5f;
		const float half_w = std::max(1.0f, focal_rect.width * 0.5f);
		const float half_h = std::max(1.0f, focal_rect.height * 0.5f);
		const float nx = (world_pos.x - cx) / half_w;
		const float ny = (world_pos.y - cy) / half_h;
		if (std::fabs(nx) > 1.8f || std::fabs(ny) > 1.8f)
		{
			return labrador::Vector2F::zero;
		}
		return labrador::Vector2F(std::clamp(nx, -1.0f, 1.0f), std::clamp(ny, -1.0f, 1.0f));
	}
} // namespace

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
	this->confirm_salvage_open_ = false;
	this->confirm_salvage_focus_ = 1;
	this->salvage_card_id_.clear();
	this->toast_text_.clear();
	this->toast_timer_ = 0.0f;
	this->focus_zone_ = 1;
	this->focus_col_ = 2;
	this->focus_pulse_ = 0.0f;
	this->foil_tilt_ = labrador::Vector2F::zero;
	this->current_card_id_.clear();
	runtime_state(this) = GalleryRuntimeState{};
	this->last_reload_gen_ = this->session_->reload_generation();
	this->search_index_.rebuild(this->session_->pack, this->last_reload_gen_);
	this->last_large_text_mode_ = large_text_mode();
	this->session_->stop_rumble();
	this->refresh_view();
	this->last_wrap_scale_ = this->camera_.scale;
	this->refresh_collection_summary();
	this->rebuild_filtered_list();
	this->session_->announce_accessibility("Card Gallery. " + this->collection_line_, false);
}

void CardGalleryState::on_activated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(false);
	}
}

void CardGalleryState::on_deactivated()
{
	this->scrubbing_jump_bar_ = false;
	runtime_state(this).inspector_dragging = false;
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(true);
	}
}

void CardGalleryState::refresh_view()
{
	if (this->session_ == nullptr || this->session_->app == nullptr)
	{
		return;
	}
	const PortraitView view = this->session_->portrait_view();
	this->viewport_ = view.viewport;
	this->camera_ = view.camera;
	this->view_height_ = view.logical_h;
}

bool CardGalleryState::has_detail_actions() const noexcept
{
	return this->view_mode_ == ViewMode::card && !this->filtered_indices_.empty() &&
		   this->filtered_pos_ < this->filtered_indices_.size() && !this->current_is_land_;
}

void CardGalleryState::clamp_focus_zone() noexcept
{
	const bool actions = this->has_detail_actions();
	if (this->focus_zone_ > 3u || (this->focus_zone_ == 3u && !actions))
	{
		this->focus_zone_ = this->filtered_indices_.empty() ? 0u : 1u;
	}
	if (this->focus_zone_ == 0u && this->focus_col_ > 4u)
	{
		this->focus_col_ = static_cast<std::size_t>(this->filter_.ownership);
	}
	else if (this->focus_zone_ == 2u && this->focus_col_ > 2u)
	{
		this->focus_col_ = 2u;
	}
	else if (this->focus_zone_ == 3u && this->focus_col_ > 1u)
	{
		this->focus_col_ = 0u;
	}
}

std::string CardGalleryState::describe_focus() const
{
	if (this->focus_zone_ == 0u)
	{
		switch (this->focus_col_)
		{
		case 0u:
			return "Filter: All";
		case 1u:
			return "Filter: Owned";
		case 2u:
			return "Filter: Missing";
		case 3u:
			return "Filter sheet button";
		default:
			return this->view_mode_ == ViewMode::list ? "Switch to Card view"
													  : "Switch to List view";
		}
	}
	if (this->focus_zone_ == 2u)
	{
		if (this->focus_col_ == 0u)
			return "Previous";
		if (this->focus_col_ == 1u)
			return "Back";
		return "Next";
	}
	if (this->focus_zone_ == 3u && this->has_detail_actions())
	{
		return (this->focus_col_ == 0u) ? "Craft button" : "Salvage button";
	}
	if (this->session_ == nullptr || this->filtered_indices_.empty())
	{
		return "No cards match";
	}
	if (this->view_mode_ == ViewMode::list)
	{
		const std::size_t start = this->current_list_page() * gallery_rows_per_page;
		const std::size_t abs_idx = start + this->list_focus_row_;
		if (abs_idx < this->filtered_indices_.size())
		{
			const std::size_t card_idx = this->filtered_indices_[abs_idx];
			if (card_idx < this->session_->pack.cards.size())
			{
				const rules::CardDef& card = this->session_->pack.cards[card_idx];
				std::string status;
				if (world::is_unlimited_land(card))
				{
					status = "Basic land";
				}
				else
				{
					const int owned = world::owned_card_count(this->session_->save,
															  this->session_->pack, card.id);
					status = (owned > 0) ? ("Owned " + std::to_string(owned)) : "Unowned";
				}
				return "Row " + std::to_string(this->list_focus_row_ + 1u) + ": " + card.name +
					   ", " + status;
			}
		}
		return "List";
	}
	if (this->filtered_pos_ < this->filtered_indices_.size())
	{
		const std::size_t card_idx = this->filtered_indices_[this->filtered_pos_];
		if (card_idx < this->session_->pack.cards.size())
		{
			const rules::CardDef& card = this->session_->pack.cards[card_idx];
			return "Card " + std::to_string(this->filtered_pos_ + 1u) + " of " +
				   std::to_string(this->filtered_indices_.size()) + ": " + card.name + ", " +
				   this->owned_badge_text_;
		}
	}
	return "Card view";
}

void CardGalleryState::announce_focus(bool assertive)
{
	if (this->session_ == nullptr)
	{
		return;
	}
	this->session_->announce_accessibility(this->describe_focus(), assertive);
}

void CardGalleryState::sync_pack_reload()
{
	if (this->session_ == nullptr)
	{
		return;
	}
	this->last_reload_gen_ = this->session_->reload_generation();
	this->search_index_.rebuild(this->session_->pack, this->last_reload_gen_);
	this->refresh_view();
	this->scrubbing_jump_bar_ = false;
	const bool closed_filter_sheet = this->filter_sheet_.is_open();
	if (closed_filter_sheet)
	{
		this->filter_sheet_.close();
	}
	if (this->confirm_salvage_open_)
	{
		const rules::CardDef* salvage_card =
			this->salvage_card_id_.empty()
				? nullptr
				: world::find_card(this->session_->pack, this->salvage_card_id_);
		if (salvage_card == nullptr ||
			!world::can_salvage_card(this->session_->save, this->session_->pack, salvage_card->id))
		{
			this->cancel_salvage_current_card();
		}
	}

	const std::string target_id = this->current_card_id_;
	const std::size_t prev_pos = this->filtered_pos_;
	const std::size_t prev_zone = this->focus_zone_;
	const std::size_t prev_col = this->focus_col_;
	this->refresh_collection_summary();
	this->rebuild_filtered_list();
	bool found = false;
	if (!target_id.empty())
	{
		for (std::size_t i = 0; i < this->filtered_indices_.size(); ++i)
		{
			const std::size_t idx = this->filtered_indices_[i];
			if (idx < this->session_->pack.cards.size() &&
				this->session_->pack.cards[idx].id == target_id)
			{
				this->filtered_pos_ = i;
				found = true;
				break;
			}
		}
	}
	if (!found && !this->filtered_indices_.empty())
	{
		this->filtered_pos_ = std::min(prev_pos, this->filtered_indices_.size() - 1u);
	}
	this->sync_list_focus_from_pos();
	this->update_cached_card_text();
	if (found && prev_zone == 3u && this->has_detail_actions())
	{
		this->focus_zone_ = prev_zone;
		this->focus_col_ = prev_col;
	}
	this->clamp_focus_zone();
	std::string msg = "Pack reloaded. " + this->counter_line_;
	if (closed_filter_sheet)
	{
		msg += " Filter sheet closed.";
	}
	this->session_->announce_accessibility(msg, false);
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
	const int pct = (total_unique > 0) ? (unique_owned * 100) / total_unique : 0;

	this->collection_complete_ = (total_unique > 0 && unique_owned >= total_unique);
	this->collection_line_ = "Owned: " + std::to_string(unique_owned) + "/" +
							 std::to_string(total_unique) + " (" + std::to_string(pct) + "%)";

	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	const labrador::FontHandle eff_small = route_accessible_font(this->session_->small_font);
	const float stats_w =
		measure_ui_text(resources, eff_small, this->collection_line_, this->camera_.scale).x;
	const float max_name_w = std::max(24.0f, header_sub_rect.width - stats_w - 8.0f);
	this->pack_name_line_ =
		truncate_text(resources, eff_small, pack.display_name, max_name_w, this->camera_.scale);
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
	if (this->session_ != nullptr)
	{
		const char* label = (ownership == OwnershipFilter::all)
								? "All"
								: (ownership == OwnershipFilter::owned ? "Owned" : "Missing");
		this->session_->announce_accessibility(std::string("Filter: ") + label + ". " +
												   std::to_string(this->filtered_indices_.size()) +
												   " cards.",
											   false);
	}
}

void CardGalleryState::set_view_mode(ViewMode mode)
{
	if (this->view_mode_ == mode)
	{
		return;
	}
	this->view_mode_ = mode;
	this->scrubbing_jump_bar_ = false;
	{
		GalleryRuntimeState& rt = runtime_state(this);
		rt.inspector_scroll = 0.0f;
		rt.inspector_dragging = false;
	}
	if (mode == ViewMode::list)
	{
		this->sync_list_focus_from_pos();
	}
	if (this->session_ != nullptr)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}
	this->update_cached_card_text();
	this->clamp_focus_zone();
	if (this->session_ != nullptr)
	{
		this->session_->announce_accessibility(
			std::string(mode == ViewMode::list ? "List view. " : "Card view. ") +
				this->counter_line_,
			false);
	}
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
	this->session_->announce_accessibility("Filter gallery sheet opened", false);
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
		this->clamp_focus_zone();
		return;
	}

	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	this->search_index_.ensure_fresh(pack, this->session_->reload_generation());
	this->filtered_indices_ =
		this->search_index_.query_indices(pack, this->filter_, &save, false, true);

	this->update_cached_card_text();
	this->clamp_focus_zone();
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
	const int next = std::clamp(static_cast<int>(this->current_list_page()) + delta, 0,
								static_cast<int>(pages - 1));
	if (static_cast<std::size_t>(next) != this->list_page_)
	{
		this->list_page_ = static_cast<std::size_t>(next);
		const std::size_t start = this->list_page_ * gallery_rows_per_page;
		const std::size_t vis =
			(this->filtered_indices_.size() > start)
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
		if (this->session_ != nullptr)
		{
			this->session_->announce_accessibility(
				"Page " + std::to_string(this->current_list_page() + 1u) + " of " +
					std::to_string(this->list_page_count()),
				false);
		}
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
	{
		GalleryRuntimeState& rt = runtime_state(this);
		rt.inspector_scroll = 0.0f;
		rt.inspector_dragging = false;
	}
	this->sync_list_focus_from_pos();
	if (this->session_ != nullptr)
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}
	this->update_cached_card_text();
	this->clamp_focus_zone();
	this->announce_focus(false);
}

void CardGalleryState::update_cached_card_text()
{
	if (this->session_ != nullptr)
	{
		this->last_wrap_scale_ = this->camera_.scale;
		this->last_large_text_mode_ = large_text_mode();
	}
	if (this->session_ == nullptr || this->session_->app == nullptr ||
		this->filtered_indices_.empty())
	{
		this->counter_line_ =
			(this->view_mode_ == ViewMode::list) ? "Page 0 / 0 (0 cards)" : "0 / 0";
		this->owned_badge_text_.clear();
		this->current_is_land_ = false;
		this->current_owned_count_ = 0;
		this->current_card_id_.clear();
		this->wrapped_rules_.clear();
		this->wrapped_flavor_.clear();
		GalleryRuntimeState& rt = runtime_state(this);
		rt.inspector_scroll = 0.0f;
		rt.inspector_dragging = false;
		return;
	}

	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;
	if (this->filtered_pos_ >= this->filtered_indices_.size())
	{
		this->filtered_pos_ = this->filtered_indices_.size() - 1u;
	}
	const std::size_t card_idx = this->filtered_indices_[this->filtered_pos_];
	if (card_idx >= pack.cards.size())
	{
		this->counter_line_ =
			(this->view_mode_ == ViewMode::list) ? "Page 0 / 0 (0 cards)" : "0 / 0";
		this->owned_badge_text_.clear();
		this->current_is_land_ = false;
		this->current_owned_count_ = 0;
		this->current_card_id_.clear();
		this->showing_back_face_ = false;
		this->wrapped_rules_.clear();
		this->wrapped_flavor_.clear();
		GalleryRuntimeState& rt = runtime_state(this);
		rt.inspector_scroll = 0.0f;
		rt.inspector_dragging = false;
		return;
	}
	const rules::CardDef& card = pack.cards[card_idx];
	const bool card_changed = (card.id != this->current_card_id_);
	this->current_card_id_ = card.id;
	if (card_changed || !is_gallery_multi_face(card))
	{
		this->showing_back_face_ = false;
	}
	const rules::CardDef display_card =
		(this->showing_back_face_ && is_gallery_multi_face(card))
			? rules::make_face_card_def(card, *card.back_face)
			: card;

	const labrador::RenderResources* resources = this->session_->app->render_resources();
	this->wrapped_rules_ =
		wrap_utf8_text(*resources, route_accessible_font(this->session_->mono_font),
					   display_card.rules_text, 218.0f, this->camera_.scale);
	this->wrapped_flavor_ =
		wrap_utf8_text(*resources, route_accessible_font(this->session_->small_font),
					   display_card.flavor_text, 218.0f, this->camera_.scale);
	{
		GalleryRuntimeState& rt = runtime_state(this);
		if (card_changed)
		{
			rt.inspector_scroll = 0.0f;
			rt.inspector_dragging = false;
		}
		else
		{
			const float max_scroll = compute_gallery_inspector_max_scroll(
				*this->session_, &display_card, this->wrapped_rules_, this->wrapped_flavor_,
				this->camera_.scale, this->view_height_);
			rt.inspector_scroll = std::clamp(rt.inspector_scroll, 0.0f, max_scroll);
		}
	}

	if (this->view_mode_ == ViewMode::list)
	{
		const std::size_t pages = this->list_page_count();
		const std::size_t cur_p = this->current_list_page();
		this->counter_line_ = "Page " + std::to_string(cur_p + 1) + " / " + std::to_string(pages) +
							  "  (" + std::to_string(this->filtered_indices_.size()) + ")";
	}
	else
	{
		this->counter_line_ = "Card " + std::to_string(this->filtered_pos_ + 1) + " / " +
							  std::to_string(this->filtered_indices_.size()) + "  |  " +
							  std::to_string(save.crafting_shards) + " SH";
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
			this->owned_badge_text_ = "Owned: " + std::to_string(this->current_owned_count_) +
									  " / " + std::to_string(max_copies);
		}
		else
		{
			this->owned_badge_text_ = "Unowned";
		}
	}
}

void CardGalleryState::show_toast(std::string text, float duration)
{
	this->toast_text_ = std::move(text);
	this->toast_timer_ = duration;
	if (this->session_ != nullptr && !this->toast_text_.empty())
	{
		this->session_->announce_accessibility(this->toast_text_, false);
	}
}

void CardGalleryState::set_showing_back_face(bool show_back)
{
	if (this->filtered_indices_.empty() || this->filtered_pos_ >= this->filtered_indices_.size())
	{
		return;
	}
	const std::size_t card_idx = this->filtered_indices_[this->filtered_pos_];
	if (card_idx >= this->session_->pack.cards.size())
	{
		return;
	}
	const rules::CardDef& card = this->session_->pack.cards[card_idx];
	if (!is_gallery_multi_face(card) || this->showing_back_face_ == show_back)
	{
		return;
	}
	this->showing_back_face_ = show_back;
	this->update_cached_card_text();
	const rules::CardDef display_card =
		show_back ? rules::make_face_card_def(card, *card.back_face) : card;
	this->session_->audio.play_sfx(SfxId::card_flip, 0.75f);
	this->session_->announce_accessibility(
		(show_back ? "Back face: " : "Front face: ") + display_card.name, false);
}

void CardGalleryState::craft_current_card()
{
	if (this->session_ == nullptr || this->filtered_indices_.empty() ||
		this->filtered_pos_ >= this->filtered_indices_.size())
	{
		return;
	}
	const std::size_t card_idx = this->filtered_indices_[this->filtered_pos_];
	if (card_idx >= this->session_->pack.cards.size())
	{
		return;
	}
	const rules::CardDef& card = this->session_->pack.cards[card_idx];
	const std::string target_id = card.id;
	const std::string target_name = card.name;
	if (card.is_token || world::is_unlimited_land(card))
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot craft this card.");
		return;
	}
	const int cost = world::single_card_craft_cost(this->session_->pack, card);
	if (!card.purchasable_single || cost <= 0)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Card not craftable.");
		return;
	}
	const int max_copies = std::max(1, this->session_->pack.max_copies_per_card);
	if (world::owned_card_count(this->session_->save, this->session_->pack, target_id) >=
		max_copies)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Max copies owned.");
		return;
	}
	if (this->session_->save.crafting_shards < cost)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Not enough Crafting Shards.");
		return;
	}
	const std::optional<int> spent =
		world::craft_single_card(this->session_->save, this->session_->pack, target_id);
	if (!spent.has_value())
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot craft card.");
		return;
	}
	this->session_->persist_save();
	const std::size_t prev_pos = this->filtered_pos_;
	const std::size_t prev_zone = this->focus_zone_;
	const std::size_t prev_col = this->focus_col_;
	this->refresh_collection_summary();
	this->rebuild_filtered_list();
	bool found = false;
	for (std::size_t i = 0; i < this->filtered_indices_.size(); ++i)
	{
		const std::size_t idx = this->filtered_indices_[i];
		if (idx < this->session_->pack.cards.size() &&
			this->session_->pack.cards[idx].id == target_id)
		{
			this->filtered_pos_ = i;
			found = true;
			break;
		}
	}
	if (!found && !this->filtered_indices_.empty())
	{
		this->filtered_pos_ = std::min(prev_pos, this->filtered_indices_.size() - 1u);
	}
	this->sync_list_focus_from_pos();
	this->update_cached_card_text();
	if (found && prev_zone == 3u && this->has_detail_actions())
	{
		this->focus_zone_ = prev_zone;
		this->focus_col_ = prev_col;
	}
	this->clamp_focus_zone();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->show_toast("Crafted " + target_name + " (-" + std::to_string(*spent) + " SH)", 2.2f);
}

void CardGalleryState::request_salvage_current_card()
{
	if (this->session_ == nullptr || this->filtered_indices_.empty() ||
		this->filtered_pos_ >= this->filtered_indices_.size())
	{
		return;
	}
	const std::size_t card_idx = this->filtered_indices_[this->filtered_pos_];
	if (card_idx >= this->session_->pack.cards.size())
	{
		return;
	}
	const rules::CardDef& card = this->session_->pack.cards[card_idx];
	if (!world::can_salvage_card(this->session_->save, this->session_->pack, card.id))
	{
		const int owned =
			world::owned_card_count(this->session_->save, this->session_->pack, card.id);
		this->session_->audio.play_sfx(SfxId::ui_back);
		if (card.is_token || world::is_unlimited_land(card))
		{
			this->show_toast("Cannot salvage this card.");
		}
		else if (owned == 1)
		{
			this->show_toast("Keep at least 1 copy.");
		}
		else
		{
			this->show_toast("No owned copies to salvage.");
		}
		return;
	}
	this->salvage_card_id_ = card.id;
	this->confirm_salvage_focus_ = 1; // default CANCEL
	this->confirm_salvage_open_ = true;
	this->session_->audio.play_sfx(SfxId::ui_tap);
	this->session_->announce_accessibility(
		"Confirm salvage 1 copy of " + card.name + ". Cancel selected.", false);
}

void CardGalleryState::confirm_salvage_current_card()
{
	this->confirm_salvage_open_ = false;
	if (this->session_ == nullptr || this->salvage_card_id_.empty())
	{
		return;
	}
	const std::string target_id = this->salvage_card_id_;
	this->salvage_card_id_.clear();
	const rules::CardDef* card = world::find_card(this->session_->pack, target_id);
	const std::string name = card != nullptr ? card->name : target_id;
	if (!world::can_salvage_card(this->session_->save, this->session_->pack, target_id))
	{
		const int owned =
			world::owned_card_count(this->session_->save, this->session_->pack, target_id);
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast(
			(card != nullptr && !card->is_token && !world::is_unlimited_land(*card) && owned == 1)
				? "Keep at least 1 copy."
				: "Cannot salvage card.");
		return;
	}
	const world::SalvageResult res =
		world::salvage_card_copies(this->session_->save, this->session_->pack, target_id, 1);
	if (!res.ok || res.cards_salvaged <= 0)
	{
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Cannot salvage card.");
		return;
	}
	this->session_->persist_save();
	const std::size_t prev_pos = this->filtered_pos_;
	const std::size_t prev_zone = this->focus_zone_;
	const std::size_t prev_col = this->focus_col_;
	this->refresh_collection_summary();
	this->rebuild_filtered_list();
	bool found = false;
	for (std::size_t i = 0; i < this->filtered_indices_.size(); ++i)
	{
		const std::size_t idx = this->filtered_indices_[i];
		if (idx < this->session_->pack.cards.size() &&
			this->session_->pack.cards[idx].id == target_id)
		{
			this->filtered_pos_ = i;
			found = true;
			break;
		}
	}
	if (!found && !this->filtered_indices_.empty())
	{
		this->filtered_pos_ = std::min(prev_pos, this->filtered_indices_.size() - 1u);
	}
	this->sync_list_focus_from_pos();
	this->update_cached_card_text();
	if (found && prev_zone == 3u && this->has_detail_actions())
	{
		this->focus_zone_ = prev_zone;
		this->focus_col_ = prev_col;
	}
	this->clamp_focus_zone();
	this->session_->audio.play_sfx(SfxId::ui_tap);
	std::string msg = "Salvaged " + name + ":";
	if (res.currency_earned > 0)
	{
		msg +=
			" +" + std::to_string(res.currency_earned) + " " + this->session_->pack.currency_name;
	}
	if (res.shards_earned > 0)
	{
		msg += " +" + std::to_string(res.shards_earned) + " Crafting Shards";
	}
	this->show_toast(std::move(msg), 2.4f);
}

void CardGalleryState::cancel_salvage_current_card() noexcept
{
	this->confirm_salvage_open_ = false;
	this->confirm_salvage_focus_ = 1;
	this->salvage_card_id_.clear();
}

void CardGalleryState::update_foil_tilt(float dt, const PointerSnapshot& ptr)
{
	if (this->session_ == nullptr || this->session_->app == nullptr ||
		this->session_->save.reduce_motion)
	{
		this->foil_tilt_ = labrador::Vector2F::zero;
		return;
	}
	const float mid_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
	const labrador::RectangleF focal = (this->view_mode_ == ViewMode::list)
										   ? list_panel_rect
										   : offset_rect_y(card_frame_rect, mid_eh);
	const labrador::Vector2F target = compute_foil_tilt_target(
		*this->session_->app->mouse(), this->session_->app->gamepads(), ptr, focal);
	const float alpha = 1.0f - std::exp(-12.0f * std::clamp(dt, 0.0f, 0.1f));
	this->foil_tilt_.x += (target.x - this->foil_tilt_.x) * alpha;
	this->foil_tilt_.y += (target.y - this->foil_tilt_.y) * alpha;
}

void CardGalleryState::update(float dt)
{
	if (this->session_ == nullptr || this->session_->app == nullptr)
	{
		return;
	}
	this->session_->poll_audio(dt);
	if (this->session_->reload_generation() != this->last_reload_gen_)
	{
		this->sync_pack_reload();
	}
	else
	{
		const float prev_scale = this->camera_.scale;
		const float prev_view_h = this->view_height_;
		this->refresh_view();
		const bool cur_large_text = large_text_mode();
		if (std::fabs(this->camera_.scale - prev_scale) > 1e-4f ||
			std::fabs(this->camera_.scale - this->last_wrap_scale_) > 1e-4f ||
			std::fabs(this->view_height_ - prev_view_h) > 1e-4f ||
			cur_large_text != this->last_large_text_mode_)
		{
			this->refresh_collection_summary();
			this->update_cached_card_text();
		}
	}
	this->focus_pulse_ += dt;
	if (this->toast_timer_ > 0.0f)
	{
		this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
	}

	const PointerSnapshot ptr =
		this->pointer_.update(dt, *this->session_->app->mouse(), *this->session_->app->touch(),
							  this->camera_, this->viewport_);
	this->update_foil_tilt(dt, ptr);
	const bool tap_only = this->session_->save.tap_only_mode;
	const bool tap_rel = effective_tap_released(ptr, tap_only);
	const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only);
	const bool pointer_active = ptr.pressed || ptr.held || ptr.released || ptr.right_pressed;
	const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const float mid_eh = std::floor(eh * 0.5f);

	if (this->confirm_salvage_open_)
	{
		const GallerySalvageLayout modal = gallery_salvage_layout(this->view_height_);
		if (ui.is_pressed(UiNavAction::cancel) || ptr.right_pressed)
		{
			this->cancel_salvage_current_card();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->session_->announce_accessibility("Salvage cancelled", false);
			return;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right) ||
			ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
		{
			this->confirm_salvage_focus_ = 1 - this->confirm_salvage_focus_;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->session_->announce_accessibility(this->confirm_salvage_focus_ == 0
													   ? "Focus: Salvage button"
													   : "Focus: Cancel button",
												   false);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->confirm_salvage_focus_ == 0)
			{
				this->confirm_salvage_current_card();
			}
			else
			{
				this->cancel_salvage_current_card();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->session_->announce_accessibility("Salvage cancelled", false);
			}
			return;
		}
		if (tap_rel)
		{
			if (contains(modal.confirm_btn, tap_pos))
			{
				this->confirm_salvage_current_card();
			}
			else if (contains(modal.cancel_btn, tap_pos) || !contains(modal.panel, tap_pos))
			{
				this->cancel_salvage_current_card();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->session_->announce_accessibility("Salvage cancelled", false);
			}
		}
		return;
	}

	if (this->filter_sheet_.is_open())
	{
		if (ptr.right_pressed)
		{
			this->filter_sheet_.close();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->session_->announce_accessibility("Filter sheet closed", false);
			return;
		}
		if (ptr.wheel_delta != 0.0f)
		{
			this->filter_sheet_.handle_wheel(ptr.wheel_delta);
		}
		const FilterSheetAction nav_act =
			this->filter_sheet_.handle_nav(ui, this->filter_, this->filter_sheet_options());
		if (nav_act == FilterSheetAction::changed)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.75f);
			this->refresh_collection_summary();
			this->rebuild_filtered_list();
			this->session_->announce_accessibility(
				"Filters updated. " + std::to_string(this->filtered_indices_.size()) + " cards.",
				false);
			return;
		}
		if (nav_act == FilterSheetAction::closed)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->session_->announce_accessibility("Filter sheet closed", false);
			return;
		}
		if (tap_rel)
		{
			const FilterSheetAction tap_act = this->filter_sheet_.handle_tap(
				tap_pos, this->view_height_, this->filter_, this->filter_sheet_options());
			if (tap_act == FilterSheetAction::changed)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.75f);
				this->refresh_collection_summary();
				this->rebuild_filtered_list();
				this->session_->announce_accessibility(
					"Filters updated. " + std::to_string(this->filtered_indices_.size()) +
						" cards.",
					false);
			}
			else if (tap_act == FilterSheetAction::closed)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->session_->announce_accessibility("Filter sheet closed", false);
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
			const std::size_t target =
				static_cast<std::size_t>(std::lround(t * static_cast<float>(pages - 1)));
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
				this->session_->announce_accessibility(
					"Page " + std::to_string(this->current_list_page() + 1u) + " of " +
						std::to_string(this->list_page_count()),
					false);
				return;
			}
			// Clear latched scrub state after cancelled touch or lost focus.
			this->scrubbing_jump_bar_ = false;
		}
	}
	else
	{
		this->scrubbing_jump_bar_ = false;
	}

	// Inspector rules scrolling (wheel, drag inside card frame, keyboard up/down).
	float inspector_max_scroll = 0.0f;
	if (this->view_mode_ == ViewMode::card && this->filtered_pos_ < this->filtered_indices_.size())
	{
		const std::size_t card_idx = this->filtered_indices_[this->filtered_pos_];
		if (card_idx < this->session_->pack.cards.size())
		{
			inspector_max_scroll = compute_gallery_inspector_max_scroll(
				*this->session_, &this->session_->pack.cards[card_idx], this->wrapped_rules_,
				this->wrapped_flavor_, this->camera_.scale, this->view_height_);
		}
	}
	runtime_state(this).inspector_scroll =
		std::clamp(runtime_state(this).inspector_scroll, 0.0f, inspector_max_scroll);

	bool swallow_card_tap = false;
	if (!tap_only && this->view_mode_ == ViewMode::card && inspector_max_scroll > 0.0f)
	{
		const labrador::RectangleF card_frame = offset_rect_y(card_frame_rect, mid_eh);
		GalleryRuntimeState& rt = runtime_state(this);
		if (ptr.dragging && (rt.inspector_dragging || contains(card_frame, ptr.press_pos)))
		{
			if (std::fabs(ptr.drag_step.y) > 0.001f)
			{
				rt.inspector_scroll =
					std::clamp(rt.inspector_scroll - ptr.drag_step.y, 0.0f, inspector_max_scroll);
			}
			rt.inspector_dragging = true;
			swallow_card_tap = true;
		}
		else if (ptr.drag_released && rt.inspector_dragging)
		{
			rt.inspector_dragging = false;
			swallow_card_tap = true;
		}
	}
	if (!ptr.held && !ptr.dragging)
	{
		runtime_state(this).inspector_dragging = false;
	}

	// Mouse wheel: scroll overflowing card rules before stepping cards.
	if (ptr.wheel_delta > 0.0f)
	{
		if (this->view_mode_ == ViewMode::list)
		{
			this->step_list_page(-1);
		}
		else if (inspector_max_scroll > 0.0f && runtime_state(this).inspector_scroll > 0.001f)
		{
			GalleryRuntimeState& rt = runtime_state(this);
			rt.inspector_scroll = std::clamp(rt.inspector_scroll - ptr.wheel_delta * 20.0f, 0.0f,
											 inspector_max_scroll);
		}
		else
		{
			this->step_card(-1);
		}
	}
	else if (ptr.wheel_delta < 0.0f)
	{
		if (this->view_mode_ == ViewMode::list)
		{
			this->step_list_page(1);
		}
		else if (inspector_max_scroll > 0.0f &&
				 runtime_state(this).inspector_scroll < inspector_max_scroll - 0.001f)
		{
			GalleryRuntimeState& rt = runtime_state(this);
			rt.inspector_scroll = std::clamp(rt.inspector_scroll - ptr.wheel_delta * 20.0f, 0.0f,
											 inspector_max_scroll);
		}
		else
		{
			this->step_card(1);
		}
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
	const std::size_t list_vis =
		(this->filtered_indices_.size() > list_start)
			? std::min(gallery_rows_per_page, this->filtered_indices_.size() - list_start)
			: 0;
	if (this->list_focus_row_ >= list_vis)
	{
		this->list_focus_row_ = list_vis > 0 ? (list_vis - 1) : 0;
	}

	const bool detail_actions = this->has_detail_actions();
	this->clamp_focus_zone();

	if (ui.is_pressed(UiNavAction::up))
	{
		if (this->view_mode_ == ViewMode::card && this->focus_zone_ == 1u &&
			inspector_max_scroll > 0.0f && runtime_state(this).inspector_scroll > 0.001f)
		{
			GalleryRuntimeState& rt = runtime_state(this);
			rt.inspector_scroll =
				std::clamp(rt.inspector_scroll - 24.0f, 0.0f, inspector_max_scroll);
			return;
		}
		if (this->view_mode_ == ViewMode::list && this->focus_zone_ == 1)
		{
			if (this->list_focus_row_ > 0)
			{
				--this->list_focus_row_;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_focus(false);
				return;
			}
			if (this->current_list_page() > 0)
			{
				this->step_list_page(-1);
				this->list_focus_row_ = gallery_rows_per_page - 1;
				this->announce_focus(false);
				return;
			}
		}
		if (detail_actions)
		{
			if (this->focus_zone_ == 2)
				this->focus_zone_ = 3;
			else if (this->focus_zone_ == 3)
				this->focus_zone_ = 1;
			else if (this->focus_zone_ == 1)
				this->focus_zone_ = 0;
			else
				this->focus_zone_ = 2;
		}
		else
		{
			this->focus_zone_ = (this->focus_zone_ + 2) % 3;
		}
		this->clamp_focus_zone();
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		this->announce_focus(false);
		return;
	}
	if (ui.is_pressed(UiNavAction::down))
	{
		if (this->view_mode_ == ViewMode::card && this->focus_zone_ == 1u &&
			inspector_max_scroll > 0.0f &&
			runtime_state(this).inspector_scroll < inspector_max_scroll - 0.001f)
		{
			GalleryRuntimeState& rt = runtime_state(this);
			rt.inspector_scroll =
				std::clamp(rt.inspector_scroll + 24.0f, 0.0f, inspector_max_scroll);
			return;
		}
		if (this->view_mode_ == ViewMode::list && this->focus_zone_ == 1)
		{
			if (this->list_focus_row_ + 1 < list_vis)
			{
				++this->list_focus_row_;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				this->announce_focus(false);
				return;
			}
			if (this->current_list_page() + 1 < this->list_page_count())
			{
				this->step_list_page(1);
				this->list_focus_row_ = 0;
				this->announce_focus(false);
				return;
			}
		}
		if (detail_actions)
		{
			if (this->focus_zone_ == 0)
				this->focus_zone_ = 1;
			else if (this->focus_zone_ == 1)
				this->focus_zone_ = 3;
			else if (this->focus_zone_ == 3)
				this->focus_zone_ = 2;
			else
				this->focus_zone_ = 0;
		}
		else
		{
			this->focus_zone_ = (this->focus_zone_ + 1) % 3;
		}
		this->clamp_focus_zone();
		this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
		this->announce_focus(false);
		return;
	}
	if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
	{
		const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
		if (this->focus_zone_ == 0)
		{
			this->focus_col_ =
				static_cast<std::size_t>((static_cast<int>(this->focus_col_) + lr + 5) % 5);
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		if (this->focus_zone_ == 2)
		{
			this->focus_col_ =
				static_cast<std::size_t>((static_cast<int>(this->focus_col_) + lr + 3) % 3);
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
			return;
		}
		if (this->focus_zone_ == 3 && detail_actions)
		{
			this->focus_col_ = (this->focus_col_ == 0) ? 1 : 0;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			this->announce_focus(false);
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
				this->set_view_mode(this->view_mode_ == ViewMode::card ? ViewMode::list
																	   : ViewMode::card);
			}
			return;
		}
		if (this->focus_zone_ == 3 && detail_actions)
		{
			if (this->focus_col_ == 0)
				this->craft_current_card();
			else
				this->request_salvage_current_card();
			return;
		}
		if (this->focus_zone_ == 2)
		{
			if (this->focus_col_ == 0)
				delta -= 1;
			else if (this->focus_col_ == 1)
				back_requested = true;
			else
				delta += 1;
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

	if (tap_rel)
	{
		if (contains(offset_rect_y(back_btn, eh), tap_pos))
		{
			back_requested = true;
		}
		else if (contains(filter_all_btn, tap_pos))
		{
			this->set_ownership_filter(OwnershipFilter::all);
		}
		else if (contains(filter_owned_btn, tap_pos))
		{
			this->set_ownership_filter(OwnershipFilter::owned);
		}
		else if (contains(filter_missing_btn, tap_pos))
		{
			this->set_ownership_filter(OwnershipFilter::missing);
		}
		else if (contains(filter_sheet_btn, tap_pos))
		{
			this->open_filter_sheet();
		}
		else if (contains(view_mode_btn, tap_pos))
		{
			this->set_view_mode(this->view_mode_ == ViewMode::card ? ViewMode::list
																   : ViewMode::card);
		}
		else if (contains(offset_rect_y(prev_btn, eh), tap_pos))
		{
			delta -= 1;
		}
		else if (contains(offset_rect_y(next_btn, eh), tap_pos))
		{
			delta += 1;
		}
		else if (this->view_mode_ == ViewMode::list)
		{
			if (contains(offset_rect_y(jump_back5_btn, eh), tap_pos))
			{
				this->step_list_page(-5);
			}
			else if (contains(offset_rect_y(jump_fwd5_btn, eh), tap_pos))
			{
				this->step_list_page(5);
			}
			else if (contains(list_panel_rect, tap_pos))
			{
				for (std::size_t r = 0; r < list_vis; ++r)
				{
					if (contains(gallery_row_rect(r), tap_pos))
					{
						this->filtered_pos_ = list_start + r;
						this->set_view_mode(ViewMode::card);
						return;
					}
				}
			}
		}
		else if (detail_actions && contains(offset_rect_y(detail_craft_btn, eh), tap_pos))
		{
			this->craft_current_card();
			return;
		}
		else if (detail_actions && contains(offset_rect_y(detail_salvage_btn, eh), tap_pos))
		{
			this->request_salvage_current_card();
			return;
		}
		else if (!this->filtered_indices_.empty() &&
				 this->filtered_pos_ < this->filtered_indices_.size() &&
				 this->filtered_indices_[this->filtered_pos_] < this->session_->pack.cards.size() &&
				 is_gallery_multi_face(
					 this->session_->pack.cards[this->filtered_indices_[this->filtered_pos_]]) &&
				 contains(gallery_flip_pill(this->view_height_).full, tap_pos))
		{
			const GalleryFlipPill pill = gallery_flip_pill(this->view_height_);
			this->set_showing_back_face(contains(pill.back_btn, tap_pos));
			return;
		}
		else if (!swallow_card_tap && !this->filtered_indices_.empty() &&
				 contains(offset_rect_y(card_frame_rect, mid_eh), tap_pos))
		{
			delta += (tap_pos.x < logical_width * 0.5f) ? -1 : 1;
		}
	}

	if (back_requested)
	{
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_back);
		erase_runtime_state(this);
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

void CardGalleryState::on_window_size_changed(int width, int height)
{
	if (this->session_ != nullptr)
	{
		this->session_->on_window_size_changed(width, height);
	}
	this->refresh_view();
	if (std::fabs(this->camera_.scale - this->last_wrap_scale_) > 1e-4f)
	{
		this->refresh_collection_summary();
		this->update_cached_card_text();
	}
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
	const PaletteColours palette = this->session_->effective_palette();
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const labrador::FontHandle eff_title = route_accessible_font(title_font);
	const labrador::FontHandle eff_mono = route_accessible_font(mono_font);
	const labrador::FontHandle eff_small = route_accessible_font(small_font);
	const float cam_scale = this->camera_.scale;
	const bool reduce_motion = this->session_->save.reduce_motion;
	const float ring_pulse = reduce_motion ? 0.0f : this->focus_pulse_;
	const bool indices_fresh = (this->last_reload_gen_ == this->session_->reload_generation());
	const bool has_valid_current_card =
		indices_fresh && !this->filtered_indices_.empty() &&
		this->filtered_pos_ < this->filtered_indices_.size() &&
		this->filtered_indices_[this->filtered_pos_] < this->session_->pack.cards.size();

	list.set_viewport(this->viewport_);
	list.set_camera(this->camera_);
	list.set_filter(labrador::TextureFilter::point);

	const float eh = std::max(0.0f, this->view_height_ - logical_height);
	const float mid_eh = std::floor(eh * 0.5f);

	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), palette.bg);

	// Header: title, active pack name, and collection completion.
	draw_panel(list, header_panel, palette.border, palette.panel);
	draw_centered_text(list, resources, eff_title, header_title_rect, "CARD GALLERY",
					   palette.accent);

	draw_ui_text(
		list, eff_small, this->pack_name_line_,
		labrador::Vector2F(std::floor(header_sub_rect.x), std::floor(header_sub_rect.y + 2.0f)),
		palette.text_muted);

	const float stats_w =
		measure_ui_text(resources, eff_small, this->collection_line_, cam_scale).x;
	draw_ui_text(list, eff_small, this->collection_line_,
				 labrador::Vector2F(std::floor(header_sub_rect.x + header_sub_rect.width - stats_w),
									std::floor(header_sub_rect.y + 2.0f)),
				 this->collection_complete_ ? palette.success : palette.accent);

	// Filter & LIST/CARD mode bar.
	const int extra_filters = this->filter_.active_count(OwnershipFilter::all, false);
	draw_button(list, resources, small_font, filter_all_btn, "ALL", palette, true,
				this->filter_.ownership == OwnershipFilter::all);
	draw_button(list, resources, small_font, filter_owned_btn, "OWN", palette, true,
				this->filter_.ownership == OwnershipFilter::owned);
	draw_button(list, resources, small_font, filter_missing_btn, "MISS", palette, true,
				this->filter_.ownership == OwnershipFilter::missing);
	draw_button(list, resources, small_font, filter_sheet_btn, gallery_filter_label(extra_filters),
				palette, true, extra_filters > 0);
	draw_button(list, resources, small_font, view_mode_btn,
				this->view_mode_ == ViewMode::list ? "CARD" : "LIST", palette, true,
				this->view_mode_ == ViewMode::list, this->view_mode_ == ViewMode::list);

	if (this->view_mode_ == ViewMode::list)
	{
		draw_panel(list, list_panel_rect, palette.border, palette.panel_alt, 1.5f);
		if (!indices_fresh || this->filtered_indices_.empty())
		{
			const char* msg = (extra_filters > 0) ? "No cards match filters." : "No cards found.";
			draw_centered_text(
				list, resources, eff_mono, list_panel_rect,
				truncate_text(resources, eff_mono, msg, list_panel_rect.width - 16.0f, cam_scale),
				palette.text_muted);
		}
		else
		{
			const std::size_t cur_page = this->current_list_page();
			const std::size_t start = cur_page * gallery_rows_per_page;
			const std::size_t end =
				std::min(start + gallery_rows_per_page, this->filtered_indices_.size());
			for (std::size_t i = start; i < end; ++i)
			{
				const std::size_t card_idx = this->filtered_indices_[i];
				if (card_idx >= this->session_->pack.cards.size())
				{
					continue;
				}
				const rules::CardDef& card = this->session_->pack.cards[card_idx];
				const bool foiled = world::is_card_foiled(this->session_->save, card.id);
				const labrador::RectangleF row = gallery_row_rect(i - start);
				const bool is_current = (i == this->filtered_pos_);
				draw_panel(list, row,
						   is_current ? palette.accent : (foiled ? palette.accent : palette.border),
						   is_current ? palette.panel_alt : palette.panel,
						   (is_current || foiled) ? 1.5f : 1.0f);
				if (foiled)
				{
					draw_foil_shimmer(list, row,
									  this->focus_pulse_ + static_cast<float>(i - start) * 0.35f,
									  reduce_motion, this->foil_tilt_);
				}

				const labrador::Colour accent = card_accent_colour(card, palette);
				list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 2.0f, 5.0f, 24.0f),
							   accent);
				list.draw_rect(labrador::RectangleF(row.x + 2.0f, row.y + 26.0f, 5.0f, 11.0f),
							   rarity_colour(card.rarity, palette));

				draw_ui_text(
					list, eff_mono,
					truncate_text(resources, eff_mono, card.name, foiled ? 148.0f : 178.0f,
								  cam_scale),
					labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 4.0f)),
					is_current ? palette.accent : palette.text);
				if (foiled)
				{
					const labrador::RectangleF foil_pill(row.x + 162.0f, row.y + 4.0f, 30.0f,
														 13.0f);
					draw_panel(list, foil_pill, palette.text, palette.accent, 1.0f);
					draw_centered_text(list, resources, small_font, foil_pill, "FOIL",
									   contrasting_ink(palette.accent));
				}
				const std::string meta_text = compact_card_meta_text(card);
				draw_ui_text(
					list, eff_small, meta_text,
					labrador::Vector2F(std::floor(row.x + 11.0f), std::floor(row.y + 23.0f)),
					palette.text_muted);

				if (card.type != rules::CardType::land)
				{
					const float meta_w =
						measure_ui_text(resources, eff_small, meta_text, cam_scale).x;
					const float mana_max_w = std::clamp(
						(row.x + 188.0f) - (row.x + 11.0f + meta_w + 6.0f), 24.0f, 76.0f);
					draw_mana_cost(list, resources, small_font, row.x + 188.0f, row.y + 28.0f,
								   card.cost, palette, 4.0f, mana_max_w, card.has_x_cost);
				}
				else
				{
					const std::vector<rules::ManaColor> colors = rules::card_mana_colors(card);
					const float meta_w =
						measure_ui_text(resources, eff_small, meta_text, cam_scale).x;
					const float min_px = row.x + 11.0f + meta_w + 8.0f;
					float px = row.x + 183.0f;
					for (auto it = colors.rbegin(); it != colors.rend(); ++it)
					{
						if (px < min_px)
						{
							break;
						}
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
					draw_centered_text(
						list, resources, eff_small, pill,
						truncate_text(resources, eff_small, "BASIC", pill.width - 6.0f, cam_scale),
						palette.accent);
				}
				else
				{
					const int owned = world::owned_card_count(this->session_->save,
															  this->session_->pack, card.id);
					if (owned > 0)
					{
						draw_panel(list, pill, palette.success,
								   palette.success.premultiplied(0.22f), 1.0f);
						draw_centered_text(list, resources, eff_small, pill,
										   "x" + std::to_string(owned), palette.success);
					}
					else
					{
						draw_panel(list, pill, palette.border, palette.bg, 1.0f);
						draw_centered_text(list, resources, eff_small, pill,
										   truncate_text(resources, eff_small, "NONE",
														 pill.width - 6.0f, cam_scale),
										   palette.text_muted);
					}
				}
			}
		}

		// Quick jump scrubber panel for instant navigation across 144+ cards.
		const std::size_t pages = this->list_page_count();
		const std::size_t cur_page = this->current_list_page();
		const std::string jump_txt =
			"PG " + std::to_string(cur_page + 1) + "/" + std::to_string(pages);
		draw_panel(list, offset_rect_y(jump_panel_rect, eh), palette.border, palette.panel, 1.5f);
		draw_button(list, resources, small_font, offset_rect_y(jump_back5_btn, eh), "-5 PG",
					palette, cur_page > 0);
		draw_centered_text(
			list, resources, eff_mono, offset_rect_y(jump_label_rect, eh),
			truncate_text(resources, eff_mono, jump_txt, jump_label_rect.width - 4.0f, cam_scale),
			palette.accent);
		draw_button(list, resources, small_font, offset_rect_y(jump_fwd5_btn, eh), "+5 PG", palette,
					cur_page + 1 < pages);

		const labrador::RectangleF track = offset_rect_y(jump_track_rect, eh);
		draw_panel(list, track, palette.border, palette.bg, 1.5f);
		const float inner_w = track.width - 6.0f;
		const float progress =
			(pages > 1) ? (static_cast<float>(cur_page) / static_cast<float>(pages - 1)) : 0.0f;
		const float fill_w = std::max(8.0f, std::round(inner_w * progress));
		const float thumb_w = std::max(
			18.0f, std::floor(inner_w / static_cast<float>(std::max<std::size_t>(1, pages))));
		const float thumb_x = track.x + 3.0f + std::round((inner_w - thumb_w) * progress);
		list.draw_rect(labrador::RectangleF(track.x + 3.0f, track.y + 3.0f,
											pages > 1 ? fill_w : inner_w, track.height - 6.0f),
					   palette.panel_alt);
		if (pages > 1)
		{
			const std::size_t ticks = std::min<std::size_t>(pages, 25);
			for (std::size_t t = 0; t < ticks; ++t)
			{
				const float tf =
					(ticks > 1) ? (static_cast<float>(t) / static_cast<float>(ticks - 1)) : 0.0f;
				const float tx = track.x + 4.0f + std::round((inner_w - 2.0f) * tf);
				list.draw_rect(labrador::RectangleF(tx, track.y + track.height - 8.0f, 1.0f, 4.0f),
							   palette.border);
			}
		}
		draw_panel(list,
				   labrador::RectangleF(thumb_x, track.y + 3.0f, thumb_w, track.height - 6.0f),
				   palette.text, palette.accent, 1.0f);
	}
	else if (has_valid_current_card)
	{
		const rules::CardDef& card =
			this->session_->pack.cards[this->filtered_indices_[this->filtered_pos_]];
		const bool multi_face = is_gallery_multi_face(card);
		const bool showing_back = multi_face && this->showing_back_face_;
		const rules::CardDef display_card =
			showing_back ? rules::make_face_card_def(card, *card.back_face) : card;
		const bool foiled = world::is_card_foiled(this->session_->save, card.id);
		const GalleryRuntimeState* rt = find_runtime_state(this);
		const float inspector_scroll = (rt != nullptr) ? rt->inspector_scroll : 0.0f;
		draw_card_inspector_overlay(
			list, resources, title_font, mono_font, small_font, display_card, nullptr,
			this->wrapped_rules_, this->wrapped_flavor_, palette, false,
			"Tap card sides to browse", &this->session_->assets, {}, nullptr, nullptr, {},
			this->view_height_, inspector_scroll, true, foiled, this->focus_pulse_, reduce_motion,
			this->foil_tilt_);
		if (multi_face)
		{
			draw_gallery_flip_pill(list, resources, small_font,
								   gallery_flip_pill(this->view_height_), showing_back, palette);
		}

		// Prominent owned status badge pill + quick CRAFT / SALVAGE bar.
		if (this->current_is_land_)
		{
			const labrador::RectangleF badge_rect = offset_rect_y(owned_badge_rect, eh);
			draw_panel(list, badge_rect, palette.accent, palette.panel_alt, 1.5f);
			draw_centered_text(list, resources, eff_mono, badge_rect,
							   truncate_text(resources, eff_mono, this->owned_badge_text_,
											 badge_rect.width - 10.0f, cam_scale),
							   palette.accent);
		}
		else
		{
			const labrador::RectangleF badge_rect = offset_rect_y(owned_compact_rect, eh);
			const std::string badge_lbl = truncate_text(
				resources, eff_small, this->owned_badge_text_, badge_rect.width - 8.0f, cam_scale);
			if (this->current_owned_count_ > 0)
			{
				draw_panel(list, badge_rect, palette.success, palette.success, 1.5f);
				draw_centered_text(list, resources, eff_small, badge_rect, badge_lbl,
								   contrasting_ink(palette.success));
			}
			else
			{
				draw_panel(list, badge_rect, palette.panel_alt, palette.bg, 1.5f);
				draw_centered_text(list, resources, eff_small, badge_rect, badge_lbl,
								   palette.text_muted);
			}

			const int craft_cost = world::single_card_craft_cost(this->session_->pack, card);
			const bool can_craft =
				world::can_craft_single_card(this->session_->save, this->session_->pack, card.id);
			const std::string craft_lbl =
				(craft_cost > 0) ? ("CRAFT " + std::to_string(craft_cost)) : "CRAFT";
			draw_button(list, resources, small_font, offset_rect_y(detail_craft_btn, eh), craft_lbl,
						palette, can_craft, false, can_craft);

			const bool can_salvage =
				world::can_salvage_card(this->session_->save, this->session_->pack, card.id);
			const int slvg_shards =
				world::shard_refund_for_rarity(this->session_->pack, card.rarity);
			const int slvg_coins = salvage_coin_refund(this->session_->pack, card.rarity);
			const std::string slvg_lbl =
				can_salvage ? (slvg_shards > 0 ? ("SLVG +" + std::to_string(slvg_shards) + "S")
											   : ("SLVG +" + std::to_string(slvg_coins)))
							: (this->current_owned_count_ == 1 ? "KEEP 1" : "SALVAGE");
			draw_button(list, resources, small_font, offset_rect_y(detail_salvage_btn, eh),
						slvg_lbl, palette, can_salvage, false, false);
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

		draw_centered_text(
			list, resources, eff_mono,
			labrador::RectangleF(empty_frame.x + 12.0f, empty_frame.y + 132.0f,
								 empty_frame.width - 24.0f, 24.0f),
			truncate_text(resources, eff_mono, empty_title, empty_frame.width - 24.0f, cam_scale),
			(extra_filters == 0 && this->filter_.ownership == OwnershipFilter::missing)
				? palette.success
				: palette.accent);
		draw_centered_text(
			list, resources, eff_small,
			labrador::RectangleF(empty_frame.x + 12.0f, empty_frame.y + 162.0f,
								 empty_frame.width - 24.0f, 18.0f),
			truncate_text(resources, eff_small, empty_sub, empty_frame.width - 24.0f, cam_scale),
			palette.text_muted);
	}

	// Filtered counter line.
	draw_centered_text(list, resources, eff_mono, offset_rect_y(counter_rect, eh),
					   truncate_text(resources, eff_mono, this->counter_line_,
									 counter_rect.width - 8.0f, cam_scale),
					   palette.accent);

	// Generous bottom navigation buttons (>= 36px tall).
	const bool can_step = (this->view_mode_ == ViewMode::list)
							  ? (this->list_page_count() > 1)
							  : (this->filtered_indices_.size() > 1);
	draw_button(list, resources, mono_font, offset_rect_y(prev_btn, eh), "PREV", palette, can_step);
	draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "BACK", palette, true,
				true);
	draw_button(list, resources, mono_font, offset_rect_y(next_btn, eh), "NEXT", palette, can_step);

	if (this->filter_sheet_.is_open())
	{
		this->filter_sheet_.draw(
			list, resources, mono_font, small_font, palette, this->filter_,
			this->filter_sheet_options(), static_cast<int>(this->filtered_indices_.size()),
			this->view_height_, this->session_->last_ui_input().show_focus_ring(), ring_pulse);
	}
	else if (!this->confirm_salvage_open_ && this->session_->last_ui_input().show_focus_ring())
	{
		const bool detail_actions = has_valid_current_card && this->has_detail_actions();
		const std::size_t vis_focus_row =
			std::min(this->list_focus_row_, gallery_rows_per_page - 1u);
		labrador::RectangleF target = (this->view_mode_ == ViewMode::list)
										  ? ((!indices_fresh || this->filtered_indices_.empty())
												 ? list_panel_rect
												 : gallery_row_rect(vis_focus_row))
										  : offset_rect_y(card_frame_rect, mid_eh);
		if (this->focus_zone_ == 0)
		{
			if (this->focus_col_ == 0)
				target = filter_all_btn;
			else if (this->focus_col_ == 1)
				target = filter_owned_btn;
			else if (this->focus_col_ == 2)
				target = filter_missing_btn;
			else if (this->focus_col_ == 3)
				target = filter_sheet_btn;
			else
				target = view_mode_btn;
		}
		else if (this->focus_zone_ == 3 && detail_actions)
		{
			target =
				offset_rect_y(this->focus_col_ == 0 ? detail_craft_btn : detail_salvage_btn, eh);
		}
		else if (this->focus_zone_ == 2)
		{
			if (this->focus_col_ == 0)
				target = offset_rect_y(prev_btn, eh);
			else if (this->focus_col_ == 1)
				target = offset_rect_y(back_btn, eh);
			else
				target = offset_rect_y(next_btn, eh);
		}
		draw_focus_ring(list, target, palette, ring_pulse);
	}

	if (this->confirm_salvage_open_ && !this->salvage_card_id_.empty())
	{
		const rules::CardDef* card = world::find_card(this->session_->pack, this->salvage_card_id_);
		if (card != nullptr)
		{
			const int owned =
				world::owned_card_count(this->session_->save, this->session_->pack, card->id);
			const bool can_salvage =
				world::can_salvage_card(this->session_->save, this->session_->pack, card->id);
			const int coins = salvage_coin_refund(this->session_->pack, card->rarity);
			const int shards = world::shard_refund_for_rarity(this->session_->pack, card->rarity);
			const GallerySalvageLayout modal = gallery_salvage_layout(this->view_height_);

			list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
						   labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, modal.panel, palette.danger, palette.panel, 2.0f);
			draw_centered_text(list, resources, eff_mono,
							   labrador::RectangleF(modal.panel.x + 8.0f, modal.panel.y + 10.0f,
													modal.panel.width - 16.0f, 20.0f),
							   truncate_text(resources, eff_mono, "SALVAGE 1 COPY?",
											 modal.panel.width - 16.0f, cam_scale),
							   palette.danger);
			draw_centered_text(list, resources, eff_small,
							   labrador::RectangleF(modal.panel.x + 8.0f, modal.panel.y + 34.0f,
													modal.panel.width - 16.0f, 16.0f),
							   truncate_text(resources, eff_small, card->name,
											 modal.panel.width - 20.0f, cam_scale),
							   palette.text);
			const std::string owned_line = owned <= 1
											   ? "Keep at least 1 copy."
											   : ("Owned: " + std::to_string(owned) + " -> " +
												  std::to_string(std::max(0, owned - 1)));
			draw_centered_text(list, resources, eff_small,
							   labrador::RectangleF(modal.panel.x + 8.0f, modal.panel.y + 54.0f,
													modal.panel.width - 16.0f, 16.0f),
							   truncate_text(resources, eff_small, owned_line,
											 modal.panel.width - 18.0f, cam_scale),
							   owned <= 1 ? palette.danger : palette.text_muted);
			std::string refund_line =
				"+" + std::to_string(coins) + " " + this->session_->pack.currency_name;
			if (shards > 0)
			{
				refund_line += "  +" + std::to_string(shards) + " Crafting Shards";
			}
			draw_centered_text(list, resources, eff_small,
							   labrador::RectangleF(modal.panel.x + 8.0f, modal.panel.y + 74.0f,
													modal.panel.width - 16.0f, 16.0f),
							   truncate_text(resources, eff_small, refund_line,
											 modal.panel.width - 18.0f, cam_scale),
							   palette.success);
			draw_button(list, resources, mono_font, modal.confirm_btn, "SALVAGE", palette,
						can_salvage, false, false);
			draw_button(list, resources, mono_font, modal.cancel_btn, "CANCEL", palette, true,
						false, true);
			if (this->session_->last_ui_input().show_focus_ring())
			{
				draw_focus_ring(
					list, this->confirm_salvage_focus_ == 0 ? modal.confirm_btn : modal.cancel_btn,
					palette, ring_pulse);
			}
		}
	}

	if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
	{
		const labrador::RectangleF toast(14.0f, 52.0f, 260.0f, 22.0f);
		draw_panel(list, toast, palette.accent, palette.bg, 1.5f);
		draw_centered_text(
			list, resources, eff_small, toast,
			truncate_text(resources, eff_small, this->toast_text_, toast.width - 12.0f, cam_scale),
			palette.accent);
	}

	this->session_->draw_status_banner(list, resources, this->view_height_);
}
} // namespace manaclub::game
