#include "game/states/club_hall_state.h"

#include "engine/app/content_root.h"
#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/pack_loader.h"
#include "game/save_io.h"
#include "game/states/card_gallery_state.h"
#include "game/states/duel_state.h"

#include <algorithm>
#include <string>

namespace manaclub::game
{
	namespace
	{
		constexpr std::size_t npcs_per_page = 4;

		std::string join_path(const std::string& base, const std::string& leaf)
		{
			if (base.empty() || base.back() == '/' || base.back() == '\\')
			{
				return base + leaf;
			}
			return base + "/" + leaf;
		}

		const labrador::RectangleF deck_prev_btn(18.0f, 76.0f, 26.0f, 26.0f);
		const labrador::RectangleF deck_next_btn(244.0f, 76.0f, 26.0f, 26.0f);

		const labrador::RectangleF club_prev_btn(18.0f, 114.0f, 26.0f, 24.0f);
		const labrador::RectangleF club_next_btn(244.0f, 114.0f, 26.0f, 24.0f);

		const labrador::RectangleF gallery_btn(12.0f, 456.0f, 176.0f, 40.0f);
		const labrador::RectangleF quit_btn(196.0f, 456.0f, 80.0f, 40.0f);

		const labrador::RectangleF modal_duel_btn(34.0f, 318.0f, 108.0f, 38.0f);
		const labrador::RectangleF modal_back_btn(148.0f, 318.0f, 106.0f, 38.0f);

		labrador::RectangleF npc_card_rect(std::size_t slot) noexcept
		{
			return labrador::RectangleF(12.0f, 152.0f + static_cast<float>(slot) * 68.0f, 264.0f, 60.0f);
		}
	}

	ClubHallState::ClubHallState(labrador::Application* app, bool enable_saves)
		: app_(app)
		, enable_saves_(enable_saves)
	{
	}

	void ClubHallState::init()
	{
		labrador::RenderResources* resources = this->app_->render_resources();
		this->title_font_ = resources->resolve_sprite_font("ui_title");
		this->mono_font_ = resources->resolve_sprite_font("ui_mono");
		this->small_font_ = resources->resolve_sprite_font("ui_small");

		const std::string content_root = labrador::executable_directory();
		const std::string active_pack_id = read_active_pack_id(content_root);
		const std::string pack_dir = join_path(join_path(content_root, "packs"), active_pack_id);
		this->pack_ = load_pack_from_directory(pack_dir);
		this->palette_ = build_palette(this->pack_.palette);
		this->save_ = this->enable_saves_
			? load_campaign_save(this->pack_)
			: world::make_default_save(this->pack_);

		this->club_index_ = 0;
		this->npc_page_ = 0;
		this->modal_npc_index_.reset();
		this->refresh_view();
	}

	void ClubHallState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->app_->resolution_manager()->resolution_vec();
		this->viewport_ = labrador::Viewport(
			labrador::RectangleF(labrador::Vector2F::zero, resolution));
		this->camera_ = labrador::Camera::frame(
			labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
			this->viewport_);
	}

	void ClubHallState::persist_save()
	{
		if (this->enable_saves_)
		{
			save_campaign_save(this->save_);
		}
	}

	void ClubHallState::cycle_deck(int delta)
	{
		if (this->pack_.starter_deck_ids.empty())
		{
			return;
		}
		const auto& starters = this->pack_.starter_deck_ids;
		std::size_t current = 0;
		for (std::size_t i = 0; i < starters.size(); ++i)
		{
			if (starters[i] == this->save_.selected_deck_id)
			{
				current = i;
				break;
			}
		}
		const int count = static_cast<int>(starters.size());
		int next = (static_cast<int>(current) + delta) % count;
		if (next < 0) next += count;
		this->save_.selected_deck_id = starters[static_cast<std::size_t>(next)];
		this->persist_save();
	}

	void ClubHallState::cycle_club(int delta)
	{
		if (this->pack_.clubs.empty())
		{
			return;
		}
		const int count = static_cast<int>(this->pack_.clubs.size());
		int next = (static_cast<int>(this->club_index_) + delta) % count;
		if (next < 0) next += count;
		this->club_index_ = static_cast<std::size_t>(next);
		this->npc_page_ = 0;
	}

	void ClubHallState::open_npc_modal(std::size_t npc_index)
	{
		if (this->club_index_ >= this->pack_.clubs.size())
		{
			return;
		}
		const auto& club = this->pack_.clubs[this->club_index_];
		if (npc_index >= club.npcs.size())
		{
			return;
		}
		const labrador::RenderResources* resources = this->app_->render_resources();
		this->modal_npc_index_ = npc_index;
		this->modal_wrapped_greeting_ = resources->wrap_text(
			this->mono_font_, club.npcs[npc_index].greeting, 214.0f);
	}

	void ClubHallState::launch_selected_duel()
	{
		if (!this->modal_npc_index_.has_value() ||
			this->club_index_ >= this->pack_.clubs.size())
		{
			return;
		}
		const auto& club = this->pack_.clubs[this->club_index_];
		const auto& npc = club.npcs[*this->modal_npc_index_];
		const std::string club_id = club.id;
		const std::string npc_id = npc.id;
		this->modal_npc_index_.reset();

		const std::uint64_t seed = this->next_seed_;
		this->next_seed_ += 17;

		this->context()->push(std::make_unique<DuelState>(
			this->app_,
			&this->pack_,
			this->palette_,
			this->save_.selected_deck_id,
			club_id,
			npc,
			seed,
			[this, club_id, npc_id](int outcome) -> world::DuelRewardSummary
			{
				const world::DuelRewardSummary reward =
					world::apply_duel_result(this->save_, this->pack_, club_id, npc_id, outcome);
				this->persist_save();
				return reward;
			}));
	}

	void ClubHallState::update(float dt)
	{
		const labrador::Keyboard& keyboard = *this->app_->keyboard();
		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->app_->mouse(), *this->app_->touch(),
			this->camera_, this->viewport_);

		if (keyboard.pressed(labrador::Key::escape))
		{
			if (this->modal_npc_index_.has_value())
			{
				this->modal_npc_index_.reset();
			}
			else
			{
				this->app_->quit();
				return;
			}
		}

		if (!ptr.tap_released)
		{
			return;
		}

		if (this->modal_npc_index_.has_value())
		{
			if (contains(modal_duel_btn, ptr.pos))
			{
				this->launch_selected_duel();
			}
			else if (contains(modal_back_btn, ptr.pos))
			{
				this->modal_npc_index_.reset();
			}
			return;
		}

		if (contains(deck_prev_btn, ptr.pos))
		{
			this->cycle_deck(-1);
			return;
		}
		if (contains(deck_next_btn, ptr.pos))
		{
			this->cycle_deck(1);
			return;
		}
		if (contains(club_prev_btn, ptr.pos))
		{
			this->cycle_club(-1);
			return;
		}
		if (contains(club_next_btn, ptr.pos))
		{
			this->cycle_club(1);
			return;
		}
		if (contains(gallery_btn, ptr.pos))
		{
			this->context()->push(std::make_unique<CardGalleryState>(
				this->app_, &this->pack_, this->palette_));
			return;
		}
		if (contains(quit_btn, ptr.pos))
		{
			this->app_->quit();
			return;
		}

		if (this->club_index_ < this->pack_.clubs.size())
		{
			const auto& club = this->pack_.clubs[this->club_index_];
			const std::size_t start = this->npc_page_ * npcs_per_page;
			for (std::size_t slot = 0; slot < npcs_per_page; ++slot)
			{
				const std::size_t idx = start + slot;
				if (idx >= club.npcs.size()) break;
				if (contains(npc_card_rect(slot), ptr.pos))
				{
					this->open_npc_modal(idx);
					return;
				}
			}
		}
	}

	void ClubHallState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void ClubHallState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}
		const labrador::RenderResources& resources = *this->app_->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
			this->palette_.bg);

		// Header banner
		draw_panel(list, labrador::RectangleF(12.0f, 10.0f, 264.0f, 54.0f),
			this->palette_.border, this->palette_.panel);
		list.draw_text(this->title_font_, "MANACLUB",
			labrador::Vector2F(20.0f, 14.0f), this->palette_.accent);
		list.draw_text(this->small_font_, this->pack_.display_name,
			labrador::Vector2F(20.0f, 36.0f), this->palette_.text);
		const std::string stats =
			std::to_string(this->save_.currency) + " " + this->pack_.currency_name +
			" | " + std::to_string(this->save_.earned_badge_club_ids.size()) + "/" +
			std::to_string(this->pack_.clubs.size()) + " Badges";
		list.draw_text(this->small_font_, stats,
			labrador::Vector2F(20.0f, 49.0f), this->palette_.success);
		const std::string record =
			std::to_string(this->save_.wins) + "W-" +
			std::to_string(this->save_.losses) + "L";
		list.draw_text(this->small_font_, record,
			labrador::Vector2F(224.0f, 18.0f), this->palette_.text_muted);

		// Starter deck selector
		draw_panel(list, labrador::RectangleF(12.0f, 70.0f, 264.0f, 36.0f),
			this->palette_.border, this->palette_.panel);
		const world::DeckDef* deck = world::find_deck(this->pack_, this->save_.selected_deck_id);
		const std::string deck_label = "Deck: " + (deck != nullptr ? deck->name : this->save_.selected_deck_id);
		draw_button(list, resources, this->mono_font_, deck_prev_btn, "<", this->palette_);
		draw_centered_text(list, resources, this->mono_font_,
			labrador::RectangleF(46.0f, 74.0f, 196.0f, 28.0f),
			truncate_text(resources, this->mono_font_, deck_label, 190.0f),
			this->palette_.text);
		draw_button(list, resources, this->mono_font_, deck_next_btn, ">", this->palette_);

		// Club selector
		draw_panel(list, labrador::RectangleF(12.0f, 110.0f, 264.0f, 32.0f),
			this->palette_.border, this->palette_.panel_alt);
		if (this->club_index_ < this->pack_.clubs.size())
		{
			const auto& club = this->pack_.clubs[this->club_index_];
			const bool has_badge = world::has_club_badge(this->save_, club.id);
			const std::string club_label = club.name + (has_badge ? " [BADGE]" : "");
			draw_button(list, resources, this->mono_font_, club_prev_btn, "<",
				this->palette_, this->pack_.clubs.size() > 1);
			draw_centered_text(list, resources, this->small_font_,
				labrador::RectangleF(46.0f, 112.0f, 196.0f, 28.0f),
				club_label, has_badge ? this->palette_.success : this->palette_.accent);
			draw_button(list, resources, this->mono_font_, club_next_btn, ">",
				this->palette_, this->pack_.clubs.size() > 1);

			// NPC challenge list
			const std::size_t start = this->npc_page_ * npcs_per_page;
			for (std::size_t slot = 0; slot < npcs_per_page; ++slot)
			{
				const std::size_t idx = start + slot;
				if (idx >= club.npcs.size()) break;
				const auto& npc = club.npcs[idx];
				const bool beaten = world::is_npc_defeated(this->save_, npc.id);
				const labrador::RectangleF card = npc_card_rect(slot);
				draw_panel(list, card,
					beaten ? this->palette_.success : this->palette_.border,
					this->palette_.panel, 1.5f);
				list.draw_text(this->mono_font_, npc.name,
					labrador::Vector2F(card.x + 10.0f, card.y + 8.0f), this->palette_.accent);
				list.draw_text(this->small_font_, npc.title,
					labrador::Vector2F(card.x + 10.0f, card.y + 26.0f), this->palette_.text_muted);
				list.draw_text(this->small_font_,
					"Reward: " + std::to_string(npc.reward_currency) + " " + this->pack_.currency_name,
					labrador::Vector2F(card.x + 10.0f, card.y + 42.0f), this->palette_.text);
				draw_centered_text(list, resources, this->small_font_,
					labrador::RectangleF(card.x + card.width - 78.0f, card.y + 18.0f, 70.0f, 22.0f),
					beaten ? "BEATEN" : "CHALLENGE",
					beaten ? this->palette_.success : this->palette_.accent);
			}
		}

		// Footer buttons
		draw_button(list, resources, this->mono_font_, gallery_btn, "CARD GALLERY", this->palette_);
		draw_button(list, resources, this->mono_font_, quit_btn, "QUIT", this->palette_);

		// NPC challenge modal
		if (this->modal_npc_index_.has_value() && this->club_index_ < this->pack_.clubs.size())
		{
			const auto& club = this->pack_.clubs[this->club_index_];
			const auto& npc = club.npcs[*this->modal_npc_index_];
			const world::DeckDef* npc_deck = world::find_deck(this->pack_, npc.deck_id);

			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
				labrador::Colour::black.premultiplied(0.75f));
			draw_panel(list, labrador::RectangleF(20.0f, 130.0f, 248.0f, 244.0f),
				this->palette_.accent, this->palette_.panel, 2.5f);
			draw_centered_text(list, resources, this->title_font_,
				labrador::RectangleF(20.0f, 144.0f, 248.0f, 26.0f),
				npc.name, this->palette_.accent);
			draw_centered_text(list, resources, this->small_font_,
				labrador::RectangleF(20.0f, 170.0f, 248.0f, 16.0f),
				npc.title + " - " + (npc_deck != nullptr ? npc_deck->name : npc.deck_id),
				this->palette_.text_muted);

			draw_panel(list, labrador::RectangleF(32.0f, 194.0f, 224.0f, 84.0f),
				this->palette_.border, this->palette_.panel_alt, 1.0f);
			list.draw_text(this->mono_font_, this->modal_wrapped_greeting_,
				labrador::Vector2F(40.0f, 202.0f), this->palette_.text);

			draw_centered_text(list, resources, this->small_font_,
				labrador::RectangleF(20.0f, 288.0f, 248.0f, 20.0f),
				"Reward: " + std::to_string(npc.reward_currency) + " " + this->pack_.currency_name,
				this->palette_.success);

			draw_button(list, resources, this->mono_font_, modal_duel_btn, "DUEL!", this->palette_, true, false, true);
			draw_button(list, resources, this->mono_font_, modal_back_btn, "BACK", this->palette_);
		}
	}
}
