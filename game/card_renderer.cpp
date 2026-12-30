#include "game/card_renderer.h"

#include <cmath>
#include <string>

namespace manaclub::game
{
	namespace
	{
		labrador::Colour highlight_border(
			TileHighlight highlight,
			const PaletteColours& palette) noexcept
		{
			switch (highlight)
			{
			case TileHighlight::normal: return palette.border;
			case TileHighlight::playable: return palette.success;
			case TileHighlight::selected: return palette.accent;
			case TileHighlight::attacking: return palette.danger;
			case TileHighlight::blocking: return palette.mana_colors[1];
			case TileHighlight::target: return palette.accent;
			case TileHighlight::danger: return palette.danger;
			}
			return palette.border;
		}

		std::string short_type_tag(const rules::CardDef& def)
		{
			switch (def.type)
			{
			case rules::CardType::land:
				return def.produces.has_value()
					? std::string("LAND +") + rules::to_char(*def.produces)
					: "LAND";
			case rules::CardType::creature:
				return std::to_string(def.power) + "/" + std::to_string(def.toughness);
			case rules::CardType::sorcery:
				return "SORC";
			case rules::CardType::instant:
				return "INST";
			}
			return "";
		}

		std::string short_effect_hint(const rules::CardDef& def)
		{
			if (def.type == rules::CardType::creature)
			{
				if (def.keywords.has(rules::Keyword::flying)) return "FLY";
				if (def.keywords.has(rules::Keyword::deathtouch)) return "DTH";
				if (def.keywords.has(rules::Keyword::first_strike)) return "FST";
				if (def.keywords.has(rules::Keyword::vigilance)) return "VIG";
				if (def.keywords.has(rules::Keyword::haste)) return "HST";
				return "CRTR";
			}
			switch (def.effect.kind)
			{
			case rules::EffectKind::deal_damage:
				return "DMG " + std::to_string(def.effect.amount);
			case rules::EffectKind::destroy_creature:
				return "KILL";
			case rules::EffectKind::tap_creature:
				return "TAP";
			case rules::EffectKind::buff_until_eot:
				return "+" + std::to_string(def.effect.power_delta) + "/+" +
					std::to_string(def.effect.toughness_delta);
			case rules::EffectKind::draw_cards:
				return "DRAW " + std::to_string(def.effect.amount);
			case rules::EffectKind::gain_life:
				return "LIFE +" + std::to_string(def.effect.amount);
			case rules::EffectKind::none:
				return "";
			}
			return "";
		}

		std::string format_card_meta(const rules::CardDef& card)
		{
			std::string line(rules::to_string(card.type));
			if (!card.subtypes.empty())
			{
				line += " - ";
				for (std::size_t i = 0; i < card.subtypes.size(); ++i)
				{
					if (i > 0) line += " ";
					line += card.subtypes[i];
				}
			}
			if (card.type == rules::CardType::land && card.produces.has_value())
			{
				line += " [+" + std::string(1, rules::to_char(*card.produces)) + "]";
			}
			return line;
		}
	}

	void draw_compact_creature_tile(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const labrador::RectangleF& rect,
		const rules::Permanent& perm,
		const rules::CardDef& def,
		const PaletteColours& palette,
		TileHighlight highlight,
		float flash_alpha)
	{
		const labrador::Colour accent = card_accent_colour(def, palette);
		const labrador::Colour border = highlight_border(highlight, palette);
		const float rotation = perm.tapped ? 0.26f : 0.0f;
		const labrador::Vector2F pivot(rect.width * 0.5f, rect.height * 0.5f);

		if (perm.tapped)
		{
			// draw_rect samples a 1x1 white texture, so origin (0.5, 0.5) pivots at center.
			const labrador::Vector2F center_origin(0.5f, 0.5f);
			const labrador::RectangleF dst(
				rect.x + pivot.x, rect.y + pivot.y, rect.width, rect.height);
			list.draw_rect(dst, border, rotation, center_origin);
			const labrador::RectangleF inner(
				rect.x + pivot.x, rect.y + pivot.y,
				rect.width - 3.0f, rect.height - 3.0f);
			list.draw_rect(inner, palette.panel, rotation, center_origin);
		}
		else
		{
			draw_panel(list, rect, border, palette.panel, 1.5f);
		}

		// Color header strip (kept upright when untapped; compact indicator when tapped).
		list.draw_rect(
			labrador::RectangleF(rect.x + 2.0f, rect.y + 2.0f, rect.width - 4.0f, 9.0f),
			accent);

		const std::string short_name =
			truncate_text(resources, small_font, def.name, rect.width - 6.0f);
		list.draw_text(
			small_font,
			short_name,
			labrador::Vector2F(std::floor(rect.x + 3.0f), std::floor(rect.y + 2.0f)),
			contrasting_ink(accent));

		// Art band silhouette (palette-tinted pixel block).
		list.draw_rect(
			labrador::RectangleF(rect.x + 3.0f, rect.y + 12.0f, rect.width - 6.0f, 16.0f),
			palette.bg);
		list.draw_rect(
			labrador::RectangleF(rect.x + 12.0f, rect.y + 15.0f, rect.width - 24.0f, 10.0f),
			accent.premultiplied(0.45f));

		if (perm.summoning_sick && !def.keywords.has(rules::Keyword::haste))
		{
			list.draw_text(
				small_font,
				"Z",
				labrador::Vector2F(std::floor(rect.x + 4.0f), std::floor(rect.y + 12.0f)),
				palette.text_muted);
		}
		if (perm.tapped)
		{
			list.draw_text(
				small_font,
				"T",
				labrador::Vector2F(std::floor(rect.x + rect.width - 10.0f), std::floor(rect.y + 12.0f)),
				palette.accent);
		}

		// Keywords row.
		draw_keyword_badges(
			list, resources, small_font,
			rect.x + 3.0f, rect.y + 30.0f, def.keywords, palette);

		// Damage marker badge if damaged.
		if (perm.damage > 0)
		{
			const labrador::RectangleF dmg_box(rect.x + 3.0f, rect.y + rect.height - 14.0f, 15.0f, 11.0f);
			list.draw_rect(dmg_box, palette.danger);
			draw_centered_text(list, resources, small_font, dmg_box,
				"-" + std::to_string(perm.damage), labrador::Colour::white);
		}

		// P/T box.
		const int eff_p = rules::effective_power(perm, def);
		const int eff_t = rules::effective_toughness(perm, def);
		const bool buffed = (perm.temp_power > 0 || perm.temp_toughness > 0);
		const bool hurt = (perm.damage > 0 || perm.temp_toughness < 0);
		const labrador::Colour pt_bg = hurt
			? palette.danger
			: (buffed ? palette.success : palette.panel_alt);
		const labrador::RectangleF pt_box(
			rect.x + rect.width - 24.0f, rect.y + rect.height - 14.0f, 21.0f, 11.0f);
		list.draw_rect(pt_box, pt_bg);
		draw_centered_text(
			list, resources, small_font, pt_box,
			std::to_string(eff_p) + "/" + std::to_string(eff_t),
			contrasting_ink(pt_bg));

		if (flash_alpha > 0.01f)
		{
			list.draw_rect(rect, labrador::Colour::white.premultiplied(flash_alpha));
		}
	}

	void draw_hand_card_tile(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const labrador::RectangleF& rect,
		const rules::CardDef& def,
		const PaletteColours& palette,
		bool playable,
		bool selected)
	{
		const labrador::Colour accent = card_accent_colour(def, palette);
		const labrador::Colour border = selected
			? palette.accent
			: (playable ? palette.success : palette.border);

		draw_panel(list, rect, border, selected ? palette.panel_alt : palette.panel,
			selected ? 2.0f : 1.5f);

		// Top mana/accent strip.
		list.draw_rect(
			labrador::RectangleF(rect.x + 2.0f, rect.y + 2.0f, rect.width - 4.0f, 13.0f),
			accent);

		if (def.type != rules::CardType::land)
		{
			draw_mana_cost(
				list, resources, small_font,
				rect.x + rect.width - 3.0f, rect.y + 8.5f,
				def.cost, palette, 4.0f);
		}
		else if (def.produces.has_value())
		{
			draw_mana_pip(
				list, resources, small_font,
				labrador::Vector2F(rect.x + rect.width - 7.5f, rect.y + 8.5f),
				accent,
				std::string(1, rules::to_char(*def.produces)),
				4.2f);
		}

		// Card name wrapped/truncated.
		const std::string name_line =
			truncate_text(resources, small_font, def.name, rect.width - 6.0f);
		list.draw_text(
			small_font,
			name_line,
			labrador::Vector2F(std::floor(rect.x + 3.0f), std::floor(rect.y + 17.0f)),
			palette.text);

		// Mini art frame.
		list.draw_rect(
			labrador::RectangleF(rect.x + 3.0f, rect.y + 28.0f, rect.width - 6.0f, 24.0f),
			palette.bg);
		list.draw_rect(
			labrador::RectangleF(rect.x + 8.0f, rect.y + 33.0f, rect.width - 16.0f, 14.0f),
			accent.premultiplied(0.55f));

		// Keywords or short effect hint.
		if (def.type == rules::CardType::creature && !def.keywords.empty())
		{
			draw_keyword_badges(
				list, resources, small_font,
				rect.x + 4.0f, rect.y + 56.0f, def.keywords, palette);
		}
		else
		{
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(rect.x + 2.0f, rect.y + 54.0f, rect.width - 4.0f, 12.0f),
				short_effect_hint(def),
				palette.text_muted);
		}

		// Bottom type/P/T pill.
		const labrador::RectangleF pill(
			rect.x + 3.0f, rect.y + rect.height - 15.0f, rect.width - 6.0f, 12.0f);
		list.draw_rect(pill, playable ? palette.success.premultiplied(0.28f) : palette.bg);
		draw_centered_text(
			list, resources, small_font, pill,
			short_type_tag(def),
			playable ? palette.text : palette.text_muted);
	}

	void draw_card_inspector_overlay(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle title_font,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const rules::CardDef& def,
		const rules::Permanent* perm,
		const std::string& wrapped_rules,
		const std::string& wrapped_flavor,
		const PaletteColours& palette,
		bool draw_backdrop,
		const std::string& footer_hint)
	{
		if (draw_backdrop)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
				labrador::Colour::black.premultiplied(0.72f));
		}

		const labrador::RectangleF frame(16.0f, 76.0f, 256.0f, 326.0f);
		const labrador::Colour accent = card_accent_colour(def, palette);
		draw_panel(list, frame, accent, palette.panel, 2.5f);

		// Card header bar with name & inline mana pips.
		const labrador::RectangleF header(frame.x + 4.0f, frame.y + 4.0f, frame.width - 8.0f, 28.0f);
		list.draw_rect(header, accent);
		const std::string title = truncate_text(resources, mono_font, def.name, 168.0f);
		list.draw_text(
			mono_font, title,
			labrador::Vector2F(std::floor(header.x + 6.0f), std::floor(header.y + 7.0f)),
			contrasting_ink(accent));
		if (def.type != rules::CardType::land)
		{
			draw_mana_cost(
				list, resources, small_font,
				header.x + header.width - 6.0f, header.y + header.height * 0.5f,
				def.cost, palette, 5.5f);
		}
		else if (def.produces.has_value())
		{
			draw_mana_pip(
				list, resources, small_font,
				labrador::Vector2F(header.x + header.width - 12.0f, header.y + header.height * 0.5f),
				palette.panel,
				std::string(1, rules::to_char(*def.produces)),
				6.0f);
		}

		// Art slot.
		const labrador::RectangleF art(frame.x + 12.0f, frame.y + 38.0f, frame.width - 24.0f, 104.0f);
		draw_panel(list, art, palette.border, palette.bg, 1.5f);
		list.draw_rect(
			labrador::RectangleF(art.x + 16.0f, art.y + 16.0f, art.width - 32.0f, art.height - 32.0f),
			accent.premultiplied(0.32f));
		draw_centered_text(
			list, resources, title_font, art,
			rules::to_string(def.type),
			accent);

		// Type & subtypes bar.
		list.draw_text(
			mono_font,
			format_card_meta(def),
			labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(frame.y + 150.0f)),
			palette.accent);

		// Keyword pills if creature.
		float text_y = frame.y + 174.0f;
		if (!def.keywords.empty())
		{
			draw_keyword_badges(
				list, resources, small_font, frame.x + 12.0f, text_y, def.keywords, palette);
			text_y += 14.0f;
		}

		// Rules box.
		const labrador::RectangleF rules_box(
			frame.x + 12.0f, text_y, frame.width - 24.0f, 94.0f - (text_y - (frame.y + 174.0f)));
		draw_panel(list, rules_box, palette.border, palette.panel_alt, 1.0f);
		if (!wrapped_rules.empty())
		{
			list.draw_text(
				mono_font, wrapped_rules,
				labrador::Vector2F(std::floor(rules_box.x + 6.0f), std::floor(rules_box.y + 6.0f)),
				palette.text);
		}
		if (!wrapped_flavor.empty())
		{
			list.draw_text(
				small_font, wrapped_flavor,
				labrador::Vector2F(std::floor(rules_box.x + 6.0f), std::floor(rules_box.y + rules_box.height - 26.0f)),
				palette.text_muted);
		}

		// P/T & live status footer.
		if (def.type == rules::CardType::creature)
		{
			const int p = perm != nullptr ? rules::effective_power(*perm, def) : def.power;
			const int t = perm != nullptr ? rules::effective_toughness(*perm, def) : def.toughness;
			std::string stat_text = std::to_string(p) + "/" + std::to_string(t);
			if (perm != nullptr && perm->damage > 0)
			{
				stat_text += " (-" + std::to_string(perm->damage) + ")";
			}
			const labrador::RectangleF pt_box(
				frame.x + frame.width - 88.0f, frame.y + 278.0f, 76.0f, 22.0f);
			draw_panel(list, pt_box, accent, palette.bg, 1.5f);
			draw_centered_text(list, resources, mono_font, pt_box, stat_text, palette.accent);
		}

		if (perm != nullptr)
		{
			std::string status;
			if (perm->tapped) status += "TAPPED ";
			if (perm->summoning_sick && !def.keywords.has(rules::Keyword::haste)) status += "SICK";
			if (!status.empty())
			{
				list.draw_text(
					small_font, status,
					labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(frame.y + 284.0f)),
					palette.text_muted);
			}
		}

		if (!footer_hint.empty())
		{
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(frame.x, frame.y + frame.height - 20.0f, frame.width, 16.0f),
				footer_hint, palette.text_muted);
		}
	}
}
