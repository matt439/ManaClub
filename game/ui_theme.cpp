#include "game/ui_theme.h"

#include "engine/core/utf8.h"
#include "game/pack_assets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <stdexcept>
#include <string>

namespace manaclub::game
{
	namespace
	{
		constexpr float tap_move_tolerance = 10.0f;
		constexpr float drag_move_threshold = 12.0f;
		constexpr float long_press_threshold = 0.35f;

		// Reuse the otherwise-unused touch_id_ slot while !from_touch_ so mouse
		// sub-frame click delivery does not require changing PointerTracker's layout.
		constexpr std::uint32_t mouse_gesture_none = 0u;
		constexpr std::uint32_t mouse_gesture_pending_release = 1u;
		constexpr std::uint32_t mouse_gesture_pending_press = 2u;
		constexpr std::uint32_t mouse_gesture_pending_press_and_release = 3u;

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

		UiFontScaleMap g_font_scale_map{};
		PointerUnwarpFn g_pointer_unwarp_fn = nullptr;
		const void* g_pointer_unwarp_ctx = nullptr;
		bool g_colorblind_mode = false;
		bool g_high_contrast_mode = false;
		bool g_large_text_mode = false;

		enum class KeywordCategory : std::uint8_t
		{
			evasion,
			combat,
			protection,
			restriction,
		};

		KeywordCategory keyword_category(rules::Keyword kw) noexcept
		{
			switch (kw)
			{
			case rules::Keyword::flying:
			case rules::Keyword::menace:
			case rules::Keyword::cant_block:
				return KeywordCategory::evasion;
			case rules::Keyword::haste:
			case rules::Keyword::first_strike:
			case rules::Keyword::double_strike:
			case rules::Keyword::deathtouch:
			case rules::Keyword::trample:
			case rules::Keyword::lifelink:
			case rules::Keyword::prowess:
				return KeywordCategory::combat;
			case rules::Keyword::vigilance:
			case rules::Keyword::reach:
			case rules::Keyword::hexproof:
			case rules::Keyword::indestructible:
			case rules::Keyword::flash:
				return KeywordCategory::protection;
			case rules::Keyword::defender:
			case rules::Keyword::cant_attack:
				return KeywordCategory::restriction;
			}
			return KeywordCategory::combat;
		}

		void draw_keyword_category_outline(
			labrador::DrawList& list,
			const labrador::RectangleF& box,
			KeywordCategory cat)
		{
			const labrador::Colour dark(8, 10, 14);
			const float x = box.x;
			const float y = box.y;
			const float w = box.width;
			const float h = box.height;

			// Base crisp 1px dark perimeter kept strictly inside [x-1, x+w+1] x [y-1, y+h+1].
			list.draw_rect(
				labrador::RectangleF(x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f),
				dark);

			const labrador::Colour rim(244, 246, 250);
			switch (cat)
			{
			case KeywordCategory::evasion:
			{
				// Upward crest notch centered along the top edge.
				const float nw = std::max(3.0f, std::min(5.0f, std::floor(w * 0.55f)));
				const float nx = std::floor(x + (w - nw) * 0.5f);
				list.draw_rect(labrador::RectangleF(nx, y - 1.0f, nw, 1.0f), rim);
				break;
			}
			case KeywordCategory::combat:
			{
				// Left and right midpoint diamond ticks.
				const float ny = std::floor(y + (h - 3.0f) * 0.5f);
				list.draw_rect(labrador::RectangleF(x - 1.0f, ny, 1.0f, 3.0f), rim);
				list.draw_rect(labrador::RectangleF(x + w, ny, 1.0f, 3.0f), rim);
				break;
			}
			case KeywordCategory::protection:
			{
				// Shield base tick centered along the bottom edge + flat top corner ticks.
				const float nw = std::max(3.0f, std::min(5.0f, std::floor(w * 0.55f)));
				const float nx = std::floor(x + (w - nw) * 0.5f);
				list.draw_rect(labrador::RectangleF(nx, y + h, nw, 1.0f), rim);
				break;
			}
			case KeywordCategory::restriction:
			{
				// Heavy barred top/bottom rails distinguishing static restrictions.
				list.draw_rect(labrador::RectangleF(x - 1.0f, y - 1.0f, w + 2.0f, 1.0f), rim);
				list.draw_rect(labrador::RectangleF(x - 1.0f, y + h, w + 2.0f, 1.0f), rim);
				break;
			}
			}
		}

		void draw_keyword_micro_glyph(
			labrador::DrawList& list,
			const labrador::RectangleF& box,
			rules::Keyword kw,
			const labrador::Colour& ink)
		{
			const float x = std::floor(box.x);
			const float y = std::floor(box.y);
			auto px = [&](float dx, float dy, float pw = 1.0f, float ph = 1.0f)
			{
				list.draw_rect(labrador::RectangleF(x + dx, y + dy, pw, ph), ink);
			};

			switch (kw)
			{
			case rules::Keyword::flying:
				// Upward wing chevron.
				px(4.0f, 1.0f, 1.0f, 2.0f);
				px(3.0f, 2.0f, 1.0f, 2.0f);
				px(5.0f, 2.0f, 1.0f, 2.0f);
				px(2.0f, 3.0f, 1.0f, 2.0f);
				px(6.0f, 3.0f, 1.0f, 2.0f);
				px(1.0f, 4.0f, 1.0f, 2.0f);
				px(7.0f, 4.0f, 1.0f, 2.0f);
				px(4.0f, 5.0f, 1.0f, 3.0f);
				break;
			case rules::Keyword::haste:
				// Forward chevron + speed trail.
				px(1.0f, 4.0f, 4.0f, 1.0f);
				px(4.0f, 2.0f, 1.0f, 1.0f);
				px(5.0f, 3.0f, 1.0f, 1.0f);
				px(6.0f, 4.0f, 1.0f, 1.0f);
				px(5.0f, 5.0f, 1.0f, 1.0f);
				px(4.0f, 6.0f, 1.0f, 1.0f);
				break;
			case rules::Keyword::first_strike:
				// Single vertical lance.
				px(4.0f, 1.0f, 1.0f, 7.0f);
				px(3.0f, 2.0f, 3.0f, 1.0f);
				px(2.0f, 6.0f, 5.0f, 1.0f);
				break;
			case rules::Keyword::double_strike:
				// Twin parallel blades.
				px(2.0f, 1.0f, 2.0f, 6.0f);
				px(5.0f, 1.0f, 2.0f, 6.0f);
				px(1.0f, 6.0f, 7.0f, 1.0f);
				break;
			case rules::Keyword::vigilance:
				// Open eye ring + pupil.
				px(2.0f, 2.0f, 5.0f, 1.0f);
				px(2.0f, 6.0f, 5.0f, 1.0f);
				px(1.0f, 3.0f, 1.0f, 3.0f);
				px(7.0f, 3.0f, 1.0f, 3.0f);
				px(4.0f, 4.0f, 1.0f, 1.0f);
				break;
			case rules::Keyword::deathtouch:
				// Crossed venomous fangs (X).
				px(1.0f, 1.0f, 2.0f, 2.0f);
				px(6.0f, 1.0f, 2.0f, 2.0f);
				px(3.0f, 3.0f, 3.0f, 3.0f);
				px(1.0f, 6.0f, 2.0f, 2.0f);
				px(6.0f, 6.0f, 2.0f, 2.0f);
				break;
			case rules::Keyword::trample:
				// Heavy downward stomp wedge.
				px(1.0f, 1.0f, 7.0f, 3.0f);
				px(2.0f, 4.0f, 5.0f, 2.0f);
				px(1.0f, 6.0f, 2.0f, 2.0f);
				px(6.0f, 6.0f, 2.0f, 2.0f);
				break;
			case rules::Keyword::lifelink:
				// Centered bold plus cross.
				px(3.0f, 1.0f, 3.0f, 7.0f);
				px(1.0f, 3.0f, 7.0f, 3.0f);
				break;
			case rules::Keyword::reach:
				// Upward bow-and-arrow.
				px(4.0f, 1.0f, 1.0f, 7.0f);
				px(2.0f, 2.0f, 5.0f, 1.0f);
				px(1.0f, 3.0f, 1.0f, 2.0f);
				px(7.0f, 3.0f, 1.0f, 2.0f);
				break;
			case rules::Keyword::menace:
				// Twin downward fangs.
				px(1.0f, 2.0f, 3.0f, 2.0f);
				px(5.0f, 2.0f, 3.0f, 2.0f);
				px(2.0f, 4.0f, 1.0f, 3.0f);
				px(6.0f, 4.0f, 1.0f, 3.0f);
				break;
			case rules::Keyword::hexproof:
				// Hollow ward shield/hex.
				px(2.0f, 1.0f, 5.0f, 1.0f);
				px(1.0f, 2.0f, 1.0f, 4.0f);
				px(7.0f, 2.0f, 1.0f, 4.0f);
				px(2.0f, 6.0f, 2.0f, 1.0f);
				px(5.0f, 6.0f, 2.0f, 1.0f);
				px(4.0f, 7.0f, 1.0f, 1.0f);
				break;
			case rules::Keyword::indestructible:
				// Solid anvil pillar.
				px(1.0f, 1.0f, 7.0f, 2.0f);
				px(3.0f, 3.0f, 3.0f, 3.0f);
				px(2.0f, 6.0f, 5.0f, 2.0f);
				break;
			case rules::Keyword::defender:
				// Battlement wall with 3 merlons.
				px(1.0f, 1.0f, 1.0f, 2.0f);
				px(4.0f, 1.0f, 1.0f, 2.0f);
				px(7.0f, 1.0f, 1.0f, 2.0f);
				px(1.0f, 3.0f, 7.0f, 5.0f);
				break;
			case rules::Keyword::flash:
				// Zigzag lightning bolt.
				px(4.0f, 1.0f, 3.0f, 1.0f);
				px(3.0f, 2.0f, 3.0f, 1.0f);
				px(2.0f, 3.0f, 5.0f, 2.0f);
				px(3.0f, 5.0f, 3.0f, 1.0f);
				px(2.0f, 6.0f, 3.0f, 1.0f);
				px(1.0f, 7.0f, 2.0f, 1.0f);
				break;
			case rules::Keyword::prowess:
				// Rising flame/spark.
				px(5.0f, 1.0f, 2.0f, 2.0f);
				px(4.0f, 2.0f, 2.0f, 3.0f);
				px(2.0f, 4.0f, 4.0f, 2.0f);
				px(3.0f, 6.0f, 3.0f, 2.0f);
				break;
			case rules::Keyword::cant_attack:
				// Slashed blade / horizontal stop bar.
				px(1.0f, 4.0f, 7.0f, 1.0f);
				px(2.0f, 6.0f, 2.0f, 1.0f);
				px(4.0f, 4.0f, 1.0f, 1.0f);
				px(5.0f, 2.0f, 2.0f, 1.0f);
				break;
			case rules::Keyword::cant_block:
				// Hollow shield with diagonal slash.
				px(1.0f, 1.0f, 7.0f, 1.0f);
				px(1.0f, 2.0f, 1.0f, 5.0f);
				px(7.0f, 2.0f, 1.0f, 5.0f);
				px(2.0f, 6.0f, 5.0f, 1.0f);
				px(2.0f, 5.0f, 1.0f, 1.0f);
				px(3.0f, 4.0f, 1.0f, 1.0f);
				px(4.0f, 3.0f, 1.0f, 1.0f);
				px(5.0f, 2.0f, 1.0f, 1.0f);
				break;
			}
		}

		std::optional<rules::ManaColor> infer_mana_color(
			std::string_view label,
			std::optional<rules::ManaColor> hint) noexcept
		{
			if (hint.has_value())
			{
				return hint;
			}
			if (label.size() == 1)
			{
				switch (label[0])
				{
				case 'W': return rules::ManaColor::white;
				case 'U': return rules::ManaColor::blue;
				case 'B': return rules::ManaColor::black;
				case 'R': return rules::ManaColor::red;
				case 'G': return rules::ManaColor::green;
				default: break;
				}
			}
			return std::nullopt;
		}

		void draw_regular_ngon(
			labrador::DrawList& list,
			const labrador::Vector2F& center,
			float radius,
			const labrador::Colour& colour,
			float angle_offset,
			std::size_t sides)
		{
			constexpr float two_pi = 6.28318530718f;
			std::array<labrador::Vector2F, 12> pts{};
			const std::size_t n = std::min(sides, pts.size());
			for (std::size_t i = 0; i < n; ++i)
			{
				const float a = angle_offset + two_pi * (static_cast<float>(i) / static_cast<float>(n));
				pts[i] = labrador::Vector2F(
					center.x + std::cos(a) * radius,
					center.y + std::sin(a) * radius);
			}
			list.draw_polygon(std::span<const labrador::Vector2F>(pts.data(), n), colour);
		}

		float snap_to_device_pixel(float coord, float camera_scale) noexcept
		{
			if (camera_scale > 0.0f && std::isfinite(camera_scale))
			{
				return std::floor(coord * camera_scale) / camera_scale;
			}
			return std::floor(coord);
		}

		// Maps common typographic punctuation (UTF-8 E2 80 xx) that bitmap/subset
		// fonts such as ui_mono.ttf may lack onto crisp ASCII equivalents so glyphs
		// never degrade to '?' and measure/wrap/draw stay strictly consistent.
		std::string_view normalize_ui_punctuation(
			std::string_view text,
			std::string& scratch)
		{
			const std::size_t first_hit = text.find("\xE2\x80");
			if (first_hit == std::string_view::npos)
			{
				return text;
			}

			bool modified = false;
			std::size_t i = first_hit;
			auto append_replacement = [&](std::size_t pos, std::string_view repl)
			{
				if (!modified)
				{
					scratch.clear();
					scratch.reserve(text.size() + 8u);
					scratch.append(text.data(), pos);
					modified = true;
				}
				scratch.append(repl);
			};

			while (i < text.size())
			{
				if (i + 2u < text.size() &&
					static_cast<unsigned char>(text[i]) == 0xE2u &&
					static_cast<unsigned char>(text[i + 1u]) == 0x80u)
				{
					const unsigned char b2 = static_cast<unsigned char>(text[i + 2u]);
					std::string_view repl;
					switch (b2)
					{
					case 0x93u: repl = "-"; break;   // U+2013 EN DASH
					case 0x94u: repl = "--"; break;  // U+2014 EM DASH
					case 0x98u: repl = "'"; break;   // U+2018 LEFT SINGLE QUOTE
					case 0x99u: repl = "'"; break;   // U+2019 RIGHT SINGLE QUOTE
					case 0x9Cu: repl = "\""; break;  // U+201C LEFT DOUBLE QUOTE
					case 0x9Du: repl = "\""; break;  // U+201D RIGHT DOUBLE QUOTE
					case 0xA2u: repl = "*"; break;   // U+2022 BULLET
					case 0xA6u: repl = "..."; break; // U+2026 HORIZONTAL ELLIPSIS
					default: break;
					}
					if (!repl.empty())
					{
						append_replacement(i, repl);
						i += 3u;
						continue;
					}
				}
				if (modified)
				{
					scratch.push_back(text[i]);
				}
				++i;
			}

			return modified ? std::string_view(scratch) : text;
		}

		// Mirrors labrador::Font::walk_glyph / Font::measure horizontal pen math
		// so wrap_utf8_text and truncate_text run in O(K log G) with zero per-step
		// candidate string allocations.
		struct FontPenTracker
		{
			float pen_x = 0.0f;
			float line_right = 0.0f;

			void reset() noexcept
			{
				this->pen_x = 0.0f;
				this->line_right = 0.0f;
			}

			void advance_cp(const labrador::Font& font, char32_t cp)
			{
				if (cp == U'\n')
				{
					this->pen_x = 0.0f;
					return;
				}
				if (cp == U'\r')
				{
					return;
				}
				const labrador::Glyph& glyph = font.drawn(cp);
				this->pen_x += glyph.x_offset;
				if (this->pen_x < 0.0f)
				{
					this->pen_x = 0.0f;
				}
				const bool is_blank = (cp == U' ' || cp == U'\t' ||
					cp == U'\v' || cp == U'\f' ||
					cp == U'\n' || cp == U'\r');
				if (!is_blank || glyph.subrect.width > 1 || glyph.subrect.height > 1)
				{
					const float right = this->pen_x + static_cast<float>(glyph.subrect.width);
					if (right > this->line_right)
					{
						this->line_right = right;
					}
				}
				this->pen_x += static_cast<float>(glyph.subrect.width) + glyph.x_advance;
			}

			float width(float draw_scale) const noexcept
			{
				return this->line_right * draw_scale;
			}
		};

		labrador::Vector2F measure_with_choice(
			const labrador::RenderResources& resources,
			const ScaledFontChoice& choice,
			std::string_view normalized_text)
		{
			const labrador::Vector2F raw = resources.measure_text(choice.font, normalized_text);
			return labrador::Vector2F(raw.x * choice.draw_scale, raw.y * choice.draw_scale);
		}

		void draw_centered_text_with_choice(
			labrador::DrawList& list,
			const ScaledFontChoice& choice,
			const labrador::Vector2F& size,
			const labrador::RectangleF& rect,
			std::string_view normalized_text,
			const labrador::Colour& colour)
		{
			const float cam_scale = list.camera().scale;
			const float x = snap_to_device_pixel(rect.x + (rect.width - size.x) * 0.5f, cam_scale);
			const float y = snap_to_device_pixel(rect.y + (rect.height - size.y) * 0.5f, cam_scale);
			list.draw_text(choice.font, normalized_text, labrador::Vector2F(x, y), colour, choice.draw_scale);
		}

		std::string extract_initials(std::string_view name)
		{
			std::string initials;
			std::size_t initial_count = 0;
			bool want_char = true;
			std::size_t idx = 0;
			while (idx < name.size())
			{
				const char32_t cp = labrador::next_utf8_code_point(name, idx);
				if (is_utf8_whitespace(cp))
				{
					want_char = true;
					continue;
				}
				if (want_char)
				{
					labrador::append_utf8(initials, upper_utf8_code_point(cp));
					want_char = false;
					++initial_count;
					if (initial_count >= 2)
					{
						break;
					}
				}
			}
			return initials.empty() ? std::string("?") : initials;
		}
	}

	PortraitView compute_portrait_view(
		const labrador::Vector2F& resolution,
		ScalingMode mode) noexcept
	{
		const float res_w = std::max(1.0f, resolution.x);
		const float res_h = std::max(1.0f, resolution.y);

		PortraitView view;
		view.scaling_mode = mode;

		if (mode == ScalingMode::aspect_fit)
		{
			const float scale_w = res_w / logical_width;
			const float scale_h_min = res_h / logical_height;
			const float scale_h_max = res_h / max_logical_height;
			float eff_scale = scale_h_min;
			float log_h = logical_height;

			if (scale_w <= scale_h_min)
			{
				if (scale_w <= scale_h_max)
				{
					eff_scale = scale_w;
					log_h = max_logical_height;
				}
				else
				{
					eff_scale = scale_w;
					log_h = std::clamp(std::floor(res_h / eff_scale), logical_height, max_logical_height);
				}
			}

			eff_scale = std::max(0.01f, eff_scale);
			view.effective_scale = eff_scale;
			view.integer_scale = std::max(1, static_cast<int>(std::floor(eff_scale)));
			view.logical_h = log_h;

			const float vp_w = std::clamp(std::floor(logical_width * eff_scale), 1.0f, res_w);
			const float vp_h = std::clamp(std::floor(log_h * eff_scale), 1.0f, res_h);
			const float vp_x = std::floor((res_w - vp_w) * 0.5f);
			const float vp_y = std::floor((res_h - vp_h) * 0.5f);
			view.viewport = labrador::Viewport(vp_x, vp_y, vp_w, vp_h);
			view.camera = labrador::Camera(0.0f, 0.0f, eff_scale);
			return view;
		}

		const int scale_x = static_cast<int>(std::floor(res_w / logical_width));
		const int scale_y = static_cast<int>(std::floor(res_h / logical_height));
		const int int_scale = std::min(scale_x, scale_y);

		if (int_scale >= 1)
		{
			const float scale_f = static_cast<float>(int_scale);
			view.integer_scale = int_scale;
			view.effective_scale = scale_f;
			view.logical_h = std::clamp(std::floor(res_h / scale_f), logical_height, max_logical_height);
			const float vp_w = logical_width * scale_f;
			const float vp_h = view.logical_h * scale_f;
			const float vp_x = std::floor((res_w - vp_w) * 0.5f);
			const float vp_y = std::floor((res_h - vp_h) * 0.5f);
			view.viewport = labrador::Viewport(vp_x, vp_y, vp_w, vp_h);
			view.camera = labrador::Camera(0.0f, 0.0f, scale_f);
		}
		else
		{
			view.integer_scale = 1;
			view.effective_scale = std::max(0.01f, std::min(res_w / logical_width, res_h / logical_height));
			view.logical_h = logical_height;
			view.viewport = labrador::Viewport(
				labrador::RectangleF(labrador::Vector2F::zero, labrador::Vector2F(res_w, res_h)));
			view.camera = labrador::Camera::frame(
				labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
				view.viewport);
		}
		return view;
	}

	void set_ui_font_scale_map(const UiFontScaleMap& map) noexcept
	{
		g_font_scale_map = map;
	}

	void set_colorblind_mode(bool enabled) noexcept
	{
		g_colorblind_mode = enabled;
	}

	bool colorblind_mode() noexcept
	{
		return g_colorblind_mode;
	}

	void set_high_contrast_mode(bool enabled) noexcept
	{
		g_high_contrast_mode = enabled;
	}

	bool high_contrast_mode() noexcept
	{
		return g_high_contrast_mode;
	}

	void set_large_text_mode(bool enabled) noexcept
	{
		g_large_text_mode = enabled;
	}

	bool large_text_mode() noexcept
	{
		return g_large_text_mode;
	}

	labrador::FontHandle route_accessible_font(labrador::FontHandle base_font) noexcept
	{
		if (!g_large_text_mode || !base_font.valid())
		{
			return base_font;
		}
		if (base_font == g_font_scale_map.small_fonts[0] &&
			g_font_scale_map.mono_fonts[0].valid())
		{
			return g_font_scale_map.mono_fonts[0];
		}
		if (base_font == g_font_scale_map.mono_fonts[0] &&
			g_font_scale_map.title_fonts[0].valid())
		{
			return g_font_scale_map.title_fonts[0];
		}
		return base_font;
	}

	void flush_deferred_ui_text(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		std::span<const DeferredUiText> items)
	{
		if (items.empty())
		{
			return;
		}
		// Group by FontHandle so identical font atlas draws submit in one batch.
		constexpr std::size_t stack_emitted_cap = 64u;
		std::array<std::uint8_t, stack_emitted_cap> stack_emitted{};
		std::vector<std::uint8_t> heap_emitted;
		std::uint8_t* emitted = stack_emitted.data();
		if (items.size() > stack_emitted_cap)
		{
			heap_emitted.assign(items.size(), 0u);
			emitted = heap_emitted.data();
		}
		for (std::size_t i = 0; i < items.size(); ++i)
		{
			if (emitted[i] != 0u || items[i].text.empty())
			{
				continue;
			}
			const labrador::FontHandle batch_font = items[i].font;
			for (std::size_t j = i; j < items.size(); ++j)
			{
				if (emitted[j] != 0u || items[j].font != batch_font)
				{
					continue;
				}
				emitted[j] = 1u;
				if (items[j].text.empty())
				{
					continue;
				}
				if (items[j].centered)
				{
					draw_centered_text(list, resources, batch_font, items[j].rect, items[j].text, items[j].colour);
				}
				else
				{
					draw_ui_text(list, batch_font, items[j].text, items[j].pos, items[j].colour);
				}
			}
		}
	}

	void set_pointer_unwarp(PointerUnwarpFn fn, const void* ctx) noexcept
	{
		g_pointer_unwarp_fn = fn;
		g_pointer_unwarp_ctx = ctx;
	}

	labrador::Vector2F screen_to_world(
		const labrador::Vector2F& raw_screen,
		const labrador::Camera& camera,
		const labrador::Viewport& viewport) noexcept
	{
		const labrador::Vector2F unwarped =
			(g_pointer_unwarp_fn != nullptr)
				? g_pointer_unwarp_fn(raw_screen, g_pointer_unwarp_ctx)
				: raw_screen;
		const labrador::Vector2I px(
			static_cast<int>(std::lround(unwarped.x)),
			static_cast<int>(std::lround(unwarped.y)));
		return camera.world_position(px, viewport);
	}

	labrador::Vector2F screen_to_world(
		const labrador::Vector2I& raw_screen,
		const labrador::Camera& camera,
		const labrador::Viewport& viewport) noexcept
	{
		if (g_pointer_unwarp_fn == nullptr)
		{
			return camera.world_position(raw_screen, viewport);
		}
		return screen_to_world(
			labrador::Vector2F(
				static_cast<float>(raw_screen.x),
				static_cast<float>(raw_screen.y)),
			camera,
			viewport);
	}

	void draw_foil_shimmer(
		labrador::DrawList& list,
		const labrador::RectangleF& rect,
		float anim_time,
		bool reduce_motion,
		const labrador::Vector2F& tilt)
	{
		if (rect.width <= 4.0f || rect.height <= 4.0f)
		{
			return;
		}
		const labrador::Colour gold_trim(255, 240, 180);
		if (reduce_motion)
		{
			// Crisp static trim when reduce_motion is enabled.
			list.draw_rect(
				labrador::RectangleF(rect.x + 1.0f, rect.y + 1.0f, rect.width - 2.0f, 2.0f),
				gold_trim.premultiplied(0.26f));
			list.draw_rect(
				labrador::RectangleF(rect.x + 1.0f, rect.y + rect.height - 2.0f, rect.width - 2.0f, 1.0f),
				labrador::Colour(204, 236, 255).premultiplied(0.20f));
			return;
		}

		const float tx = std::isfinite(tilt.x) ? std::clamp(tilt.x, -1.0f, 1.0f) : 0.0f;
		const float ty = std::isfinite(tilt.y) ? std::clamp(tilt.y, -1.0f, 1.0f) : 0.0f;
		const float tilt_mag = std::min(1.0f, std::sqrt(tx * tx + ty * ty));

		const float base_cycle = std::fmod(std::max(0.0f, anim_time), 3.2f) / 3.2f;
		float shifted = base_cycle + tx * 0.42f + ty * 0.16f;
		shifted = shifted - std::floor(shifted);

		auto draw_specular_band = [&](float center_norm, float width_frac, float skew_scale, const labrador::Colour& col, float alpha)
		{
			const float band_w = std::max(4.0f, rect.width * width_frac);
			const float band_x = rect.x - rect.width * 0.40f + center_norm * (rect.width * 1.80f);
			const float x0_top = std::clamp(band_x, rect.x, rect.x + rect.width);
			const float x1_top = std::clamp(band_x + band_w, rect.x, rect.x + rect.width);
			const float skew = std::min(rect.height * 0.30f, band_w * skew_scale) * (1.0f + ty * 0.25f);
			const float x0_bot = std::clamp(band_x - skew, rect.x, rect.x + rect.width);
			const float x1_bot = std::clamp(band_x + band_w - skew, rect.x, rect.x + rect.width);
			if ((x1_top - x0_top) < 0.5f && (x1_bot - x0_bot) < 0.5f)
			{
				return;
			}
			const std::array<labrador::Vector2F, 4> band = {{
				labrador::Vector2F(x0_top, rect.y),
				labrador::Vector2F(std::max(x0_top + 0.5f, x1_top), rect.y),
				labrador::Vector2F(std::max(x0_bot + 0.5f, x1_bot), rect.y + rect.height),
				labrador::Vector2F(x0_bot, rect.y + rect.height),
			}};
			list.draw_polygon(band, col.premultiplied(alpha));
		};

		// Two-band tactile specular sheen: warm broad band + cool narrow trailing glint.
		const float boost = 1.0f + tilt_mag * 0.35f;
		draw_specular_band(shifted, 0.18f, 1.35f, labrador::Colour(255, 246, 206), std::min(0.32f, 0.17f * boost));
		float secondary_phase = shifted - 0.14f;
		if (secondary_phase < 0.0f) secondary_phase += 1.0f;
		draw_specular_band(secondary_phase, 0.065f, 1.35f, labrador::Colour(200, 238, 255), std::min(0.38f, 0.23f * boost));

		// Subtle 1-2px directional border sheen shift responding to tilt or gentle idle sway.
		const float idle_x = std::sin(anim_time * 1.9f) * 0.65f;
		const float eff_tx = (tilt_mag > 0.02f) ? tx : idle_x;
		const float eff_ty = (tilt_mag > 0.02f) ? ty : (std::cos(anim_time * 1.4f) * 0.5f);
		const float shift_x = std::round(eff_tx * 1.5f);
		const float shift_y = std::round(eff_ty * 1.5f);
		const labrador::Colour rim = gold_trim.premultiplied(0.20f + 0.14f * tilt_mag);
		const labrador::Colour cool_rim = labrador::Colour(188, 232, 255).premultiplied(0.16f + 0.12f * tilt_mag);
		if (shift_y >= 0.0f)
		{
			list.draw_rect(labrador::RectangleF(rect.x + 1.0f, rect.y + std::min(2.0f, shift_y), rect.width - 2.0f, 1.0f), rim);
		}
		else
		{
			list.draw_rect(labrador::RectangleF(rect.x + 1.0f, rect.y + rect.height - 1.0f - std::min(2.0f, -shift_y), rect.width - 2.0f, 1.0f), cool_rim);
		}
		if (shift_x >= 0.0f)
		{
			list.draw_rect(labrador::RectangleF(rect.x + std::min(2.0f, shift_x), rect.y + 1.0f, 1.0f, rect.height - 2.0f), rim);
		}
		else
		{
			list.draw_rect(labrador::RectangleF(rect.x + rect.width - 1.0f - std::min(2.0f, -shift_x), rect.y + 1.0f, 1.0f, rect.height - 2.0f), cool_rim);
		}
	}

	ScaledFontChoice select_scaled_font(labrador::FontHandle base_font, float camera_scale) noexcept
	{
		const std::array<labrador::FontHandle, 4>* family = nullptr;
		if (base_font.valid() && base_font == g_font_scale_map.small_fonts[0])
		{
			family = &g_font_scale_map.small_fonts;
		}
		else if (base_font.valid() && base_font == g_font_scale_map.mono_fonts[0])
		{
			family = &g_font_scale_map.mono_fonts;
		}
		else if (base_font.valid() && base_font == g_font_scale_map.title_fonts[0])
		{
			family = &g_font_scale_map.title_fonts;
		}

		if (family == nullptr)
		{
			return ScaledFontChoice{ base_font, 1.0f };
		}

		int tier = 1;
		if (camera_scale >= 1.0f && std::isfinite(camera_scale))
		{
			if (std::fabs(camera_scale - std::round(camera_scale)) < 1e-3f)
			{
				const int k = static_cast<int>(std::lround(camera_scale));
				if (k <= 4)
				{
					tier = k;
				}
				else
				{
					tier = 4;
					for (int t = 4; t >= 1; --t)
					{
						if ((k % t) == 0)
						{
							tier = t;
							break;
						}
					}
				}
			}
			else if (camera_scale > 1.0f)
			{
				tier = std::clamp(static_cast<int>(std::ceil(camera_scale)), 1, 4);
			}
		}

		const labrador::FontHandle chosen = (*family)[static_cast<std::size_t>(tier - 1)];
		if (chosen.valid())
		{
			return ScaledFontChoice{ chosen, 1.0f / static_cast<float>(tier) };
		}
		return ScaledFontChoice{ base_font, 1.0f };
	}

	labrador::Vector2F measure_ui_text(
		const labrador::RenderResources& resources,
		labrador::FontHandle base_font,
		std::string_view text,
		float camera_scale)
	{
		std::string norm_scratch;
		const std::string_view norm_text = normalize_ui_punctuation(text, norm_scratch);
		const ScaledFontChoice choice = select_scaled_font(base_font, camera_scale);
		return measure_with_choice(resources, choice, norm_text);
	}

	void draw_ui_text(
		labrador::DrawList& list,
		labrador::FontHandle font,
		std::string_view text,
		const labrador::Vector2F& position,
		const labrador::Colour& colour)
	{
		std::string norm_scratch;
		const std::string_view norm_text = normalize_ui_punctuation(text, norm_scratch);
		const float cam_scale = list.camera().scale;
		const ScaledFontChoice choice = select_scaled_font(font, cam_scale);
		const labrador::Vector2F snapped(
			snap_to_device_pixel(position.x, cam_scale),
			snap_to_device_pixel(position.y, cam_scale));
		list.draw_text(choice.font, norm_text, snapped, colour, choice.draw_scale);
	}

	PaletteColours apply_high_contrast(const PaletteColours&) noexcept
	{
		PaletteColours hc;
		hc.bg = labrador::Colour(4, 6, 10);
		hc.panel = labrador::Colour(12, 16, 24);
		hc.panel_alt = labrador::Colour(20, 26, 38);
		hc.border = labrador::Colour(236, 240, 248);
		hc.accent = labrador::Colour(255, 224, 48);
		hc.text = labrador::Colour(255, 255, 255);
		hc.text_muted = labrador::Colour(212, 220, 232);
		hc.danger = labrador::Colour(255, 92, 92);
		hc.success = labrador::Colour(84, 242, 138);
		hc.mana_generic = labrador::Colour(206, 212, 222);
		hc.mana_colors = {{
			labrador::Colour(255, 248, 210), // W
			labrador::Colour(96, 184, 255),  // U
			labrador::Colour(196, 148, 255), // B
			labrador::Colour(255, 112, 86),  // R
			labrador::Colour(96, 230, 128),  // G
		}};
		return hc;
	}

	labrador::Colour colour_from_hex_or(
		std::string_view hex,
		const labrador::Colour& fallback)
	{
		if (!hex.empty() && hex.front() == '#')
		{
			hex.remove_prefix(1);
		}
		if (const auto parsed = labrador::colour_from_hex(hex); parsed.has_value())
		{
			return parsed->premultiplied();
		}
		return fallback;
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
		if (g_high_contrast_mode)
		{
			return apply_high_contrast(palette);
		}
		return palette;
	}

	CardFrameDescriptor build_card_frame_descriptor(
		const rules::CardDef& card,
		const PaletteColours& palette) noexcept
	{
		CardFrameDescriptor desc;
		desc.is_land = (card.type == rules::CardType::land);
		desc.is_artifact = (card.type == rules::CardType::artifact);
		desc.is_equipment = desc.is_artifact && card.is_equipment;
		desc.is_enchantment = (card.type == rules::CardType::enchantment);
		desc.is_saga = rules::is_saga(card);
		desc.is_aura = desc.is_enchantment && card.is_aura;
		desc.is_creature = (card.type == rules::CardType::creature);
		desc.is_instant_or_sorcery =
			(card.type == rules::CardType::instant || card.type == rules::CardType::sorcery);
		desc.rarity = card.rarity;

		if (desc.is_land)
		{
			if (card.produces.has_value())
			{
				desc.color_flags.add(*card.produces);
			}
			for (const rules::ManaColor mc : card.produces_colors)
			{
				desc.color_flags.add(mc);
			}
			if (desc.color_flags.empty() && card.color.has_value())
			{
				desc.color_flags.add(*card.color);
			}
		}
		else
		{
			if (card.color.has_value())
			{
				desc.color_flags.add(*card.color);
			}
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				if (card.cost.colored[i] > 0)
				{
					desc.color_flags.add(static_cast<rules::ManaColor>(i));
				}
			}
		}

		for (std::size_t i = 0; i < rules::mana_color_count; ++i)
		{
			const auto mc = static_cast<rules::ManaColor>(i);
			if (desc.color_flags.has(mc))
			{
				desc.palette_colors[desc.color_count++] = palette.mana_colors[i];
			}
		}

		desc.is_dual_land = (desc.is_land && desc.color_count >= 2);
		desc.is_multicolor = (!desc.is_land && desc.color_count >= 2);
		desc.is_generic_land = (desc.is_land && desc.color_count == 0);

		if (desc.color_count == 0)
		{
			if (desc.is_artifact)
			{
				desc.primary_colour = mix_colour(palette.border, labrador::Colour(188, 200, 218), 0.55f);
			}
			else if (desc.is_generic_land)
			{
				desc.primary_colour = mix_colour(palette.border, labrador::Colour(176, 152, 114), 0.52f);
			}
			else
			{
				desc.primary_colour = palette.border;
			}
			desc.secondary_colour = desc.primary_colour;
		}
		else if (desc.color_count == 1)
		{
			desc.primary_colour = desc.palette_colors[0];
			desc.secondary_colour = desc.palette_colors[0];
		}
		else
		{
			desc.primary_colour = desc.palette_colors[0];
			desc.secondary_colour = desc.palette_colors[1];
		}

		return desc;
	}

	labrador::Colour card_accent_colour(
		const rules::CardDef& card,
		const PaletteColours& palette) noexcept
	{
		const CardFrameDescriptor desc = build_card_frame_descriptor(card, palette);
		if (desc.is_multicolor)
		{
			return g_high_contrast_mode
				? palette.accent
				: mix_colour(palette.accent, labrador::Colour(218, 178, 86), 0.5f);
		}
		return desc.primary_colour;
	}

	labrador::Colour rarity_colour(
		rules::CardRarity rarity,
		const PaletteColours& palette) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return mix_colour(palette.text_muted, palette.text, 0.35f);
		case rules::CardRarity::uncommon:
			return labrador::Colour(88, 192, 242);
		case rules::CardRarity::rare:
			return labrador::Colour(248, 198, 72);
		}
		return palette.text_muted;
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

	labrador::RectangleI world_rect_to_clip(
		const labrador::RectangleF& world_rect,
		const labrador::Camera& camera,
		const labrador::Viewport& viewport) noexcept
	{
		if (!(camera.scale > 0.0f) || !std::isfinite(camera.scale))
		{
			return labrador::RectangleI(0, 0, 0, 0);
		}
		const labrador::RectangleI vp = viewport.pixel_rect();
		const float x0_f = (world_rect.x - camera.translation.x) * camera.scale +
			static_cast<float>(vp.x);
		const float y0_f = (world_rect.y - camera.translation.y) * camera.scale +
			static_cast<float>(vp.y);
		const float x1_f = (world_rect.x + world_rect.width - camera.translation.x) * camera.scale +
			static_cast<float>(vp.x);
		const float y1_f = (world_rect.y + world_rect.height - camera.translation.y) * camera.scale +
			static_cast<float>(vp.y);
		if (!std::isfinite(x0_f) || !std::isfinite(y0_f) ||
			!std::isfinite(x1_f) || !std::isfinite(y1_f))
		{
			return labrador::RectangleI(0, 0, 0, 0);
		}

		const int x0 = std::max(vp.x, static_cast<int>(std::floor(x0_f)));
		const int y0 = std::max(vp.y, static_cast<int>(std::floor(y0_f)));
		const int x1 = std::min(vp.x + vp.width, static_cast<int>(std::ceil(x1_f)));
		const int y1 = std::min(vp.y + vp.height, static_cast<int>(std::ceil(y1_f)));
		return labrador::RectangleI(
			x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
	}

	bool is_utf8_whitespace(char32_t code_point) noexcept
	{
		return code_point == U' ' ||
			code_point == U'\t' ||
			code_point == U'\n' ||
			code_point == U'\r' ||
			code_point == U'\v' ||
			code_point == U'\f' ||
			code_point == 0x00A0u ||
			(code_point >= 0x2000u && code_point <= 0x200Au) ||
			code_point == 0x2028u ||
			code_point == 0x2029u ||
			code_point == 0x202Fu ||
			code_point == 0x205Fu ||
			code_point == 0x3000u;
	}

	char32_t upper_utf8_code_point(char32_t code_point) noexcept
	{
		if (code_point >= U'a' && code_point <= U'z')
		{
			return code_point - (U'a' - U'A');
		}
		if ((code_point >= 0x00E0u && code_point <= 0x00F6u) ||
			(code_point >= 0x00F8u && code_point <= 0x00FEu))
		{
			return code_point - 0x20u;
		}
		if (code_point == 0x00FFu)
		{
			return 0x0178u;
		}
		if (code_point == 0x0131u)
		{
			return U'I';
		}
		if (code_point == 0x017Fu)
		{
			return U'S';
		}
		if ((code_point >= 0x0101u && code_point <= 0x012Fu && (code_point & 1u) == 1u) ||
			(code_point >= 0x0133u && code_point <= 0x0137u && (code_point & 1u) == 1u) ||
			(code_point >= 0x013Au && code_point <= 0x0148u && (code_point & 1u) == 0u) ||
			(code_point >= 0x014Bu && code_point <= 0x0177u && (code_point & 1u) == 1u) ||
			(code_point >= 0x017Au && code_point <= 0x017Eu && (code_point & 1u) == 0u))
		{
			return code_point - 1u;
		}
		return code_point;
	}

	void pop_utf8_code_point(std::string& text)
	{
		if (text.empty())
		{
			return;
		}
		std::size_t idx = 0;
		std::size_t prev = 0;
		while (idx < text.size())
		{
			prev = idx;
			(void)labrador::next_utf8_code_point(text, idx);
		}
		text.resize(prev);
	}

	std::string trim_utf8(std::string_view text)
	{
		std::size_t idx = 0;
		std::size_t start = text.size();
		std::size_t end = 0;
		bool found = false;
		while (idx < text.size())
		{
			const std::size_t cp_start = idx;
			const char32_t cp = labrador::next_utf8_code_point(text, idx);
			if (!is_utf8_whitespace(cp))
			{
				if (!found)
				{
					start = cp_start;
					found = true;
				}
				end = idx;
			}
		}
		if (!found)
		{
			return {};
		}
		return std::string(text.substr(start, end - start));
	}

	std::string wrap_utf8_text(
		const labrador::RenderResources& resources,
		labrador::FontHandle font,
		std::string_view text,
		float max_width,
		float camera_scale)
	{
		if (text.empty())
		{
			return {};
		}
		std::string norm_scratch;
		const std::string_view src = normalize_ui_punctuation(text, norm_scratch);
		if (!std::isfinite(max_width) || max_width <= 0.0f)
		{
			return std::string(src);
		}

		const ScaledFontChoice choice = select_scaled_font(font, camera_scale);
		const labrador::Font* font_ptr = resources.font(choice.font);
		if (font_ptr == nullptr)
		{
			return std::string(src);
		}
		const float draw_scale = choice.draw_scale;

		std::string out;
		out.reserve(src.size() + 8u);
		std::string line;
		FontPenTracker line_pen;
		std::string pending_ws;

		auto emit_line = [&]()
		{
			out += line;
			line.clear();
			line_pen.reset();
		};

		auto advance_and_check_fit = [&](FontPenTracker& tracker, std::string_view sv) -> bool
		{
			std::size_t p = 0u;
			while (p < sv.size())
			{
				const char32_t ch_cp = labrador::next_utf8_code_point(sv, p);
				tracker.advance_cp(*font_ptr, ch_cp);
				if (tracker.width(draw_scale) > max_width)
				{
					return false;
				}
			}
			return tracker.width(draw_scale) <= max_width;
		};

		auto append_broken_word = [&](std::string_view word)
		{
			std::size_t wi = 0u;
			while (wi < word.size())
			{
				const std::size_t w_cp_start = wi;
				const char32_t w_cp = labrador::next_utf8_code_point(word, wi);
				const std::string_view ch = word.substr(w_cp_start, wi - w_cp_start);
				if (line.empty())
				{
					line.append(ch);
					line_pen.advance_cp(*font_ptr, w_cp);
					continue;
				}
				FontPenTracker w_trial = line_pen;
				w_trial.advance_cp(*font_ptr, w_cp);
				if (w_trial.width(draw_scale) <= max_width)
				{
					line.append(ch);
					line_pen = w_trial;
				}
				else
				{
					emit_line();
					out.push_back('\n');
					line.assign(ch);
					line_pen.advance_cp(*font_ptr, w_cp);
				}
			}
		};

		std::size_t idx = 0u;
		while (idx < src.size())
		{
			const std::size_t cp_start = idx;
			const char32_t cp = labrador::next_utf8_code_point(src, idx);
			if (cp == U'\n')
			{
				emit_line();
				out.push_back('\n');
				pending_ws.clear();
				continue;
			}
			if (cp == U'\r')
			{
				continue;
			}
			if (is_utf8_whitespace(cp))
			{
				pending_ws.append(src.substr(cp_start, idx - cp_start));
				continue;
			}

			// Gather contiguous non-whitespace word.
			const std::size_t word_start = cp_start;
			std::size_t word_end = idx;
			while (idx < src.size())
			{
				const std::size_t next_start = idx;
				const char32_t next_cp = labrador::next_utf8_code_point(src, idx);
				if (next_cp == U'\n' || next_cp == U'\r' || is_utf8_whitespace(next_cp))
				{
					idx = next_start;
					break;
				}
				word_end = idx;
			}
			const std::string_view word = src.substr(word_start, word_end - word_start);

			if (line.empty())
			{
				FontPenTracker word_pen;
				if (advance_and_check_fit(word_pen, word))
				{
					line.assign(word);
					line_pen = word_pen;
				}
				else
				{
					append_broken_word(word);
				}
			}
			else
			{
				FontPenTracker trial = line_pen;
				if (advance_and_check_fit(trial, pending_ws) &&
					advance_and_check_fit(trial, word))
				{
					line += pending_ws;
					line.append(word);
					line_pen = trial;
				}
				else
				{
					emit_line();
					out.push_back('\n');
					FontPenTracker word_pen;
					if (advance_and_check_fit(word_pen, word))
					{
						line.assign(word);
						line_pen = word_pen;
					}
					else
					{
						append_broken_word(word);
					}
				}
			}
			pending_ws.clear();
		}

		emit_line();
		return out;
	}

	std::string truncate_text(
		const labrador::RenderResources& resources,
		labrador::FontHandle font,
		std::string_view text,
		float max_width,
		float camera_scale)
	{
		if (text.empty() || !std::isfinite(max_width) || max_width <= 0.0f)
		{
			return {};
		}
		std::string norm_scratch;
		const std::string_view src = normalize_ui_punctuation(text, norm_scratch);
		const ScaledFontChoice choice = select_scaled_font(font, camera_scale);
		const labrador::Font* font_ptr = resources.font(choice.font);
		if (font_ptr == nullptr)
		{
			return {};
		}
		const float draw_scale = choice.draw_scale;

		struct PrefixState
		{
			std::size_t byte_end = 0u;
			FontPenTracker pen;
		};

		constexpr std::size_t stack_prefix_cap = 64u;
		std::array<PrefixState, stack_prefix_cap> stack_states{};
		std::vector<PrefixState> heap_states;
		std::size_t state_count = 0u;
		auto push_state = [&](const PrefixState& st)
		{
			if (heap_states.empty())
			{
				if (state_count < stack_prefix_cap)
				{
					stack_states[state_count++] = st;
					return;
				}
				heap_states.reserve(stack_prefix_cap * 2u);
				heap_states.assign(stack_states.begin(), stack_states.end());
			}
			heap_states.push_back(st);
			++state_count;
		};
		auto state_at = [&](std::size_t k) noexcept -> const PrefixState&
		{
			return heap_states.empty() ? stack_states[k] : heap_states[k];
		};

		FontPenTracker full_pen;
		std::size_t idx = 0u;
		bool overflowed = false;
		while (idx < src.size())
		{
			const char32_t cp = labrador::next_utf8_code_point(src, idx);
			full_pen.advance_cp(*font_ptr, cp);
			if (full_pen.width(draw_scale) > max_width)
			{
				overflowed = true;
				break;
			}
			push_state(PrefixState{ idx, full_pen });
		}

		if (!overflowed)
		{
			return std::string(src);
		}

		FontPenTracker single_dot_pen;
		single_dot_pen.advance_cp(*font_ptr, U'.');
		FontPenTracker double_dot_pen = single_dot_pen;
		double_dot_pen.advance_cp(*font_ptr, U'.');
		const bool fits_double_dot = double_dot_pen.width(draw_scale) <= max_width;

		if (fits_double_dot)
		{
			for (std::size_t i = state_count; i > 0u; --i)
			{
				const PrefixState& st = state_at(i - 1u);
				FontPenTracker trial = st.pen;
				trial.advance_cp(*font_ptr, U'.');
				trial.advance_cp(*font_ptr, U'.');
				if (trial.width(draw_scale) <= max_width)
				{
					std::string out;
					out.reserve(st.byte_end + 2u);
					out.append(src.data(), st.byte_end);
					out += "..";
					return out;
				}
			}
		}

		for (std::size_t i = state_count; i > 0u; --i)
		{
			const PrefixState& st = state_at(i - 1u);
			FontPenTracker trial = st.pen;
			trial.advance_cp(*font_ptr, U'.');
			if (trial.width(draw_scale) <= max_width)
			{
				std::string out;
				out.reserve(st.byte_end + 1u);
				out.append(src.data(), st.byte_end);
				out.push_back('.');
				return out;
			}
		}

		if (state_count > 0u)
		{
			return std::string(src.substr(0u, state_at(0u).byte_end));
		}
		if (fits_double_dot)
		{
			return "..";
		}
		if (single_dot_pen.width(draw_scale) <= max_width)
		{
			return ".";
		}
		return {};
	}

	PointerSnapshot PointerTracker::update(
		float dt,
		const labrador::Mouse& mouse,
		const labrador::Touch& touch,
		const labrador::Camera& camera,
		const labrador::Viewport& viewport)
	{
		PointerSnapshot snap;
		snap.right_pressed = mouse.pressed(labrador::MouseButton::right);
		snap.wheel_delta = mouse.wheel();

		auto finish_release = [&](const labrador::Vector2F& prev_pos) noexcept
		{
			const float dx = this->last_pos_.x - this->press_pos_.x;
			const float dy = this->last_pos_.y - this->press_pos_.y;
			const float dist_sq = dx * dx + dy * dy;
			const bool short_move = dist_sq <= (tap_move_tolerance * tap_move_tolerance);
			snap.released = true;
			snap.pos = this->last_pos_;
			snap.press_pos = this->press_pos_;
			snap.drag_step = labrador::Vector2F(
				this->last_pos_.x - prev_pos.x,
				this->last_pos_.y - prev_pos.y);
			if (this->dragging_)
			{
				snap.drag_released = true;
				snap.drag_delta = labrador::Vector2F(dx, dy);
				snap.tap_released = false;
				snap.long_pressed = false;
			}
			else
			{
				snap.tap_released = short_move && !this->long_press_fired_ &&
					this->held_time_ < long_press_threshold;
			}
			this->active_ = false;
			this->from_touch_ = false;
			this->touch_id_ = mouse_gesture_none;
			this->dragging_ = false;
		};

		auto advance_hold = [&](const labrador::Vector2F& prev_pos) noexcept
		{
			this->held_time_ += dt;
			const float dx = this->last_pos_.x - this->press_pos_.x;
			const float dy = this->last_pos_.y - this->press_pos_.y;
			const float dist_sq = dx * dx + dy * dy;
			const bool short_move = dist_sq <= (tap_move_tolerance * tap_move_tolerance);
			const bool exceeded_drag = dist_sq >= (drag_move_threshold * drag_move_threshold);
			snap.held = true;
			snap.pos = this->last_pos_;
			snap.press_pos = this->press_pos_;
			snap.drag_step = labrador::Vector2F(
				this->last_pos_.x - prev_pos.x,
				this->last_pos_.y - prev_pos.y);
			if (!this->dragging_ && !this->long_press_fired_ && exceeded_drag)
			{
				this->dragging_ = true;
				snap.drag_started = true;
			}
			if (this->dragging_)
			{
				snap.dragging = true;
				snap.drag_delta = labrador::Vector2F(dx, dy);
			}
			else if (!this->long_press_fired_ && short_move && this->held_time_ >= long_press_threshold)
			{
				this->long_press_fired_ = true;
				snap.long_pressed = true;
			}
		};

		auto arm_mouse_press = [&](const labrador::Vector2F& world, std::uint32_t gesture_state) noexcept
		{
			this->active_ = true;
			this->from_touch_ = false;
			this->touch_id_ = gesture_state;
			this->held_time_ = 0.0f;
			this->long_press_fired_ = false;
			this->dragging_ = false;
			this->press_pos_ = world;
			this->last_pos_ = world;
		};

		if (this->active_ && this->from_touch_)
		{
			if (touch.released(this->touch_id_))
			{
				const labrador::Vector2F prev_pos = this->last_pos_;
				const auto* prev = touch.previous_state().find(this->touch_id_);
				if (prev != nullptr)
				{
					this->last_pos_ = screen_to_world(prev->position, camera, viewport);
				}
				finish_release(prev_pos);
				return snap;
			}
			const auto* pt = touch.state().find(this->touch_id_);
			if (pt == nullptr)
			{
				// Cancelled touch.
				this->active_ = false;
				this->from_touch_ = false;
				this->touch_id_ = mouse_gesture_none;
				this->dragging_ = false;
				return snap;
			}
			const labrador::Vector2F prev_pos = this->last_pos_;
			this->last_pos_ = screen_to_world(pt->position, camera, viewport);
			advance_hold(prev_pos);
			return snap;
		}

		if (this->active_ && !this->from_touch_)
		{
			if (this->touch_id_ == mouse_gesture_pending_press_and_release)
			{
				this->touch_id_ = mouse_gesture_pending_release;
				snap.pressed = true;
				snap.held = true;
				snap.pos = this->press_pos_;
				snap.press_pos = this->press_pos_;
				return snap;
			}
			else if (this->touch_id_ == mouse_gesture_pending_press)
			{
				if (mouse.released(labrador::MouseButton::left))
				{
					this->touch_id_ = mouse_gesture_pending_release;
				}
				else if (!mouse.held(labrador::MouseButton::left))
				{
					this->active_ = false;
					this->touch_id_ = mouse_gesture_none;
					this->dragging_ = false;
				}
				else
				{
					this->touch_id_ = mouse_gesture_none;
				}

				if (this->active_)
				{
					snap.pressed = true;
					snap.held = true;
					snap.pos = this->press_pos_;
					snap.press_pos = this->press_pos_;
					return snap;
				}
			}
			else if (this->touch_id_ == mouse_gesture_pending_release)
			{
				// Complete the sub-frame down+up click at its press-frame position
				// so post-release cursor motion cannot move or cancel the tap.
				const labrador::Vector2F prev_pos = this->last_pos_;
				finish_release(prev_pos);
				if (mouse.pressed(labrador::MouseButton::left))
				{
					arm_mouse_press(
						screen_to_world(mouse.position(), camera, viewport),
						mouse.held(labrador::MouseButton::left)
							? mouse_gesture_pending_press
							: mouse_gesture_pending_press_and_release);
				}
				return snap;
			}
			else if (mouse.released(labrador::MouseButton::left))
			{
				const labrador::Vector2F prev_pos = this->last_pos_;
				const labrador::Vector2F world = screen_to_world(mouse.position(), camera, viewport);
				if (mouse.pressed(labrador::MouseButton::left))
				{
					// Same-frame up+down (or up+down+up): finish the outgoing release at
					// its last held position and defer the new press edge by one frame so
					// callers never observe released and pressed together.
					finish_release(prev_pos);
					arm_mouse_press(
						world,
						mouse.held(labrador::MouseButton::left)
							? mouse_gesture_pending_press
							: mouse_gesture_pending_press_and_release);
					return snap;
				}
				this->last_pos_ = world;
				finish_release(prev_pos);
				return snap;
			}
			else if (!mouse.held(labrador::MouseButton::left))
			{
				this->active_ = false;
				this->touch_id_ = mouse_gesture_none;
				this->dragging_ = false;
				return snap;
			}
			else
			{
				const labrador::Vector2F prev_pos = this->last_pos_;
				this->last_pos_ = screen_to_world(mouse.position(), camera, viewport);
				advance_hold(prev_pos);
				return snap;
			}
		}

		// Not active: check for new touch press first, then mouse press.
		for (const labrador::TouchPoint& pt : touch.points())
		{
			if (touch.pressed(pt.id))
			{
				const labrador::Vector2F world = screen_to_world(pt.position, camera, viewport);
				this->active_ = true;
				this->from_touch_ = true;
				this->touch_id_ = pt.id;
				this->held_time_ = 0.0f;
				this->long_press_fired_ = false;
				this->dragging_ = false;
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
			const labrador::Vector2F world = screen_to_world(mouse.position(), camera, viewport);
			const bool sub_frame_click =
				mouse.released(labrador::MouseButton::left) &&
				!mouse.held(labrador::MouseButton::left);
			arm_mouse_press(
				world,
				sub_frame_click ? mouse_gesture_pending_release : mouse_gesture_none);
			snap.pressed = true;
			snap.held = true;
			snap.pos = world;
			snap.press_pos = world;
			return snap;
		}

		snap.pos = screen_to_world(mouse.position(), camera, viewport);
		return snap;
	}

	void draw_focus_ring(
		labrador::DrawList& list,
		const labrador::RectangleF& rect,
		const PaletteColours& palette,
		float pulse_time)
	{
		if (rect.width <= 0.0f || rect.height <= 0.0f)
		{
			return;
		}

		const float x = std::floor(rect.x) - 1.0f;
		const float y = std::floor(rect.y) - 1.0f;
		const float w = std::ceil(rect.width) + 2.0f;
		const float h = std::ceil(rect.height) + 2.0f;

		const float wave = (pulse_time > 0.0f)
			? (0.5f + 0.5f * std::sin(pulse_time * 6.0f))
			: 0.0f;
		const labrador::Colour highlight = mix_colour(palette.accent, palette.text, wave * 0.45f);
		const labrador::Colour backing(10, 12, 18);

		// Crisp 1px dark outer backing for contrast over bright cards/buttons.
		list.draw_rect(labrador::RectangleF(x - 1.0f, y - 1.0f, w + 2.0f, 1.0f), backing);
		list.draw_rect(labrador::RectangleF(x - 1.0f, y + h, w + 2.0f, 1.0f), backing);
		list.draw_rect(labrador::RectangleF(x - 1.0f, y, 1.0f, h), backing);
		list.draw_rect(labrador::RectangleF(x + w, y, 1.0f, h), backing);

		// Thin continuous highlight frame.
		list.draw_rect(labrador::RectangleF(x, y, w, 1.0f), highlight);
		list.draw_rect(labrador::RectangleF(x, y + h - 1.0f, w, 1.0f), highlight);
		list.draw_rect(labrador::RectangleF(x, y, 1.0f, h), highlight);
		list.draw_rect(labrador::RectangleF(x + w - 1.0f, y, 1.0f, h), highlight);

		// Bold pixel corner brackets.
		const float arm = std::max(3.0f, std::min(6.0f, std::floor(std::min(w, h) * 0.28f)));
		const float t = 2.0f;
		const labrador::Colour corner_col = palette.text;
		// Top-left
		list.draw_rect(labrador::RectangleF(x - 1.0f, y - 1.0f, arm, t), corner_col);
		list.draw_rect(labrador::RectangleF(x - 1.0f, y - 1.0f, t, arm), corner_col);
		// Top-right
		list.draw_rect(labrador::RectangleF(x + w + 1.0f - arm, y - 1.0f, arm, t), corner_col);
		list.draw_rect(labrador::RectangleF(x + w - 1.0f, y - 1.0f, t, arm), corner_col);
		// Bottom-left
		list.draw_rect(labrador::RectangleF(x - 1.0f, y + h - 1.0f, arm, t), corner_col);
		list.draw_rect(labrador::RectangleF(x - 1.0f, y + h + 1.0f - arm, t, arm), corner_col);
		// Bottom-right
		list.draw_rect(labrador::RectangleF(x + w + 1.0f - arm, y + h - 1.0f, arm, t), corner_col);
		list.draw_rect(labrador::RectangleF(x + w - 1.0f, y + h + 1.0f - arm, t, arm), corner_col);
	}

	void draw_panel(
		labrador::DrawList& list,
		const labrador::RectangleF& rect,
		const labrador::Colour& border,
		const labrador::Colour& fill,
		float border_px)
	{
		const float b = (border_px > 0.0f) ? std::max(1.0f, std::floor(border_px)) : 0.0f;
		list.draw_rect(rect, border);
		if (rect.width > b * 2.0f && rect.height > b * 2.0f)
		{
			list.draw_rect(
				labrador::RectangleF(
					rect.x + b,
					rect.y + b,
					rect.width - b * 2.0f,
					rect.height - b * 2.0f),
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
		std::string norm_scratch;
		const std::string_view norm_text = normalize_ui_punctuation(text, norm_scratch);
		const float cam_scale = list.camera().scale;
		const ScaledFontChoice choice = select_scaled_font(font, cam_scale);
		const labrador::Vector2F size = measure_with_choice(resources, choice, norm_text);
		draw_centered_text_with_choice(list, choice, size, rect, norm_text, colour);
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
		const PaletteColours eff = g_high_contrast_mode ? apply_high_contrast(palette) : palette;
		labrador::Colour border = eff.border;
		labrador::Colour fill = eff.panel;
		labrador::Colour ink = eff.text;

		if (!enabled)
		{
			border = eff.panel_alt;
			fill = eff.bg;
			ink = eff.text_muted;
		}
		else if (accent)
		{
			border = eff.text;
			fill = eff.accent;
			ink = contrasting_ink(eff.accent);
		}
		else if (active)
		{
			border = eff.accent;
			fill = eff.panel_alt;
			ink = eff.accent;
		}

		draw_panel(list, rect, border, fill, g_high_contrast_mode ? 2.0f : 1.5f);
		if (text.empty() || rect.width <= 0.0f || rect.height <= 0.0f)
		{
			return;
		}

		const float cam_scale = list.camera().scale;
		const float pad_x = (rect.width >= 18.0f) ? 6.0f : 2.0f;
		const float inner_w = std::max(0.0f, rect.width - pad_x);
		const float inner_h = std::max(0.0f, rect.height - 3.0f);

		// Auto-fit ladder: accessible/requested -> mono -> small -> 2-line wrap -> truncate.
		std::array<labrador::FontHandle, 4> candidates{};
		std::size_t cand_count = 0;
		auto push_unique_font = [&](labrador::FontHandle h) noexcept
		{
			if (!h.valid())
			{
				return;
			}
			for (std::size_t i = 0; i < cand_count; ++i)
			{
				if (candidates[i] == h)
				{
					return;
				}
			}
			if (cand_count < candidates.size())
			{
				candidates[cand_count++] = h;
			}
		};

		if (g_large_text_mode)
		{
			push_unique_font(route_accessible_font(font));
		}
		push_unique_font(font);
		if (font == g_font_scale_map.title_fonts[0])
		{
			push_unique_font(g_font_scale_map.mono_fonts[0]);
			push_unique_font(g_font_scale_map.small_fonts[0]);
		}
		else if (font == g_font_scale_map.mono_fonts[0])
		{
			push_unique_font(g_font_scale_map.small_fonts[0]);
		}
		else if (g_large_text_mode && g_font_scale_map.small_fonts[0].valid())
		{
			push_unique_font(g_font_scale_map.small_fonts[0]);
		}

		std::string norm_scratch;
		const std::string_view norm_text = normalize_ui_punctuation(text, norm_scratch);
		for (std::size_t i = 0; i < cand_count; ++i)
		{
			const ScaledFontChoice choice = select_scaled_font(candidates[i], cam_scale);
			const labrador::Vector2F measured = measure_with_choice(resources, choice, norm_text);
			if (measured.x <= inner_w &&
				(measured.y <= inner_h + 0.5f || i + 1u == cand_count))
			{
				draw_centered_text_with_choice(list, choice, measured, rect, norm_text, ink);
				return;
			}
		}

		const labrador::FontHandle fit_font = (cand_count > 0) ? candidates[cand_count - 1] : font;
		const ScaledFontChoice fit_choice = select_scaled_font(fit_font, cam_scale);
		const std::string wrapped = wrap_utf8_text(resources, fit_font, norm_text, inner_w, cam_scale);
		const std::size_t nl = wrapped.find('\n');
		if (nl != std::string::npos && wrapped.find('\n', nl + 1) == std::string::npos)
		{
			const std::string_view line1(wrapped.data(), nl);
			const std::string_view line2(wrapped.data() + nl + 1, wrapped.size() - nl - 1);
			const labrador::Vector2F m1 = measure_with_choice(resources, fit_choice, line1);
			const labrador::Vector2F m2 = measure_with_choice(resources, fit_choice, line2);
			const labrador::Vector2F total_m = measure_with_choice(resources, fit_choice, wrapped);
			if (total_m.y <= inner_h + 0.5f &&
				m1.x <= inner_w + 0.5f &&
				m2.x <= inner_w + 0.5f)
			{
				const float top_y = rect.y + (rect.height - total_m.y) * 0.5f;
				const float line_h = total_m.y * 0.5f;
				draw_centered_text_with_choice(
					list, fit_choice, m1,
					labrador::RectangleF(rect.x, top_y, rect.width, line_h),
					line1, ink);
				draw_centered_text_with_choice(
					list, fit_choice, m2,
					labrador::RectangleF(rect.x, top_y + line_h, rect.width, line_h),
					line2, ink);
				return;
			}
		}

		const std::string clipped = truncate_text(resources, fit_font, norm_text, inner_w, cam_scale);
		if (!clipped.empty())
		{
			const labrador::Vector2F clipped_sz = measure_with_choice(resources, fit_choice, clipped);
			draw_centered_text_with_choice(list, fit_choice, clipped_sz, rect, clipped, ink);
		}
	}

	void draw_mana_pip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const labrador::Vector2F& center,
		const labrador::Colour& colour,
		std::string_view label,
		float radius,
		std::optional<rules::ManaColor> color_hint,
		std::vector<DeferredUiText>* deferred_text)
	{
		const float cx = std::floor(center.x) + 0.5f;
		const float cy = std::floor(center.y) + 0.5f;
		const labrador::Vector2F c(cx, cy);
		const labrador::Colour dark_outline(8, 10, 14);
		const labrador::Colour ink = contrasting_ink(colour);

		if (g_colorblind_mode)
		{
			const std::optional<rules::ManaColor> mc = infer_mana_color(label, color_hint);
			const float outer_r = radius + 1.5f;
			const float inner_r = radius + 0.3f;
			const float pip_r = std::max(2.0f, radius - 0.6f);
			const labrador::Colour hi_ring = (ink.r > 0.5f)
				? labrador::Colour(250, 250, 246)
				: labrador::Colour(248, 246, 240);

			if (!mc.has_value())
			{
				// Generic mana: Circle with double ring.
				draw_regular_ngon(list, c, outer_r, dark_outline, 0.0f, 10);
				draw_regular_ngon(list, c, inner_r, hi_ring, 0.0f, 10);
				draw_regular_ngon(list, c, pip_r, colour, 0.0f, 10);
			}
			else
			{
				switch (*mc)
				{
				case rules::ManaColor::white:
				{
					// W = Sun / Cross-diamond (convex diamond + crisp cardinal rays).
					const float arm_len = outer_r * 2.0f;
					const float arm_w = std::max(2.5f, radius * 0.62f);
					list.draw_rect(
						labrador::RectangleF(cx - arm_w * 0.5f, cy - outer_r, arm_w, arm_len),
						dark_outline);
					list.draw_rect(
						labrador::RectangleF(cx - outer_r, cy - arm_w * 0.5f, arm_len, arm_w),
						dark_outline);
					draw_regular_ngon(list, c, outer_r, dark_outline, 0.0f, 4);
					draw_regular_ngon(list, c, inner_r, hi_ring, 0.0f, 4);
					const float r_w = std::max(1.5f, arm_w - 1.6f);
					list.draw_rect(
						labrador::RectangleF(cx - r_w * 0.5f, cy - inner_r + 0.5f, r_w, (inner_r - 0.5f) * 2.0f),
						colour);
					list.draw_rect(
						labrador::RectangleF(cx - inner_r + 0.5f, cy - r_w * 0.5f, (inner_r - 0.5f) * 2.0f, r_w),
						colour);
					draw_regular_ngon(list, c, pip_r, colour, 0.0f, 4);
					break;
				}
				case rules::ManaColor::blue:
				{
					// U = Water drop (pointed teardrop: triangle crown + rounded base).
					auto draw_drop = [&](float s, const labrador::Colour& col)
					{
						const float r = s;
						const std::array<labrador::Vector2F, 6> drop = {{
							labrador::Vector2F(cx, cy - r * 1.15f),
							labrador::Vector2F(cx + r * 0.90f, cy + r * 0.05f),
							labrador::Vector2F(cx + r * 0.72f, cy + r * 0.80f),
							labrador::Vector2F(cx, cy + r * 1.05f),
							labrador::Vector2F(cx - r * 0.72f, cy + r * 0.80f),
							labrador::Vector2F(cx - r * 0.90f, cy + r * 0.05f),
						}};
						list.draw_polygon(drop, col);
					};
					draw_drop(outer_r, dark_outline);
					draw_drop(inner_r, hi_ring);
					draw_drop(pip_r, colour);
					break;
				}
				case rules::ManaColor::black:
				{
					// B = Diamond / Skull pip (bold diamond with high-contrast inner rim).
					draw_regular_ngon(list, c, outer_r, dark_outline, 0.0f, 4);
					draw_regular_ngon(list, c, inner_r, hi_ring, 0.0f, 4);
					draw_regular_ngon(list, c, pip_r, colour, 0.0f, 4);
					// Small top skull-notch dots when pip is large enough to remain legible.
					if (radius >= 4.5f)
					{
						list.draw_rect(labrador::RectangleF(cx - 2.0f, cy - 1.5f, 1.0f, 1.0f), dark_outline);
						list.draw_rect(labrador::RectangleF(cx + 1.0f, cy - 1.5f, 1.0f, 1.0f), dark_outline);
					}
					break;
				}
				case rules::ManaColor::red:
				{
					// R = Triangle / Flame (upward-pointing equilateral triangle).
					auto draw_flame_tri = [&](float s, const labrador::Colour& col)
					{
						const float y_off = s * 0.14f;
						const std::array<labrador::Vector2F, 3> tri = {{
							labrador::Vector2F(cx, cy - s * 1.15f + y_off),
							labrador::Vector2F(cx + s * 1.12f, cy + s * 0.88f + y_off),
							labrador::Vector2F(cx - s * 1.12f, cy + s * 0.88f + y_off),
						}};
						list.draw_polygon(tri, col);
					};
					draw_flame_tri(outer_r, dark_outline);
					draw_flame_tri(inner_r, hi_ring);
					draw_flame_tri(pip_r, colour);
					break;
				}
				case rules::ManaColor::green:
				{
					// G = Hexagon / Leaf.
					constexpr float flat_top = 0.0f;
					draw_regular_ngon(list, c, outer_r, dark_outline, flat_top, 6);
					draw_regular_ngon(list, c, inner_r, hi_ring, flat_top, 6);
					draw_regular_ngon(list, c, pip_r, colour, flat_top, 6);
					break;
				}
				}
			}

			const float size = radius * 2.0f;
			const labrador::RectangleF text_rect(cx - radius, cy - radius, size, size);
			if (deferred_text != nullptr)
			{
				deferred_text->push_back(DeferredUiText{
					small_font, std::string(label), labrador::Vector2F::zero, text_rect, ink, true });
			}
			else
			{
				draw_centered_text(list, resources, small_font, text_rect, label, ink);
			}
			return;
		}

		const float size = radius * 2.0f;
		const float x = std::floor(center.x - radius);
		const float y = std::floor(center.y - radius);
		list.draw_rect(
			labrador::RectangleF(x - 1.0f, y - 1.0f, size + 2.0f, size + 2.0f),
			dark_outline);
		list.draw_rect(labrador::RectangleF(x, y, size, size), colour);
		const labrador::RectangleF text_rect(x, y, size, size);
		if (deferred_text != nullptr)
		{
			deferred_text->push_back(DeferredUiText{
				small_font, std::string(label), labrador::Vector2F::zero, text_rect, ink, true });
		}
		else
		{
			draw_centered_text(list, resources, small_font, text_rect, label, ink);
		}
	}

	void draw_mana_cost(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		float right_x,
		float center_y,
		const rules::ManaCost& cost,
		const PaletteColours& palette,
		float radius,
		float max_width,
		bool has_x_cost,
		std::vector<DeferredUiText>* deferred_text)
	{
		struct Pip
		{
			labrador::Colour colour;
			std::string label;
			std::optional<rules::ManaColor> color_hint;
			int mana_value = 0;
		};

		const float step = radius * 2.0f + (g_colorblind_mode ? 2.5f : 1.5f);
		const float pip_span = radius * 2.0f + (g_colorblind_mode ? 3.0f : 2.0f);
		const bool constrained = (max_width >= 0.0f);
		const std::size_t max_fit = !constrained
			? 0u
			: (max_width < pip_span
				? 1u
				: (1u + static_cast<std::size_t>(std::floor((max_width - pip_span) / step))));

		std::array<int, rules::mana_color_count> colored{};
		std::array<bool, rules::mana_color_count> folded_color{};
		int colored_total = 0;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			colored[c] = std::max(0, cost.colored[c]);
			colored_total += colored[c];
		}

		const int generic = std::max(0, cost.generic);
		const int raw_total = (has_x_cost ? 1 : 0) + (generic > 0 ? 1 : 0) + colored_total;

		// On narrow hand cards (<= 46 px available), fold repeated identical colored pips
		// whenever the cost has 4+ total pips so 4+ identical pips stay compact and legible.
		auto current_pip_count = [&]() noexcept -> std::size_t
		{
			std::size_t count = (has_x_cost ? 1u : 0u) + (generic > 0 ? 1u : 0u);
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (colored[c] > 0)
				{
					count += folded_color[c] ? 1u : static_cast<std::size_t>(colored[c]);
				}
			}
			return count == 0u ? 1u : count;
		};

		if (constrained && max_width <= 46.0f && raw_total >= 4)
		{
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (colored[c] >= 2)
				{
					folded_color[c] = true;
				}
			}
		}

		while (constrained && current_pip_count() > max_fit)
		{
			std::size_t best_c = rules::mana_color_count;
			int best_count = 1;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (!folded_color[c] && colored[c] > best_count)
				{
					best_count = colored[c];
					best_c = c;
				}
			}
			if (best_c == rules::mana_color_count)
			{
				break;
			}
			folded_color[best_c] = true;
		}

		std::vector<Pip> pips;
		if (has_x_cost)
		{
			pips.push_back(Pip{ palette.mana_generic, "X", std::nullopt, 0 });
		}
		if (cost.empty() && !has_x_cost)
		{
			pips.push_back(Pip{ palette.mana_generic, "0", std::nullopt, 0 });
		}
		else
		{
			if (generic > 0)
			{
				pips.push_back(Pip{ palette.mana_generic, std::to_string(generic), std::nullopt, generic });
			}
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (colored[c] <= 0)
				{
					continue;
				}
				const auto mc = static_cast<rules::ManaColor>(c);
				if (folded_color[c])
				{
					pips.push_back(Pip{ palette.mana_colors[c], std::to_string(colored[c]), mc, colored[c] });
				}
				else
				{
					const char ch = rules::to_char(mc);
					for (int i = 0; i < colored[c]; ++i)
					{
						pips.push_back(Pip{ palette.mana_colors[c], std::string(1, ch), mc, 1 });
					}
				}
			}
		}

		if (constrained && pips.size() > max_fit)
		{
			std::vector<Pip> clamped;
			if (max_fit <= 1u)
			{
				const int total_mv = generic + colored_total;
				const std::string lbl = has_x_cost
					? (total_mv > 0 ? ("X+" + std::to_string(total_mv)) : "X")
					: std::to_string(total_mv);
				clamped.push_back(Pip{ palette.mana_generic, lbl, std::nullopt, total_mv });
			}
			else if (has_x_cost)
			{
				const std::size_t keep_right = max_fit - 2u;
				const std::size_t keep_start = pips.size() - keep_right;
				int omitted_mv = 0;
				for (std::size_t i = 1u; i < keep_start; ++i)
				{
					omitted_mv += pips[i].mana_value;
				}
				clamped.push_back(pips.front());
				clamped.push_back(Pip{
					palette.mana_generic,
					"+" + std::to_string(omitted_mv),
					std::nullopt,
					omitted_mv });
				for (std::size_t i = keep_start; i < pips.size(); ++i)
				{
					clamped.push_back(pips[i]);
				}
			}
			else
			{
				const std::size_t keep_right = max_fit - 1u;
				const std::size_t keep_start = pips.size() - keep_right;
				int omitted_mv = 0;
				for (std::size_t i = 0u; i < keep_start; ++i)
				{
					omitted_mv += pips[i].mana_value;
				}
				clamped.push_back(Pip{
					palette.mana_generic,
					"+" + std::to_string(omitted_mv),
					std::nullopt,
					omitted_mv });
				for (std::size_t i = keep_start; i < pips.size(); ++i)
				{
					clamped.push_back(pips[i]);
				}
			}
			pips = std::move(clamped);
		}

		std::vector<DeferredUiText> local_text;
		std::vector<DeferredUiText>* text_sink = (deferred_text != nullptr) ? deferred_text : &local_text;
		if (deferred_text == nullptr)
		{
			local_text.reserve(pips.size());
		}

		float cx = right_x - radius;
		for (std::size_t i = pips.size(); i > 0; --i)
		{
			const Pip& pip = pips[i - 1];
			draw_mana_pip(list, resources, small_font, labrador::Vector2F(cx, center_y),
				pip.colour, pip.label, radius, pip.color_hint, text_sink);
			cx -= step;
		}
		if (deferred_text == nullptr)
		{
			flush_deferred_ui_text(list, resources, local_text);
		}
	}

	void draw_keyword_badges(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		float x,
		float y,
		rules::KeywordFlags keywords,
		const PaletteColours& palette,
		float max_width,
		bool compact_glyphs,
		std::vector<DeferredUiText>* deferred_text,
		rules::KeywordFlags counter_keywords)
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
		const std::array<Entry, 17> table = {{
			{ rules::Keyword::flying, "FLY", palette.mana_colors[1] },
			{ rules::Keyword::haste, "HST", palette.mana_colors[3] },
			{ rules::Keyword::first_strike, "1ST", palette.accent },
			{ rules::Keyword::double_strike, "2ST", palette.accent },
			{ rules::Keyword::vigilance, "VIG", palette.mana_colors[0] },
			{ rules::Keyword::deathtouch, "DTH", palette.mana_colors[2] },
			{ rules::Keyword::trample, "TRM", palette.mana_colors[4] },
			{ rules::Keyword::lifelink, "LFK", palette.success },
			{ rules::Keyword::reach, "RCH", palette.border },
			{ rules::Keyword::menace, "MEN", palette.danger },
			{ rules::Keyword::hexproof, "HEX", palette.mana_colors[1] },
			{ rules::Keyword::indestructible, "IND", palette.accent },
			{ rules::Keyword::defender, "DEF", palette.text_muted },
			{ rules::Keyword::flash, "FLS", palette.mana_colors[1] },
			{ rules::Keyword::prowess, "PRW", palette.mana_colors[3] },
			{ rules::Keyword::cant_attack, "!ATK", palette.text_muted },
			{ rules::Keyword::cant_block, "!BLK", palette.text_muted },
		}};

		const float cam_scale = list.camera().scale;
		const float gap = g_colorblind_mode ? 3.0f : 1.5f;
		const float cb_pad = g_colorblind_mode ? 1.0f : 0.0f;

		std::array<const Entry*, 17> active{};
		std::array<float, 17> widths{};
		std::size_t active_count = 0;
		for (const Entry& entry : table)
		{
			if (!keywords.has(entry.kw))
			{
				continue;
			}
			active[active_count] = &entry;
			if (compact_glyphs)
			{
				widths[active_count] = 9.0f;
			}
			else
			{
				widths[active_count] = std::max(
					16.0f,
					measure_ui_text(resources, small_font, entry.label, cam_scale).x + 3.0f);
			}
			++active_count;
		}
		if (active_count == 0)
		{
			return;
		}

		std::size_t show_count = active_count;
		std::size_t overflow_count = 0;
		float overflow_w = 0.0f;
		std::string overflow_label;
		const bool clamped = (max_width >= 0.0f);
		if (clamped)
		{
			const float inner_w = max_width - cb_pad * 2.0f;
			if (inner_w <= 0.0f)
			{
				return;
			}
			float total_w = 0.0f;
			for (std::size_t i = 0; i < active_count; ++i)
			{
				total_w += widths[i] + (i > 0 ? gap : 0.0f);
			}
			if (total_w > inner_w)
			{
				show_count = 0;
				overflow_count = 0;
				for (std::size_t k = active_count; k > 0; --k)
				{
					const std::size_t keep = k - 1;
					const std::size_t rem = active_count - keep;
					const std::string lbl = "+" + std::to_string(rem);
					const float chip_w = std::max(12.0f,
						measure_ui_text(resources, small_font, lbl, cam_scale).x + 3.0f);
					float needed = chip_w;
					for (std::size_t i = 0; i < keep; ++i)
					{
						needed += widths[i] + gap;
					}
					if (needed <= inner_w)
					{
						show_count = keep;
						overflow_count = rem;
						overflow_w = chip_w;
						overflow_label = lbl;
						break;
					}
				}
				if (show_count == 0 && overflow_count == 0)
				{
					return;
				}
			}
		}

		std::vector<DeferredUiText> local_text;
		std::vector<DeferredUiText>* text_sink = (deferred_text != nullptr) ? deferred_text : &local_text;

		float cur_x = clamped ? (x + cb_pad) : x;
		for (std::size_t i = 0; i < show_count; ++i)
		{
			const Entry& entry = *active[i];
			const labrador::RectangleF box(cur_x, y, widths[i], 9.0f);
			if (g_colorblind_mode)
			{
				draw_keyword_category_outline(list, box, keyword_category(entry.kw));
			}
			list.draw_rect(box, entry.bg);
			const labrador::Colour ink = contrasting_ink(entry.bg);
			if (compact_glyphs)
			{
				draw_keyword_micro_glyph(list, box, entry.kw, ink);
			}
			else
			{
				text_sink->push_back(DeferredUiText{
					small_font, entry.label, labrador::Vector2F::zero, box, ink, true });
			}
			if (counter_keywords.has(entry.kw))
			{
				// Subtle gold counter pip marking keywords granted by a keyword counter.
				list.draw_rect(labrador::RectangleF(box.x, box.y - 1.0f, box.width, 1.0f), palette.accent);
				list.draw_rect(labrador::RectangleF(box.x + box.width - 2.0f, box.y, 2.0f, 2.0f), palette.accent);
			}
			cur_x += widths[i] + gap;
		}
		if (overflow_count > 0)
		{
			const labrador::RectangleF box(cur_x, y, overflow_w, 9.0f);
			if (g_colorblind_mode)
			{
				list.draw_rect(
					labrador::RectangleF(box.x - 1.0f, box.y - 1.0f, box.width + 2.0f, box.height + 2.0f),
					labrador::Colour(8, 10, 14));
			}
			list.draw_rect(box, palette.border);
			text_sink->push_back(DeferredUiText{
				small_font, overflow_label, labrador::Vector2F::zero, box, contrasting_ink(palette.border), true });
		}
		if (deferred_text == nullptr && !local_text.empty())
		{
			flush_deferred_ui_text(list, resources, local_text);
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

	void draw_portrait_box(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const PackAssets* assets,
		std::string_view portrait_key,
		std::string_view fallback_name,
		const labrador::RectangleF& rect,
		const PaletteColours& palette,
		const labrador::Colour& border_colour)
	{
		draw_panel(list, rect, border_colour, palette.bg, 1.5f);
		const labrador::RectangleF inner(
			rect.x + 2.0f,
			rect.y + 2.0f,
			std::max(0.0f, rect.width - 4.0f),
			std::max(0.0f, rect.height - 4.0f));
		if (inner.width <= 0.0f || inner.height <= 0.0f)
		{
			return;
		}
		if (assets != nullptr &&
			assets->draw_portrait(list, resources, portrait_key, inner))
		{
			return;
		}

		// Procedural silhouette + initials fallback.
		const float inset = std::max(2.0f, std::min(inner.width, inner.height) * 0.14f);
		if (inner.width > inset * 2.0f && inner.height > inset * 2.0f)
		{
			list.draw_rect(
				labrador::RectangleF(
					inner.x + inset,
					inner.y + inset,
					inner.width - inset * 2.0f,
					inner.height - inset * 2.0f),
				border_colour.premultiplied(0.28f));
		}

		draw_centered_text(list, resources, small_font, inner, extract_initials(fallback_name), palette.text);
	}

	void draw_avatar_badge(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const PackAssets* assets,
		const world::PackData* pack,
		std::string_view avatar_id,
		const labrador::RectangleF& rect,
		const PaletteColours& palette,
		const labrador::Colour& border_colour,
		std::string_view fallback_label)
	{
		const PaletteColours eff = g_high_contrast_mode ? apply_high_contrast(palette) : palette;
		draw_panel(list, rect, border_colour, eff.bg, 1.5f);
		const labrador::RectangleF inner(
			rect.x + 2.0f,
			rect.y + 2.0f,
			std::max(0.0f, rect.width - 4.0f),
			std::max(0.0f, rect.height - 4.0f));
		if (inner.width <= 0.0f || inner.height <= 0.0f)
		{
			return;
		}

		const world::CosmeticDef* def = (pack != nullptr && !avatar_id.empty())
			? world::find_cosmetic(*pack, avatar_id)
			: nullptr;
		if (def != nullptr && def->kind != world::CosmeticKind::avatar)
		{
			def = nullptr;
		}

		if (assets != nullptr)
		{
			if (def != nullptr && !def->art_key.empty() &&
				assets->draw_portrait(list, resources, def->art_key, inner))
			{
				return;
			}
			if (!avatar_id.empty() &&
				assets->draw_portrait(list, resources, avatar_id, inner))
			{
				return;
			}
		}

		// Procedural pixel silhouette & palette-tint fallback.
		const labrador::Colour primary = (def != nullptr)
			? colour_from_hex_or(def->primary_hex, eff.panel_alt)
			: eff.panel_alt;
		const labrador::Colour secondary = (def != nullptr)
			? colour_from_hex_or(def->secondary_hex, eff.bg)
			: eff.bg;
		const labrador::Colour accent = (def != nullptr)
			? colour_from_hex_or(def->accent_hex, border_colour)
			: border_colour;

		list.draw_rect(inner, secondary);
		const float band_h = std::max(1.0f, std::floor(inner.height * 0.28f));
		list.draw_rect(
			labrador::RectangleF(inner.x, inner.y, inner.width, band_h),
			primary.premultiplied(0.55f));

		if (inner.width >= 8.0f && inner.height >= 8.0f)
		{
			std::uint32_t hash = 2166136261u;
			for (const char ch : avatar_id)
			{
				hash ^= static_cast<std::uint8_t>(ch);
				hash *= 16777619u;
			}

			const float s = std::min(inner.width, inner.height);
			const float head_sz = std::max(3.0f, std::floor(s * 0.36f));
			const float head_x = std::floor(inner.x + (inner.width - head_sz) * 0.5f);
			const float head_y = std::floor(inner.y + inner.height * 0.18f);
			const float shoulder_w = std::max(head_sz + 2.0f, std::floor(inner.width * 0.72f));
			const float shoulder_h = std::max(2.0f, std::floor(inner.height * 0.34f));
			const float shoulder_x = std::floor(inner.x + (inner.width - shoulder_w) * 0.5f);
			const float shoulder_y = inner.y + inner.height - shoulder_h;

			const labrador::Colour silhouette_col =
				(def == nullptr && !fallback_label.empty())
					? primary.premultiplied(0.45f)
					: primary;
			list.draw_rect(
				labrador::RectangleF(shoulder_x, shoulder_y, shoulder_w, shoulder_h),
				silhouette_col);
			list.draw_rect(
				labrador::RectangleF(head_x, head_y, head_sz, head_sz),
				silhouette_col);

			const std::uint32_t motif = hash % 3u;
			if (motif == 0u)
			{
				const float stripe_h = std::max(1.0f, std::floor(head_sz * 0.25f));
				list.draw_rect(
					labrador::RectangleF(
						head_x,
						head_y + std::floor(head_sz * 0.20f),
						head_sz,
						stripe_h),
					accent);
			}
			else if (motif == 1u)
			{
				const float collar_h = std::max(1.0f, std::floor(shoulder_h * 0.28f));
				list.draw_rect(
					labrador::RectangleF(shoulder_x, shoulder_y, shoulder_w, collar_h),
					accent);
			}
			else
			{
				const float cx = inner.x + inner.width * 0.5f;
				const float cy = std::max(inner.y + 2.0f, head_y - 1.5f);
				const float r = std::max(1.5f, std::floor(s * 0.10f));
				const std::array<labrador::Vector2F, 4> crest = {{
					labrador::Vector2F(cx, cy - r),
					labrador::Vector2F(cx + r, cy),
					labrador::Vector2F(cx, cy + r),
					labrador::Vector2F(cx - r, cy),
				}};
				list.draw_polygon(crest, accent);
			}
		}

		if (def == nullptr && !fallback_label.empty() &&
			inner.width >= 14.0f && inner.height >= 14.0f)
		{
			draw_centered_text(
				list, resources, small_font, inner,
				extract_initials(fallback_label), eff.text);
		}
	}

	void draw_badge_box(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const PackAssets* assets,
		std::string_view badge_key,
		const labrador::RectangleF& rect,
		const PaletteColours& palette,
		bool earned,
		bool locked)
	{
		const labrador::Colour border = locked
			? palette.panel_alt
			: (earned ? palette.accent : palette.border);
		const labrador::Colour fill = earned && !locked ? palette.panel_alt : palette.bg;
		draw_panel(list, rect, border, fill, 1.5f);

		const labrador::RectangleF inner(
			rect.x + 2.0f,
			rect.y + 2.0f,
			std::max(0.0f, rect.width - 4.0f),
			std::max(0.0f, rect.height - 4.0f));
		if (inner.width <= 0.0f || inner.height <= 0.0f)
		{
			return;
		}

		if (assets != nullptr &&
			assets->draw_badge(list, resources, badge_key, inner))
		{
			if (locked)
			{
				list.draw_rect(inner, labrador::Colour::black.premultiplied(0.72f));
			}
			else if (!earned)
			{
				list.draw_rect(inner, labrador::Colour::black.premultiplied(0.52f));
			}
			return;
		}

		if (locked)
		{
			draw_centered_text(list, resources, small_font, inner, "?", palette.text_muted);
		}
		else if (earned)
		{
			const float cx = inner.x + inner.width * 0.5f;
			const float cy = inner.y + inner.height * 0.5f;
			const float rx = inner.width * 0.36f;
			const float ry = inner.height * 0.36f;
			const std::array<labrador::Vector2F, 4> diamond = {{
				labrador::Vector2F(cx, cy - ry),
				labrador::Vector2F(cx + rx, cy),
				labrador::Vector2F(cx, cy + ry),
				labrador::Vector2F(cx - rx, cy),
			}};
			list.draw_polygon(diamond, palette.accent);
			draw_centered_text(list, resources, small_font, inner, "*",
				contrasting_ink(palette.accent));
		}
		else
		{
			draw_centered_text(list, resources, small_font, inner, "-", palette.text_muted);
		}
	}
}
