#include "game/states/card_gallery_state.h"

#include "engine/core/state_context.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"

namespace manaclub::game
{
	namespace
	{
		const labrador::RectangleF prev_btn(16.0f, 446.0f, 76.0f, 34.0f);
		const labrador::RectangleF back_btn(106.0f, 446.0f, 76.0f, 34.0f);
		const labrador::RectangleF next_btn(196.0f, 446.0f, 76.0f, 34.0f);
	}

	CardGalleryState::CardGalleryState(
		labrador::Application* app,
		const world::PackData* pack,
		PaletteColours palette)
		: app_(app)
		, pack_(pack)
		, palette_(std::move(palette))
	{
	}

	void CardGalleryState::init()
	{
		labrador::RenderResources* resources = this->app_->render_resources();
		this->title_font_ = resources->resolve_sprite_font("ui_title");
		this->mono_font_ = resources->resolve_sprite_font("ui_mono");
		this->small_font_ = resources->resolve_sprite_font("ui_small");
		this->card_index_ = 0;
		this->update_cached_card_text();
		this->refresh_view();
	}

	void CardGalleryState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->app_->resolution_manager()->resolution_vec();
		this->viewport_ = labrador::Viewport(
			labrador::RectangleF(labrador::Vector2F::zero, resolution));
		this->camera_ = labrador::Camera::frame(
			labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
			this->viewport_);
	}

	void CardGalleryState::step_card(int delta)
	{
		if (this->pack_ == nullptr || this->pack_->cards.empty())
		{
			return;
		}
		const int count = static_cast<int>(this->pack_->cards.size());
		int next = (static_cast<int>(this->card_index_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->card_index_ = static_cast<std::size_t>(next);
		this->update_cached_card_text();
	}

	void CardGalleryState::update_cached_card_text()
	{
		if (this->pack_ == nullptr || this->pack_->cards.empty())
		{
			this->counter_line_ = "0 / 0";
			this->wrapped_rules_.clear();
			this->wrapped_flavor_.clear();
			return;
		}
		const labrador::RenderResources* resources = this->app_->render_resources();
		const rules::CardDef& card = this->pack_->cards[this->card_index_];
		this->wrapped_rules_ = resources->wrap_text(this->mono_font_, card.rules_text, 218.0f);
		this->wrapped_flavor_ = resources->wrap_text(this->small_font_, card.flavor_text, 218.0f);
		this->counter_line_ =
			"Card " + std::to_string(this->card_index_ + 1) +
			" / " + std::to_string(this->pack_->cards.size());
	}

	void CardGalleryState::update(float dt)
	{
		const labrador::Keyboard& keyboard = *this->app_->keyboard();
		const labrador::Gamepads& pads = *this->app_->gamepads();
		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->app_->mouse(), *this->app_->touch(),
			this->camera_, this->viewport_);

		bool back_requested = keyboard.pressed(labrador::Key::escape);
		int delta = 0;
		if (keyboard.pressed(labrador::Key::left) || keyboard.pressed(labrador::Key::a))
		{
			delta -= 1;
		}
		if (keyboard.pressed(labrador::Key::right) || keyboard.pressed(labrador::Key::d))
		{
			delta += 1;
		}

		for (int slot = 0; slot < labrador::Gamepads::max_count; ++slot)
		{
			if (pads.pressed(slot, labrador::GamepadButton::b))
			{
				back_requested = true;
			}
			if (pads.pressed(slot, labrador::GamepadButton::dpad_left))
			{
				delta -= 1;
			}
			if (pads.pressed(slot, labrador::GamepadButton::dpad_right))
			{
				delta += 1;
			}
		}

		if (ptr.tap_released)
		{
			if (contains(back_btn, ptr.pos))
			{
				back_requested = true;
			}
			else if (contains(prev_btn, ptr.pos))
			{
				delta -= 1;
			}
			else if (contains(next_btn, ptr.pos))
			{
				delta += 1;
			}
			else if (ptr.pos.y >= 76.0f && ptr.pos.y <= 402.0f)
			{
				delta += (ptr.pos.x < logical_width * 0.5f) ? -1 : 1;
			}
		}

		if (back_requested)
		{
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

		draw_panel(list, labrador::RectangleF(12.0f, 14.0f, 264.0f, 48.0f),
			this->palette_.border, this->palette_.panel);
		draw_centered_text(list, resources, this->title_font_,
			labrador::RectangleF(12.0f, 18.0f, 264.0f, 24.0f),
			"CARD GALLERY", this->palette_.accent);
		draw_centered_text(list, resources, this->small_font_,
			labrador::RectangleF(12.0f, 42.0f, 264.0f, 14.0f),
			this->pack_->display_name, this->palette_.text_muted);

		if (!this->pack_->cards.empty())
		{
			draw_card_inspector_overlay(
				list,
				resources,
				this->title_font_,
				this->mono_font_,
				this->small_font_,
				this->pack_->cards[this->card_index_],
				nullptr,
				this->wrapped_rules_,
				this->wrapped_flavor_,
				this->palette_,
				false,
				"Tap card sides to browse");
		}

		draw_centered_text(list, resources, this->mono_font_,
			labrador::RectangleF(12.0f, 412.0f, 264.0f, 22.0f),
			this->counter_line_, this->palette_.accent);

		draw_button(list, resources, this->mono_font_, prev_btn, "PREV", this->palette_);
		draw_button(list, resources, this->mono_font_, back_btn, "BACK", this->palette_, true, true);
		draw_button(list, resources, this->mono_font_, next_btn, "NEXT", this->palette_);
	}
}
