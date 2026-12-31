#include "game/states/starter_picker_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "game/states/club_overworld_state.h"
#include "game/states/title_state.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t max_key_cards = 4;

		const labrador::RectangleF prev_deck_btn(16.0f, 65.0f, 36.0f, 36.0f);
		const labrador::RectangleF next_deck_btn(236.0f, 65.0f, 36.0f, 36.0f);

		const labrador::RectangleF start_btn_with_back(16.0f, 412.0f, 256.0f, 42.0f);
		const labrador::RectangleF back_btn(16.0f, 462.0f, 256.0f, 38.0f);
		const labrador::RectangleF start_btn_solo(16.0f, 434.0f, 256.0f, 44.0f);

		labrador::RectangleF key_card_rect(std::size_t slot) noexcept
		{
			const float col = static_cast<float>(slot % 2);
			const float row = static_cast<float>(slot / 2);
			return labrador::RectangleF(21.0f + col * 128.0f, 186.0f + row * 104.0f, 118.0f, 94.0f);
		}
	}

	StarterPickerState::StarterPickerState(std::shared_ptr<GameSession> session, bool allow_back)
		: session_(std::move(session))
		, allow_back_(allow_back)
	{
		if (this->session_ == nullptr)
		{
			throw std::invalid_argument("StarterPickerState requires a non-null GameSession.");
		}
	}

	void StarterPickerState::init()
	{
		this->deck_index_ = 0;
		this->inspected_card_id_.reset();
		this->focus_index_ = 0;
		this->focus_pulse_ = 0.0f;
		this->session_->stop_rumble();
		this->rebuild_preview();
		this->refresh_view();
	}

	void StarterPickerState::refresh_view()
	{
		if (this->session_->app == nullptr)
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

	void StarterPickerState::step_deck(int delta)
	{
		const auto& starters = this->session_->pack.starter_deck_ids;
		if (starters.empty())
		{
			return;
		}
		const int count = static_cast<int>(starters.size());
		int next = (static_cast<int>(this->deck_index_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->deck_index_ = static_cast<std::size_t>(next);
		this->inspected_card_id_.reset();
		this->rebuild_preview();
	}

	void StarterPickerState::rebuild_preview()
	{
		this->current_deck_id_.clear();
		this->current_deck_name_.clear();
		this->land_count_ = 0;
		this->creature_count_ = 0;
		this->spell_count_ = 0;
		this->deck_colors_.fill(false);
		this->key_card_ids_.clear();

		const auto& pack = this->session_->pack;
		if (pack.starter_deck_ids.empty())
		{
			return;
		}
		if (this->deck_index_ >= pack.starter_deck_ids.size())
		{
			this->deck_index_ = 0;
		}

		this->current_deck_id_ = pack.starter_deck_ids[this->deck_index_];
		const world::DeckDef* deck = world::find_deck(pack, this->current_deck_id_);
		if (deck == nullptr)
		{
			this->current_deck_name_ = this->current_deck_id_;
			return;
		}
		this->current_deck_name_ = deck->name;

		struct Candidate
		{
			std::string id;
			int rarity_rank = 0;
			int mana_value = 0;
			std::size_t order = 0;
		};
		std::vector<Candidate> candidates;

		for (std::size_t i = 0; i < deck->entries.size(); ++i)
		{
			const world::DeckEntry& entry = deck->entries[i];
			const rules::CardDef* card = world::find_card(pack, entry.card_id);
			if (card == nullptr)
			{
				continue;
			}

			if (card->type == rules::CardType::land)
			{
				this->land_count_ += entry.count;
				for (const rules::ManaColor mc : rules::card_mana_colors(*card))
				{
					this->deck_colors_[rules::color_index(mc)] = true;
				}
				continue;
			}

			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (card->cost.colored[c] > 0)
				{
					this->deck_colors_[c] = true;
				}
			}

			if (card->type == rules::CardType::creature)
			{
				this->creature_count_ += entry.count;
			}
			else
			{
				this->spell_count_ += entry.count;
			}

			const bool already_added = std::any_of(
				candidates.begin(), candidates.end(),
				[&](const Candidate& cand) { return cand.id == card->id; });
			if (!already_added)
			{
				int rank = 0;
				switch (card->rarity)
				{
				case rules::CardRarity::rare: rank = 2; break;
				case rules::CardRarity::uncommon: rank = 1; break;
				case rules::CardRarity::common: rank = 0; break;
				}
				candidates.push_back(Candidate{ card->id, rank, card->cost.total(), i });
			}
		}

		std::sort(
			candidates.begin(), candidates.end(),
			[](const Candidate& a, const Candidate& b)
			{
				if (a.rarity_rank != b.rarity_rank) return a.rarity_rank > b.rarity_rank;
				if (a.mana_value != b.mana_value) return a.mana_value > b.mana_value;
				return a.order < b.order;
			});

		const std::size_t pick_count = std::min(max_key_cards, candidates.size());
		this->key_card_ids_.reserve(pick_count);
		for (std::size_t i = 0; i < pick_count; ++i)
		{
			this->key_card_ids_.push_back(std::move(candidates[i].id));
		}
	}

	void StarterPickerState::open_inspector(const std::string& card_id)
	{
		const rules::CardDef* card = world::find_card(this->session_->pack, card_id);
		if (card == nullptr)
		{
			return;
		}
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->inspected_card_id_ = card_id;
		this->wrapped_rules_ =
			resources->wrap_text(this->session_->mono_font, card->rules_text, 218.0f);
		this->wrapped_flavor_ =
			resources->wrap_text(this->session_->small_font, card->flavor_text, 218.0f);
	}

	void StarterPickerState::start_adventure()
	{
		if (this->current_deck_id_.empty())
		{
			return;
		}
		this->session_->stop_rumble();
		this->session_->start_new_game_with_starter(this->current_deck_id_);
		this->context()->transition_to(std::make_unique<ClubOverworldState>(this->session_));
	}

	void StarterPickerState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->focus_pulse_ += dt;

		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->session_->app->mouse(), *this->session_->app->touch(),
			this->camera_, this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		if (ui.is_pressed(UiNavAction::cancel))
		{
			if (this->inspected_card_id_.has_value())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->inspected_card_id_.reset();
			}
			else if (this->allow_back_)
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->transition_to(std::make_unique<TitleState>(this->session_));
			}
			return;
		}

		if (this->inspected_card_id_.has_value())
		{
			if (ui.is_pressed(UiNavAction::confirm) || ptr.tap_released)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->inspected_card_id_.reset();
			}
			return;
		}

		const bool can_cycle = this->session_->pack.starter_deck_ids.size() > 1;
		const std::size_t key_count = this->key_card_ids_.size();
		const std::size_t start_idx = 1 + key_count;
		const std::size_t back_idx = start_idx + 1;
		const std::size_t item_count = this->allow_back_ ? (back_idx + 1) : (start_idx + 1);
		if (this->focus_index_ >= item_count)
		{
			this->focus_index_ = 0;
		}

		if (can_cycle && ui.is_pressed(UiNavAction::tab_prev))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->step_deck(-1);
			return;
		}
		if (can_cycle && ui.is_pressed(UiNavAction::tab_next))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->step_deck(1);
			return;
		}

		if (ui.is_pressed(UiNavAction::up))
		{
			this->focus_index_ = (this->focus_index_ + item_count - 1) % item_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->focus_index_ = (this->focus_index_ + 1) % item_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}

		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::right))
		{
			const int lr = ui.is_pressed(UiNavAction::right) ? 1 : -1;
			if (this->focus_index_ >= 1 && this->focus_index_ <= key_count)
			{
				const std::size_t cur = this->focus_index_ - 1;
				const std::size_t next = (cur + key_count + static_cast<std::size_t>(lr > 0 ? 1 : -1)) % key_count;
				this->focus_index_ = 1 + next;
				this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				return;
			}
			if (can_cycle)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->step_deck(lr);
				return;
			}
		}

		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->focus_index_ == 0)
			{
				if (!this->current_deck_id_.empty())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->start_adventure();
				}
			}
			else if (this->focus_index_ <= key_count)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(this->key_card_ids_[this->focus_index_ - 1]);
			}
			else if (this->focus_index_ == start_idx)
			{
				if (!this->current_deck_id_.empty())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->start_adventure();
				}
			}
			else if (this->allow_back_)
			{
				this->session_->stop_rumble();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->context()->transition_to(std::make_unique<TitleState>(this->session_));
			}
			return;
		}

		if (!ptr.tap_released)
		{
			return;
		}

		if (can_cycle && contains(prev_deck_btn, ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->step_deck(-1);
			return;
		}
		if (can_cycle && contains(next_deck_btn, ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->step_deck(1);
			return;
		}

		for (std::size_t i = 0; i < this->key_card_ids_.size(); ++i)
		{
			if (contains(key_card_rect(i), ptr.pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(this->key_card_ids_[i]);
				return;
			}
		}

		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const labrador::RectangleF start_rect = offset_rect_y(
			this->allow_back_ ? start_btn_with_back : start_btn_solo, eh);
		if (!this->current_deck_id_.empty() && contains(start_rect, ptr.pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->start_adventure();
			return;
		}

		if (this->allow_back_ && contains(offset_rect_y(back_btn, eh), ptr.pos))
		{
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->transition_to(std::make_unique<TitleState>(this->session_));
		}
	}

	void StarterPickerState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void StarterPickerState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		const GameSession& session = *this->session_;
		const PaletteColours& palette = session.palette;
		const labrador::RenderResources& resources = *this->session_->app->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		const float eh = std::max(0.0f, this->view_height_ - logical_height);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			palette.bg);

		// Header
		draw_panel(list, labrador::RectangleF(12.0f, 10.0f, 264.0f, 44.0f),
			palette.border, palette.panel, 1.5f);
		draw_centered_text(
			list, resources, session.title_font,
			labrador::RectangleF(12.0f, 13.0f, 264.0f, 24.0f),
			"CHOOSE STARTER", palette.accent);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(12.0f, 37.0f, 264.0f, 13.0f),
			session.pack.display_name, palette.text_muted);

		// Deck selector row
		const std::size_t starter_count = session.pack.starter_deck_ids.size();
		const bool can_cycle = starter_count > 1;
		draw_panel(list, labrador::RectangleF(12.0f, 60.0f, 264.0f, 46.0f),
			palette.accent, palette.panel, 2.0f);
		draw_button(list, resources, session.mono_font, prev_deck_btn, "<", palette, can_cycle);
		draw_button(list, resources, session.mono_font, next_deck_btn, ">", palette, can_cycle);

		draw_centered_text(
			list, resources, session.mono_font,
			labrador::RectangleF(56.0f, 66.0f, 176.0f, 20.0f),
			truncate_text(resources, session.mono_font, this->current_deck_name_, 170.0f),
			palette.text);
		const std::string index_label = starter_count > 0
			? ("Deck " + std::to_string(this->deck_index_ + 1) + " / " + std::to_string(starter_count))
			: "No Starter Decks";
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(56.0f, 86.0f, 176.0f, 14.0f),
			index_label, palette.text_muted);

		// Mana color pips + card type breakdown
		draw_panel(list, labrador::RectangleF(12.0f, 112.0f, 264.0f, 46.0f),
			palette.border, palette.panel_alt, 1.5f);

		std::size_t active_color_count = 0;
		for (const bool present : this->deck_colors_)
		{
			if (present)
			{
				++active_color_count;
			}
		}
		if (active_color_count > 0)
		{
			const float step = 20.0f;
			const float total_w = static_cast<float>(active_color_count - 1) * step;
			float cx = logical_width * 0.5f - total_w * 0.5f;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (!this->deck_colors_[c])
				{
					continue;
				}
				const char sym = rules::to_char(static_cast<rules::ManaColor>(c));
				draw_mana_pip(
					list, resources, session.small_font,
					labrador::Vector2F(cx, 126.0f),
					palette.mana_colors[c],
					std::string(1, sym),
					6.0f);
				cx += step;
			}
		}

		const std::string breakdown =
			"Lands: " + std::to_string(this->land_count_) +
			"  Crtr: " + std::to_string(this->creature_count_) +
			"  Spell: " + std::to_string(this->spell_count_);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(18.0f, 139.0f, 252.0f, 14.0f),
			breakdown, palette.text);

		// Key cards 2x2 showcase
		draw_panel(list, labrador::RectangleF(12.0f, 164.0f, 264.0f, 234.0f),
			palette.border, palette.panel_alt, 1.5f);
		draw_centered_text(
			list, resources, session.small_font,
			labrador::RectangleF(12.0f, 169.0f, 264.0f, 14.0f),
			"KEY CARDS  (TAP TO INSPECT)", palette.accent);

		for (std::size_t i = 0; i < this->key_card_ids_.size(); ++i)
		{
			const rules::CardDef* card = world::find_card(session.pack, this->key_card_ids_[i]);
			if (card == nullptr)
			{
				continue;
			}
			draw_hand_card_tile(
				list,
				resources,
				session.small_font,
				key_card_rect(i),
				*card,
				palette,
				false,
				false,
				&session.assets);
		}

		// Footer buttons
		const labrador::RectangleF start_rect = offset_rect_y(
			this->allow_back_ ? start_btn_with_back : start_btn_solo, eh);
		draw_button(
			list, resources, session.mono_font, start_rect,
			"START ADVENTURE", palette,
			!this->current_deck_id_.empty(), false, !this->current_deck_id_.empty());
		if (this->allow_back_)
		{
			draw_button(list, resources, session.mono_font, offset_rect_y(back_btn, eh), "BACK", palette);
		}

		if (session.last_ui_input().show_focus_ring() && !this->inspected_card_id_.has_value())
		{
			const std::size_t key_count = this->key_card_ids_.size();
			const std::size_t start_idx = 1 + key_count;
			labrador::RectangleF target(12.0f, 60.0f, 264.0f, 46.0f);
			if (this->focus_index_ == 0)
			{
				target = labrador::RectangleF(12.0f, 60.0f, 264.0f, 46.0f);
			}
			else if (this->focus_index_ <= key_count)
			{
				target = key_card_rect(this->focus_index_ - 1);
			}
			else if (this->focus_index_ == start_idx)
			{
				target = start_rect;
			}
			else
			{
				target = offset_rect_y(back_btn, eh);
			}
			draw_focus_ring(list, target, palette, this->focus_pulse_);
		}

		// Card inspector overlay
		if (this->inspected_card_id_.has_value())
		{
			const rules::CardDef* card = world::find_card(session.pack, *this->inspected_card_id_);
			if (card != nullptr)
			{
				draw_card_inspector_overlay(
					list,
					resources,
					session.title_font,
					session.mono_font,
					session.small_font,
					*card,
					nullptr,
					this->wrapped_rules_,
					this->wrapped_flavor_,
					palette,
					true,
					"Tap anywhere / Esc to close",
					&session.assets,
					{},
					nullptr,
					nullptr,
					{},
					this->view_height_);
			}
		}
	}
}
