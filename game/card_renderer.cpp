#include "game/card_renderer.h"

#include "game/pack_assets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
namespace
{
	CardVisualHooks g_card_visual_hooks{};

	void draw_card_frame_panel(labrador::DrawList& list, const labrador::RenderResources& resources,
							   const labrador::RectangleF& rect, const rules::CardDef& def,
							   CardFrameStyle style, const labrador::Colour& border,
							   const labrador::Colour& fill, float border_px)
	{
		if (g_card_visual_hooks.draw_card_frame != nullptr &&
			g_card_visual_hooks.draw_card_frame(list, resources, rect, def, style, border, fill,
												g_card_visual_hooks.card_frame_ctx))
		{
			return;
		}
		draw_panel(list, rect, border, fill, border_px);
	}

	labrador::Colour highlight_border(TileHighlight highlight,
									  const PaletteColours& palette) noexcept
	{
		switch (highlight)
		{
		case TileHighlight::normal:
			return palette.border;
		case TileHighlight::playable:
			return palette.success;
		case TileHighlight::selected:
			return palette.accent;
		case TileHighlight::attacking:
			return palette.danger;
		case TileHighlight::blocking:
			return palette.mana_colors[1];
		case TileHighlight::target:
			return palette.accent;
		case TileHighlight::danger:
			return palette.danger;
		}
		return palette.border;
	}

	void draw_regular_ngon(labrador::DrawList& list, const labrador::Vector2F& center, float radius,
						   const labrador::Colour& colour, float angle_offset, std::size_t sides)
	{
		constexpr float two_pi = 6.28318530718f;
		std::array<labrador::Vector2F, 12> pts{};
		const std::size_t n = std::min(sides, pts.size());
		for (std::size_t i = 0; i < n; ++i)
		{
			const float a = angle_offset + two_pi * (static_cast<float>(i) / static_cast<float>(n));
			pts[i] = labrador::Vector2F(center.x + std::cos(a) * radius,
										center.y + std::sin(a) * radius);
		}
		list.draw_polygon(std::span<const labrador::Vector2F>(pts.data(), n), colour);
	}

	void draw_six_point_star(labrador::DrawList& list, const labrador::Vector2F& center,
							 float radius, const labrador::Colour& colour)
	{
		constexpr float pi = 3.14159265359f;
		constexpr float two_pi = 6.28318530718f;
		std::array<labrador::Vector2F, 3> up{};
		std::array<labrador::Vector2F, 3> down{};
		for (std::size_t i = 0; i < 3; ++i)
		{
			const float a_up = -pi * 0.5f + two_pi * (static_cast<float>(i) / 3.0f);
			const float a_dn = pi * 0.5f + two_pi * (static_cast<float>(i) / 3.0f);
			up[i] = labrador::Vector2F(center.x + std::cos(a_up) * radius,
									   center.y + std::sin(a_up) * radius);
			down[i] = labrador::Vector2F(center.x + std::cos(a_dn) * radius,
										 center.y + std::sin(a_dn) * radius);
		}
		// Two convex equilateral triangles form a sharp 6-point hexagram.
		list.draw_polygon(up, colour);
		list.draw_polygon(down, colour);
	}

	void draw_tile_highlight_markers(labrador::DrawList& list, const labrador::RectangleF& rect,
									 TileHighlight highlight, const labrador::Colour& marker_colour)
	{
		if (highlight == TileHighlight::normal || rect.width < 12.0f || rect.height < 12.0f)
		{
			return;
		}

		const labrador::Colour dark(8, 10, 14);
		const float x = std::floor(rect.x);
		const float y = std::floor(rect.y);
		const float w = std::ceil(rect.width);
		const float h = std::ceil(rect.height);

		auto draw_double_corners = [&]()
		{
			// Outer L brackets + inner corner dots.
			constexpr float arm = 5.0f;
			// Top-left
			list.draw_rect(labrador::RectangleF(x - 1.0f, y - 1.0f, arm, 2.0f), dark);
			list.draw_rect(labrador::RectangleF(x - 1.0f, y - 1.0f, 2.0f, arm), dark);
			list.draw_rect(labrador::RectangleF(x, y, arm - 1.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x, y, 1.0f, arm - 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + 2.0f, y + 2.0f, 2.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + 2.0f, y + 2.0f, 1.0f, 2.0f), marker_colour);
			// Top-right
			list.draw_rect(labrador::RectangleF(x + w + 1.0f - arm, y - 1.0f, arm, 2.0f), dark);
			list.draw_rect(labrador::RectangleF(x + w - 1.0f, y - 1.0f, 2.0f, arm), dark);
			list.draw_rect(labrador::RectangleF(x + w - (arm - 1.0f), y, arm - 1.0f, 1.0f),
						   marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 1.0f, y, 1.0f, arm - 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 4.0f, y + 2.0f, 2.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 3.0f, y + 2.0f, 1.0f, 2.0f), marker_colour);
			// Bottom-left
			list.draw_rect(labrador::RectangleF(x - 1.0f, y + h - 1.0f, arm, 2.0f), dark);
			list.draw_rect(labrador::RectangleF(x - 1.0f, y + h + 1.0f - arm, 2.0f, arm), dark);
			list.draw_rect(labrador::RectangleF(x, y + h - 1.0f, arm - 1.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x, y + h - (arm - 1.0f), 1.0f, arm - 1.0f),
						   marker_colour);
			list.draw_rect(labrador::RectangleF(x + 2.0f, y + h - 3.0f, 2.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + 2.0f, y + h - 4.0f, 1.0f, 2.0f), marker_colour);
			// Bottom-right
			list.draw_rect(labrador::RectangleF(x + w + 1.0f - arm, y + h - 1.0f, arm, 2.0f), dark);
			list.draw_rect(labrador::RectangleF(x + w - 1.0f, y + h + 1.0f - arm, 2.0f, arm), dark);
			list.draw_rect(
				labrador::RectangleF(x + w - (arm - 1.0f), y + h - 1.0f, arm - 1.0f, 1.0f),
				marker_colour);
			list.draw_rect(
				labrador::RectangleF(x + w - 1.0f, y + h - (arm - 1.0f), 1.0f, arm - 1.0f),
				marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 4.0f, y + h - 3.0f, 2.0f, 1.0f),
						   marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 3.0f, y + h - 4.0f, 1.0f, 2.0f),
						   marker_colour);
		};

		switch (highlight)
		{
		case TileHighlight::normal:
			break;
		case TileHighlight::playable:
		{
			// Dashed corners.
			list.draw_rect(labrador::RectangleF(x, y, 2.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + 4.0f, y, 2.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x, y + 3.0f, 1.0f, 2.0f), marker_colour);

			list.draw_rect(labrador::RectangleF(x + w - 2.0f, y, 2.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 6.0f, y, 2.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 1.0f, y + 3.0f, 1.0f, 2.0f), marker_colour);

			list.draw_rect(labrador::RectangleF(x, y + h - 1.0f, 2.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + 4.0f, y + h - 1.0f, 2.0f, 1.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x, y + h - 5.0f, 1.0f, 2.0f), marker_colour);

			list.draw_rect(labrador::RectangleF(x + w - 2.0f, y + h - 1.0f, 2.0f, 1.0f),
						   marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 6.0f, y + h - 1.0f, 2.0f, 1.0f),
						   marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 1.0f, y + h - 5.0f, 1.0f, 2.0f),
						   marker_colour);
			break;
		}
		case TileHighlight::selected:
			draw_double_corners();
			break;
		case TileHighlight::target:
		{
			draw_double_corners();
			// Midpoint reticle notches distinguishing target from selected.
			const float mx = std::floor(x + w * 0.5f);
			const float my = std::floor(y + h * 0.5f);
			list.draw_rect(labrador::RectangleF(mx - 2.0f, y - 1.0f, 4.0f, 2.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(mx - 2.0f, y + h - 1.0f, 4.0f, 2.0f),
						   marker_colour);
			list.draw_rect(labrador::RectangleF(x - 1.0f, my - 2.0f, 2.0f, 4.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 1.0f, my - 2.0f, 2.0f, 4.0f),
						   marker_colour);
			break;
		}
		case TileHighlight::attacking:
		{
			// Top notch (upward attacking chevron).
			const float mx = std::floor(x + w * 0.5f);
			const std::array<labrador::Vector2F, 3> outer = {{
				labrador::Vector2F(mx, y - 4.0f),
				labrador::Vector2F(mx + 6.0f, y + 2.0f),
				labrador::Vector2F(mx - 6.0f, y + 2.0f),
			}};
			const std::array<labrador::Vector2F, 3> inner = {{
				labrador::Vector2F(mx, y - 3.0f),
				labrador::Vector2F(mx + 4.5f, y + 1.0f),
				labrador::Vector2F(mx - 4.5f, y + 1.0f),
			}};
			list.draw_rect(labrador::RectangleF(x, y, w, 2.0f), marker_colour);
			list.draw_polygon(outer, dark);
			list.draw_polygon(inner, marker_colour);
			break;
		}
		case TileHighlight::blocking:
		{
			// Reinforced bottom shield bar + centered downward notch.
			const float mx = std::floor(x + w * 0.5f);
			list.draw_rect(labrador::RectangleF(x - 1.0f, y + h - 2.0f, w + 2.0f, 3.0f), dark);
			list.draw_rect(labrador::RectangleF(x, y + h - 2.0f, w, 2.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(mx - 4.0f, y + h - 1.0f, 8.0f, 2.0f),
						   marker_colour);
			list.draw_rect(labrador::RectangleF(mx - 2.0f, y + h + 1.0f, 4.0f, 1.0f),
						   marker_colour);
			break;
		}
		case TileHighlight::danger:
		{
			// Corner danger caps + side pips.
			const float my = std::floor(y + h * 0.5f);
			list.draw_rect(labrador::RectangleF(x - 1.0f, y - 1.0f, 4.0f, 3.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 3.0f, y - 1.0f, 4.0f, 3.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x - 1.0f, y + h - 2.0f, 4.0f, 3.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 3.0f, y + h - 2.0f, 4.0f, 3.0f),
						   marker_colour);
			list.draw_rect(labrador::RectangleF(x - 1.0f, my - 1.0f, 2.0f, 2.0f), marker_colour);
			list.draw_rect(labrador::RectangleF(x + w - 1.0f, my - 1.0f, 2.0f, 2.0f),
						   marker_colour);
			break;
		}
		}
	}

	void draw_pt_state_carets(labrador::DrawList& list, const labrador::RectangleF& pt_box,
							  bool buffed, bool hurt, float max_up = 3.5f)
	{
		const labrador::Colour dark(8, 10, 14);
		const labrador::Colour hi(248, 246, 240);
		if (buffed)
		{
			// Crisp upward caret notch (^) perched on the top-left edge of pt_box.
			const float up = std::clamp(max_up, 1.5f, 3.5f);
			const float hw = std::max(2.0f, up);
			const float inner_up = std::max(0.75f, up - 1.0f);
			const float inner_hw = std::max(1.25f, hw - 1.0f);
			const float cx = std::floor(pt_box.x + 5.0f);
			const float ty = std::floor(pt_box.y);
			const std::array<labrador::Vector2F, 3> outer = {{
				labrador::Vector2F(cx, ty - up),
				labrador::Vector2F(cx + hw, ty + 0.5f),
				labrador::Vector2F(cx - hw, ty + 0.5f),
			}};
			const std::array<labrador::Vector2F, 3> inner = {{
				labrador::Vector2F(cx, ty - inner_up),
				labrador::Vector2F(cx + inner_hw, ty),
				labrador::Vector2F(cx - inner_hw, ty),
			}};
			list.draw_polygon(outer, dark);
			list.draw_polygon(inner, hi);
		}
		if (hurt)
		{
			// Crisp downward caret notch (v) perched on the bottom-right edge of pt_box.
			const float cx = std::floor(pt_box.x + pt_box.width - 5.0f);
			const float by = std::floor(pt_box.y + pt_box.height);
			const std::array<labrador::Vector2F, 3> outer = {{
				labrador::Vector2F(cx, by + 3.5f),
				labrador::Vector2F(cx + 3.5f, by - 0.5f),
				labrador::Vector2F(cx - 3.5f, by - 0.5f),
			}};
			const std::array<labrador::Vector2F, 3> inner = {{
				labrador::Vector2F(cx, by + 2.5f),
				labrador::Vector2F(cx + 2.5f, by),
				labrador::Vector2F(cx - 2.5f, by),
			}};
			list.draw_polygon(outer, dark);
			list.draw_polygon(inner, hi);
		}
	}

	std::string format_land_colors_tag(const rules::CardDef& def)
	{
		const rules::ManaColorList colors = rules::card_mana_colors(def);
		std::string tag;
		for (std::size_t i = 0; i < colors.size(); ++i)
		{
			if (i > 0)
				tag.push_back('/');
			tag.push_back(rules::to_char(colors[i]));
		}
		return tag;
	}

	std::string format_granted_bonuses(const rules::CardDef& def)
	{
		std::string out;
		if (def.grants_power != 0 || def.grants_toughness != 0)
		{
			if (def.grants_power >= 0)
				out.push_back('+');
			out += std::to_string(def.grants_power);
			out.push_back('/');
			if (def.grants_toughness >= 0)
				out.push_back('+');
			out += std::to_string(def.grants_toughness);
		}
		auto append_kw = [&out](const char* label)
		{
			if (!out.empty())
				out.push_back(' ');
			out += label;
		};
		if (def.grants_keywords.has(rules::Keyword::flying))
			append_kw("FLY");
		if (def.grants_keywords.has(rules::Keyword::haste))
			append_kw("HST");
		if (def.grants_keywords.has(rules::Keyword::first_strike))
			append_kw("FST");
		if (def.grants_keywords.has(rules::Keyword::double_strike))
			append_kw("2ST");
		if (def.grants_keywords.has(rules::Keyword::vigilance))
			append_kw("VIG");
		if (def.grants_keywords.has(rules::Keyword::deathtouch))
			append_kw("DTH");
		if (def.grants_keywords.has(rules::Keyword::trample))
			append_kw("TRM");
		if (def.grants_keywords.has(rules::Keyword::lifelink))
			append_kw("LFK");
		if (def.grants_keywords.has(rules::Keyword::reach))
			append_kw("RCH");
		if (def.grants_keywords.has(rules::Keyword::menace))
			append_kw("MEN");
		if (def.grants_keywords.has(rules::Keyword::hexproof))
			append_kw("HEX");
		if (def.grants_keywords.has(rules::Keyword::indestructible))
			append_kw("IND");
		if (def.grants_keywords.has(rules::Keyword::defender))
			append_kw("DEF");
		if (def.grants_keywords.has(rules::Keyword::flash))
			append_kw("FLS");
		if (def.grants_keywords.has(rules::Keyword::prowess))
			append_kw("PRW");
		if (def.grants_keywords.has(rules::Keyword::cant_attack))
			append_kw("!ATK");
		if (def.grants_keywords.has(rules::Keyword::cant_block))
			append_kw("!BLK");
		if (!def.grants_protection_colors.empty())
		{
			std::string pro = "PRO ";
			bool first = true;
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				const auto mc = static_cast<rules::ManaColor>(i);
				if (!def.grants_protection_colors.has(mc))
				{
					continue;
				}
				if (!first)
					pro.push_back('/');
				pro.push_back(rules::to_char(mc));
				first = false;
			}
			if (!out.empty())
				out.push_back(' ');
			out += pro;
		}
		if (def.grants_ward_cost > 0)
		{
			if (!out.empty())
				out.push_back(' ');
			out += format_ward_label(def.grants_ward_cost);
		}
		return out;
	}

	std::string format_mana_color_flags(rules::ManaColorFlags flags)
	{
		std::string out;
		for (std::size_t i = 0; i < rules::mana_color_count; ++i)
		{
			const auto mc = static_cast<rules::ManaColor>(i);
			if (!flags.has(mc))
			{
				continue;
			}
			if (!out.empty())
				out.push_back('/');
			out.push_back(rules::to_char(mc));
		}
		return out;
	}

	const char* first_keyword_short_label(rules::KeywordFlags flags) noexcept
	{
		if (flags.has(rules::Keyword::flying))
			return "FLY";
		if (flags.has(rules::Keyword::haste))
			return "HST";
		if (flags.has(rules::Keyword::first_strike))
			return "1ST";
		if (flags.has(rules::Keyword::double_strike))
			return "2ST";
		if (flags.has(rules::Keyword::vigilance))
			return "VIG";
		if (flags.has(rules::Keyword::deathtouch))
			return "DTH";
		if (flags.has(rules::Keyword::trample))
			return "TRM";
		if (flags.has(rules::Keyword::lifelink))
			return "LFK";
		if (flags.has(rules::Keyword::reach))
			return "RCH";
		if (flags.has(rules::Keyword::menace))
			return "MEN";
		if (flags.has(rules::Keyword::hexproof))
			return "HEX";
		if (flags.has(rules::Keyword::indestructible))
			return "IND";
		if (flags.has(rules::Keyword::defender))
			return "DEF";
		if (flags.has(rules::Keyword::flash))
			return "FLS";
		if (flags.has(rules::Keyword::prowess))
			return "PRW";
		if (flags.has(rules::Keyword::cant_attack))
			return "!ATK";
		if (flags.has(rules::Keyword::cant_block))
			return "!BLK";
		return nullptr;
	}

	void draw_protection_color_dots(labrador::DrawList& list, const labrador::RectangleF& box,
									rules::ManaColorFlags prot, const PaletteColours& palette)
	{
		const int count = prot.count();
		if (count <= 0 || box.width < 6.0f || box.height < 4.0f)
		{
			return;
		}
		const bool cb = colorblind_mode();
		// Inset strictly inside the 1px badge border on left, right, and bottom.
		const float inner_w = box.width - 2.0f;
		const float gap =
			(count > 1) ? std::min(0.5f, std::max(0.0f, (inner_w - static_cast<float>(count)) /
															static_cast<float>(count - 1)))
						: 0.0f;
		const float max_dot_w = cb ? 3.5f : 3.0f;
		const float raw_dot_w =
			(inner_w - static_cast<float>(count - 1) * gap) / static_cast<float>(count);
		const float dot_w = std::min(max_dot_w, raw_dot_w);
		if (dot_w <= 0.0f)
		{
			return;
		}
		const float dot_h = cb ? std::min(2.0f, box.height - 2.0f) : 1.5f;
		const float total_w =
			static_cast<float>(count) * dot_w + static_cast<float>(count - 1) * gap;
		float dx = std::max(box.x + 1.0f, std::floor(box.x + 1.0f + (inner_w - total_w) * 0.5f));
		const float dy = std::max(box.y + 1.0f, box.y + box.height - 1.0f - dot_h);
		for (std::size_t i = 0; i < rules::mana_color_count; ++i)
		{
			const auto mc = static_cast<rules::ManaColor>(i);
			if (!prot.has(mc))
			{
				continue;
			}
			const labrador::Colour col = palette.mana_colors[i];
			if (!cb)
			{
				list.draw_rect(labrador::RectangleF(dx, dy, dot_w, dot_h), col);
			}
			else
			{
				const float cx = dx + dot_w * 0.5f;
				const float cy = dy + dot_h * 0.5f;
				switch (mc)
				{
				case rules::ManaColor::white:
				{
					// W = Sun / cross glyph.
					const float arm_w = std::min(dot_w, 1.0f);
					const float arm_h = std::min(dot_h, 1.0f);
					list.draw_rect(labrador::RectangleF(dx, cy - arm_h * 0.5f, dot_w, arm_h), col);
					list.draw_rect(labrador::RectangleF(cx - arm_w * 0.5f, dy, arm_w, dot_h), col);
					break;
				}
				case rules::ManaColor::blue:
				{
					// U = Water drop glyph.
					const std::array<labrador::Vector2F, 4> drop = {{
						labrador::Vector2F(cx, dy),
						labrador::Vector2F(dx + dot_w, dy + dot_h * 0.72f),
						labrador::Vector2F(cx, dy + dot_h),
						labrador::Vector2F(dx, dy + dot_h * 0.72f),
					}};
					list.draw_polygon(drop, col);
					break;
				}
				case rules::ManaColor::black:
				{
					// B = Diamond glyph.
					const std::array<labrador::Vector2F, 4> diamond = {{
						labrador::Vector2F(cx, dy),
						labrador::Vector2F(dx + dot_w, cy),
						labrador::Vector2F(cx, dy + dot_h),
						labrador::Vector2F(dx, cy),
					}};
					list.draw_polygon(diamond, col);
					break;
				}
				case rules::ManaColor::red:
				{
					// R = Upward flame triangle glyph.
					const std::array<labrador::Vector2F, 3> tri = {{
						labrador::Vector2F(cx, dy),
						labrador::Vector2F(dx + dot_w, dy + dot_h),
						labrador::Vector2F(dx, dy + dot_h),
					}};
					list.draw_polygon(tri, col);
					break;
				}
				case rules::ManaColor::green:
				{
					// G = Flat-top hexagon / leaf glyph.
					const float inset_x = dot_w * 0.24f;
					const std::array<labrador::Vector2F, 6> hex = {{
						labrador::Vector2F(dx + inset_x, dy),
						labrador::Vector2F(dx + dot_w - inset_x, dy),
						labrador::Vector2F(dx + dot_w, cy),
						labrador::Vector2F(dx + dot_w - inset_x, dy + dot_h),
						labrador::Vector2F(dx + inset_x, dy + dot_h),
						labrador::Vector2F(dx, cy),
					}};
					list.draw_polygon(hex, col);
					break;
				}
				}
			}
			dx += dot_w + gap;
		}
	}

	labrador::Colour dim_frame_colour(const labrador::Colour& base, const labrador::Colour& target,
									  float factor) noexcept
	{
		return labrador::Colour(base.r * factor + target.r * (1.0f - factor),
								base.g * factor + target.g * (1.0f - factor),
								base.b * factor + target.b * (1.0f - factor), 1.0f);
	}

	void draw_split_header_bar(labrador::DrawList& list, const labrador::RectangleF& header,
							   const CardFrameDescriptor& desc, const PaletteColours& palette,
							   bool dimmed)
	{
		const auto maybe_dim = [&](const labrador::Colour& col) noexcept
		{ return dimmed ? dim_frame_colour(col, palette.bg, 0.62f) : col; };

		if (desc.color_count <= 1)
		{
			list.draw_rect(header, maybe_dim(desc.primary_colour));
			return;
		}

		const float count_f = static_cast<float>(desc.color_count);
		const float band_w = header.width / count_f;
		for (std::size_t i = 0; i < desc.color_count; ++i)
		{
			const float bx0 = header.x + std::floor(static_cast<float>(i) * band_w);
			const float bx1 = (i + 1 == desc.color_count)
								  ? (header.x + header.width)
								  : (header.x + std::floor(static_cast<float>(i + 1) * band_w));
			list.draw_rect(
				labrador::RectangleF(bx0, header.y, std::max(1.0f, bx1 - bx0), header.height),
				maybe_dim(desc.palette_colors[i]));
		}

		// Crisp seam divider separating split color zones.
		const labrador::Colour gold_trim = maybe_dim(labrador::Colour(238, 198, 92));
		const labrador::Colour seam_col =
			desc.is_multicolor ? gold_trim : maybe_dim(labrador::Colour(20, 24, 34));
		for (std::size_t i = 1; i < desc.color_count; ++i)
		{
			const float sx = header.x + std::floor(static_cast<float>(i) * band_w);
			list.draw_rect(labrador::RectangleF(sx, header.y, 1.0f, header.height), seam_col);
		}

		// Gold top/bottom frame rail distinguishes multicolor spells from dual lands.
		if (desc.is_multicolor)
		{
			list.draw_rect(labrador::RectangleF(header.x, header.y, header.width, 1.0f), gold_trim);
			list.draw_rect(
				labrador::RectangleF(header.x, header.y + header.height - 1.0f, header.width, 1.0f),
				gold_trim);
		}
		else if (desc.is_dual_land)
		{
			const labrador::Colour stone_trim = maybe_dim(labrador::Colour(188, 174, 146));
			list.draw_rect(
				labrador::RectangleF(header.x, header.y + header.height - 1.0f, header.width, 1.0f),
				stone_trim);
		}
	}

	void draw_saga_chapter_rail(labrador::DrawList& list, const labrador::RectangleF& rail_rect,
								int total_chapters, int lore_counters,
								const PaletteColours& palette)
	{
		const int chapters = std::clamp(total_chapters, 1, 6);
		if (rail_rect.width < 1.5f || rail_rect.height < 8.0f)
		{
			return;
		}
		const labrador::Colour dark(10, 12, 18);
		list.draw_rect(rail_rect, dark.premultiplied(0.85f));
		list.draw_rect(labrador::RectangleF(rail_rect.x, rail_rect.y, 1.0f, rail_rect.height),
					   palette.border.premultiplied(0.65f));

		const float gap = (rail_rect.height >= 40.0f) ? 3.0f : 1.5f;
		const float avail_h =
			std::max(1.0f, rail_rect.height - gap * static_cast<float>(chapters + 1));
		const float notch_h = std::max(2.0f, std::floor(avail_h / static_cast<float>(chapters)));
		const float notch_w = std::max(1.0f, rail_rect.width - 1.0f);
		const float total_stack_h =
			static_cast<float>(chapters) * notch_h + static_cast<float>(chapters - 1) * gap;
		float ny = std::floor(rail_rect.y + (rail_rect.height - total_stack_h) * 0.5f);

		for (int ch = 1; ch <= chapters; ++ch)
		{
			const bool completed = (ch <= lore_counters);
			const bool current = (lore_counters > 0 && ch == lore_counters);
			const labrador::RectangleF notch(rail_rect.x + 0.5f, ny, notch_w, notch_h);
			if (completed)
			{
				list.draw_rect(notch, palette.accent);
				if (current && notch_h >= 3.0f)
				{
					const float inset_y = std::floor(notch_h * 0.30f);
					list.draw_rect(
						labrador::RectangleF(notch.x, notch.y + inset_y, notch.width,
											 std::max(1.0f, notch.height - inset_y * 2.0f)),
						labrador::Colour(255, 248, 210));
				}
			}
			else
			{
				list.draw_rect(notch, palette.border.premultiplied(0.8f));
				if (notch_w >= 2.5f && notch_h >= 4.0f)
				{
					list.draw_rect(labrador::RectangleF(notch.x + 1.0f, notch.y + 1.0f,
														notch.width - 2.0f, notch.height - 2.0f),
								   palette.bg);
				}
			}
			ny += notch_h + gap;
		}
	}

	bool ascii_iequals(std::string_view a, std::string_view b) noexcept
	{
		if (a.size() != b.size())
		{
			return false;
		}
		for (std::size_t i = 0; i < a.size(); ++i)
		{
			unsigned char ca = static_cast<unsigned char>(a[i]);
			unsigned char cb = static_cast<unsigned char>(b[i]);
			if (ca >= 'A' && ca <= 'Z')
				ca = static_cast<unsigned char>(ca + ('a' - 'A'));
			if (cb >= 'A' && cb <= 'Z')
				cb = static_cast<unsigned char>(cb + ('a' - 'A'));
			if (ca != cb)
			{
				return false;
			}
		}
		return true;
	}

	void draw_frame_type_grammar(labrador::DrawList& list, const labrador::RectangleF& rect,
								 const CardFrameDescriptor& desc, CardFrameStyle style,
								 const rules::Permanent* perm, const rules::CardDef& def,
								 const PaletteColours& palette, bool dog_ear_top_right = false,
								 float dog_ear_size = 0.0f)
	{
		if (rect.width < 12.0f || rect.height < 12.0f)
		{
			return;
		}
		const float x = std::floor(rect.x);
		const float y = std::floor(rect.y);
		const float w = std::ceil(rect.width);
		const float h = std::ceil(rect.height);
		const labrador::Colour dark(8, 10, 14);
		const bool is_insp = (style == CardFrameStyle::inspector);
		const bool has_uncommon = (!def.is_token && desc.rarity == rules::CardRarity::uncommon);
		const bool has_rare = (!def.is_token && desc.rarity == rules::CardRarity::rare);
		const float top_cut = dog_ear_top_right ? dog_ear_size : 0.0f;

		// 1. Artifact / Equipment: metallic double-bezel corners.
		if (desc.is_artifact)
		{
			// Inset the metallic bezel inside rare gold filigree so both remain legible.
			const float bezel_in = has_rare ? (is_insp ? 3.0f : 2.0f) : 0.0f;
			const float arm = is_insp
								  ? 8.0f
								  : (style == CardFrameStyle::hand_tile ? (has_rare ? 4.0f : 5.0f)
																		: (has_rare ? 3.0f : 3.5f));
			const labrador::Colour steel_hi = high_contrast_mode()
												  ? labrador::Colour(244, 248, 255)
												  : labrador::Colour(208, 220, 236);
			const labrador::Colour steel_mid(112, 128, 148);
			const float b_t = is_insp ? 2.0f : 1.0f;

			auto draw_bezel_corner = [&](float cx, float cy, float sx, float sy)
			{
				const float bx = cx + sx * bezel_in;
				const float by = cy + sy * bezel_in;
				const float ox = (sx > 0.0f) ? bx : (bx - arm);
				const float oy = (sy > 0.0f) ? by : (by - b_t);
				const float vx = (sx > 0.0f) ? bx : (bx - b_t);
				const float vy = (sy > 0.0f) ? by : (by - arm);
				list.draw_rect(labrador::RectangleF(ox, oy, arm, b_t), steel_hi);
				list.draw_rect(labrador::RectangleF(vx, vy, b_t, arm), steel_hi);
				const float ix = bx + sx * (is_insp ? 3.0f : 2.0f);
				const float iy = by + sy * (is_insp ? 3.0f : 2.0f);
				const float rivet = is_insp ? 2.0f : 1.0f;
				list.draw_rect(labrador::RectangleF(sx > 0.0f ? ix : ix - rivet,
													sy > 0.0f ? iy : iy - rivet, rivet, rivet),
							   steel_mid);
			};
			draw_bezel_corner(x, y, 1.0f, 1.0f);
			if (!dog_ear_top_right)
			{
				draw_bezel_corner(x + w, y, -1.0f, 1.0f);
			}
			draw_bezel_corner(x, y + h, 1.0f, -1.0f);
			draw_bezel_corner(x + w, y + h, -1.0f, -1.0f);

			if (is_insp)
			{
				const float rail_inset = bezel_in + arm + 2.0f + (has_uncommon ? 5.0f : 0.0f);
				const float rail_w = std::max(0.0f, w - rail_inset * 2.0f);
				list.draw_rect(labrador::RectangleF(x + rail_inset, y + 2.0f, rail_w, 1.0f),
							   steel_mid);
				list.draw_rect(labrador::RectangleF(x + rail_inset, y + h - 3.0f, rail_w, 1.0f),
							   steel_mid);
			}
		}

		// 2. Enchantment / Aura (non-Saga): dotted double inner border.
		if (desc.is_enchantment && !desc.is_saga)
		{
			const labrador::Colour rim = desc.is_aura ? palette.accent.premultiplied(0.72f)
													  : desc.primary_colour.premultiplied(0.68f);
			const float inset = is_insp ? 3.0f : 2.0f;
			const float dash = is_insp ? 3.0f : 2.0f;
			const float step = is_insp ? 5.0f : 4.0f;
			const float ix0 = x + inset;
			const float iy0 = y + inset;
			const float ix1 = x + w - inset - 1.0f;
			const float iy1 = y + h - inset - 1.0f;
			for (float dx = ix0; dx <= ix1; dx += step)
			{
				const float seg = std::min(dash, ix1 - dx + 1.0f);
				list.draw_rect(labrador::RectangleF(dx, iy0, seg, 1.0f), rim);
				list.draw_rect(labrador::RectangleF(dx, iy1, seg, 1.0f), rim);
			}
			for (float dy = iy0 + step * 0.5f; dy <= iy1; dy += step)
			{
				const float seg = std::min(dash, iy1 - dy + 1.0f);
				list.draw_rect(labrador::RectangleF(ix0, dy, 1.0f, seg), rim);
				list.draw_rect(labrador::RectangleF(ix1, dy, 1.0f, seg), rim);
			}
		}

		// 3. Saga: vertical left-edge chapter-notch rail (completed vs remaining).
		if (desc.is_saga)
		{
			const int total_ch = static_cast<int>(def.saga_chapters.size());
			const int lore = (perm != nullptr) ? perm->saga_lore_counters : 0;
			labrador::RectangleF rail{};
			if (style == CardFrameStyle::compact_tile)
			{
				rail = labrador::RectangleF(x + 1.0f, y + 12.0f, 2.0f,
											std::min(20.0f, std::max(8.0f, h - 36.0f)));
			}
			else if (style == CardFrameStyle::hand_tile)
			{
				rail = labrador::RectangleF(x + 1.0f, y + 28.0f, 2.0f, 24.0f);
			}
			else
			{
				rail = labrador::RectangleF(x + 4.5f, y + 38.0f, 6.0f, 104.0f);
			}
			draw_saga_chapter_rail(list, rail, total_ch, lore, palette);
		}

		// 4. Rarity-tiered frame accents (non-token cards).
		if (has_uncommon)
		{
			// Metallic corner rivets; shift clear of artifact bezel L-arms when paired.
			const labrador::Colour rivet_col(136, 206, 246);
			const float rs = is_insp ? 3.0f : 2.0f;
			const float art_arm =
				is_insp ? 8.0f : (style == CardFrameStyle::hand_tile ? 5.0f : 3.5f);
			const float off_x =
				desc.is_artifact ? (art_arm + (is_insp ? 2.0f : 1.5f)) : (is_insp ? 2.0f : 1.0f);
			const float off_y = is_insp ? 2.0f : 1.0f;
			const std::array<labrador::Vector2F, 4> corners = {{
				labrador::Vector2F(x + off_x, y + off_y),
				labrador::Vector2F(x + w - off_x - rs, y + off_y),
				labrador::Vector2F(x + off_x, y + h - off_y - rs),
				labrador::Vector2F(x + w - off_x - rs, y + h - off_y - rs),
			}};
			for (std::size_t ci = 0; ci < corners.size(); ++ci)
			{
				if (dog_ear_top_right && ci == 1u)
				{
					continue;
				}
				const labrador::Vector2F& pt = corners[ci];
				list.draw_rect(labrador::RectangleF(pt.x - 0.5f, pt.y - 0.5f, rs + 1.0f, rs + 1.0f),
							   dark);
				list.draw_rect(labrador::RectangleF(pt.x, pt.y, rs, rs), rivet_col);
			}
		}
		else if (has_rare)
		{
			// Gold filigree + highlight border.
			const labrador::Colour gold(248, 202, 76);
			const labrador::Colour gold_hi(255, 242, 186);
			const float fil = is_insp ? 10.0f : (style == CardFrameStyle::hand_tile ? 5.0f : 3.5f);
			const float pip_sz = (desc.is_artifact && !is_insp) ? 1.0f : 1.5f;
			const float pip_off = (desc.is_artifact && is_insp) ? 1.0f : (is_insp ? 2.0f : 1.0f);

			// Crisp 1px top highlight edge, trimmed short of tapped dog-ear cutout.
			list.draw_rect(
				labrador::RectangleF(x + 1.0f, y, std::max(0.0f, w - 2.0f - top_cut), 1.0f),
				gold_hi.premultiplied(0.75f));

			// Corner filigree L-curls.
			auto draw_curl = [&](float cx, float cy, float sx, float sy)
			{
				list.draw_rect(labrador::RectangleF(sx > 0.0f ? cx : cx - fil,
													sy > 0.0f ? cy : cy - 1.0f, fil, 1.0f),
							   gold);
				list.draw_rect(labrador::RectangleF(sx > 0.0f ? cx : cx - 1.0f,
													sy > 0.0f ? cy : cy - fil, 1.0f, fil),
							   gold);
				const float px = cx + sx * pip_off;
				const float py = cy + sy * pip_off;
				list.draw_rect(labrador::RectangleF(sx > 0.0f ? px : px - pip_sz,
													sy > 0.0f ? py : py - pip_sz, pip_sz, pip_sz),
							   gold_hi);
			};
			draw_curl(x, y, 1.0f, 1.0f);
			if (!dog_ear_top_right)
			{
				draw_curl(x + w, y, -1.0f, 1.0f);
			}
			draw_curl(x, y + h, 1.0f, -1.0f);
			draw_curl(x + w, y + h, -1.0f, -1.0f);

			if (is_insp)
			{
				// Top and bottom center gold crest diamonds.
				const float mx = x + w * 0.5f;
				const std::array<labrador::Vector2F, 4> top_crest = {{
					labrador::Vector2F(mx, y - 2.5f),
					labrador::Vector2F(mx + 4.5f, y + 1.0f),
					labrador::Vector2F(mx, y + 4.5f),
					labrador::Vector2F(mx - 4.5f, y + 1.0f),
				}};
				const std::array<labrador::Vector2F, 4> bot_crest = {{
					labrador::Vector2F(mx, y + h - 4.5f),
					labrador::Vector2F(mx + 4.5f, y + h - 1.0f),
					labrador::Vector2F(mx, y + h + 2.5f),
					labrador::Vector2F(mx - 4.5f, y + h - 1.0f),
				}};
				list.draw_polygon(top_crest, gold);
				list.draw_polygon(bot_crest, gold);
			}
		}
	}

	std::string short_type_tag(const rules::CardDef& def)
	{
		switch (def.type)
		{
		case rules::CardType::land:
		{
			const rules::ManaColorList colors = rules::card_mana_colors(def);
			if (colors.empty())
			{
				return "LAND";
			}
			if (colors.size() <= 2u)
			{
				return "L +" + format_land_colors_tag(def);
			}
			std::string compact;
			for (std::size_t i = 0; i < colors.size(); ++i)
			{
				compact.push_back(rules::to_char(colors[i]));
			}
			return (colors.size() == 3u) ? ("L +" + compact) : ("L+" + compact);
		}
		case rules::CardType::creature:
			return std::to_string(def.power) + "/" + std::to_string(def.toughness);
		case rules::CardType::sorcery:
			return "SORC";
		case rules::CardType::instant:
			return "INST";
		case rules::CardType::artifact:
			return def.is_equipment ? "EQP" : "ART";
		case rules::CardType::enchantment:
			if (rules::is_saga(def))
				return "SAGA";
			return def.is_aura ? "AURA" : "ENCH";
		case rules::CardType::ally:
			return "LYL " + std::to_string(def.starting_loyalty);
		}
		return "";
	}

	labrador::Colour dim_colour(const labrador::Colour& base, const labrador::Colour& target,
								float factor) noexcept
	{
		return labrador::Colour(base.r * factor + target.r * (1.0f - factor),
								base.g * factor + target.g * (1.0f - factor),
								base.b * factor + target.b * (1.0f - factor), 1.0f);
	}

	bool is_redundant_hand_trigger_badge(const rules::CardDef& def, const char* trg_label,
										 std::string_view hand_v3_label) noexcept
	{
		if (trg_label == nullptr || hand_v3_label.empty())
		{
			return false;
		}
		const std::string_view t(trg_label);
		if (t == "SAGA" && rules::is_saga(def))
		{
			return true;
		}
		if (def.triggers.empty() && def.activated_abilities.empty())
		{
			if (t == "MOD" || t == "CYC" || t == "FB" || t == "SAC" || t == "DSC")
			{
				return true;
			}
		}
		return false;
	}

	void draw_multiface_pip(labrador::DrawList& list, const labrador::RectangleF& box,
							const PaletteColours& palette, bool is_back_or_transformed)
	{
		if (box.width < 9.0f || box.height < 6.0f)
		{
			return;
		}
		const labrador::Colour dark(8, 10, 14);
		const labrador::Colour bg = is_back_or_transformed ? palette.accent : dark;
		const labrador::Colour fg =
			is_back_or_transformed ? contrasting_ink(palette.accent) : palette.accent;
		draw_panel(list, box, palette.accent, bg, 1.0f);
		const float cy = std::floor(box.y + box.height * 0.5f);
		const float lx = std::floor(box.x + 2.0f);
		const float rx = std::floor(box.x + box.width - 2.0f);
		// Left chevron '<'
		const std::array<labrador::Vector2F, 3> left_tri = {{
			{lx, cy},
			{lx + 2.5f, cy - 2.0f},
			{lx + 2.5f, cy + 2.0f},
		}};
		// Right chevron '>'
		const std::array<labrador::Vector2F, 3> right_tri = {{
			{rx, cy},
			{rx - 2.5f, cy - 2.0f},
			{rx - 2.5f, cy + 2.0f},
		}};
		list.draw_polygon(left_tri, fg);
		list.draw_polygon(right_tri, fg);
	}

	std::string format_hand_v3_label(const rules::CardDef& def)
	{
		const std::string add_cost_label = format_additional_cost_label(def.additional_cost);
		int count = 0;
		if (!def.modal_options.empty())
			++count;
		if (def.cycling_cost.has_value())
			++count;
		if (def.flashback_cost.has_value())
			++count;
		if (rules::is_saga(def))
			++count;
		if (!add_cost_label.empty())
			++count;
		if (def.kicker_cost.has_value())
			++count;
		if (def.has_delve)
			++count;
		if (def.has_convoke)
			++count;
		if (def.escape_cost.has_value())
			++count;

		if (count == 0)
		{
			switch (def.multi_face_kind)
			{
			case rules::MultiFaceKind::adventure:
				return "ADV";
			case rules::MultiFaceKind::transform_dfc:
				return "DFC";
			case rules::MultiFaceKind::modal_dfc:
				return "MDFC";
			case rules::MultiFaceKind::none:
				return {};
			}
			return {};
		}
		if (count == 1 && def.multi_face_kind == rules::MultiFaceKind::none)
		{
			if (!def.modal_options.empty())
				return "MODAL";
			if (def.cycling_cost.has_value())
			{
				const std::string cyc_cost = rules::format_mana_cost(*def.cycling_cost);
				return (cyc_cost.size() <= 2u) ? ("CYCLE " + cyc_cost) : ("CYC " + cyc_cost);
			}
			if (def.flashback_cost.has_value())
				return "FB " + rules::format_mana_cost(*def.flashback_cost);
			if (rules::is_saga(def))
			{
				const int max_ch = static_cast<int>(def.saga_chapters.size());
				return (max_ch <= 1) ? "I" : ("I-" + format_roman_numeral(max_ch));
			}
			if (def.kicker_cost.has_value())
				return "KICK " + rules::format_mana_cost(*def.kicker_cost);
			if (def.has_delve)
				return "DELVE";
			if (def.has_convoke)
				return "CNVK";
			if (def.escape_cost.has_value())
				return "ESC " + rules::format_mana_cost(*def.escape_cost);
			if (def.additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature)
			{
				return def.additional_cost.count > 1
						   ? ("SAC " + std::to_string(def.additional_cost.count))
						   : "SAC";
			}
			if (def.additional_cost.kind == rules::AdditionalCostKind::discard_card)
			{
				return def.additional_cost.count > 1
						   ? ("DISC " + std::to_string(def.additional_cost.count))
						   : "DISC";
			}
			return add_cost_label;
		}

		std::string out;
		auto append = [&out](const std::string& part)
		{
			if (!out.empty())
				out.push_back('/');
			out += part;
		};
		// Multi-face and v5 mechanic badges lead the compact label so truncation
		// never hides them on multi-mechanic cards.
		switch (def.multi_face_kind)
		{
		case rules::MultiFaceKind::adventure:
			append("ADV");
			break;
		case rules::MultiFaceKind::transform_dfc:
			append("DFC");
			break;
		case rules::MultiFaceKind::modal_dfc:
			append("MDFC");
			break;
		case rules::MultiFaceKind::none:
			break;
		}
		if (def.kicker_cost.has_value())
			append("K" + rules::format_mana_cost(*def.kicker_cost));
		if (def.has_delve)
			append("DLV");
		if (def.has_convoke)
			append("CNV");
		if (def.escape_cost.has_value())
			append("E" + rules::format_mana_cost(*def.escape_cost));
		if (!def.modal_options.empty())
			append("MOD");
		if (def.cycling_cost.has_value())
			append("C" + rules::format_mana_cost(*def.cycling_cost));
		if (def.flashback_cost.has_value())
			append("FB" + rules::format_mana_cost(*def.flashback_cost));
		if (rules::is_saga(def))
			append("SG");
		if (def.additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature)
			append("SAC");
		else if (def.additional_cost.kind == rules::AdditionalCostKind::discard_card)
			append("DSC");
		return out;
	}

	void draw_land_mana_pips(labrador::DrawList& list, const labrador::RenderResources& resources,
							 labrador::FontHandle small_font, float right_x, float center_y,
							 const rules::ManaColorList& colors, const PaletteColours& palette,
							 float radius, float max_width,
							 std::vector<DeferredUiText>* deferred_text = nullptr)
	{
		if (colors.empty())
		{
			return;
		}
		const float step = radius * 2.0f + (colorblind_mode() ? 2.5f : 1.5f);
		const float pip_span = radius * 2.0f + (colorblind_mode() ? 3.0f : 2.0f);
		const std::size_t max_fit =
			(max_width < 0.0f)
				? colors.size()
				: (max_width < pip_span ? 1u
										: (1u + static_cast<std::size_t>(
													std::floor((max_width - pip_span) / step))));

		std::vector<DeferredUiText> local_text;
		std::vector<DeferredUiText>* text_sink =
			(deferred_text != nullptr) ? deferred_text : &local_text;

		float px = right_x - radius;
		if (colors.size() <= max_fit)
		{
			for (std::size_t i = colors.size(); i > 0; --i)
			{
				const rules::ManaColor mc = colors[i - 1u];
				draw_mana_pip(list, resources, small_font, labrador::Vector2F(px, center_y),
							  palette.mana_colors[rules::color_index(mc)],
							  std::string(1, rules::to_char(mc)), radius, mc, text_sink);
				px -= step;
			}
		}
		else if (max_fit <= 1u)
		{
			draw_mana_pip(list, resources, small_font, labrador::Vector2F(px, center_y),
						  palette.mana_generic, "+" + std::to_string(colors.size()), radius,
						  std::nullopt, text_sink);
		}
		else
		{
			const std::size_t keep_right = max_fit - 1u;
			const std::size_t omitted = colors.size() - keep_right;
			for (std::size_t i = 0; i < keep_right; ++i)
			{
				const rules::ManaColor mc = colors[colors.size() - 1u - i];
				draw_mana_pip(list, resources, small_font, labrador::Vector2F(px, center_y),
							  palette.mana_colors[rules::color_index(mc)],
							  std::string(1, rules::to_char(mc)), radius, mc, text_sink);
				px -= step;
			}
			draw_mana_pip(list, resources, small_font, labrador::Vector2F(px, center_y),
						  palette.mana_generic, "+" + std::to_string(omitted), radius, std::nullopt,
						  text_sink);
		}

		if (deferred_text == nullptr && !local_text.empty())
		{
			flush_deferred_ui_text(list, resources, local_text);
		}
	}

	std::string short_effect_hint(const rules::CardDef& def)
	{
		return format_card_effect_hint(def);
	}

	std::string_view card_art_key(const rules::CardDef& def) noexcept
	{
		return !def.art.empty() ? std::string_view(def.art) : std::string_view(def.id);
	}

	const char* trigger_badge_label(const rules::CardDef& def) noexcept
	{
		return format_card_trigger_badge(def);
	}

	const char* rarity_short_label(rules::CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return "C";
		case rules::CardRarity::uncommon:
			return "U";
		case rules::CardRarity::rare:
			return "R";
		}
		return "C";
	}

	void draw_rarity_gem(labrador::DrawList& list, const labrador::Vector2F& center, float radius,
						 const labrador::Colour& fill, rules::CardRarity rarity)
	{
		const float outer_r = radius + 1.0f;
		const labrador::Colour dark(10, 12, 18);
		switch (rarity)
		{
		case rules::CardRarity::common:
			// Circle silhouette for common cards.
			draw_regular_ngon(list, center, outer_r, dark, 0.0f, 10);
			draw_regular_ngon(list, center, radius, fill, 0.0f, 10);
			break;
		case rules::CardRarity::uncommon:
			// Diamond silhouette for uncommon cards.
			draw_regular_ngon(list, center, outer_r, dark, 0.0f, 4);
			draw_regular_ngon(list, center, radius, fill, 0.0f, 4);
			break;
		case rules::CardRarity::rare:
			// 6-point hex/star silhouette for rare cards.
			draw_six_point_star(list, center, outer_r + 0.3f, dark);
			draw_six_point_star(list, center, radius + 0.2f, fill);
			break;
		}
	}

	std::string format_card_meta(const rules::CardDef& card)
	{
		std::string line;
		if (card.is_token)
		{
			line += "token ";
		}
		line += rules::to_string(card.type);
		std::string_view skip_subtype{};
		if (card.type == rules::CardType::artifact && card.is_equipment)
		{
			line += " - equipment";
			skip_subtype = "equipment";
		}
		else if (card.type == rules::CardType::enchantment && rules::is_saga(card))
		{
			line += " - " + format_saga_range_label(card);
			skip_subtype = "saga";
		}
		else if (card.type == rules::CardType::enchantment && card.is_aura)
		{
			line += " - aura";
			skip_subtype = "aura";
		}
		bool emitted_subtype_sep = false;
		for (const std::string& st : card.subtypes)
		{
			if (!skip_subtype.empty() && ascii_iequals(st, skip_subtype))
			{
				continue;
			}
			if (!emitted_subtype_sep)
			{
				line += " - ";
				emitted_subtype_sep = true;
			}
			else
			{
				line.push_back(' ');
			}
			line += st;
		}
		if (card.type == rules::CardType::land)
		{
			const std::string tag = format_land_colors_tag(card);
			if (!tag.empty())
			{
				line += " [+" + tag + "]";
			}
		}
		return line;
	}

	bool card_uses_effect_kind(const rules::CardDef& def, rules::EffectKind sought) noexcept
	{
		auto scan = [sought](const std::vector<rules::SpellEffect>& effs) noexcept
		{
			for (const rules::SpellEffect& eff : effs)
			{
				if (eff.kind == sought)
				{
					return true;
				}
			}
			return false;
		};

		if (scan(def.effects))
			return true;
		for (const rules::ModalOption& opt : def.modal_options)
		{
			if (scan(opt.effects))
				return true;
		}
		for (const rules::SagaChapterDef& ch : def.saga_chapters)
		{
			if (scan(ch.effects))
				return true;
		}
		for (const rules::TriggerDef& trg : def.triggers)
		{
			if (scan(trg.effects))
				return true;
		}
		for (const rules::ActivatedAbilityDef& ab : def.activated_abilities)
		{
			if (scan(ab.effects))
				return true;
		}
		return false;
	}

	struct InspectorRulesLayout
	{
		float frame_y = 76.0f;
		float text_y = 250.0f;
		labrador::RectangleF rules_box{};
		labrador::RectangleF rules_area{};
		labrador::RectangleF flavor_area{};
		bool split_flavor = false;
		labrador::FontHandle rules_font;
		std::string rules_text;
		std::string reminders_text;
		float rules_h = 0.0f;
		float reminders_h = 0.0f;
		float content_h = 0.0f;
		bool overflows = false;
		float max_scroll = 0.0f;
		float rules_text_w = 0.0f;
	};

	float compute_inspector_text_y(const rules::CardDef& def, const rules::Permanent* perm,
								   const rules::MatchState* match,
								   const rules::CardCatalog* catalog, float frame_y)
	{
		float text_y = frame_y + 174.0f;
		const char* trg_label = trigger_badge_label(def);
		const rules::KeywordFlags shown_kw = [&]() noexcept
		{
			if (perm != nullptr && match != nullptr && catalog != nullptr)
			{
				return rules::effective_keywords(*match, *perm, *catalog);
			}
			rules::KeywordFlags kw = def.keywords;
			if (perm != nullptr)
			{
				kw.bits |= perm->keyword_counters.bits;
			}
			return kw;
		}();
		const rules::ManaColorFlags shown_prot =
			(perm != nullptr && match != nullptr && catalog != nullptr)
				? rules::effective_stats(*match, *perm, *catalog).protection_colors
				: def.protection_colors;
		const int shown_ward = (perm != nullptr && match != nullptr && catalog != nullptr)
								   ? rules::effective_ward_cost(*match, *perm, *catalog)
								   : def.ward_cost;
		const bool has_badge_row =
			!shown_kw.empty() || !shown_prot.empty() || shown_ward > 0 || trg_label != nullptr;
		if (has_badge_row)
		{
			text_y += 14.0f;
		}

		bool has_equip_info = false;
		if (def.type == rules::CardType::artifact && def.is_equipment)
		{
			has_equip_info = true;
		}
		else if (def.type == rules::CardType::enchantment && def.is_aura)
		{
			has_equip_info = !format_granted_bonuses(def).empty();
		}
		if (has_equip_info)
		{
			text_y += 12.0f;
		}

		const bool has_v3_info = def.has_x_cost || !def.modal_options.empty() ||
								 def.cycling_cost.has_value() || def.flashback_cost.has_value() ||
								 rules::is_saga(def) ||
								 !format_additional_cost_label(def.additional_cost).empty() ||
								 def.kicker_cost.has_value() || def.has_delve || def.has_convoke ||
								 def.escape_cost.has_value() ||
								 def.multi_face_kind != rules::MultiFaceKind::none;
		if (has_v3_info)
		{
			text_y += 12.0f;
		}
		return text_y;
	}

	InspectorRulesLayout
	build_inspector_rules_layout(const labrador::RenderResources& resources,
								 labrador::FontHandle mono_font, labrador::FontHandle small_font,
								 const rules::CardDef& def, const rules::Permanent* perm,
								 std::string_view wrapped_rules, std::string_view wrapped_flavor,
								 const rules::MatchState* match, const rules::CardCatalog* catalog,
								 bool show_reminders, float camera_scale, float view_height)
	{
		const labrador::FontHandle eff_mono = route_accessible_font(mono_font);
		const labrador::FontHandle eff_small = route_accessible_font(small_font);

		InspectorRulesLayout layout;
		layout.frame_y = 76.0f + std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
		const labrador::RectangleF frame(16.0f, layout.frame_y, 256.0f, 326.0f);
		layout.text_y = compute_inspector_text_y(def, perm, match, catalog, layout.frame_y);

		layout.rules_box =
			labrador::RectangleF(frame.x + 12.0f, layout.text_y, frame.width - 24.0f,
								 std::max(0.0f, 94.0f - (layout.text_y - (frame.y + 174.0f))));

		const float inner_x = layout.rules_box.x + 2.0f;
		const float inner_y = layout.rules_box.y + 2.0f;
		const float inner_w = std::max(0.0f, layout.rules_box.width - 4.0f);
		const float inner_h = std::max(0.0f, layout.rules_box.height - 4.0f);

		const std::string raw_reminders =
			show_reminders ? format_card_reminders(def, perm, match, catalog) : std::string{};
		const bool has_rules = !wrapped_rules.empty();
		const bool has_reminders = !raw_reminders.empty();
		const bool has_main = has_rules || has_reminders;
		const bool has_flavor = !wrapped_flavor.empty();

		layout.split_flavor = has_main && has_flavor;
		const float divider_gap = layout.split_flavor ? 2.0f : 0.0f;
		const float flavor_h =
			has_flavor ? measure_ui_text(resources, eff_small, wrapped_flavor, camera_scale).y
					   : 0.0f;
		const float flavor_reserve =
			!has_flavor ? 0.0f : (!has_main ? inner_h : std::min(inner_h * 0.42f, flavor_h + 6.0f));
		const float rules_area_h =
			has_main ? std::max(0.0f, inner_h - flavor_reserve - divider_gap) : 0.0f;

		layout.rules_area = labrador::RectangleF(inner_x, inner_y, inner_w, rules_area_h);
		layout.flavor_area = labrador::RectangleF(inner_x, inner_y + rules_area_h + divider_gap,
												  inner_w, std::max(0.0f, flavor_reserve));

		constexpr float pad_top = 4.0f;
		constexpr float pad_bottom = 3.0f;
		constexpr float section_gap = 3.0f;

		auto measure_layout_for =
			[&](labrador::FontHandle r_font, const std::string& r_text, float wrap_w)
		{
			const std::string rem_wrapped =
				has_reminders
					? wrap_utf8_text(resources, eff_small, raw_reminders, wrap_w, camera_scale)
					: std::string{};
			const float r_h =
				r_text.empty() ? 0.0f : measure_ui_text(resources, r_font, r_text, camera_scale).y;
			const float rem_h =
				rem_wrapped.empty()
					? 0.0f
					: measure_ui_text(resources, eff_small, rem_wrapped, camera_scale).y;
			float total = pad_top + r_h;
			if (!r_text.empty() && !rem_wrapped.empty())
			{
				total += section_gap;
			}
			total += rem_h + pad_bottom;
			layout.rules_font = r_font;
			layout.rules_text = r_text;
			layout.reminders_text = rem_wrapped;
			layout.rules_h = r_h;
			layout.reminders_h = rem_h;
			layout.content_h = total;
			layout.rules_text_w = wrap_w;
		};

		const float full_w = std::max(1.0f, layout.rules_box.width - 12.0f);
		const std::string_view rewrap_src =
			!def.rules_text.empty() ? std::string_view(def.rules_text) : wrapped_rules;
		const std::string initial_rules =
			(has_rules &&
			 measure_ui_text(resources, eff_mono, wrapped_rules, camera_scale).x > full_w + 0.5f)
				? wrap_utf8_text(resources, eff_mono, rewrap_src, full_w, camera_scale)
				: std::string(wrapped_rules);
		measure_layout_for(eff_mono, initial_rules, full_w);

		if (has_main && layout.content_h > layout.rules_area.height + 0.5f && eff_small.valid() &&
			eff_small != eff_mono)
		{
			// Step down from eff_mono to eff_small before enabling scrolling.
			const std::string small_rules =
				has_rules ? wrap_utf8_text(resources, eff_small, rewrap_src, full_w, camera_scale)
						  : std::string{};
			measure_layout_for(eff_small, small_rules, full_w);
		}

		if (has_main && layout.content_h > layout.rules_area.height + 0.5f)
		{
			// Reserve narrow right scrollbar width and re-wrap once at final width.
			const float scroll_w = std::max(1.0f, layout.rules_box.width - 17.0f);
			const std::string refit_rules = has_rules
												? wrap_utf8_text(resources, layout.rules_font,
																 rewrap_src, scroll_w, camera_scale)
												: std::string{};
			measure_layout_for(layout.rules_font, refit_rules, scroll_w);

			layout.overflows = (layout.content_h > layout.rules_area.height + 0.5f);
			if (layout.overflows)
			{
				const float cue_h = std::min(10.0f, layout.rules_area.height);
				const float visible_h = std::max(0.0f, layout.rules_area.height - cue_h);
				layout.max_scroll = std::max(0.0f, layout.content_h - visible_h);
			}
		}

		return layout;
	}
} // namespace

void set_card_visual_hooks(const CardVisualHooks& hooks) noexcept
{
	g_card_visual_hooks = hooks;
}

const CardVisualHooks& card_visual_hooks() noexcept
{
	return g_card_visual_hooks;
}

void draw_card_back(labrador::DrawList& list, const labrador::RenderResources& resources,
					const labrador::RectangleF& rect, const PaletteColours& palette,
					std::string_view card_back_id, const PackAssets*)
{
	if (g_card_visual_hooks.draw_card_back != nullptr &&
		g_card_visual_hooks.draw_card_back(list, resources, rect, card_back_id,
										   g_card_visual_hooks.card_back_ctx))
	{
		return;
	}

	// Procedural pixel-art card-back fallback.
	const PaletteColours eff = high_contrast_mode() ? apply_high_contrast(palette) : palette;
	draw_panel(list, rect, eff.border, eff.panel_alt, 1.5f);
	const float inset = std::max(2.0f, std::min(rect.width, rect.height) * 0.12f);
	if (rect.width <= inset * 2.0f + 2.0f || rect.height <= inset * 2.0f + 2.0f)
	{
		return;
	}
	const labrador::RectangleF inner(rect.x + inset, rect.y + inset, rect.width - inset * 2.0f,
									 rect.height - inset * 2.0f);
	draw_panel(list, inner, eff.accent, eff.bg, 1.0f);

	const float cx = inner.x + inner.width * 0.5f;
	const float cy = inner.y + inner.height * 0.5f;
	const float rx = std::max(2.0f, inner.width * 0.32f);
	const float ry = std::max(2.0f, inner.height * 0.28f);
	const std::array<labrador::Vector2F, 4> diamond = {{
		labrador::Vector2F(cx, cy - ry),
		labrador::Vector2F(cx + rx, cy),
		labrador::Vector2F(cx, cy + ry),
		labrador::Vector2F(cx - rx, cy),
	}};
	list.draw_polygon(diamond, eff.accent);
	const std::array<labrador::Vector2F, 4> core = {{
		labrador::Vector2F(cx, cy - ry * 0.5f),
		labrador::Vector2F(cx + rx * 0.5f, cy),
		labrador::Vector2F(cx, cy + ry * 0.5f),
		labrador::Vector2F(cx - rx * 0.5f, cy),
	}};
	list.draw_polygon(core, eff.panel);
}

std::string format_roman_numeral(int value)
{
	switch (value)
	{
	case 1:
		return "I";
	case 2:
		return "II";
	case 3:
		return "III";
	case 4:
		return "IV";
	case 5:
		return "V";
	case 6:
		return "VI";
	default:
		return std::to_string(value);
	}
}

std::string format_ward_label(int ward_cost)
{
	if (ward_cost <= 0)
	{
		return {};
	}
	return "WARD " + std::to_string(ward_cost);
}

std::string format_additional_cost_label(const rules::AdditionalCostDef& cost)
{
	if (cost.kind == rules::AdditionalCostKind::sacrifice_creature)
	{
		return cost.count > 1 ? ("COST: SAC " + std::to_string(cost.count)) : "COST: SAC";
	}
	if (cost.kind == rules::AdditionalCostKind::discard_card)
	{
		return cost.count > 1 ? ("COST: DISC " + std::to_string(cost.count)) : "COST: DISC";
	}
	return {};
}

std::string format_saga_range_label(const rules::CardDef& def)
{
	if (!rules::is_saga(def))
	{
		return {};
	}
	const int max_ch = static_cast<int>(def.saga_chapters.size());
	if (max_ch <= 1)
	{
		return "SAGA I";
	}
	return "SAGA I-" + format_roman_numeral(max_ch);
}

std::string format_card_effect_hint(const rules::CardDef& def)
{
	if (rules::is_saga(def))
	{
		return format_saga_range_label(def);
	}
	if (!def.modal_options.empty())
	{
		return "MODAL";
	}
	if (def.type == rules::CardType::creature)
	{
		if (def.keywords.has(rules::Keyword::double_strike))
			return "2ST";
		if (def.keywords.has(rules::Keyword::flying))
			return "FLY";
		if (def.keywords.has(rules::Keyword::deathtouch))
			return "DTH";
		if (def.keywords.has(rules::Keyword::first_strike))
			return "FST";
		if (def.keywords.has(rules::Keyword::prowess))
			return "PRW";
		if (def.keywords.has(rules::Keyword::vigilance))
			return "VIG";
		if (def.keywords.has(rules::Keyword::haste))
			return "HST";
		if (def.keywords.has(rules::Keyword::trample))
			return "TRM";
		if (def.keywords.has(rules::Keyword::lifelink))
			return "LFK";
		if (def.keywords.has(rules::Keyword::reach))
			return "RCH";
		if (def.keywords.has(rules::Keyword::menace))
			return "MEN";
		if (def.keywords.has(rules::Keyword::hexproof))
			return "HEX";
		if (def.keywords.has(rules::Keyword::indestructible))
			return "IND";
		if (def.keywords.has(rules::Keyword::cant_attack))
			return "!ATK";
		if (def.keywords.has(rules::Keyword::cant_block))
			return "!BLK";
		if (def.keywords.has(rules::Keyword::defender))
			return "DEF";
		if (def.keywords.has(rules::Keyword::flash))
			return "FLS";
		if (def.ward_cost > 0)
			return format_ward_label(def.ward_cost);
		return "CRTR";
	}
	if ((def.type == rules::CardType::artifact && def.is_equipment) ||
		(def.type == rules::CardType::enchantment && def.is_aura))
	{
		const std::string bonus = format_granted_bonuses(def);
		if (!bonus.empty())
			return bonus;
		return def.is_equipment ? "EQP" : "AURA";
	}
	const auto& effs = def.effects;
	if (effs.empty())
	{
		if (def.cycling_cost.has_value())
		{
			return "CYCLE " + rules::format_mana_cost(*def.cycling_cost);
		}
		if (def.flashback_cost.has_value())
		{
			return "FB " + rules::format_mana_cost(*def.flashback_cost);
		}
		if (def.additional_cost.kind != rules::AdditionalCostKind::none)
		{
			return format_additional_cost_label(def.additional_cost);
		}
		if (def.has_x_cost)
		{
			return "X";
		}
		return !def.activated_abilities.empty() ? "ACT" : "";
	}
	const rules::SpellEffect& eff = effs.front();
	const auto amount_text = [&eff, &def]() -> std::string
	{ return (def.has_x_cost && eff.use_x) ? "X" : std::to_string(eff.amount); };
	switch (eff.kind)
	{
	case rules::EffectKind::deal_damage:
		return "DMG " + amount_text();
	case rules::EffectKind::destroy_creature:
		return "KILL";
	case rules::EffectKind::tap_creature:
		return "TAP";
	case rules::EffectKind::buff_until_eot:
	{
		std::string out;
		if (eff.power_delta >= 0)
			out.push_back('+');
		out += std::to_string(eff.power_delta);
		out.push_back('/');
		if (eff.toughness_delta >= 0)
			out.push_back('+');
		out += std::to_string(eff.toughness_delta);
		return out;
	}
	case rules::EffectKind::draw_cards:
		return "DRAW " + amount_text();
	case rules::EffectKind::gain_life:
		return "LIFE +" + amount_text();
	case rules::EffectKind::add_plus_counters:
		return "+" + amount_text() + "/+" + amount_text();
	case rules::EffectKind::create_tokens:
		return "TKN x" + amount_text();
	case rules::EffectKind::exile_creature:
		return "EXILE";
	case rules::EffectKind::counter_spell:
		return "CNTR";
	case rules::EffectKind::deal_damage_all:
		return "ALL " + amount_text();
	case rules::EffectKind::destroy_all_creatures:
		return "WIPE";
	case rules::EffectKind::bounce_creature:
		return "BNCE";
	case rules::EffectKind::destroy_support:
		return "SHAT";
	case rules::EffectKind::scry:
		return "SCRY " + amount_text();
	case rules::EffectKind::mill:
		return "MILL " + amount_text();
	case rules::EffectKind::discard_opponent:
		return "DISC " + amount_text();
	case rules::EffectKind::reanimate_creature:
		return "REAN";
	case rules::EffectKind::return_from_graveyard:
		return "REGN";
	case rules::EffectKind::add_mana:
		return "+MANA";
	case rules::EffectKind::fight:
		return "FGHT";
	case rules::EffectKind::opponent_sacrifices:
		return "SAC " + std::to_string(std::max(1, eff.amount));
	case rules::EffectKind::drain_life:
		return "DRN " + amount_text();
	case rules::EffectKind::fetch_basic_land:
		return "LAND";
	case rules::EffectKind::create_token_copy:
		return "COPY";
	case rules::EffectKind::prevent_combat_damage:
		return "PREVT";
	case rules::EffectKind::add_shield_counters:
		return "SHD +" + amount_text();
	case rules::EffectKind::add_minus_counters:
		return "-" + amount_text() + "/-" + amount_text();
	case rules::EffectKind::add_keyword_counter:
	{
		const char* kw_short = first_keyword_short_label(eff.grants_keywords);
		return kw_short != nullptr ? (std::string(kw_short) + " +") : "KW CTR";
	}
	case rules::EffectKind::add_stun_counters:
		return "STN +" + amount_text();
	case rules::EffectKind::add_charge_counters:
		return "CHG +" + amount_text();
	case rules::EffectKind::transform_permanent:
		return "FLIP";
	case rules::EffectKind::none:
		return !def.activated_abilities.empty() ? "ACT" : "";
	}
	return "";
}

const char* format_card_trigger_badge(const rules::CardDef& def) noexcept
{
	if (rules::is_saga(def))
	{
		return "SAGA";
	}
	if (def.triggers.empty())
	{
		if (!def.activated_abilities.empty())
			return "ACT";
		if (!def.modal_options.empty())
			return "MOD";
		if (def.flashback_cost.has_value())
			return "FB";
		if (def.cycling_cost.has_value())
			return "CYC";
		if (def.additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature)
			return "SAC";
		if (def.additional_cost.kind == rules::AdditionalCostKind::discard_card)
			return "DSC";
		return nullptr;
	}
	std::uint32_t mask = 0;
	for (const rules::TriggerDef& trg : def.triggers)
	{
		mask |= (std::uint32_t{1} << static_cast<std::uint32_t>(trg.event));
	}
	int distinct = 0;
	for (std::uint32_t m = mask; m != 0; m &= (m - 1))
	{
		++distinct;
	}
	if (distinct != 1)
	{
		return "TRG";
	}
	switch (def.triggers.front().event)
	{
	case rules::TriggerEvent::when_enters:
		return "ETB";
	case rules::TriggerEvent::when_dies:
		return "DIES";
	case rules::TriggerEvent::when_attacks:
		return "ATK";
	case rules::TriggerEvent::when_deals_combat_damage:
		return "HIT";
	case rules::TriggerEvent::at_upkeep:
		return "UPK";
	case rules::TriggerEvent::at_end_step:
		return "END";
	case rules::TriggerEvent::when_cast_noncreature:
		return "CST";
	case rules::TriggerEvent::when_gains_life:
		return "LFE";
	case rules::TriggerEvent::when_any_creature_dies:
		return "MORT";
	case rules::TriggerEvent::when_land_enters:
		return "LND";
	case rules::TriggerEvent::when_other_creature_enters:
		return "ALLY";
	case rules::TriggerEvent::when_blocks:
		return "BLK";
	case rules::TriggerEvent::when_becomes_blocked:
		return "BLKD";
	case rules::TriggerEvent::when_cast_self:
		return "CAST";
	case rules::TriggerEvent::when_cast_creature:
		return "CRTR";
	case rules::TriggerEvent::when_leaves_battlefield:
		return "LTB";
	}
	return "TRG";
}

std::string format_combat_trade_badge(bool self_dies, bool opponent_dies, int trample_damage)
{
	const bool cb = colorblind_mode();
	if (trample_damage > 0)
	{
		return (cb ? ">> TRMP " : "TRMP ") + std::to_string(trample_damage);
	}
	if (self_dies && opponent_dies)
	{
		return cb ? "= TRADE" : "TRADE";
	}
	if (opponent_dies)
	{
		return cb ? "+ KILL" : "KILL";
	}
	if (self_dies)
	{
		return cb ? "! DIES" : "DIES";
	}
	return {};
}

std::string format_card_reminders(const rules::CardDef& def, const rules::Permanent* perm,
								  const rules::MatchState* match, const rules::CardCatalog* catalog)
{
	std::string out;
	auto add = [&out](std::string_view line)
	{
		if (!out.empty())
		{
			out.push_back('\n');
		}
		out.append(line);
	};

	const rules::KeywordFlags kw = [&]() noexcept
	{
		if (perm != nullptr && match != nullptr && catalog != nullptr)
		{
			return rules::effective_keywords(*match, *perm, *catalog);
		}
		rules::KeywordFlags flags = def.keywords;
		if (perm != nullptr)
		{
			flags.bits |= perm->keyword_counters.bits;
		}
		return flags;
	}();

	if (kw.has(rules::Keyword::flying))
		add("Flying: blocked only by flying or reach.");
	if (kw.has(rules::Keyword::haste))
		add("Haste: attacks and taps right away.");
	if (kw.has(rules::Keyword::first_strike))
		add("First strike: deals combat damage first.");
	if (kw.has(rules::Keyword::double_strike))
		add("Double strike: hits in first and normal combat.");
	if (kw.has(rules::Keyword::vigilance))
		add("Vigilance: attacking doesn't tap it.");
	if (kw.has(rules::Keyword::deathtouch))
		add("Deathtouch: any damage destroys a creature.");
	if (kw.has(rules::Keyword::trample))
		add("Trample: excess damage hits the opponent.");
	if (kw.has(rules::Keyword::lifelink))
		add("Lifelink: damage dealt heals you.");
	if (kw.has(rules::Keyword::reach))
		add("Reach: can block flying creatures.");
	if (kw.has(rules::Keyword::menace))
		add("Menace: must be blocked by 2+ creatures.");
	if (kw.has(rules::Keyword::hexproof))
		add("Hexproof: foes can't target it.");
	if (kw.has(rules::Keyword::indestructible))
		add("Indestructible: damage/destroy won't kill it.");
	if (kw.has(rules::Keyword::defender))
		add("Defender: can't attack.");
	if (kw.has(rules::Keyword::flash))
		add("Flash: cast any time you have priority.");
	if (kw.has(rules::Keyword::prowess))
		add("Prowess: +1/+1 on noncreature cast.");
	if (kw.has(rules::Keyword::cant_attack))
		add("Can't attack.");
	if (kw.has(rules::Keyword::cant_block))
		add("Can't block.");

	const int ward = (perm != nullptr && match != nullptr && catalog != nullptr)
						 ? rules::effective_ward_cost(*match, *perm, *catalog)
						 : def.ward_cost;
	if (ward > 0)
	{
		add("Ward " + std::to_string(ward) + ": foes pay " + std::to_string(ward) +
			" more to target.");
	}
	if (def.cycling_cost.has_value())
	{
		add("Cycling: pay " + rules::format_mana_cost(*def.cycling_cost) +
			" and discard to draw 1.");
	}
	if (def.flashback_cost.has_value())
	{
		add("Flashback: cast from grave for " + rules::format_mana_cost(*def.flashback_cost) +
			", then exile.");
	}
	if (rules::is_saga(def))
	{
		add("Saga: +1 lore each turn; sacs after final chapter.");
	}
	if (def.has_x_cost)
	{
		add("X cost: choose X and pay that much extra mana.");
	}
	if (card_uses_effect_kind(def, rules::EffectKind::scry))
	{
		add("Scry: peek top card(s); keep or put on bottom.");
	}
	if (card_uses_effect_kind(def, rules::EffectKind::mill))
	{
		add("Mill: move top card(s) to the graveyard.");
	}
	if (card_uses_effect_kind(def, rules::EffectKind::prevent_combat_damage))
	{
		add("Prevents all combat damage this turn.");
	}
	rules::ManaColorFlags prot =
		(perm != nullptr && match != nullptr && catalog != nullptr)
			? rules::effective_stats(*match, *perm, *catalog).protection_colors
			: def.protection_colors;
	prot.bits = static_cast<std::uint8_t>(prot.bits | def.grants_protection_colors.bits);
	for (const rules::StaticBuffDef& sb : def.static_buffs)
	{
		prot.bits = static_cast<std::uint8_t>(prot.bits | sb.protection_colors.bits);
	}
	if (!prot.empty())
	{
		add("Protection (" + format_mana_color_flags(prot) +
			"): avoids targeting, blocks, and damage from those colors.");
	}
	const bool has_shield_rem = (perm != nullptr && perm->shield_counters > 0) ||
								card_uses_effect_kind(def, rules::EffectKind::add_shield_counters);
	const bool has_minus_rem = (perm != nullptr && perm->minus_one_counters > 0) ||
							   card_uses_effect_kind(def, rules::EffectKind::add_minus_counters);
	const bool has_stun_rem = (perm != nullptr && perm->stun_counters > 0) ||
							  card_uses_effect_kind(def, rules::EffectKind::add_stun_counters);
	bool uses_charge = card_uses_effect_kind(def, rules::EffectKind::add_charge_counters);
	if (!uses_charge)
	{
		for (const rules::ActivatedAbilityDef& ab : def.activated_abilities)
		{
			if (ab.charge_cost > 0)
			{
				uses_charge = true;
				break;
			}
		}
	}
	const bool has_charge_rem = (perm != nullptr && perm->charge_counters > 0) || uses_charge;
	if (has_shield_rem)
		add("Shield: prevents the next damage or destroy event.");
	if (has_minus_rem)
		add("-1/-1 counters cancel +1/+1 counters.");
	if (has_stun_rem)
		add("Stun: removes 1 instead of untapping.");
	if (has_charge_rem)
		add("Charge: spends counters to power abilities.");
	bool has_static_prevent_damage = false;
	for (const rules::ReplacementDef& rep : def.replacements)
	{
		switch (rep.kind)
		{
		case rules::ReplacementKind::enters_with_plus_counters:
			add("Enters with " + std::to_string(rep.amount) + " +1/+1 counter(s).");
			break;
		case rules::ReplacementKind::exile_instead_of_graveyard:
			add("Exiles instead of hitting the graveyard.");
			break;
		case rules::ReplacementKind::prevent_next_damage:
			if (rep.amount > 0)
			{
				has_static_prevent_damage = true;
				if (perm == nullptr)
				{
					add("Prevents the next " + std::to_string(rep.amount) + " damage.");
				}
			}
			break;
		case rules::ReplacementKind::double_tokens:
			add("Doubles tokens created.");
			break;
		case rules::ReplacementKind::none:
			break;
		}
	}
	if (perm != nullptr)
	{
		int remaining_prevent = 0;
		for (const rules::ReplacementDef& rep : perm->replacements)
		{
			if (rep.kind == rules::ReplacementKind::prevent_next_damage && rep.amount > 0)
			{
				remaining_prevent += rep.amount;
			}
		}
		if (remaining_prevent > 0)
		{
			add("Prevents the next " + std::to_string(remaining_prevent) + " damage.");
		}
		else if (has_static_prevent_damage)
		{
			add("Damage prevention spent.");
		}
	}

	return out;
}

void draw_combat_trade_badge(labrador::DrawList& list, const labrador::RenderResources& resources,
							 labrador::FontHandle small_font, const labrador::RectangleF& rect,
							 bool self_dies, bool opponent_dies, int trample_damage,
							 const PaletteColours& palette)
{
	const std::string label = format_combat_trade_badge(self_dies, opponent_dies, trample_damage);
	if (label.empty())
	{
		return;
	}
	const labrador::Colour bg =
		(trample_damage > 0)
			? palette.accent
			: ((self_dies && opponent_dies) ? palette.mana_colors[0]
											: (opponent_dies ? palette.success : palette.danger));
	if (colorblind_mode())
	{
		draw_panel(list, rect, labrador::Colour(8, 10, 14), bg, 1.0f);
	}
	else
	{
		list.draw_rect(rect, bg);
	}
	draw_centered_text(list, resources, small_font, rect, label, contrasting_ink(bg));
}

float compute_inspector_rules_max_scroll(
	const labrador::RenderResources& resources, labrador::FontHandle mono_font,
	labrador::FontHandle small_font, const rules::CardDef& def, const rules::Permanent* perm,
	std::string_view wrapped_rules, std::string_view wrapped_flavor, const rules::MatchState* match,
	const rules::CardCatalog* catalog, bool show_reminders, float camera_scale, float view_height)
{
	const InspectorRulesLayout layout = build_inspector_rules_layout(
		resources, mono_font, small_font, def, perm, wrapped_rules, wrapped_flavor, match, catalog,
		show_reminders, camera_scale, view_height);
	return layout.max_scroll;
}

namespace
{
	bool rects_overlap(const labrador::RectangleF& a, const labrador::RectangleF& b) noexcept
	{
		return a.x < b.x + b.width && a.x + a.width > b.x && a.y < b.y + b.height &&
			   a.y + a.height > b.y;
	}

	struct CompactCreatureTileLayout
	{
		labrador::RectangleF tile_rect;
		labrador::RectangleF art_rect;
		CardFrameDescriptor frame_desc;
		labrador::Colour accent;
		labrador::Colour base_border;
		labrador::Colour header_accent;
		bool draw_tapped = false;
		float dog_ear_size = 0.0f;
		float mid_row_y = 0.0f;
		float pt_y = 0.0f;
		float pt_h = 11.0f;
	};

	CompactCreatureTileLayout draw_compact_creature_tile_backdrop(
		labrador::DrawList& list, const labrador::RenderResources& resources,
		const labrador::RectangleF& rect, const rules::Permanent& perm, const rules::CardDef& def,
		const PaletteColours& palette, TileHighlight highlight, const TokenStackVisual* stack)
	{
		CompactCreatureTileLayout out;
		out.frame_desc = build_card_frame_descriptor(def, palette);
		out.accent = card_accent_colour(def, palette);
		out.base_border = highlight_border(highlight, palette);
		out.draw_tapped = (stack != nullptr) ? (stack->untapped_count == 0) : perm.tapped;

		if (stack != nullptr && !out.draw_tapped)
		{
			if (stack->total_count >= 3)
			{
				draw_panel(
					list,
					labrador::RectangleF(rect.x + 3.0f, rect.y - 3.0f, rect.width, rect.height),
					palette.border, palette.panel_alt, 1.0f);
			}
			if (stack->total_count >= 2)
			{
				draw_panel(
					list,
					labrador::RectangleF(rect.x + 1.5f, rect.y - 1.5f, rect.width, rect.height),
					palette.border, palette.panel_alt, 1.0f);
			}
		}

		out.tile_rect = out.draw_tapped ? labrador::RectangleF(rect.x + 1.0f, rect.y + 1.0f,
															   std::max(0.0f, rect.width - 2.0f),
															   std::max(0.0f, rect.height - 2.0f))
										: rect;
		const labrador::Colour frame_border =
			(out.draw_tapped && highlight == TileHighlight::normal)
				? dim_colour(out.base_border, palette.bg, 0.72f)
				: out.base_border;
		const labrador::Colour frame_fill =
			out.draw_tapped ? dim_colour(palette.panel, palette.bg, 0.50f) : palette.panel;
		out.header_accent =
			out.draw_tapped ? dim_colour(out.accent, palette.bg, 0.62f) : out.accent;

		if (out.draw_tapped)
		{
			list.draw_rect(rect, labrador::Colour::black.premultiplied(0.45f));
		}
		draw_card_frame_panel(list, resources, out.tile_rect, def, CardFrameStyle::compact_tile,
							  frame_border, frame_fill, 1.5f);

		const labrador::RectangleF header_rect(out.tile_rect.x + 2.0f, out.tile_rect.y + 2.0f,
											   std::max(0.0f, out.tile_rect.width - 4.0f), 9.0f);
		draw_split_header_bar(list, header_rect, out.frame_desc, palette, out.draw_tapped);

		out.dog_ear_size = out.draw_tapped ? 7.0f : 0.0f;
		if (out.draw_tapped)
		{
			const float rx = out.tile_rect.x + out.tile_rect.width;
			const float ry = out.tile_rect.y;
			const std::array<labrador::Vector2F, 3> cutout = {{
				labrador::Vector2F(rx - out.dog_ear_size, ry),
				labrador::Vector2F(rx, ry),
				labrador::Vector2F(rx, ry + out.dog_ear_size),
			}};
			list.draw_polygon(cutout, palette.bg);
			const std::array<labrador::Vector2F, 3> flap = {{
				labrador::Vector2F(rx - out.dog_ear_size, ry),
				labrador::Vector2F(rx - out.dog_ear_size, ry + out.dog_ear_size),
				labrador::Vector2F(rx, ry + out.dog_ear_size),
			}};
			list.draw_polygon(flap, palette.accent);
		}

		// Anchor bottom P/T row, middle keyword/counter row (>= 2px clear even for
		// colorblind outlines), and dynamically sized art band from tile_rect.height.
		const float h = out.tile_rect.height;
		out.pt_h = (h >= 54.0f) ? 11.0f : std::max(9.0f, std::min(10.0f, h - 36.5f));
		const float bot_pad = (h >= 57.0f) ? 3.0f : ((h >= 54.0f) ? 2.0f : 1.5f);
		out.pt_y = out.tile_rect.y + h - bot_pad - out.pt_h;
		constexpr float mid_row_h = 9.0f;
		constexpr float mid_gap = 2.0f;
		out.mid_row_y = std::floor(out.pt_y - mid_gap - mid_row_h);
		const float art_h =
			std::max(8.0f, std::min(20.0f, (out.mid_row_y - 1.0f) - (out.tile_rect.y + 12.0f)));
		out.art_rect = labrador::RectangleF(out.tile_rect.x + 3.0f, out.tile_rect.y + 12.0f,
											std::max(0.0f, out.tile_rect.width - 6.0f), art_h);
		list.draw_rect(out.art_rect, palette.bg);
		return out;
	}

	bool draw_compact_creature_tile_art(labrador::DrawList& list,
										const labrador::RenderResources& resources,
										const rules::CardDef& def,
										const CompactCreatureTileLayout& layout,
										const PackAssets* assets)
	{
		return assets != nullptr &&
			   assets->draw_card_art(list, resources, card_art_key(def), layout.art_rect);
	}

	void draw_compact_creature_tile_overlays(
		labrador::DrawList& list, const labrador::RenderResources& resources,
		labrador::FontHandle small_font, const CompactCreatureTileLayout& layout, bool drew_art,
		const rules::Permanent& perm, const rules::CardDef& def, const PaletteColours& palette,
		TileHighlight highlight, const TokenStackVisual* stack, const rules::MatchState* match,
		const rules::CardCatalog* catalog, int attached_count, bool show_act_badge, bool foiled,
		float anim_time, bool reduce_motion, const labrador::Vector2F& tilt,
		std::vector<DeferredUiText>& deferred_text, int precomputed_equip_count = -1,
		int precomputed_aura_count = -1)
	{
		const float cam_scale = list.camera().scale;
		const labrador::Colour dark(8, 10, 14);
		const labrador::RectangleF& tile_rect = layout.tile_rect;
		const labrador::RectangleF& art_rect = layout.art_rect;

		if (!drew_art)
		{
			const float sil_w = std::max(0.0f, art_rect.width - 18.0f);
			const float sil_h = std::max(4.0f, art_rect.height - 6.0f);
			const float sil_y = art_rect.y + std::floor((art_rect.height - sil_h) * 0.5f);
			if (sil_w > 0.0f && sil_h > 0.0f)
			{
				list.draw_rect(labrador::RectangleF(art_rect.x + 9.0f, sil_y, sil_w, sil_h),
							   layout.accent.premultiplied(0.45f));
			}
		}
		if (layout.draw_tapped)
		{
			list.draw_rect(art_rect, labrador::Colour::black.premultiplied(0.30f));
		}

		draw_frame_type_grammar(list, tile_rect, layout.frame_desc, CardFrameStyle::compact_tile,
								&perm, def, palette, layout.draw_tapped, layout.dog_ear_size);

		if (foiled)
		{
			draw_foil_shimmer(list, tile_rect, anim_time, reduce_motion, tilt);
		}

		draw_tile_highlight_markers(list, tile_rect, highlight, layout.base_border);

		const float name_max_w =
			std::max(0.0f, tile_rect.width - 6.0f -
							   (layout.draw_tapped ? (layout.dog_ear_size - 1.0f) : 0.0f));
		const bool split_hdr = (layout.frame_desc.color_count >= 2);
		if (split_hdr && name_max_w > 4.0f)
		{
			// High-contrast nameplate keeps card names crisp across split WUBRG headers.
			list.draw_rect(labrador::RectangleF(tile_rect.x + 2.0f, tile_rect.y + 2.0f,
												std::min(tile_rect.width - 4.0f, name_max_w + 2.0f),
												9.0f),
						   palette.bg.premultiplied(0.76f));
		}
		deferred_text.push_back(DeferredUiText{
			small_font,
			truncate_text(resources, small_font, def.name, name_max_w, cam_scale),
			labrador::Vector2F(std::floor(tile_rect.x + 3.0f), std::floor(tile_rect.y + 2.0f)),
			{},
			split_hdr ? palette.text : contrasting_ink(layout.header_accent),
			false,
		});

		const rules::KeywordFlags eff_kw = [&]() noexcept
		{
			if (match != nullptr && catalog != nullptr)
			{
				return rules::effective_keywords(*match, perm, *catalog);
			}
			rules::KeywordFlags kw = def.keywords;
			kw.bits |= perm.keyword_counters.bits;
			return kw;
		}();
		const rules::ManaColorFlags eff_prot =
			(match != nullptr && catalog != nullptr)
				? rules::effective_stats(*match, perm, *catalog).protection_colors
				: def.protection_colors;
		const bool show_sick = (stack != nullptr)
								   ? (stack->ready_count == 0 && stack->untapped_count > 0 &&
									  !eff_kw.has(rules::Keyword::haste))
								   : (perm.summoning_sick && !eff_kw.has(rules::Keyword::haste));
		const bool single_art_row = (art_rect.height < 19.0f);
		const float badge_top_y = single_art_row
									  ? (art_rect.y + std::floor((art_rect.height - 9.0f) * 0.5f))
									  : (art_rect.y + 1.0f);
		const float badge_bot_y =
			single_art_row ? badge_top_y : (art_rect.y + art_rect.height - 9.0f);

		if (show_sick)
		{
			deferred_text.push_back(DeferredUiText{
				small_font,
				"Z",
				labrador::Vector2F(std::floor(art_rect.x + 2.0f), std::floor(badge_top_y)),
				{},
				palette.text_muted,
				false,
			});
		}

		const bool is_multiface_tile = perm.transformed || def.back_face.has_value();
		float top_left_x = art_rect.x + 1.0f + (show_sick ? 7.0f : 0.0f);
		float top_right_limit = art_rect.x + art_rect.width - 1.0f;
		if (is_multiface_tile && (top_right_limit - top_left_x) >= 11.0f)
		{
			draw_multiface_pip(list, labrador::RectangleF(top_left_x, badge_top_y + 1.0f, 10.0f, 7.0f),
							   palette, perm.transformed);
			top_left_x += 11.5f;
		}

		auto queue_badge = [&](const labrador::RectangleF& box, const labrador::Colour& bg,
							   std::string text, bool force_border, const labrador::Colour& ink)
		{
			if (force_border || colorblind_mode())
			{
				draw_panel(list, box, dark, bg, 1.0f);
			}
			else
			{
				list.draw_rect(box, bg);
			}
			deferred_text.push_back(DeferredUiText{
				small_font,
				std::move(text),
				labrador::Vector2F::zero,
				box,
				ink,
				true,
			});
		};

		float bot_right_limit_store = art_rect.x + art_rect.width - 1.0f;
		float bot_left_x_store = art_rect.x + 1.0f;
		float& bot_right_limit = single_art_row ? top_right_limit : bot_right_limit_store;
		float& bot_left_x = single_art_row ? top_left_x : bot_left_x_store;

		if (stack != nullptr)
		{
			const std::string count_text = "x" + std::to_string(stack->total_count);
			const float pill_w = std::min(
				std::max(0.0f, top_right_limit - top_left_x),
				std::max(16.0f,
						 measure_ui_text(resources, small_font, count_text, cam_scale).x + 6.0f));
			if (pill_w >= 10.0f)
			{
				const labrador::RectangleF count_box(top_right_limit - pill_w, badge_top_y, pill_w,
													 9.0f);
				queue_badge(count_box, palette.accent, count_text, false,
							contrasting_ink(palette.accent));
				top_right_limit = count_box.x - 1.5f;
			}

			if (layout.draw_tapped)
			{
				const float tap_x = top_left_x;
				const float tap_w = std::min(
					std::max(0.0f, top_right_limit - tap_x),
					std::max(16.0f,
							 measure_ui_text(resources, small_font, "TAP", cam_scale).x + 4.0f));
				if (tap_w >= 12.0f)
				{
					const labrador::RectangleF tap_box(tap_x, badge_top_y, tap_w, 9.0f);
					queue_badge(tap_box, palette.accent, tap_w >= 15.0f ? "TAP" : "T", true,
								contrasting_ink(palette.accent));
					top_left_x = tap_box.x + tap_box.width + 1.5f;
				}
			}

			std::string status_text;
			labrador::Colour status_bg = palette.panel_alt;
			if (stack->attacking_count > 0)
			{
				status_text = "A" + std::to_string(stack->attacking_count);
				if (stack->blocked_count > 0)
				{
					status_text += " B" + std::to_string(stack->blocked_count);
				}
				status_bg = palette.danger;
			}
			else if (stack->blocking_count > 0)
			{
				status_text = "B" + std::to_string(stack->blocking_count);
				status_bg = palette.mana_colors[1];
			}
			else if (stack->total_count > 1 && stack->ready_count < stack->total_count)
			{
				status_text =
					std::to_string(stack->ready_count) + "/" + std::to_string(stack->total_count);
				status_bg = palette.panel;
			}

			if (!status_text.empty())
			{
				const float max_sw = std::max(0.0f, bot_right_limit - bot_left_x);
				const float sw = std::min(
					max_sw,
					std::max(16.0f,
							 measure_ui_text(resources, small_font, status_text, cam_scale).x +
								 5.0f));
				if (sw >= 10.0f)
				{
					const labrador::RectangleF status_box(bot_left_x, badge_bot_y, sw, 9.0f);
					queue_badge(status_box, status_bg, status_text, false,
								contrasting_ink(status_bg));
					bot_left_x = status_box.x + status_box.width + 1.5f;
				}
			}
		}
		else if (perm.tapped)
		{
			const float max_tap_w = std::max(0.0f, top_right_limit - top_left_x);
			const float desired_w =
				std::max(16.0f, measure_ui_text(resources, small_font, "TAP", cam_scale).x + 4.0f);
			const float tap_w = (desired_w <= max_tap_w) ? desired_w : std::min(max_tap_w, 12.0f);
			if (tap_w >= 8.0f)
			{
				const labrador::RectangleF tap_box(top_right_limit - tap_w, badge_top_y, tap_w,
												   9.0f);
				queue_badge(tap_box, palette.accent, tap_w >= 15.0f ? "TAP" : "T", true,
							contrasting_ink(palette.accent));
				top_right_limit = tap_box.x - 1.5f;
			}
		}

		if (foiled && top_right_limit - top_left_x >= 10.0f)
		{
			const labrador::RectangleF foil_box(top_left_x, badge_top_y, 9.0f, 8.5f);
			queue_badge(foil_box, palette.accent, "F", true, contrasting_ink(palette.accent));
			top_left_x = foil_box.x + foil_box.width + 1.5f;
		}

		const int shown_ward = (match != nullptr && catalog != nullptr)
								   ? rules::effective_ward_cost(*match, perm, *catalog)
								   : def.ward_cost;
		if (shown_ward > 0)
		{
			const std::string ward_text = format_ward_label(shown_ward);
			const std::string short_ward = "W" + std::to_string(shown_ward);
			const float desired_ww = std::max(
				28.0f, measure_ui_text(resources, small_font, ward_text, cam_scale).x + 4.0f);
			const float short_ww = std::max(
				14.0f, measure_ui_text(resources, small_font, short_ward, cam_scale).x + 4.0f);
			const float bot_avail = bot_right_limit - bot_left_x;
			const float top_avail = top_right_limit - top_left_x;
			if (bot_avail >= desired_ww)
			{
				const labrador::RectangleF ward_box(bot_right_limit - desired_ww, badge_bot_y,
													desired_ww, 9.0f);
				queue_badge(ward_box, palette.mana_colors[1], ward_text, false,
							contrasting_ink(palette.mana_colors[1]));
				bot_right_limit = ward_box.x - 1.5f;
			}
			else if (bot_avail >= short_ww)
			{
				const labrador::RectangleF ward_box(bot_right_limit - short_ww, badge_bot_y,
													short_ww, 9.0f);
				queue_badge(ward_box, palette.mana_colors[1], short_ward, false,
							contrasting_ink(palette.mana_colors[1]));
				bot_right_limit = ward_box.x - 1.5f;
			}
			else if (!single_art_row && top_avail >= short_ww)
			{
				const labrador::RectangleF ward_box(top_left_x, badge_top_y, short_ww, 9.0f);
				queue_badge(ward_box, palette.mana_colors[1], short_ward, false,
							contrasting_ink(palette.mana_colors[1]));
				top_left_x = ward_box.x + ward_box.width + 1.5f;
			}
			else if (bot_avail >= 10.0f)
			{
				const float ww = std::min(bot_avail, short_ww);
				const labrador::RectangleF ward_box(bot_right_limit - ww, badge_bot_y, ww, 9.0f);
				queue_badge(ward_box, palette.mana_colors[1], short_ward, false,
							contrasting_ink(palette.mana_colors[1]));
				bot_right_limit = ward_box.x - 1.5f;
			}
		}

		int equip_count = 0;
		int aura_count = 0;
		if (precomputed_equip_count >= 0 && precomputed_aura_count >= 0)
		{
			equip_count = precomputed_equip_count;
			aura_count = precomputed_aura_count;
		}
		else if (match != nullptr && catalog != nullptr)
		{
			for (const rules::Permanent& other : match->battlefield)
			{
				if (other.attached_to != perm.instance_id)
				{
					continue;
				}
				const rules::CardDef* odef = catalog->find(other.card_id);
				if (odef == nullptr)
				{
					continue;
				}
				if (odef->type == rules::CardType::artifact && odef->is_equipment)
				{
					++equip_count;
				}
				else if (odef->type == rules::CardType::enchantment && odef->is_aura)
				{
					++aura_count;
				}
			}
		}
		const int total_attached = std::max(attached_count, equip_count + aura_count);
		if (total_attached > 0)
		{
			std::string att_text;
			if (equip_count > 0 && aura_count > 0)
				att_text = "EA" + std::to_string(total_attached);
			else if (equip_count > 0)
				att_text = equip_count > 1 ? ("E" + std::to_string(equip_count)) : "EQ";
			else if (aura_count > 0)
				att_text = aura_count > 1 ? ("A" + std::to_string(aura_count)) : "AU";
			else
				att_text = "+" + std::to_string(total_attached);
			const float max_aw = std::max(0.0f, bot_right_limit - bot_left_x);
			const float aw = std::min(
				max_aw,
				std::max(14.0f,
						 measure_ui_text(resources, small_font, att_text, cam_scale).x + 4.0f));
			if (aw >= 10.0f)
			{
				const labrador::RectangleF att_box(bot_left_x, badge_bot_y, aw, 9.0f);
				const labrador::Colour att_bg =
					equip_count > 0 ? palette.accent : palette.mana_colors[2];
				queue_badge(att_box, att_bg, att_text, false, contrasting_ink(att_bg));
				bot_left_x = att_box.x + att_box.width + 1.5f;
			}
		}

		if (show_act_badge)
		{
			const float act_w =
				std::max(18.0f, measure_ui_text(resources, small_font, "ACT", cam_scale).x + 4.0f);
			const float bottom_avail = bot_right_limit - bot_left_x;
			if (bottom_avail >= act_w)
			{
				const labrador::RectangleF act_box(bot_left_x, badge_bot_y, act_w, 9.0f);
				queue_badge(act_box, palette.accent, "ACT", true, contrasting_ink(palette.accent));
				bot_left_x = act_box.x + act_box.width + 1.5f;
			}
			else if (!single_art_row && top_right_limit - top_left_x >= act_w)
			{
				const labrador::RectangleF act_box(top_left_x, badge_top_y, act_w, 9.0f);
				queue_badge(act_box, palette.accent, "ACT", true, contrasting_ink(palette.accent));
				top_left_x = act_box.x + act_box.width + 1.5f;
			}
			else if (bottom_avail >= 10.0f)
			{
				const labrador::RectangleF act_box(bot_left_x, badge_bot_y, bottom_avail, 9.0f);
				queue_badge(act_box, palette.accent, "A", true, contrasting_ink(palette.accent));
				bot_left_x = act_box.x + act_box.width + 1.5f;
			}
		}

		// Protection indicator (PRO + protected color pips) allocated without collisions.
		if (!eff_prot.empty())
		{
			const labrador::Colour pro_bg(62, 68, 128);
			const float pro_full_w =
				std::max(17.0f, measure_ui_text(resources, small_font, "PRO", cam_scale).x + 3.0f);
			const float bot_avail = bot_right_limit - bot_left_x;
			const float top_avail = top_right_limit - top_left_x;
			std::optional<labrador::RectangleF> pro_box;
			std::string pro_text = "PRO";
			if (bot_avail >= pro_full_w)
			{
				pro_box = labrador::RectangleF(bot_right_limit - pro_full_w, badge_bot_y,
											   pro_full_w, 9.0f);
				bot_right_limit = pro_box->x - 1.5f;
			}
			else if (!single_art_row && top_avail >= pro_full_w)
			{
				pro_box = labrador::RectangleF(top_left_x, badge_top_y, pro_full_w, 9.0f);
				top_left_x = pro_box->x + pro_box->width + 1.5f;
			}
			else if (bot_avail >= 10.0f)
			{
				pro_text = "P";
				const float pw = std::min(bot_avail, 11.0f);
				pro_box = labrador::RectangleF(bot_right_limit - pw, badge_bot_y, pw, 9.0f);
				bot_right_limit = pro_box->x - 1.5f;
			}
			else if (!single_art_row && top_avail >= 10.0f)
			{
				pro_text = "P";
				const float pw = std::min(top_avail, 11.0f);
				pro_box = labrador::RectangleF(top_left_x, badge_top_y, pw, 9.0f);
				top_left_x = pro_box->x + pro_box->width + 1.5f;
			}
			if (pro_box.has_value())
			{
				queue_badge(*pro_box, pro_bg, pro_text, true, labrador::Colour::white);
				draw_protection_color_dots(list, *pro_box, eff_prot, palette);
			}
		}

		// Compute P/T & damage boxes early so overflow v4.0 counter chips can sit cleanly beside
		// them.
		const int shown_counters =
			(stack != nullptr) ? stack->max_plus_counters : perm.plus_one_counters;
		const int eff_p = (match != nullptr && catalog != nullptr)
							  ? rules::effective_power(*match, perm, *catalog)
							  : rules::effective_power(perm, def);
		const int eff_t = (match != nullptr && catalog != nullptr)
							  ? rules::effective_toughness(*match, perm, *catalog)
							  : rules::effective_toughness(perm, def);
		const bool buffed = (shown_counters > 0 || perm.temp_power > 0 || perm.temp_toughness > 0 ||
							 eff_p > def.power || eff_t > def.toughness);
		const int shown_damage = (stack != nullptr) ? stack->max_damage : perm.damage;
		const bool hurt = (shown_damage > 0 || perm.minus_one_counters > 0 ||
						   perm.temp_toughness < 0 || eff_t < def.toughness);
		const labrador::Colour pt_bg =
			hurt ? palette.danger : (buffed ? palette.success : palette.panel_alt);
		std::string pt_text = std::to_string(eff_p) + "/" + std::to_string(eff_t);
		if (stack != nullptr && stack->has_mixed_stats && shown_counters == 0)
		{
			pt_text += "*";
		}
		const float pt_w = std::min(
			std::max(0.0f, tile_rect.width - 6.0f),
			std::max(23.0f, measure_ui_text(resources, small_font, pt_text, cam_scale).x + 6.0f));
		const labrador::RectangleF pt_box(tile_rect.x + tile_rect.width - 3.0f - pt_w, layout.pt_y,
										  pt_w, layout.pt_h);

		float bottom_ctr_x = tile_rect.x + 3.0f;
		if (shown_damage > 0)
		{
			const std::string dmg_text = "-" + std::to_string(shown_damage);
			const float max_dmg_w = std::max(0.0f, pt_box.x - 1.5f - bottom_ctr_x);
			if (max_dmg_w >= 10.0f)
			{
				const float measured_w =
					measure_ui_text(resources, small_font, dmg_text, cam_scale).x + 4.0f;
				const float dmg_w = std::min(max_dmg_w, std::max(14.0f, measured_w));
				const labrador::RectangleF dmg_box(bottom_ctr_x, layout.pt_y, dmg_w, layout.pt_h);
				queue_badge(dmg_box, palette.danger, dmg_text, false, labrador::Colour::white);
				bottom_ctr_x = dmg_box.x + dmg_box.width + 1.5f;
			}
		}

		// Collect compact v4.0 counter chips: +1/+1, -1/-1, SHD, STN, CHG.
		struct CounterChip
		{
			std::string label;
			std::string compact;
			labrador::Colour bg;
		};
		std::array<CounterChip, 5> chips{};
		std::size_t chip_count = 0;
		if (shown_counters > 0)
		{
			std::string counter_text = "+" + std::to_string(shown_counters);
			if (stack != nullptr && stack->has_mixed_stats)
			{
				counter_text += "*";
			}
			chips[chip_count++] = CounterChip{counter_text, counter_text, palette.accent};
		}
		if (perm.minus_one_counters > 0)
		{
			const std::string m_short = "-" + std::to_string(perm.minus_one_counters);
			const std::string m_full = m_short + "/" + m_short;
			chips[chip_count++] = CounterChip{m_full, m_short, labrador::Colour(134, 42, 86)};
		}
		if (perm.shield_counters > 0)
		{
			const std::string s_lbl =
				perm.shield_counters > 1 ? ("SH" + std::to_string(perm.shield_counters)) : "SHD";
			chips[chip_count++] = CounterChip{s_lbl, "S" + std::to_string(perm.shield_counters),
											  labrador::Colour(74, 198, 224)};
		}
		if (perm.stun_counters > 0)
		{
			const std::string st_lbl =
				perm.stun_counters > 1 ? ("ST" + std::to_string(perm.stun_counters)) : "STN";
			chips[chip_count++] = CounterChip{st_lbl, "I" + std::to_string(perm.stun_counters),
											  labrador::Colour(114, 146, 228)};
		}
		if (perm.charge_counters > 0)
		{
			const std::string ch_lbl =
				perm.charge_counters > 1 ? ("C" + std::to_string(perm.charge_counters)) : "CHG";
			chips[chip_count++] = CounterChip{ch_lbl, ch_lbl, labrador::Colour(226, 152, 52)};
		}

		// Plan counter chips right-to-left on layout.mid_row_y, reserving room for keyword glyphs.
		const float ctr_right_origin = tile_rect.x + tile_rect.width - 3.0f;
		float ctr_right = ctr_right_origin;
		const float row_left = tile_rect.x + 3.0f;
		const float kw_reserve =
			eff_kw.empty() ? 0.0f
						   : std::min(22.0f, std::max(10.0f, (tile_rect.width - 6.0f) * 0.38f));
		const float ctr_min_x = row_left + kw_reserve;
		constexpr float mid_row_h = 9.0f;
		struct PlannedRowChip
		{
			labrador::RectangleF box{};
			std::string text{};
			labrador::Colour bg{};
		};
		std::array<PlannedRowChip, 5> row1_plan{};
		std::size_t row1_count = 0;
		std::size_t overflow_start = chip_count;
		for (std::size_t i = 0; i < chip_count; ++i)
		{
			const float full_w = std::max(
				15.0f, measure_ui_text(resources, small_font, chips[i].label, cam_scale).x + 4.0f);
			const float short_w = std::max(
				12.0f,
				measure_ui_text(resources, small_font, chips[i].compact, cam_scale).x + 3.0f);
			const float avail = ctr_right - ctr_min_x;
			const bool use_full = (full_w <= avail);
			const float chip_w = use_full ? full_w : short_w;
			if (chip_w <= avail)
			{
				const labrador::RectangleF box(ctr_right - chip_w, layout.mid_row_y, chip_w,
											   mid_row_h);
				row1_plan[row1_count++] = PlannedRowChip{
					box,
					use_full ? chips[i].label : chips[i].compact,
					chips[i].bg,
				};
				ctr_right = box.x - 1.5f;
			}
			else
			{
				overflow_start = i;
				break;
			}
		}

		// If counters spill over and the bottom row has no room (e.g., 5-slot damaged tile),
		// replace trailing row-1 chip(s) as needed with a "+N" badge so none are dropped silently.
		const float pt_row_right_limit = pt_box.x - 1.5f;
		const bool bottom_can_spill = (pt_row_right_limit - bottom_ctr_x) >= 10.0f;
		if (overflow_start < chip_count && !bottom_can_spill)
		{
			while (true)
			{
				const std::size_t rem = chip_count - row1_count;
				const std::string more_lbl = "+" + std::to_string(rem);
				const float more_w = std::max(
					11.0f, measure_ui_text(resources, small_font, more_lbl, cam_scale).x + 3.0f);
				const float avail_kw = ctr_right - ctr_min_x;
				const float avail_all = ctr_right - row_left;
				if (more_w <= avail_kw || (row1_count == 0u && more_w <= avail_all))
				{
					const labrador::RectangleF more_box(ctr_right - more_w, layout.mid_row_y,
														more_w, mid_row_h);
					row1_plan[row1_count++] = PlannedRowChip{more_box, more_lbl, palette.border};
					ctr_right = more_box.x - 1.5f;
					break;
				}
				if (row1_count == 0u)
				{
					const float clamped_w = std::min(avail_all, more_w);
					if (clamped_w >= 9.0f)
					{
						const labrador::RectangleF more_box(ctr_right - clamped_w, layout.mid_row_y,
															clamped_w, mid_row_h);
						row1_plan[row1_count++] =
							PlannedRowChip{more_box, more_lbl, palette.border};
						ctr_right = more_box.x - 1.5f;
					}
					break;
				}
				--row1_count;
				ctr_right = (row1_count == 0u) ? ctr_right_origin
											   : (row1_plan[row1_count - 1u].box.x - 1.5f);
			}
			overflow_start = chip_count;
		}

		for (std::size_t i = 0; i < row1_count; ++i)
		{
			queue_badge(row1_plan[i].box, row1_plan[i].bg, std::move(row1_plan[i].text), false,
						contrasting_ink(row1_plan[i].bg));
		}

		// Spill remaining counter chips cleanly onto the bottom row left of P/T.
		for (std::size_t i = overflow_start; i < chip_count; ++i)
		{
			const float avail = pt_row_right_limit - bottom_ctr_x;
			if (avail < 10.0f)
			{
				break;
			}
			const std::size_t rem = chip_count - i;
			const float full_w = std::max(
				14.0f, measure_ui_text(resources, small_font, chips[i].label, cam_scale).x + 4.0f);
			const float short_w = std::max(
				10.0f,
				measure_ui_text(resources, small_font, chips[i].compact, cam_scale).x + 3.0f);
			const bool needs_more_slot = (rem > 1u && avail < short_w + 13.0f);
			if (needs_more_slot)
			{
				const std::string more_lbl = "+" + std::to_string(rem);
				const float more_w = std::min(
					avail,
					std::max(11.0f,
							 measure_ui_text(resources, small_font, more_lbl, cam_scale).x + 3.0f));
				const labrador::RectangleF more_box(bottom_ctr_x, layout.pt_y, more_w, layout.pt_h);
				queue_badge(more_box, palette.border, more_lbl, false,
							contrasting_ink(palette.border));
				break;
			}
			const float reserve_next = (rem > 1u) ? 13.0f : 0.0f;
			if (full_w + reserve_next <= avail)
			{
				const labrador::RectangleF box(bottom_ctr_x, layout.pt_y, full_w, layout.pt_h);
				queue_badge(box, chips[i].bg, chips[i].label, false, contrasting_ink(chips[i].bg));
				bottom_ctr_x = box.x + box.width + 1.5f;
			}
			else if (short_w <= avail)
			{
				const labrador::RectangleF box(bottom_ctr_x, layout.pt_y, short_w, layout.pt_h);
				queue_badge(box, chips[i].bg, chips[i].compact, false,
							contrasting_ink(chips[i].bg));
				bottom_ctr_x = box.x + box.width + 1.5f;
			}
			else
			{
				const std::string more_lbl = "+" + std::to_string(rem);
				const float more_w = std::min(
					avail,
					std::max(10.0f,
							 measure_ui_text(resources, small_font, more_lbl, cam_scale).x + 3.0f));
				const labrador::RectangleF more_box(bottom_ctr_x, layout.pt_y, more_w, layout.pt_h);
				queue_badge(more_box, palette.border, more_lbl, false,
							contrasting_ink(palette.border));
				break;
			}
		}

		draw_keyword_badges(list, resources, small_font, row_left, layout.mid_row_y, eff_kw,
							palette, std::max(0.0f, ctr_right - row_left), true, &deferred_text,
							perm.keyword_counters);

		if (colorblind_mode())
		{
			draw_panel(list, pt_box, labrador::Colour(248, 246, 240), pt_bg, 1.0f);
		}
		else
		{
			list.draw_rect(pt_box, pt_bg);
		}
		const float max_caret_up = std::max(1.5f, layout.pt_y - (layout.mid_row_y + mid_row_h));
		draw_pt_state_carets(list, pt_box, buffed, hurt, max_caret_up);
		deferred_text.push_back(DeferredUiText{small_font, pt_text, labrador::Vector2F::zero,
											   pt_box, contrasting_ink(pt_bg), true});
	}

	struct HandCardTileLayout
	{
		labrador::RectangleF art_rect;
		CardFrameDescriptor frame_desc;
		labrador::Colour accent;
	};

	HandCardTileLayout draw_hand_card_tile_backdrop(labrador::DrawList& list,
													const labrador::RenderResources& resources,
													const labrador::RectangleF& rect,
													const rules::CardDef& def,
													const PaletteColours& palette, bool playable,
													bool selected)
	{
		HandCardTileLayout out;
		out.frame_desc = build_card_frame_descriptor(def, palette);
		out.accent = card_accent_colour(def, palette);
		const labrador::Colour border =
			selected ? palette.accent : (playable ? palette.success : palette.border);

		draw_card_frame_panel(list, resources, rect, def, CardFrameStyle::hand_tile, border,
							  selected ? palette.panel_alt : palette.panel, selected ? 2.0f : 1.5f);

		const labrador::RectangleF header_rect(rect.x + 2.0f, rect.y + 2.0f, rect.width - 4.0f,
											   13.0f);
		draw_split_header_bar(list, header_rect, out.frame_desc, palette, false);

		out.art_rect =
			labrador::RectangleF(rect.x + 3.0f, rect.y + 28.0f, rect.width - 6.0f, 24.0f);
		list.draw_rect(out.art_rect, palette.bg);
		return out;
	}

	bool draw_hand_card_tile_art(labrador::DrawList& list,
								 const labrador::RenderResources& resources,
								 const rules::CardDef& def, const HandCardTileLayout& layout,
								 const PackAssets* assets)
	{
		return assets != nullptr &&
			   assets->draw_card_art(list, resources, card_art_key(def), layout.art_rect);
	}

	void draw_hand_card_tile_overlays(labrador::DrawList& list,
									  const labrador::RenderResources& resources,
									  labrador::FontHandle small_font,
									  const labrador::RectangleF& rect,
									  const HandCardTileLayout& layout, bool drew_art,
									  const rules::CardDef& def, const PaletteColours& palette,
									  bool playable, bool foiled, float anim_time,
									  bool reduce_motion, const labrador::Vector2F& tilt,
									  std::vector<DeferredUiText>& deferred_text)
	{
		const float cam_scale = list.camera().scale;
		const labrador::Colour dark(8, 10, 14);
		const labrador::RectangleF& art_rect = layout.art_rect;

		if (!drew_art)
		{
			list.draw_rect(
				labrador::RectangleF(rect.x + 8.0f, rect.y + 33.0f, rect.width - 16.0f, 14.0f),
				layout.accent.premultiplied(0.55f));
		}

		draw_frame_type_grammar(list, rect, layout.frame_desc, CardFrameStyle::hand_tile, nullptr,
								def, palette);

		if (def.back_face.has_value())
		{
			draw_multiface_pip(list,
							   labrador::RectangleF(art_rect.x + 1.5f, art_rect.y + 1.5f, 11.0f,
													7.0f),
							   palette, false);
		}

		if (foiled)
		{
			draw_foil_shimmer(list, rect, anim_time, reduce_motion, tilt);
		}

		const float mana_max_w = std::max(0.0f, rect.width - 6.0f);
		if (def.type != rules::CardType::land)
		{
			draw_mana_cost(list, resources, small_font, rect.x + rect.width - 3.0f, rect.y + 8.5f,
						   def.cost, palette, 4.0f, mana_max_w, def.has_x_cost, &deferred_text);
		}
		else
		{
			draw_land_mana_pips(list, resources, small_font, rect.x + rect.width - 3.0f,
								rect.y + 8.5f, rules::card_mana_colors(def), palette, 4.2f,
								mana_max_w, &deferred_text);
		}

		deferred_text.push_back(DeferredUiText{
			small_font,
			truncate_text(resources, small_font, def.name, rect.width - 6.0f, cam_scale),
			labrador::Vector2F(std::floor(rect.x + 3.0f), std::floor(rect.y + 17.0f)),
			{},
			palette.text,
			false,
		});

		const labrador::Colour rar_colour = rarity_colour(def.rarity, palette);
		const labrador::Vector2F gem_center(art_rect.x + art_rect.width - 5.5f,
											art_rect.y + art_rect.height - 5.5f);
		draw_rarity_gem(list, gem_center, 3.0f, rar_colour, def.rarity);
		if (colorblind_mode() && !def.is_token)
		{
			const labrador::RectangleF rar_tag(gem_center.x - 12.5f, gem_center.y - 4.0f, 8.0f,
											   8.0f);
			list.draw_rect(rar_tag, dark.premultiplied(0.85f));
			deferred_text.push_back(DeferredUiText{small_font, rarity_short_label(def.rarity),
												   labrador::Vector2F::zero, rar_tag, rar_colour,
												   true});
		}

		if (foiled)
		{
			const float reserve_right = (colorblind_mode() && !def.is_token) ? 21.0f : 13.0f;
			const float max_foil_w = std::max(0.0f, art_rect.width - reserve_right);
			if (max_foil_w >= 9.0f)
			{
				const float full_w =
					measure_ui_text(resources, small_font, "FOIL", cam_scale).x + 4.0f;
				const bool use_full = (full_w <= max_foil_w);
				const char* foil_lbl = use_full ? "FOIL" : "F";
				const float fw = use_full ? full_w : std::min(max_foil_w, 9.0f);
				const labrador::RectangleF foil_box(art_rect.x + 1.0f,
													art_rect.y + art_rect.height - 9.5f, fw, 9.0f);
				draw_panel(list, foil_box, dark, palette.accent, 1.0f);
				deferred_text.push_back(DeferredUiText{small_font, foil_lbl,
													   labrador::Vector2F::zero, foil_box,
													   contrasting_ink(palette.accent), true});
			}
		}

		const labrador::RectangleF pill(rect.x + 3.0f, rect.y + rect.height - 15.0f,
										rect.width - 6.0f, 12.0f);

		const char* trg_label = trigger_badge_label(def);
		const std::string ward_label = format_ward_label(def.ward_cost);
		const std::string hand_v3_label = format_hand_v3_label(def);
		const bool has_kw = (def.type == rules::CardType::creature && !def.keywords.empty());
		const bool has_ward = !ward_label.empty();
		const bool has_v3 = !hand_v3_label.empty();
		const bool show_trg = (trg_label != nullptr &&
							   !is_redundant_hand_trigger_badge(def, trg_label, hand_v3_label));

		const float row1_y = rect.y + 54.0f;
		const float row2_y = rect.y + 65.0f;
		const bool has_two_rows = (pill.y - 1.0f - row1_y) >= 20.0f;
		const float inner_w = std::max(0.0f, rect.width - 6.0f);

		auto draw_trg_pill = [&](float x, float y, float w)
		{
			const labrador::RectangleF trg_box(x, y, w, 9.0f);
			if (colorblind_mode())
			{
				draw_panel(list, trg_box, dark, palette.accent, 1.0f);
			}
			else
			{
				list.draw_rect(trg_box, palette.accent);
			}
			deferred_text.push_back(DeferredUiText{small_font, trg_label, labrador::Vector2F::zero,
												   trg_box, contrasting_ink(palette.accent), true});
		};

		auto draw_secondary_row = [&](float y)
		{
			if (has_ward && has_v3)
			{
				const std::string short_ward = "W" + std::to_string(def.ward_cost);
				const float ww = std::min(
					inner_w,
					std::max(14.0f,
							 measure_ui_text(resources, small_font, short_ward, cam_scale).x +
								 4.0f));
				const labrador::RectangleF ward_box(rect.x + 3.0f, y, ww, 9.0f);
				if (colorblind_mode())
				{
					draw_panel(list, ward_box, dark, palette.mana_colors[1], 1.0f);
				}
				else
				{
					list.draw_rect(ward_box, palette.mana_colors[1]);
				}
				deferred_text.push_back(
					DeferredUiText{small_font, short_ward, labrador::Vector2F::zero, ward_box,
								   contrasting_ink(palette.mana_colors[1]), true});
				const float v3_x = ward_box.x + ward_box.width + 2.0f;
				const float v3_w = std::max(0.0f, (rect.x + rect.width - 3.0f) - v3_x);
				if (v3_w >= 8.0f)
				{
					deferred_text.push_back(DeferredUiText{
						small_font,
						truncate_text(resources, small_font, hand_v3_label, v3_w, cam_scale),
						labrador::Vector2F::zero,
						labrador::RectangleF(v3_x, y, v3_w, 9.5f),
						palette.accent,
						true,
					});
				}
			}
			else if (has_ward)
			{
				deferred_text.push_back(DeferredUiText{
					small_font,
					truncate_text(resources, small_font, ward_label, rect.width - 4.0f, cam_scale),
					labrador::Vector2F::zero,
					labrador::RectangleF(rect.x + 2.0f, y, rect.width - 4.0f, 10.0f),
					palette.mana_colors[1],
					true,
				});
			}
			else if (has_v3)
			{
				deferred_text.push_back(DeferredUiText{
					small_font,
					truncate_text(resources, small_font, hand_v3_label, rect.width - 4.0f,
								  cam_scale),
					labrador::Vector2F::zero,
					labrador::RectangleF(rect.x + 2.0f, y, rect.width - 4.0f, 10.0f),
					palette.accent,
					true,
				});
			}
		};

		if (has_kw)
		{
			const float tag_w =
				show_trg
					? std::min(
						  inner_w,
						  std::max(18.0f,
								   measure_ui_text(resources, small_font, trg_label, cam_scale).x +
									   4.0f))
					: 0.0f;
			const bool has_secondary = has_ward || has_v3;
			const bool trg_inline =
				show_trg && (!has_two_rows || has_secondary || (inner_w - tag_w - 1.5f) >= 24.0f);
			const float kw_max_w = trg_inline ? std::max(0.0f, inner_w - tag_w - 1.5f) : inner_w;
			draw_keyword_badges(list, resources, small_font, rect.x + 3.0f, row1_y, def.keywords,
								palette, kw_max_w, true, &deferred_text);
			if (trg_inline)
			{
				draw_trg_pill(rect.x + rect.width - 3.0f - tag_w, row1_y, tag_w);
			}
			else if (show_trg)
			{
				draw_trg_pill(std::floor(rect.x + (rect.width - tag_w) * 0.5f), row2_y, tag_w);
			}
			if (has_secondary && has_two_rows)
			{
				draw_secondary_row(row2_y);
			}
		}
		else if (has_ward || has_v3)
		{
			draw_secondary_row(row1_y);
			if (show_trg && has_two_rows)
			{
				const float tag_w = std::min(
					inner_w,
					std::max(18.0f, measure_ui_text(resources, small_font, trg_label, cam_scale).x +
										4.0f));
				draw_trg_pill(std::floor(rect.x + (rect.width - tag_w) * 0.5f), row2_y, tag_w);
			}
		}
		else if (show_trg)
		{
			const float tag_w = std::min(
				inner_w,
				std::max(18.0f,
						 measure_ui_text(resources, small_font, trg_label, cam_scale).x + 4.0f));
			draw_trg_pill(std::floor(rect.x + (rect.width - tag_w) * 0.5f), row1_y + 1.0f, tag_w);
		}
		else
		{
			deferred_text.push_back(DeferredUiText{
				small_font,
				truncate_text(resources, small_font, short_effect_hint(def), rect.width - 4.0f,
							  cam_scale),
				labrador::Vector2F::zero,
				labrador::RectangleF(rect.x + 2.0f, row1_y, rect.width - 4.0f, 12.0f),
				palette.text_muted,
				true,
			});
		}

		// Use an opaque interior fill so colorblind border colours cannot bleed through.
		const labrador::Colour pill_fill =
			playable ? dim_colour(palette.success, palette.bg, 0.28f) : palette.bg;
		if (colorblind_mode())
		{
			draw_panel(list, pill,
					   def.type == rules::CardType::land
						   ? layout.accent
						   : (playable ? palette.success : palette.text),
					   pill_fill, 1.0f);
		}
		else
		{
			list.draw_rect(pill, pill_fill);
		}
		deferred_text.push_back(DeferredUiText{
			small_font,
			truncate_text(resources, small_font, short_type_tag(def),
						  std::max(0.0f, pill.width - 2.0f), cam_scale),
			labrador::Vector2F::zero,
			pill,
			playable ? contrasting_ink(pill_fill) : palette.text_muted,
			true,
		});
	}

	void draw_compact_creature_tile_impl(
		labrador::DrawList& list, const labrador::RenderResources& resources,
		labrador::FontHandle small_font, const labrador::RectangleF& rect,
		const rules::Permanent& perm, const rules::CardDef& def, const PaletteColours& palette,
		TileHighlight highlight, float flash_alpha, const PackAssets* assets,
		const TokenStackVisual* stack, const rules::MatchState* match,
		const rules::CardCatalog* catalog, int attached_count, bool show_act_badge, bool foiled,
		float anim_time, bool reduce_motion, const labrador::Vector2F& tilt,
		std::vector<DeferredUiText>& deferred_text, int precomputed_equip_count,
		int precomputed_aura_count)
	{
		rules::CardDef transformed_def;
		const rules::CardDef* eff_def = &def;
		if (perm.transformed && def.back_face.has_value())
		{
			transformed_def = rules::make_face_card_def(def, *def.back_face);
			eff_def = &transformed_def;
		}
		const CompactCreatureTileLayout layout = draw_compact_creature_tile_backdrop(
			list, resources, rect, perm, *eff_def, palette, highlight, stack);
		const bool drew_art =
			draw_compact_creature_tile_art(list, resources, *eff_def, layout, assets);
		deferred_text.clear();
		draw_compact_creature_tile_overlays(
			list, resources, small_font, layout, drew_art, perm, *eff_def, palette, highlight,
			stack, match, catalog, attached_count, show_act_badge, foiled, anim_time, reduce_motion,
			tilt, deferred_text, precomputed_equip_count, precomputed_aura_count);
		flush_deferred_ui_text(list, resources, deferred_text);
		if (flash_alpha > 0.01f)
		{
			list.draw_rect(layout.tile_rect, labrador::Colour::white.premultiplied(flash_alpha));
		}
	}

	struct AttachmentTally
	{
		int perm_id = 0;
		int equip_count = 0;
		int aura_count = 0;
	};
} // namespace

void draw_compact_creature_tile(labrador::DrawList& list,
								const labrador::RenderResources& resources,
								labrador::FontHandle small_font, const labrador::RectangleF& rect,
								const rules::Permanent& perm, const rules::CardDef& def,
								const PaletteColours& palette, TileHighlight highlight,
								float flash_alpha, const PackAssets* assets,
								const TokenStackVisual* stack, const rules::MatchState* match,
								const rules::CardCatalog* catalog, int attached_count,
								bool show_act_badge, bool foiled, float anim_time,
								bool reduce_motion, const labrador::Vector2F& tilt)
{
	std::vector<DeferredUiText> deferred_text;
	deferred_text.reserve(12);
	draw_compact_creature_tile_impl(list, resources, small_font, rect, perm, def, palette,
									highlight, flash_alpha, assets, stack, match, catalog,
									attached_count, show_act_badge, foiled, anim_time,
									reduce_motion, tilt, deferred_text, -1, -1);
}

void draw_compact_creature_tiles_batched(
	labrador::DrawList& list, const labrador::RenderResources& resources,
	labrador::FontHandle small_font, std::span<const CompactCreatureTileItem> items,
	const PaletteColours& palette, const PackAssets* assets, const rules::MatchState* match,
	const rules::CardCatalog* catalog, float anim_time, bool reduce_motion,
	std::vector<DeferredUiText>* external_text, const labrador::Vector2F& tilt)
{
	std::vector<std::size_t> valid;
	valid.reserve(items.size());
	bool needs_tally = false;
	for (std::size_t i = 0; i < items.size(); ++i)
	{
		if (items[i].perm != nullptr && items[i].def != nullptr)
		{
			valid.push_back(i);
			if (items[i].equip_count < 0 || items[i].aura_count < 0)
			{
				needs_tally = true;
			}
		}
	}
	if (valid.empty())
	{
		return;
	}

	// Precompute equipment/aura counts in a single O(B) pass over the battlefield
	// whenever any non-stacked item lacks caller-supplied counts.
	std::vector<AttachmentTally> tallies;
	const bool have_tally = (needs_tally && match != nullptr && catalog != nullptr);
	if (have_tally)
	{
		for (const rules::Permanent& other : match->battlefield)
		{
			if (other.attached_to == 0)
			{
				continue;
			}
			const rules::CardDef* odef = catalog->find(other.card_id);
			if (odef == nullptr)
			{
				continue;
			}
			const bool is_eq = (odef->type == rules::CardType::artifact && odef->is_equipment);
			const bool is_au = (odef->type == rules::CardType::enchantment && odef->is_aura);
			if (!is_eq && !is_au)
			{
				continue;
			}
			AttachmentTally* found = nullptr;
			for (AttachmentTally& entry : tallies)
			{
				if (entry.perm_id == other.attached_to)
				{
					found = &entry;
					break;
				}
			}
			if (found == nullptr)
			{
				tallies.push_back(AttachmentTally{other.attached_to, 0, 0});
				found = &tallies.back();
			}
			if (is_eq)
				++found->equip_count;
			if (is_au)
				++found->aura_count;
		}
	}

	auto resolve_attach_counts =
		[&](const CompactCreatureTileItem& item, int& eq_out, int& au_out) noexcept
	{
		if (item.equip_count >= 0 && item.aura_count >= 0)
		{
			eq_out = item.equip_count;
			au_out = item.aura_count;
			return;
		}
		if (have_tally)
		{
			eq_out = 0;
			au_out = 0;
			for (const AttachmentTally& entry : tallies)
			{
				if (entry.perm_id == item.perm->instance_id)
				{
					eq_out = entry.equip_count;
					au_out = entry.aura_count;
					return;
				}
			}
			return;
		}
		eq_out = -1;
		au_out = -1;
	};

	auto effective_tilt =
		[&tilt](const labrador::Vector2F& item_tilt) noexcept -> labrador::Vector2F
	{ return (item_tilt.x != 0.0f || item_tilt.y != 0.0f) ? item_tilt : tilt; };

	bool has_overlap = false;
	for (std::size_t i = 0; i < valid.size() && !has_overlap; ++i)
	{
		for (std::size_t j = i + 1; j < valid.size(); ++j)
		{
			if (rects_overlap(items[valid[i]].rect, items[valid[j]].rect))
			{
				has_overlap = true;
				break;
			}
		}
	}
	if (has_overlap)
	{
		if (external_text != nullptr && !external_text->empty())
		{
			flush_deferred_ui_text(list, resources, *external_text);
			external_text->clear();
		}
		std::vector<DeferredUiText> painter_text;
		painter_text.reserve(12);
		for (const std::size_t idx : valid)
		{
			const CompactCreatureTileItem& item = items[idx];
			int eq_cnt = -1;
			int au_cnt = -1;
			resolve_attach_counts(item, eq_cnt, au_cnt);
			draw_compact_creature_tile_impl(
				list, resources, small_font, item.rect, *item.perm, *item.def, palette,
				item.highlight, item.flash_alpha, assets, item.stack, match, catalog,
				item.attached_count, item.show_act_badge, item.foiled, anim_time, reduce_motion,
				effective_tilt(item.tilt), painter_text, eq_cnt, au_cnt);
		}
		return;
	}

	std::vector<rules::CardDef> transformed_defs;
	std::vector<const rules::CardDef*> effective_defs;
	effective_defs.reserve(valid.size());
	for (const std::size_t idx : valid)
	{
		const CompactCreatureTileItem& item = items[idx];
		if (item.perm->transformed && item.def->back_face.has_value())
		{
			transformed_defs.push_back(rules::make_face_card_def(*item.def, *item.def->back_face));
			effective_defs.push_back(nullptr);
		}
		else
		{
			effective_defs.push_back(item.def);
		}
	}
	if (!transformed_defs.empty())
	{
		std::size_t t_idx = 0;
		for (std::size_t i = 0; i < valid.size(); ++i)
		{
			if (effective_defs[i] == nullptr)
			{
				effective_defs[i] = &transformed_defs[t_idx++];
			}
		}
	}

	std::vector<CompactCreatureTileLayout> layouts;
	layouts.reserve(valid.size());
	// Pass 1: backdrop/frame/header/art-bg quads (single white-texture batch).
	for (std::size_t i = 0; i < valid.size(); ++i)
	{
		const CompactCreatureTileItem& item = items[valid[i]];
		layouts.push_back(draw_compact_creature_tile_backdrop(list, resources, item.rect,
															  *item.perm, *effective_defs[i],
															  palette, item.highlight, item.stack));
	}

	// Pass 2: card art sprites (single card-art atlas batch).
	std::vector<bool> drew_art;
	drew_art.reserve(valid.size());
	for (std::size_t i = 0; i < valid.size(); ++i)
	{
		drew_art.push_back(draw_compact_creature_tile_art(list, resources, *effective_defs[i],
														  layouts[i], assets));
	}

	// Pass 3: overlay shapes, foil shimmer, badges & micro-glyphs (single white-texture batch).
	std::vector<DeferredUiText> local_text;
	std::vector<DeferredUiText>* text_sink =
		(external_text != nullptr) ? external_text : &local_text;
	if (external_text == nullptr)
	{
		local_text.reserve(valid.size() * 10);
	}
	for (std::size_t i = 0; i < valid.size(); ++i)
	{
		const CompactCreatureTileItem& item = items[valid[i]];
		int eq_cnt = -1;
		int au_cnt = -1;
		resolve_attach_counts(item, eq_cnt, au_cnt);
		draw_compact_creature_tile_overlays(
			list, resources, small_font, layouts[i], drew_art[i], *item.perm, *effective_defs[i],
			palette, item.highlight, item.stack, match, catalog, item.attached_count,
			item.show_act_badge, item.foiled, anim_time, reduce_motion, effective_tilt(item.tilt),
			*text_sink, eq_cnt, au_cnt);
	}

	bool has_flash = false;
	for (std::size_t i = 0; i < valid.size(); ++i)
	{
		if (items[valid[i]].flash_alpha > 0.01f)
		{
			has_flash = true;
			break;
		}
	}

	// Pass 4: all tile labels together (single font atlas batch).
	if (external_text == nullptr)
	{
		flush_deferred_ui_text(list, resources, local_text);
	}
	else if (has_flash && !external_text->empty())
	{
		// Flush queued text before Pass 5 so hit flashes render over tile labels.
		flush_deferred_ui_text(list, resources, *external_text);
		external_text->clear();
	}

	// Pass 5: optional hit flashes.
	if (has_flash)
	{
		for (std::size_t i = 0; i < valid.size(); ++i)
		{
			const float flash_alpha = items[valid[i]].flash_alpha;
			if (flash_alpha > 0.01f)
			{
				list.draw_rect(layouts[i].tile_rect,
							   labrador::Colour::white.premultiplied(flash_alpha));
			}
		}
	}
}

void draw_hand_card_tile(labrador::DrawList& list, const labrador::RenderResources& resources,
						 labrador::FontHandle small_font, const labrador::RectangleF& rect,
						 const rules::CardDef& def, const PaletteColours& palette, bool playable,
						 bool selected, const PackAssets* assets, bool foiled, float anim_time,
						 bool reduce_motion, const labrador::Vector2F& tilt)
{
	const HandCardTileLayout layout =
		draw_hand_card_tile_backdrop(list, resources, rect, def, palette, playable, selected);
	const bool drew_art = draw_hand_card_tile_art(list, resources, def, layout, assets);
	std::vector<DeferredUiText> deferred_text;
	deferred_text.reserve(14);
	draw_hand_card_tile_overlays(list, resources, small_font, rect, layout, drew_art, def, palette,
								 playable, foiled, anim_time, reduce_motion, tilt, deferred_text);
	flush_deferred_ui_text(list, resources, deferred_text);
}

void draw_hand_card_tiles_batched(labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  labrador::FontHandle small_font,
								  std::span<const HandCardTileItem> items,
								  const PaletteColours& palette, const PackAssets* assets,
								  float anim_time, bool reduce_motion,
								  const labrador::Vector2F& tilt)
{
	std::vector<std::size_t> unselected;
	std::vector<std::size_t> selected;
	unselected.reserve(items.size());
	for (std::size_t i = 0; i < items.size(); ++i)
	{
		if (items[i].def == nullptr)
		{
			continue;
		}
		if (items[i].selected)
		{
			selected.push_back(i);
		}
		else
		{
			unselected.push_back(i);
		}
	}

	if (unselected.empty() && selected.empty())
	{
		return;
	}

	auto effective_tilt =
		[&tilt](const labrador::Vector2F& item_tilt) noexcept -> labrador::Vector2F
	{ return (item_tilt.x != 0.0f || item_tilt.y != 0.0f) ? item_tilt : tilt; };

	// Shared scratch buffers avoid per-card heap allocations across runs and groups.
	std::vector<std::size_t> run;
	std::vector<HandCardTileLayout> layouts;
	std::vector<bool> drew_art;
	std::vector<DeferredUiText> deferred_text;
	run.reserve(items.size());
	layouts.reserve(items.size());
	drew_art.reserve(items.size());
	deferred_text.reserve(items.size() * 12);

	auto flush_run = [&]()
	{
		if (run.empty())
		{
			return;
		}
		deferred_text.clear();
		if (run.size() == 1u)
		{
			const HandCardTileItem& item = items[run[0]];
			const HandCardTileLayout layout = draw_hand_card_tile_backdrop(
				list, resources, item.rect, *item.def, palette, item.playable, item.selected);
			const bool did_draw_art =
				draw_hand_card_tile_art(list, resources, *item.def, layout, assets);
			draw_hand_card_tile_overlays(list, resources, small_font, item.rect, layout,
										 did_draw_art, *item.def, palette, item.playable,
										 item.foiled, anim_time, reduce_motion,
										 effective_tilt(item.tilt), deferred_text);
			flush_deferred_ui_text(list, resources, deferred_text);
			run.clear();
			return;
		}

		layouts.clear();
		// Pass 1: backdrop/frame/header/art-bg quads (single white-texture batch).
		for (const std::size_t idx : run)
		{
			const HandCardTileItem& item = items[idx];
			layouts.push_back(draw_hand_card_tile_backdrop(list, resources, item.rect, *item.def,
														   palette, item.playable, item.selected));
		}

		// Pass 2: card art sprites (single card-art atlas batch).
		drew_art.clear();
		for (std::size_t i = 0; i < run.size(); ++i)
		{
			drew_art.push_back(
				draw_hand_card_tile_art(list, resources, *items[run[i]].def, layouts[i], assets));
		}

		// Pass 3: overlays, foil shimmer, mana pips, rarity gems & badges.
		for (std::size_t i = 0; i < run.size(); ++i)
		{
			const HandCardTileItem& item = items[run[i]];
			draw_hand_card_tile_overlays(list, resources, small_font, item.rect, layouts[i],
										 drew_art[i], *item.def, palette, item.playable,
										 item.foiled, anim_time, reduce_motion,
										 effective_tilt(item.tilt), deferred_text);
		}

		// Pass 4: all small_font text together (single font atlas batch).
		flush_deferred_ui_text(list, resources, deferred_text);
		run.clear();
	};

	auto draw_group = [&](const std::vector<std::size_t>& group)
	{
		if (group.empty())
		{
			return;
		}
		// Partition into maximal contiguous non-overlapping painter's-order runs
		// so non-overlapping cards batch while overlapping cards preserve exact z-order.
		run.clear();
		for (const std::size_t idx : group)
		{
			bool overlaps_run = false;
			for (const std::size_t existing : run)
			{
				if (rects_overlap(items[existing].rect, items[idx].rect))
				{
					overlaps_run = true;
					break;
				}
			}
			if (overlaps_run)
			{
				flush_run();
			}
			run.push_back(idx);
		}
		flush_run();
	};

	draw_group(unselected);
	draw_group(selected);
}

float card_inspector_summary_max_width(rules::CardType type) noexcept
{
	// Creature P/T and Ally LYL boxes occupy the right side of the summary row.
	return (type == rules::CardType::creature || type == rules::CardType::ally) ? 148.0f : 232.0f;
}

std::string hand_card_mechanic_label(const rules::CardDef& def)
{
	return format_hand_v3_label(def);
}

std::pair<const char*, const char*> card_face_tab_labels(rules::MultiFaceKind kind) noexcept
{
	switch (kind)
	{
	case rules::MultiFaceKind::adventure:
		return {"CREATURE", "ADVENTURE"};
	case rules::MultiFaceKind::transform_dfc:
		return {"DAY", "NIGHT"};
	case rules::MultiFaceKind::modal_dfc:
		return {"SPELL", "LAND"};
	case rules::MultiFaceKind::none:
		return {"FRONT", "BACK"};
	}
	return {"FRONT", "BACK"};
}

rules::CardDef effective_display_card_def(const rules::CardDef& def, bool show_back_face)
{
	if (show_back_face && def.back_face.has_value())
	{
		return rules::make_face_card_def(def, *def.back_face);
	}
	return def;
}

labrador::RectangleF card_face_tab_rect(float view_height) noexcept
{
	const float frame_y = 76.0f + std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
	const float tab_y = std::max(4.0f, frame_y - 26.0f);
	// 194px wide (x 16..210) so the bar clears DuelState's REM button (x >= 214) by 4px.
	return labrador::RectangleF(16.0f, tab_y, 194.0f, 24.0f);
}

bool hit_test_card_face_tab(const labrador::Vector2F& pos, float view_height,
							bool& out_back_face) noexcept
{
	const labrador::RectangleF bar = card_face_tab_rect(view_height);
	if (!contains(bar, pos))
	{
		return false;
	}
	out_back_face = (pos.x >= bar.x + bar.width * 0.5f);
	return true;
}

void draw_card_inspector_face_tab(labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  labrador::FontHandle small_font, const rules::CardDef& def,
								  bool showing_back_face, const PaletteColours& palette,
								  float view_height)
{
	if (!def.back_face.has_value())
	{
		return;
	}
	const labrador::RectangleF bar = card_face_tab_rect(view_height);
	const float half_w = std::floor((bar.width - 4.0f) * 0.5f);
	const labrador::RectangleF left_tab(bar.x, bar.y, half_w, bar.height);
	const labrador::RectangleF right_tab(bar.x + half_w + 4.0f, bar.y, bar.width - half_w - 4.0f,
										 bar.height);
	const auto [front_lbl, back_lbl] = card_face_tab_labels(def.multi_face_kind);
	draw_button(list, resources, small_font, left_tab, front_lbl, palette, true, !showing_back_face,
				!showing_back_face);
	draw_button(list, resources, small_font, right_tab, back_lbl, palette, true, showing_back_face,
				showing_back_face);
}

void draw_card_inspector_overlay(
	labrador::DrawList& list, const labrador::RenderResources& resources,
	labrador::FontHandle title_font, labrador::FontHandle mono_font,
	labrador::FontHandle small_font, const rules::CardDef& base_def, const rules::Permanent* perm,
	std::string_view wrapped_rules, std::string_view wrapped_flavor, const PaletteColours& palette,
	bool draw_backdrop, std::string_view footer_hint, const PackAssets* assets,
	std::string_view stack_summary, const rules::MatchState* match,
	const rules::CardCatalog* catalog, std::string_view attached_summary, float view_height,
	float rules_scroll_offset, bool show_reminders, bool foiled, float anim_time,
	bool reduce_motion, const labrador::Vector2F& tilt, bool show_back_face)
{
	const bool back_active = show_back_face && base_def.back_face.has_value();
	const rules::CardDef face_def = effective_display_card_def(base_def, back_active);
	const rules::CardDef& def = back_active ? face_def : base_def;
	std::string back_rules_buf;
	std::string back_flavor_buf;
	std::string_view active_rules = wrapped_rules;
	std::string_view active_flavor = wrapped_flavor;
	if (back_active)
	{
		if (!def.rules_text.empty())
		{
			back_rules_buf = wrap_utf8_text(resources, small_font, def.rules_text, 220.0f,
											list.camera().scale);
		}
		if (!def.flavor_text.empty())
		{
			back_flavor_buf = wrap_utf8_text(resources, small_font, def.flavor_text, 220.0f,
											 list.camera().scale);
		}
		active_rules = back_rules_buf;
		active_flavor = back_flavor_buf;
	}
	const float cam_scale = list.camera().scale;
	const labrador::FontHandle eff_mono = route_accessible_font(mono_font);
	const labrador::FontHandle eff_small = route_accessible_font(small_font);
	// Pass unrouted fonts: build_inspector_rules_layout routes them once internally.
	const InspectorRulesLayout rlayout = build_inspector_rules_layout(
		resources, mono_font, small_font, def, perm, active_rules, active_flavor, match, catalog,
		show_reminders, cam_scale, view_height);
	const labrador::RectangleF frame(16.0f, rlayout.frame_y, 256.0f, 326.0f);
	const CardFrameDescriptor frame_desc = build_card_frame_descriptor(def, palette);
	const labrador::Colour accent = card_accent_colour(def, palette);
	const labrador::Colour dark(8, 10, 14);

	// Pass 1: backdrop + frame + header + art border quads (engine:white batch).
	if (draw_backdrop)
	{
		list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, view_height),
					   labrador::Colour::black.premultiplied(0.72f));
	}

	if (base_def.back_face.has_value())
	{
		draw_card_inspector_face_tab(list, resources, small_font, base_def, back_active, palette,
									 view_height);
	}

	draw_card_frame_panel(list, resources, frame, def, CardFrameStyle::inspector, accent,
						  palette.panel, 2.5f);

	const labrador::RectangleF header(frame.x + 4.0f, frame.y + 4.0f, frame.width - 8.0f, 28.0f);
	draw_split_header_bar(list, header, frame_desc, palette, false);

	const labrador::RectangleF art(frame.x + 12.0f, frame.y + 38.0f, frame.width - 24.0f, 104.0f);
	draw_panel(list, art, palette.border, palette.bg, 1.5f);
	const labrador::RectangleF art_inner(art.x + 2.0f, art.y + 2.0f, art.width - 4.0f,
										 art.height - 4.0f);

	// Pass 2: card art sprite (texture batch).
	const bool drew_art =
		(assets != nullptr && assets->draw_card_art(list, resources, card_art_key(def), art_inner));

	// Pass 3: frame grammar, overlay shapes, mana pips, rarity gem, badge boxes, rules_box panel,
	// P/T & counter boxes.
	std::vector<DeferredUiText> deferred_text;
	deferred_text.reserve(24);

	draw_frame_type_grammar(list, frame, frame_desc, CardFrameStyle::inspector, perm, def, palette);

	if (!drew_art)
	{
		list.draw_rect(labrador::RectangleF(art.x + 16.0f, art.y + 16.0f, art.width - 32.0f,
											art.height - 32.0f),
					   accent.premultiplied(0.32f));
		deferred_text.push_back(DeferredUiText{title_font, std::string(rules::to_string(def.type)),
											   labrador::Vector2F::zero, art, accent, true});
	}
	if (foiled)
	{
		draw_foil_shimmer(list, art_inner, anim_time, reduce_motion, tilt);
		const float fw =
			std::max(26.0f, measure_ui_text(resources, small_font, "FOIL", cam_scale).x + 8.0f);
		const labrador::RectangleF foil_box(art_inner.x + 4.0f,
											art_inner.y + art_inner.height - 14.0f, fw, 10.0f);
		draw_panel(list, foil_box, dark, palette.accent, 1.0f);
		deferred_text.push_back(DeferredUiText{small_font, "FOIL", labrador::Vector2F::zero,
											   foil_box, contrasting_ink(palette.accent), true});
	}

	const bool split_hdr = (frame_desc.color_count >= 2);
	const std::string insp_name = truncate_text(resources, eff_mono, def.name, 168.0f, cam_scale);
	if (split_hdr)
	{
		const float plate_w = std::min(
			174.0f,
			std::max(32.0f, measure_ui_text(resources, eff_mono, insp_name, cam_scale).x + 8.0f));
		list.draw_rect(
			labrador::RectangleF(header.x + 3.0f, header.y + 4.0f, plate_w, header.height - 8.0f),
			palette.bg.premultiplied(0.76f));
	}
	deferred_text.push_back(DeferredUiText{
		eff_mono,
		insp_name,
		labrador::Vector2F(std::floor(header.x + 6.0f), std::floor(header.y + 7.0f)),
		{},
		split_hdr ? palette.text : contrasting_ink(accent),
		false,
	});

	const float header_mana_max_w = std::max(0.0f, header.width - 168.0f - 12.0f);
	if (def.type != rules::CardType::land)
	{
		draw_mana_cost(list, resources, small_font, header.x + header.width - 6.0f,
					   header.y + header.height * 0.5f, def.cost, palette, 5.5f, header_mana_max_w,
					   def.has_x_cost, &deferred_text);
	}
	else
	{
		draw_land_mana_pips(list, resources, small_font, header.x + header.width - 6.0f,
							header.y + header.height * 0.5f, rules::card_mana_colors(def), palette,
							5.5f, header_mana_max_w, &deferred_text);
	}

	const labrador::Colour rar_colour = rarity_colour(def.rarity, palette);
	deferred_text.push_back(DeferredUiText{
		eff_mono,
		truncate_text(resources, eff_mono, format_card_meta(def), frame.width - 54.0f, cam_scale),
		labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(frame.y + 150.0f)),
		{},
		palette.accent,
		false,
	});
	if (def.is_token)
	{
		deferred_text.push_back(DeferredUiText{
			small_font,
			"TKN",
			labrador::Vector2F(std::floor(frame.x + frame.width - 30.0f),
							   std::floor(frame.y + 152.0f)),
			{},
			palette.accent,
			false,
		});
	}
	else
	{
		draw_rarity_gem(list, labrador::Vector2F(frame.x + frame.width - 28.0f, frame.y + 157.0f),
						4.0f, rar_colour, def.rarity);
		deferred_text.push_back(DeferredUiText{
			small_font,
			rarity_short_label(def.rarity),
			labrador::Vector2F(std::floor(frame.x + frame.width - 20.0f),
							   std::floor(frame.y + 152.0f)),
			{},
			rar_colour,
			false,
		});
	}

	// Keyword pills (full readable labels in inspector), protection, ward cost & trigger row.
	float text_y = frame.y + 174.0f;
	const char* trg_label = trigger_badge_label(def);
	const rules::KeywordFlags shown_kw = [&]() noexcept
	{
		if (perm != nullptr && match != nullptr && catalog != nullptr)
		{
			return rules::effective_keywords(*match, *perm, *catalog);
		}
		rules::KeywordFlags kw = def.keywords;
		if (perm != nullptr)
		{
			kw.bits |= perm->keyword_counters.bits;
		}
		return kw;
	}();
	const rules::ManaColorFlags shown_prot =
		(perm != nullptr && match != nullptr && catalog != nullptr)
			? rules::effective_stats(*match, *perm, *catalog).protection_colors
			: def.protection_colors;
	const int shown_ward = (perm != nullptr && match != nullptr && catalog != nullptr)
							   ? rules::effective_ward_cost(*match, *perm, *catalog)
							   : def.ward_cost;
	const std::string ward_label = format_ward_label(shown_ward);
	const std::string prot_label =
		!shown_prot.empty() ? ("PRO " + format_mana_color_flags(shown_prot)) : std::string{};
	if (!shown_kw.empty() || !prot_label.empty() || !ward_label.empty() || trg_label != nullptr)
	{
		float right_x = frame.x + frame.width - 12.0f;
		std::optional<labrador::RectangleF> trg_box;
		if (trg_label != nullptr)
		{
			const float tag_w = std::max(
				22.0f, measure_ui_text(resources, small_font, trg_label, cam_scale).x + 6.0f);
			trg_box = labrador::RectangleF(right_x - tag_w, text_y, tag_w, 10.0f);
			right_x -= tag_w + 3.0f;
		}
		std::optional<labrador::RectangleF> ward_box;
		if (!ward_label.empty())
		{
			const float ww = std::max(
				34.0f, measure_ui_text(resources, small_font, ward_label, cam_scale).x + 6.0f);
			ward_box = labrador::RectangleF(right_x - ww, text_y, ww, 10.0f);
			right_x -= ww + 3.0f;
		}
		std::optional<labrador::RectangleF> prot_box;
		if (!prot_label.empty())
		{
			const float pw = std::max(
				28.0f, measure_ui_text(resources, small_font, prot_label, cam_scale).x + 6.0f);
			prot_box = labrador::RectangleF(right_x - pw, text_y, pw, 10.0f);
			right_x -= pw + 3.0f;
		}

		draw_keyword_badges(list, resources, small_font, frame.x + 12.0f, text_y, shown_kw, palette,
							std::max(0.0f, right_x - (frame.x + 12.0f)), false, &deferred_text,
							perm != nullptr ? perm->keyword_counters : rules::KeywordFlags{});

		if (trg_box.has_value())
		{
			if (colorblind_mode())
				draw_panel(list, *trg_box, dark, palette.accent, 1.0f);
			else
				list.draw_rect(*trg_box, palette.accent);
			deferred_text.push_back(DeferredUiText{small_font, trg_label, labrador::Vector2F::zero,
												   *trg_box, contrasting_ink(palette.accent),
												   true});
		}
		if (ward_box.has_value())
		{
			if (colorblind_mode())
				draw_panel(list, *ward_box, dark, palette.mana_colors[1], 1.0f);
			else
				list.draw_rect(*ward_box, palette.mana_colors[1]);
			deferred_text.push_back(DeferredUiText{small_font, ward_label, labrador::Vector2F::zero,
												   *ward_box,
												   contrasting_ink(palette.mana_colors[1]), true});
		}
		if (prot_box.has_value())
		{
			const labrador::Colour pro_bg(62, 68, 128);
			if (colorblind_mode())
				draw_panel(list, *prot_box, dark, pro_bg, 1.0f);
			else
				list.draw_rect(*prot_box, pro_bg);
			draw_protection_color_dots(list, *prot_box, shown_prot, palette);
			deferred_text.push_back(DeferredUiText{small_font, prot_label, labrador::Vector2F::zero,
												   *prot_box, labrador::Colour::white, true});
		}
		text_y += 14.0f;
	}

	// Optional equipment/aura stat line.
	std::string equip_info;
	if (def.type == rules::CardType::artifact && def.is_equipment)
	{
		equip_info = "Equip " + rules::format_mana_cost(def.equip_cost);
		const std::string bonus = format_granted_bonuses(def);
		if (!bonus.empty())
			equip_info += " -> " + bonus;
	}
	else if (def.type == rules::CardType::enchantment && def.is_aura)
	{
		const std::string bonus = format_granted_bonuses(def);
		if (!bonus.empty())
			equip_info = "Grants " + bonus;
	}
	if (!equip_info.empty())
	{
		deferred_text.push_back(DeferredUiText{
			eff_small,
			truncate_text(resources, eff_small, equip_info, frame.width - 24.0f, cam_scale),
			labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(text_y)),
			{},
			palette.accent,
			false,
		});
		text_y += 12.0f;
	}

	// Optional v3.0 mechanic pills.
	{
		std::string v3_info;
		auto append_v3 = [&v3_info](const std::string& part)
		{
			if (part.empty())
				return;
			if (!v3_info.empty())
				v3_info += " | ";
			v3_info += part;
		};
		if (def.has_x_cost)
			append_v3("X");
		if (!def.modal_options.empty())
			append_v3("MODAL");
		if (def.cycling_cost.has_value())
		{
			append_v3("CYCLE " + rules::format_mana_cost(*def.cycling_cost));
		}
		if (def.flashback_cost.has_value())
		{
			append_v3("FB " + rules::format_mana_cost(*def.flashback_cost));
		}
		if (rules::is_saga(def))
		{
			if (perm != nullptr && perm->saga_lore_counters > 0)
			{
				const int max_ch = static_cast<int>(def.saga_chapters.size());
				append_v3("SAGA " + format_roman_numeral(perm->saga_lore_counters) + "/" +
						  format_roman_numeral(max_ch));
			}
			else
			{
				append_v3(format_saga_range_label(def));
			}
		}
		append_v3(format_additional_cost_label(def.additional_cost));
		if (def.kicker_cost.has_value())
		{
			append_v3("KICK " + rules::format_mana_cost(*def.kicker_cost));
		}
		if (def.has_delve)
			append_v3("DELVE");
		if (def.has_convoke)
			append_v3("CONVOKE");
		if (def.escape_cost.has_value())
		{
			append_v3("ESC " + rules::format_mana_cost(*def.escape_cost));
		}
		if (base_def.multi_face_kind == rules::MultiFaceKind::adventure)
			append_v3("ADV");
		else if (base_def.multi_face_kind == rules::MultiFaceKind::transform_dfc)
			append_v3("DFC");
		else if (base_def.multi_face_kind == rules::MultiFaceKind::modal_dfc)
			append_v3("MDFC");
		if (!v3_info.empty())
		{
			deferred_text.push_back(DeferredUiText{
				eff_small,
				truncate_text(resources, eff_small, v3_info, frame.width - 24.0f, cam_scale),
				labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(text_y)),
				{},
				palette.accent,
				false,
			});
		}
	}

	// Rules box panel quad & P/T/status quads before flushing Pass 3 text.
	draw_panel(list, rlayout.rules_box, palette.border, palette.panel_alt, 1.0f);

	if (rlayout.split_flavor && rlayout.rules_area.width > 0.0f)
	{
		list.draw_rect(labrador::RectangleF(rlayout.rules_area.x + 4.0f,
											rlayout.rules_area.y + rlayout.rules_area.height + 0.5f,
											std::max(0.0f, rlayout.rules_area.width - 8.0f), 1.0f),
					   palette.border.premultiplied(0.5f));
	}

	// P/T & live status footer quads.
	if (def.type == rules::CardType::creature)
	{
		const int p = perm != nullptr ? ((match != nullptr && catalog != nullptr)
											 ? rules::effective_power(*match, *perm, *catalog)
											 : rules::effective_power(*perm, def))
									  : def.power;
		const int t = perm != nullptr ? ((match != nullptr && catalog != nullptr)
											 ? rules::effective_toughness(*match, *perm, *catalog)
											 : rules::effective_toughness(*perm, def))
									  : def.toughness;
		const bool buffed =
			perm != nullptr && (perm->plus_one_counters > 0 || perm->temp_power > 0 ||
								perm->temp_toughness > 0 || p > def.power || t > def.toughness);
		const bool hurt =
			perm != nullptr && (perm->damage > 0 || perm->temp_toughness < 0 || t < def.toughness);
		std::string stat_text = std::to_string(p) + "/" + std::to_string(t);
		if (perm != nullptr && perm->damage > 0)
		{
			stat_text += " (-" + std::to_string(perm->damage) + ")";
		}
		const labrador::RectangleF pt_box(frame.x + frame.width - 88.0f, frame.y + 278.0f, 76.0f,
										  22.0f);
		draw_panel(list, pt_box, accent, palette.bg, 1.5f);
		if (perm != nullptr)
		{
			draw_pt_state_carets(list, pt_box, buffed, hurt);
		}
		const float pt_max_w = std::max(1.0f, pt_box.width - 6.0f);
		labrador::FontHandle pt_font = eff_mono;
		if (measure_ui_text(resources, pt_font, stat_text, cam_scale).x > pt_max_w)
		{
			if (mono_font.valid() &&
				measure_ui_text(resources, mono_font, stat_text, cam_scale).x <= pt_max_w)
			{
				pt_font = mono_font;
			}
			else if (small_font.valid())
			{
				pt_font = small_font;
			}
			else if (mono_font.valid())
			{
				pt_font = mono_font;
			}
		}
		deferred_text.push_back(DeferredUiText{
			pt_font,
			truncate_text(resources, pt_font, stat_text, pt_max_w, cam_scale),
			labrador::Vector2F::zero,
			pt_box,
			palette.accent,
			true,
		});
	}

	else if (def.type == rules::CardType::ally)
	{
		const int loyalty_val = (perm != nullptr) ? perm->loyalty_counters : def.starting_loyalty;
		const std::string lyl_text = "LYL " + std::to_string(loyalty_val);
		const labrador::RectangleF lyl_box(frame.x + frame.width - 88.0f, frame.y + 278.0f, 76.0f,
										   22.0f);
		draw_panel(list, lyl_box, accent, palette.bg, 1.5f);
		deferred_text.push_back(DeferredUiText{
			eff_mono,
			truncate_text(resources, eff_mono, lyl_text, lyl_box.width - 6.0f, cam_scale),
			labrador::Vector2F::zero,
			lyl_box,
			palette.accent,
			true,
		});
	}

	if (!stack_summary.empty())
	{
		const float max_sum_w = card_inspector_summary_max_width(def.type);
		deferred_text.push_back(DeferredUiText{
			eff_small,
			truncate_text(resources, eff_small, stack_summary, max_sum_w, cam_scale),
			labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(frame.y + 284.0f)),
			{},
			palette.accent,
			false,
		});
	}
	else if (!attached_summary.empty())
	{
		const float max_sum_w = card_inspector_summary_max_width(def.type);
		deferred_text.push_back(DeferredUiText{
			eff_small,
			truncate_text(resources, eff_small, attached_summary, max_sum_w, cam_scale),
			labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(frame.y + 284.0f)),
			{},
			palette.accent,
			false,
		});
	}
	else if (perm != nullptr)
	{
		float status_x = frame.x + 12.0f;
		const float status_limit =
			(def.type == rules::CardType::creature || def.type == rules::CardType::ally)
				? (frame.x + frame.width - 92.0f)
				: (frame.x + frame.width - 12.0f);
		auto draw_status_pill = [&](const std::string& lbl, const labrador::Colour& bg)
		{
			const float avail = status_limit - status_x;
			if (avail < 14.0f)
			{
				return;
			}
			const float pw = std::min(
				avail,
				std::max(24.0f, measure_ui_text(resources, eff_small, lbl, cam_scale).x + 6.0f));
			const labrador::RectangleF box(status_x, frame.y + 281.0f, pw, 16.0f);
			if (colorblind_mode())
				draw_panel(list, box, dark, bg, 1.0f);
			else
				list.draw_rect(box, bg);
			deferred_text.push_back(DeferredUiText{
				eff_small, truncate_text(resources, eff_small, lbl, pw - 2.0f, cam_scale),
				labrador::Vector2F::zero, box, contrasting_ink(bg), true});
			status_x += pw + 4.0f;
		};

		if (perm->plus_one_counters > 0)
		{
			draw_status_pill("+" + std::to_string(perm->plus_one_counters) + "/+" +
								 std::to_string(perm->plus_one_counters),
							 palette.success);
		}
		if (perm->minus_one_counters > 0)
		{
			draw_status_pill("-" + std::to_string(perm->minus_one_counters) + "/-" +
								 std::to_string(perm->minus_one_counters),
							 labrador::Colour(134, 42, 86));
		}
		if (perm->shield_counters > 0)
		{
			draw_status_pill("SHD " + std::to_string(perm->shield_counters),
							 labrador::Colour(74, 198, 224));
		}
		if (perm->stun_counters > 0)
		{
			draw_status_pill("STN " + std::to_string(perm->stun_counters),
							 labrador::Colour(114, 146, 228));
		}
		if (perm->charge_counters > 0)
		{
			draw_status_pill("CHG " + std::to_string(perm->charge_counters),
							 labrador::Colour(226, 152, 52));
		}
		std::string status;
		if (perm->tapped)
			status += "TAPPED ";
		if (perm->summoning_sick && !shown_kw.has(rules::Keyword::haste))
			status += "SICK";
		if (!status.empty() && status_limit - status_x >= 16.0f)
		{
			deferred_text.push_back(DeferredUiText{
				eff_small,
				truncate_text(resources, eff_small, status, status_limit - status_x, cam_scale),
				labrador::Vector2F(std::floor(status_x), std::floor(frame.y + 284.0f)),
				{},
				palette.text_muted,
				false,
			});
		}
	}

	if (!footer_hint.empty())
	{
		deferred_text.push_back(DeferredUiText{
			eff_small,
			std::string(footer_hint),
			labrador::Vector2F::zero,
			labrador::RectangleF(frame.x, frame.y + frame.height - 20.0f, frame.width, 16.0f),
			palette.text_muted,
			true,
		});
	}

	// Pass 4a: unclipped inspector text grouped by font atlas.
	flush_deferred_ui_text(list, resources, deferred_text);

	// Pass 4b: clipped scrollable rules + plain-English reminders + flavor text.
	const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
	auto push_intersected_clip = [&](const labrador::RectangleF& world_rect)
	{
		labrador::RectangleI clip = world_rect_to_clip(world_rect, list.camera(), list.viewport());
		if (prev_clip.has_value())
		{
			const int cx0 = std::max(prev_clip->x, clip.x);
			const int cy0 = std::max(prev_clip->y, clip.y);
			const int cx1 = std::min(prev_clip->x + prev_clip->width, clip.x + clip.width);
			const int cy1 = std::min(prev_clip->y + prev_clip->height, clip.y + clip.height);
			clip = labrador::RectangleI(cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
		}
		list.set_clip_rect(clip);
	};
	auto restore_clip = [&]()
	{
		if (prev_clip.has_value())
		{
			list.set_clip_rect(*prev_clip);
		}
		else
		{
			list.clear_clip_rect();
		}
	};

	const bool has_main = !rlayout.rules_text.empty() || !rlayout.reminders_text.empty();
	if (has_main && rlayout.rules_area.height > 0.0f)
	{
		constexpr float pad_top = 4.0f;
		constexpr float section_gap = 3.0f;
		const float cue_h = rlayout.overflows ? std::min(10.0f, rlayout.rules_area.height) : 0.0f;
		const float clamped_scroll =
			rlayout.overflows ? std::clamp(rules_scroll_offset, 0.0f, rlayout.max_scroll) : 0.0f;
		const labrador::RectangleF rules_clip(rlayout.rules_area.x, rlayout.rules_area.y,
											  rlayout.rules_area.width,
											  std::max(0.0f, rlayout.rules_area.height - cue_h));

		push_intersected_clip(rules_clip);
		float draw_y = rlayout.rules_area.y + pad_top - clamped_scroll;
		if (!rlayout.rules_text.empty())
		{
			draw_ui_text(
				list, rlayout.rules_font, rlayout.rules_text,
				labrador::Vector2F(std::floor(rlayout.rules_box.x + 6.0f), std::floor(draw_y)),
				palette.text);
			draw_y += rlayout.rules_h + section_gap;
		}
		if (!rlayout.reminders_text.empty())
		{
			draw_ui_text(
				list, eff_small, rlayout.reminders_text,
				labrador::Vector2F(std::floor(rlayout.rules_box.x + 6.0f), std::floor(draw_y)),
				palette.text_muted);
		}

		if (rlayout.overflows && cue_h > 0.0f)
		{
			restore_clip();
			const labrador::RectangleF track(rlayout.rules_area.x + rlayout.rules_area.width - 3.0f,
											 rules_clip.y + 1.0f, 2.0f,
											 std::max(0.0f, rules_clip.height - 2.0f));
			if (track.height >= 4.0f && rlayout.content_h > 0.0f)
			{
				list.draw_rect(track, palette.bg.premultiplied(0.75f));
				const float thumb_frac =
					std::clamp(rules_clip.height / rlayout.content_h, 0.15f, 1.0f);
				const float thumb_h = std::max(4.0f, track.height * thumb_frac);
				const float scroll_frac =
					(rlayout.max_scroll > 0.0f) ? (clamped_scroll / rlayout.max_scroll) : 0.0f;
				const float thumb_y = track.y + (track.height - thumb_h) * scroll_frac;
				list.draw_rect(labrador::RectangleF(track.x, thumb_y, track.width, thumb_h),
							   palette.accent);
			}

			const labrador::RectangleF cue_rect(
				rlayout.rules_area.x, rlayout.rules_area.y + rlayout.rules_area.height - cue_h,
				rlayout.rules_area.width, cue_h);
			push_intersected_clip(cue_rect);
			list.draw_rect(cue_rect, palette.bg.premultiplied(0.92f));
			list.draw_rect(labrador::RectangleF(cue_rect.x, cue_rect.y, cue_rect.width, 1.0f),
						   palette.accent.premultiplied(0.55f));
			if (cue_h >= 7.0f)
			{
				const bool can_up = clamped_scroll > 0.5f;
				const bool can_down = clamped_scroll < rlayout.max_scroll - 0.5f;
				const char* cue_label =
					(can_up && can_down) ? "^ v SCROLL" : (can_up ? "^ MORE ^" : "v MORE v");
				draw_centered_text(list, resources, small_font, cue_rect, cue_label,
								   palette.accent);
			}
		}
	}

	if (!active_flavor.empty() && rlayout.flavor_area.height > 0.0f)
	{
		push_intersected_clip(rlayout.flavor_area);
		const float flavor_draw_y =
			!has_main ? (rlayout.rules_box.y + 8.0f) : (rlayout.flavor_area.y + 2.0f);
		draw_ui_text(
			list, eff_small, active_flavor,
			labrador::Vector2F(std::floor(rlayout.rules_box.x + 6.0f), std::floor(flavor_draw_y)),
			palette.text_muted);
	}

	restore_clip();
}
} // namespace manaclub::game
