#include "game/ui_theme.h"

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace manaclub::game
{
	namespace
	{
		constexpr float tap_move_tolerance = 10.0f;
		constexpr float long_press_threshold = 0.35f;

		labrador::Colour parse_required_hex(
			const std::string& hex,
			const char* field_name)
		{
			const auto parsed = labrador::colour_from_hex(hex);
			if (!parsed.has_value())
			{
				throw std::runtime_error(
					std::string("Palette: invalid hex for '") +
					field_name + "': '" + hex + "'.");
			}
			return *parsed;
		}

		labrador::Colour mix_colour(
			const labrador::Colour& a,
			const labrador::Colour& b,
			float t) noexcept
		{
			return labrador::Colour(
				a.r + (b.r - a.r) * t,
				a.g + (b.g - a.g) * t,
				a.b + (b.b - a.b) * t,
				1.0f);
		}
	}

	PaletteColours build_palette(const world::PaletteInfo& info)
	{
		PaletteColours palette;
		palette.bg = parse_required_hex(info.bg_hex, "bg_hex");
		palette.panel = parse_required_hex(info.panel_hex, "panel_hex");
		palette.border = parse_required_hex(info.border_hex, "border_hex");
		palette.accent = parse_required_hex(info.accent_hex, "accent_hex");
		palette.text = parse_required_hex(info.text_hex, "text_hex");
		palette.panel_alt = mix_colour(palette.bg, palette.panel, 0.55f);
		palette.text_muted = mix_colour(palette.text, palette.panel, 0.45f);
		return palette;
	}

	labrador::Colour card_accent_colour(
		const rules::CardDef& card,
		const PaletteColours& palette) noexcept
	{
		if (card.type == rules::CardType::land && card.produces.has_value())
		{
			return palette.mana_colors[rules::color_index(*card.produces)];
		}
		for (std::size_t i = 0; i < rules::mana_color_count; ++i)
		{
			if (card.cost.colored[i] > 0)
			{
				return palette.mana_colors[i];
			}
		}
		return palette.border;
	}

	labrador::Colour contrasting_ink(const labrador::Colour& bg) noexcept
	{
		const float luminance = 0.299f * bg.r + 0.587f * bg.g + 0.114f * bg.b;
		return luminance > 0.58f
			? labrador::Colour(18, 22, 32)
			: labrador::Colour(248, 246, 240);
	}

	bool contains(const labrador::RectangleF& rect, const labrador::Vector2F& pt) noexcept
	{
		return pt.x >= rect.x && pt.x <= rect.x + rect.width &&
			pt.y >= rect.y && pt.y <= rect.y + rect.height;
	}

	std::string truncate_text(
		const labrador::RenderResources& resources,
		labrador::FontHandle font,
		std::string_view text,
		float max_width)
	{
		if (text.empty() || resources.measure_text(font, text).x <= max_width)
		{
			return std::string(text);
		}
		std::string out(text);
		while (out.size() > 1)
		{
			out.pop_back();
			if (resources.measure_text(font, out + ".").x <= max_width)
			{
				return out + ".";
			}
		}
		return out;
	}

	PointerSnapshot PointerTracker::update(
		float dt,
		const labrador::Mouse& mouse,
		const labrador::Touch& touch,
		const labrador::Camera& camera,
		const labrador::Viewport& viewport)
	{
		PointerSnapshot snap;

		if (this->active_ && this->from_touch_)
		{
			if (touch.released(this->touch_id_))
			{
				const auto* prev = touch.previous_state().find(this->touch_id_);
				if (prev != nullptr)
				{
					this->last_pos_ = camera.world_position(prev->position, viewport);
				}
				const float dx = this->last_pos_.x - this->press_pos_.x;
				const float dy = this->last_pos_.y - this->press_pos_.y;
				const bool short_move = (dx * dx + dy * dy) <= (tap_move_tolerance * tap_move_tolerance);
				snap.released = true;
				snap.tap_released = short_move && !this->long_press_fired_ &&
					this->held_time_ < long_press_threshold;
				snap.pos = this->last_pos_;
				snap.press_pos = this->press_pos_;
				this->active_ = false;
				this->from_touch_ = false;
				this->touch_id_ = 0;
				return snap;
			}
			const auto* pt = touch.state().find(this->touch_id_);
			if (pt == nullptr)
			{
				// Cancelled touch.
				this->active_ = false;
				this->from_touch_ = false;
				this->touch_id_ = 0;
				return snap;
			}
			this->last_pos_ = camera.world_position(pt->position, viewport);
			this->held_time_ += dt;
			const float dx = this->last_pos_.x - this->press_pos_.x;
			const float dy = this->last_pos_.y - this->press_pos_.y;
			const bool short_move = (dx * dx + dy * dy) <= (tap_move_tolerance * tap_move_tolerance);
			snap.held = true;
			snap.pos = this->last_pos_;
			snap.press_pos = this->press_pos_;
			if (!this->long_press_fired_ && short_move && this->held_time_ >= long_press_threshold)
			{
				this->long_press_fired_ = true;
				snap.long_pressed = true;
			}
			return snap;
		}

		if (this->active_ && !this->from_touch_)
		{
			if (mouse.released(labrador::MouseButton::left))
			{
				this->last_pos_ = camera.world_position(mouse.position(), viewport);
				const float dx = this->last_pos_.x - this->press_pos_.x;
				const float dy = this->last_pos_.y - this->press_pos_.y;
				const bool short_move = (dx * dx + dy * dy) <= (tap_move_tolerance * tap_move_tolerance);
				snap.released = true;
				snap.tap_released = short_move && !this->long_press_fired_ &&
					this->held_time_ < long_press_threshold;
				snap.pos = this->last_pos_;
				snap.press_pos = this->press_pos_;
				this->active_ = false;
				return snap;
			}
			if (!mouse.held(labrador::MouseButton::left))
			{
				this->active_ = false;
				return snap;
			}
			this->last_pos_ = camera.world_position(mouse.position(), viewport);
			this->held_time_ += dt;
			const float dx = this->last_pos_.x - this->press_pos_.x;
			const float dy = this->last_pos_.y - this->press_pos_.y;
			const bool short_move = (dx * dx + dy * dy) <= (tap_move_tolerance * tap_move_tolerance);
			snap.held = true;
			snap.pos = this->last_pos_;
			snap.press_pos = this->press_pos_;
			if (!this->long_press_fired_ && short_move && this->held_time_ >= long_press_threshold)
			{
				this->long_press_fired_ = true;
				snap.long_pressed = true;
			}
			return snap;
		}

		// Not active: check for new touch press first, then mouse press.
		for (const labrador::TouchPoint& pt : touch.points())
		{
			if (touch.pressed(pt.id))
			{
				const labrador::Vector2F world = camera.world_position(pt.position, viewport);
				this->active_ = true;
				this->from_touch_ = true;
				this->touch_id_ = pt.id;
				this->held_time_ = 0.0f;
				this->long_press_fired_ = false;
				this->press_pos_ = world;
				this->last_pos_ = world;
				snap.pressed = true;
				snap.held = true;
				snap.pos = world;
				snap.press_pos = world;
				return snap;
			}
		}

		if (mouse.pressed(labrador::MouseButton::left))
		{
			const labrador::Vector2F world = camera.world_position(mouse.position(), viewport);
			this->active_ = true;
			this->from_touch_ = false;
			this->touch_id_ = 0;
			this->held_time_ = 0.0f;
			this->long_press_fired_ = false;
			this->press_pos_ = world;
			this->last_pos_ = world;
			snap.pressed = true;
			snap.held = true;
			snap.pos = world;
			snap.press_pos = world;
			return snap;
		}

		snap.pos = camera.world_position(mouse.position(), viewport);
		return snap;
	}

	void draw_panel(
		labrador::DrawList& list,
		const labrador::RectangleF& rect,
		const labrador::Colour& border,
		const labrador::Colour& fill,
		float border_px)
	{
		list.draw_rect(rect, border);
		if (rect.width > border_px * 2.0f && rect.height > border_px * 2.0f)
		{
			list.draw_rect(
				labrador::RectangleF(
					rect.x + border_px,
					rect.y + border_px,
					rect.width - border_px * 2.0f,
					rect.height - border_px * 2.0f),
				fill);
		}
	}

	void draw_centered_text(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle font,
		const labrador::RectangleF& rect,
		std::string_view text,
		const labrador::Colour& colour)
	{
		const labrador::Vector2F size = resources.measure_text(font, text);
		const float x = std::floor(rect.x + (rect.width - size.x) * 0.5f);
		const float y = std::floor(rect.y + (rect.height - size.y) * 0.5f);
		list.draw_text(font, text, labrador::Vector2F(x, y), colour);
	}

	void draw_button(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle font,
		const labrador::RectangleF& rect,
		std::string_view text,
		const PaletteColours& palette,
		bool enabled,
		bool active,
		bool accent)
	{
		labrador::Colour border = palette.border;
		labrador::Colour fill = palette.panel;
		labrador::Colour ink = palette.text;

		if (!enabled)
		{
			border = palette.panel_alt;
			fill = palette.bg;
			ink = palette.text_muted;
		}
		else if (accent)
		{
			border = palette.text;
			fill = palette.accent;
			ink = contrasting_ink(palette.accent);
		}
		else if (active)
		{
			border = palette.accent;
			fill = palette.panel_alt;
			ink = palette.accent;
		}

		draw_panel(list, rect, border, fill, 1.5f);
		draw_centered_text(list, resources, font, rect, text, ink);
	}

	void draw_mana_pip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const labrador::Vector2F& center,
		const labrador::Colour& colour,
		std::string_view label,
		float radius)
	{
		const float size = radius * 2.0f;
		const float x = std::floor(center.x - radius);
		const float y = std::floor(center.y - radius);
		list.draw_rect(
			labrador::RectangleF(x - 1.0f, y - 1.0f, size + 2.0f, size + 2.0f),
			labrador::Colour(10, 12, 18));
		list.draw_rect(labrador::RectangleF(x, y, size, size), colour);
		draw_centered_text(
			list,
			resources,
			small_font,
			labrador::RectangleF(x, y - 0.5f, size, size),
			label,
			contrasting_ink(colour));
	}

	void draw_mana_cost(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		float right_x,
		float center_y,
		const rules::ManaCost& cost,
		const PaletteColours& palette,
		float radius)
	{
		struct Pip
		{
			labrador::Colour colour;
			std::string label;
		};
		std::vector<Pip> pips;
		if (cost.empty())
		{
			pips.push_back(Pip{ palette.mana_generic, "0" });
		}
		else
		{
			if (cost.generic > 0)
			{
				pips.push_back(Pip{ palette.mana_generic, std::to_string(cost.generic) });
			}
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				const char ch = rules::to_char(static_cast<rules::ManaColor>(c));
				for (int i = 0; i < cost.colored[c]; ++i)
				{
					pips.push_back(Pip{ palette.mana_colors[c], std::string(1, ch) });
				}
			}
		}

		const float step = radius * 2.0f + 1.5f;
		float cx = right_x - radius;
		for (std::size_t i = pips.size(); i > 0; --i)
		{
			const Pip& pip = pips[i - 1];
			draw_mana_pip(list, resources, small_font, labrador::Vector2F(cx, center_y),
				pip.colour, pip.label, radius);
			cx -= step;
		}
	}

	void draw_keyword_badges(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		float x,
		float y,
		rules::KeywordFlags keywords,
		const PaletteColours& palette)
	{
		if (keywords.empty())
		{
			return;
		}
		struct Entry
		{
			rules::Keyword kw;
			const char* label;
			labrador::Colour bg;
		};
		const std::array<Entry, 5> table = {{
			{ rules::Keyword::flying, "F", palette.mana_colors[1] },
			{ rules::Keyword::haste, "H", palette.mana_colors[3] },
			{ rules::Keyword::first_strike, "1", palette.accent },
			{ rules::Keyword::vigilance, "V", palette.mana_colors[0] },
			{ rules::Keyword::deathtouch, "D", palette.mana_colors[2] },
		}};

		float cur_x = x;
		for (const Entry& entry : table)
		{
			if (!keywords.has(entry.kw))
			{
				continue;
			}
			const labrador::RectangleF box(cur_x, y, 8.0f, 9.0f);
			list.draw_rect(box, entry.bg);
			draw_centered_text(list, resources, small_font, box, entry.label,
				contrasting_ink(entry.bg));
			cur_x += 9.5f;
		}
	}

	void draw_pixel_arrow(
		labrador::DrawList& list,
		const labrador::Vector2F& from,
		const labrador::Vector2F& to,
		const labrador::Colour& colour,
		float shaft_width)
	{
		const float dx = to.x - from.x;
		const float dy = to.y - from.y;
		const float len = std::sqrt(dx * dx + dy * dy);
		if (len < 4.0f)
		{
			return;
		}
		const float ux = dx / len;
		const float uy = dy / len;
		const float nx = -uy;
		const float ny = ux;

		const float head_len = std::min(8.0f, len * 0.45f);
		const float head_half = shaft_width * 2.1f;
		const float half = shaft_width * 0.5f;
		const labrador::Vector2F shaft_end(to.x - ux * head_len, to.y - uy * head_len);

		const std::array<labrador::Vector2F, 4> shaft = {{
			labrador::Vector2F(from.x + nx * half, from.y + ny * half),
			labrador::Vector2F(from.x - nx * half, from.y - ny * half),
			labrador::Vector2F(shaft_end.x - nx * half, shaft_end.y - ny * half),
			labrador::Vector2F(shaft_end.x + nx * half, shaft_end.y + ny * half),
		}};
		list.draw_polygon(shaft, colour);

		const std::array<labrador::Vector2F, 3> head = {{
			to,
			labrador::Vector2F(shaft_end.x + nx * head_half, shaft_end.y + ny * head_half),
			labrador::Vector2F(shaft_end.x - nx * head_half, shaft_end.y - ny * head_half),
		}};
		list.draw_polygon(head, colour);
	}
}
