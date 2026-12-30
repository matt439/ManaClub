#include "game/states/title_state.h"

#include "engine/app/content_root.h"
#include "engine/input/gamepads.h"
#include "engine/input/keyboard.h"
#include "engine/input/mouse.h"
#include "engine/input/touch.h"
#include "engine/math/rectanglef.h"
#include "engine/math/vector2f.h"
#include "engine/render/render_resources.h"
#include "game/pack_loader.h"
#include "rules/card.h"
#include "rules/mana.h"

#include <cmath>
#include <stdexcept>
#include <string>

namespace manaclub::game
{
	namespace
	{
		constexpr float logical_width = 288.0f;
		constexpr float logical_height = 512.0f;
		constexpr float wrap_text_width = 236.0f;

		labrador::Colour parse_required_hex(
			const std::string& hex,
			const char* field_name)
		{
			const auto parsed = labrador::colour_from_hex(hex);
			if (!parsed.has_value())
			{
				throw std::runtime_error(
					std::string("TitleState: invalid palette hex for '") +
					field_name + "': '" + hex + "'.");
			}
			return *parsed;
		}

		std::string join_path(const std::string& base, const std::string& leaf)
		{
			if (base.empty() || base.back() == '/' || base.back() == '\\')
			{
				return base + leaf;
			}
			return base + "/" + leaf;
		}

		std::string format_card_meta(const rules::CardDef& card)
		{
			std::string line(rules::to_string(card.type));
			if (!card.subtypes.empty())
			{
				line += " - ";
				for (std::size_t i = 0; i < card.subtypes.size(); ++i)
				{
					if (i > 0)
					{
						line += " ";
					}
					line += card.subtypes[i];
				}
			}
			if (card.type == rules::CardType::creature)
			{
				line += "  [" + std::to_string(card.power) + "/" +
					std::to_string(card.toughness) + "]";
			}
			else if (card.type == rules::CardType::land && card.produces.has_value())
			{
				line += "  [+" + std::string(1, rules::to_char(*card.produces)) + "]";
			}
			return line;
		}

		void draw_panel(
			labrador::DrawList& list,
			const labrador::RectangleF& rect,
			const labrador::Colour& border,
			const labrador::Colour& fill)
		{
			list.draw_rect(rect, border);
			list.draw_rect(
				labrador::RectangleF(
					rect.x + 2.0f,
					rect.y + 2.0f,
					rect.width - 4.0f,
					rect.height - 4.0f),
				fill);
		}
	}

	TitleState::TitleState(labrador::Application* app) : app_(app)
	{
	}

	void TitleState::init()
	{
		labrador::RenderResources* resources = this->app_->render_resources();
		this->title_font_ = resources->resolve_sprite_font("ui_title");
		this->mono_font_ = resources->resolve_sprite_font("ui_mono");

		const std::string content_root = labrador::executable_directory();
		const std::string active_pack_id = read_active_pack_id(content_root);
		const std::string pack_dir = join_path(join_path(content_root, "packs"), active_pack_id);
		this->pack_ = load_pack_from_directory(pack_dir);

		this->palette_.bg = parse_required_hex(this->pack_.palette.bg_hex, "bg_hex");
		this->palette_.panel = parse_required_hex(this->pack_.palette.panel_hex, "panel_hex");
		this->palette_.border = parse_required_hex(this->pack_.palette.border_hex, "border_hex");
		this->palette_.accent = parse_required_hex(this->pack_.palette.accent_hex, "accent_hex");
		this->palette_.text = parse_required_hex(this->pack_.palette.text_hex, "text_hex");

		this->stats_line_ =
			std::to_string(this->pack_.cards.size()) + " cards  " +
			std::to_string(this->pack_.decks.size()) + " decks  " +
			std::to_string(this->pack_.clubs.size()) + " clubs";
		this->pack_summary_line_ =
			"Currency: " + this->pack_.currency_name + " | " +
			std::to_string(this->pack_.palette.max_colors) + "-col";

		this->card_index_ = 0;
		this->update_cached_card_text();
		this->refresh_view();
	}

	void TitleState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->app_->resolution_manager()->resolution_vec();
		this->viewport_ = labrador::Viewport(
			labrador::RectangleF(labrador::Vector2F::zero, resolution));
		this->camera_ = labrador::Camera::frame(
			labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
			this->viewport_);
	}

	void TitleState::step_card(int delta)
	{
		if (this->pack_.cards.empty())
		{
			return;
		}
		const int count = static_cast<int>(this->pack_.cards.size());
		int next = (static_cast<int>(this->card_index_) + delta) % count;
		if (next < 0)
		{
			next += count;
		}
		this->card_index_ = static_cast<std::size_t>(next);
		this->update_cached_card_text();
	}

	void TitleState::update_cached_card_text()
	{
		if (this->pack_.cards.empty())
		{
			this->card_header_line_ = "No cards";
			this->card_meta_line_.clear();
			this->card_wrapped_rules_.clear();
			this->card_counter_line_ = "0 / 0";
			return;
		}

		const rules::CardDef& card = this->pack_.cards[this->card_index_];
		this->card_header_line_ = card.name + "  (" + rules::format_mana_cost(card.cost) + ")";
		this->card_meta_line_ = format_card_meta(card);

		const labrador::RenderResources* resources = this->app_->render_resources();
		const std::string body = card.rules_text.empty() ? card.flavor_text : card.rules_text;
		this->card_wrapped_rules_ = resources->wrap_text(this->mono_font_, body, wrap_text_width);

		this->card_counter_line_ =
			"Card " + std::to_string(this->card_index_ + 1) +
			" / " + std::to_string(this->pack_.cards.size());
	}

	void TitleState::update(float)
	{
		const labrador::Keyboard& keyboard = *this->app_->keyboard();
		const labrador::Mouse& mouse = *this->app_->mouse();
		const labrador::Touch& touch = *this->app_->touch();
		const labrador::Gamepads& pads = *this->app_->gamepads();

		bool quit_requested = keyboard.pressed(labrador::Key::escape);
		int delta = 0;
		if (keyboard.pressed(labrador::Key::left) || keyboard.pressed(labrador::Key::a))
		{
			delta -= 1;
		}
		if (keyboard.pressed(labrador::Key::right) || keyboard.pressed(labrador::Key::d) ||
			keyboard.pressed(labrador::Key::space) || keyboard.pressed(labrador::Key::enter))
		{
			delta += 1;
		}

		if (mouse.pressed(labrador::MouseButton::left))
		{
			const labrador::Vector2F world = this->camera_.world_position(
				mouse.position(), this->viewport_);
			delta += (world.x < logical_width * 0.5f) ? -1 : 1;
		}

		for (const labrador::TouchPoint& point : touch.points())
		{
			if (touch.pressed(point.id))
			{
				const labrador::Vector2F world = this->camera_.world_position(
					point.position, this->viewport_);
				delta += (world.x < logical_width * 0.5f) ? -1 : 1;
				break;
			}
		}

		for (int slot = 0; slot < labrador::Gamepads::max_count; ++slot)
		{
			if (pads.pressed(slot, labrador::GamepadButton::b))
			{
				quit_requested = true;
			}
			if (pads.pressed(slot, labrador::GamepadButton::dpad_left))
			{
				delta -= 1;
			}
			if (pads.pressed(slot, labrador::GamepadButton::dpad_right) ||
				pads.pressed(slot, labrador::GamepadButton::a))
			{
				delta += 1;
			}
		}

		if (quit_requested)
		{
			this->app_->quit();
			return;
		}

		if (delta != 0)
		{
			this->step_card(delta);
		}
	}

	void TitleState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void TitleState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		// Base portrait canvas
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
			this->palette_.bg);

		// Header banner
		draw_panel(list, labrador::RectangleF(12.0f, 16.0f, 264.0f, 70.0f),
			this->palette_.border, this->palette_.panel);
		list.draw_text(this->title_font_, "MANACLUB",
			labrador::Vector2F(24.0f, 26.0f), this->palette_.accent);
		list.draw_text(this->mono_font_, this->pack_.display_name,
			labrador::Vector2F(24.0f, 54.0f), this->palette_.text);

		// Pack summary box
		draw_panel(list, labrador::RectangleF(12.0f, 98.0f, 264.0f, 58.0f),
			this->palette_.border, this->palette_.panel);
		list.draw_text(this->mono_font_, this->stats_line_,
			labrador::Vector2F(24.0f, 110.0f), this->palette_.text);
		list.draw_text(this->mono_font_, this->pack_summary_line_,
			labrador::Vector2F(24.0f, 130.0f), this->palette_.accent);

		// Card inspector preview frame
		draw_panel(list, labrador::RectangleF(12.0f, 170.0f, 264.0f, 250.0f),
			this->palette_.accent, this->palette_.panel);
		list.draw_rect(
			labrador::RectangleF(24.0f, 212.0f, 240.0f, 96.0f),
			this->palette_.bg);
		list.draw_text(this->mono_font_, this->card_header_line_,
			labrador::Vector2F(24.0f, 184.0f), this->palette_.accent);
		list.draw_text(this->mono_font_, "256-COL ART SLOT",
			labrador::Vector2F(82.0f, 254.0f), this->palette_.border);
		list.draw_text(this->mono_font_, this->card_meta_line_,
			labrador::Vector2F(24.0f, 320.0f), this->palette_.text);
		list.draw_text(this->mono_font_, this->card_wrapped_rules_,
			labrador::Vector2F(24.0f, 344.0f), this->palette_.text);
		list.draw_text(this->mono_font_, this->card_counter_line_,
			labrador::Vector2F(24.0f, 396.0f), this->palette_.accent);

		// Handheld footer controls
		draw_panel(list, labrador::RectangleF(12.0f, 434.0f, 264.0f, 62.0f),
			this->palette_.border, this->palette_.panel);
		list.draw_text(this->mono_font_, "Left/Right or Tap: Card",
			labrador::Vector2F(24.0f, 448.0f), this->palette_.text);
		list.draw_text(this->mono_font_, "Esc / B: Quit",
			labrador::Vector2F(24.0f, 468.0f), this->palette_.border);
	}
}
