#include "game/card_renderer.h"

#include "game/pack_assets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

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
			case rules::EffectKind::add_plus_counters:
				return "+" + std::to_string(def.effect.amount) + "/+" +
					std::to_string(def.effect.amount);
			case rules::EffectKind::create_tokens:
				return "TKN x" + std::to_string(def.effect.amount);
			case rules::EffectKind::none:
				return "";
			}
			return "";
		}

		std::string_view card_art_key(const rules::CardDef& def) noexcept
		{
			return !def.art.empty() ? std::string_view(def.art) : std::string_view(def.id);
		}

		const char* trigger_badge_label(const rules::CardDef& def) noexcept
		{
			if (def.triggers.empty())
			{
				return nullptr;
			}
			bool has_enters = false;
			bool has_dies = false;
			for (const rules::TriggerDef& trg : def.triggers)
			{
				if (trg.event == rules::TriggerEvent::when_enters)
				{
					has_enters = true;
				}
				else if (trg.event == rules::TriggerEvent::when_dies)
				{
					has_dies = true;
				}
			}
			if (has_enters && !has_dies)
			{
				return "ETB";
			}
			if (has_dies && !has_enters)
			{
				return "DIES";
			}
			return "TRG";
		}

		const char* rarity_short_label(rules::CardRarity rarity) noexcept
		{
			switch (rarity)
			{
			case rules::CardRarity::common: return "C";
			case rules::CardRarity::uncommon: return "U";
			case rules::CardRarity::rare: return "R";
			}
			return "C";
		}

		void draw_rarity_gem(
			labrador::DrawList& list,
			const labrador::Vector2F& center,
			float radius,
			const labrador::Colour& fill)
		{
			const float outer_r = radius + 1.0f;
			const std::array<labrador::Vector2F, 4> backing = {{
				labrador::Vector2F(center.x, center.y - outer_r),
				labrador::Vector2F(center.x + outer_r, center.y),
				labrador::Vector2F(center.x, center.y + outer_r),
				labrador::Vector2F(center.x - outer_r, center.y),
			}};
			list.draw_polygon(backing, labrador::Colour(10, 12, 18));

			const std::array<labrador::Vector2F, 4> gem = {{
				labrador::Vector2F(center.x, center.y - radius),
				labrador::Vector2F(center.x + radius, center.y),
				labrador::Vector2F(center.x, center.y + radius),
				labrador::Vector2F(center.x - radius, center.y),
			}};
			list.draw_polygon(gem, fill);
		}

		std::string format_card_meta(const rules::CardDef& card)
		{
			std::string line;
			if (card.is_token)
			{
				line += "token ";
			}
			line += rules::to_string(card.type);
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
		float flash_alpha,
		const PackAssets* assets,
		const TokenStackVisual* stack)
	{
		const labrador::Colour accent = card_accent_colour(def, palette);
		const labrador::Colour border = highlight_border(highlight, palette);
		const bool draw_tapped = (stack != nullptr) ? (stack->untapped_count == 0) : perm.tapped;
		const float rotation = draw_tapped ? 0.26f : 0.0f;
		const labrador::Vector2F pivot(rect.width * 0.5f, rect.height * 0.5f);

		if (stack != nullptr && !draw_tapped)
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

		if (draw_tapped)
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

		// Color header strip.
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

		// Art band (pack PNG art or palette-tinted pixel silhouette fallback).
		const labrador::RectangleF art_rect(
			rect.x + 3.0f, rect.y + 12.0f, rect.width - 6.0f, 20.0f);
		list.draw_rect(art_rect, palette.bg);
		if (assets == nullptr ||
			!assets->draw_card_art(list, resources, card_art_key(def), art_rect))
		{
			list.draw_rect(
				labrador::RectangleF(rect.x + 12.0f, rect.y + 16.0f, rect.width - 24.0f, 12.0f),
				accent.premultiplied(0.45f));
		}

		const bool show_sick = (stack != nullptr)
			? (stack->ready_count == 0 && stack->untapped_count > 0 && !def.keywords.has(rules::Keyword::haste))
			: (perm.summoning_sick && !def.keywords.has(rules::Keyword::haste));
		if (show_sick)
		{
			list.draw_text(
				small_font,
				"Z",
				labrador::Vector2F(std::floor(art_rect.x + 2.0f), std::floor(art_rect.y + 1.0f)),
				palette.text_muted);
		}

		if (stack != nullptr)
		{
			// Prominent xN badge in top-right of art area.
			const std::string count_text = "x" + std::to_string(stack->total_count);
			const float pill_w = std::max(16.0f, resources.measure_text(small_font, count_text).x + 6.0f);
			const labrador::RectangleF count_box(
				art_rect.x + art_rect.width - pill_w - 1.0f,
				art_rect.y + 1.0f,
				pill_w,
				9.5f);
			list.draw_rect(count_box, palette.accent);
			draw_centered_text(
				list, resources, small_font, count_box,
				count_text, contrasting_ink(palette.accent));

			// Compact status pill in bottom-left of art area.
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
				status_text = std::to_string(stack->ready_count) + "/" + std::to_string(stack->total_count);
				status_bg = palette.panel;
			}

			if (!status_text.empty())
			{
				const float sw = std::max(16.0f, resources.measure_text(small_font, status_text).x + 5.0f);
				const labrador::RectangleF status_box(
					art_rect.x + 1.0f,
					art_rect.y + art_rect.height - 10.0f,
					std::min(art_rect.width - 2.0f, sw),
					9.5f);
				list.draw_rect(status_box, status_bg);
				draw_centered_text(
					list, resources, small_font, status_box,
					status_text, contrasting_ink(status_bg));
			}

			if (draw_tapped)
			{
				list.draw_text(
					small_font,
					"T",
					labrador::Vector2F(std::floor(art_rect.x + 2.0f), std::floor(art_rect.y + 1.0f)),
					palette.accent);
			}
		}
		else if (perm.tapped)
		{
			list.draw_text(
				small_font,
				"T",
				labrador::Vector2F(std::floor(art_rect.x + art_rect.width - 8.0f), std::floor(art_rect.y + 1.0f)),
				palette.accent);
		}

		// Keywords row + optional +1/+1 counter badge.
		draw_keyword_badges(
			list, resources, small_font,
			rect.x + 3.0f, rect.y + 34.0f, def.keywords, palette);

		const int shown_counters = (stack != nullptr) ? stack->max_plus_counters : perm.plus_one_counters;
		if (shown_counters > 0)
		{
			std::string counter_text = "+" + std::to_string(shown_counters);
			if (stack != nullptr && stack->has_mixed_stats)
			{
				counter_text += "*";
			}
			const float pill_w = std::max(15.0f, resources.measure_text(small_font, counter_text).x + 5.0f);
			const labrador::RectangleF ctr_box(
				rect.x + rect.width - 3.0f - pill_w, rect.y + 34.0f, pill_w, 9.5f);
			list.draw_rect(ctr_box, palette.accent);
			draw_centered_text(
				list, resources, small_font, ctr_box,
				counter_text, contrasting_ink(palette.accent));
		}

		// Damage marker badge if damaged.
		const int shown_damage = (stack != nullptr) ? stack->max_damage : perm.damage;
		if (shown_damage > 0)
		{
			const labrador::RectangleF dmg_box(rect.x + 3.0f, rect.y + rect.height - 14.0f, 16.0f, 11.0f);
			list.draw_rect(dmg_box, palette.danger);
			draw_centered_text(list, resources, small_font, dmg_box,
				"-" + std::to_string(shown_damage), labrador::Colour::white);
		}

		// P/T box.
		const int eff_p = rules::effective_power(perm, def);
		const int eff_t = rules::effective_toughness(perm, def);
		const bool buffed = (shown_counters > 0 || perm.temp_power > 0 || perm.temp_toughness > 0);
		const bool hurt = (shown_damage > 0 || perm.temp_toughness < 0);
		const labrador::Colour pt_bg = hurt
			? palette.danger
			: (buffed ? palette.success : palette.panel_alt);
		std::string pt_text = std::to_string(eff_p) + "/" + std::to_string(eff_t);
		if (stack != nullptr && stack->has_mixed_stats && shown_counters == 0)
		{
			pt_text += "*";
		}
		const float pt_w = std::max(23.0f, resources.measure_text(small_font, pt_text).x + 6.0f);
		const labrador::RectangleF pt_box(
			rect.x + rect.width - 3.0f - pt_w, rect.y + rect.height - 14.0f, pt_w, 11.0f);
		list.draw_rect(pt_box, pt_bg);
		draw_centered_text(
			list, resources, small_font, pt_box,
			pt_text,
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
		bool selected,
		const PackAssets* assets)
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

		// Mini art frame (pack PNG art or procedural fallback).
		const labrador::RectangleF art_rect(
			rect.x + 3.0f, rect.y + 28.0f, rect.width - 6.0f, 24.0f);
		list.draw_rect(art_rect, palette.bg);
		if (assets == nullptr ||
			!assets->draw_card_art(list, resources, card_art_key(def), art_rect))
		{
			list.draw_rect(
				labrador::RectangleF(rect.x + 8.0f, rect.y + 33.0f, rect.width - 16.0f, 14.0f),
				accent.premultiplied(0.55f));
		}

		// Rarity gem pip anchored inside bottom-right of the art frame.
		draw_rarity_gem(
			list,
			labrador::Vector2F(art_rect.x + art_rect.width - 5.5f, art_rect.y + art_rect.height - 5.5f),
			3.0f,
			rarity_colour(def.rarity, palette));

		// Trigger tag + keywords / short effect hint.
		const char* trg_label = trigger_badge_label(def);
		if (def.type == rules::CardType::creature && !def.keywords.empty())
		{
			draw_keyword_badges(
				list, resources, small_font,
				rect.x + 4.0f, rect.y + 56.0f, def.keywords, palette);
		}
		else if (trg_label == nullptr)
		{
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(rect.x + 2.0f, rect.y + 54.0f, rect.width - 4.0f, 12.0f),
				short_effect_hint(def),
				palette.text_muted);
		}

		if (trg_label != nullptr)
		{
			const float tag_w = (trg_label[3] != '\0') ? 21.0f : 18.0f;
			const float tag_x = (def.type == rules::CardType::creature && !def.keywords.empty())
				? (rect.x + rect.width - 3.0f - tag_w)
				: std::floor(rect.x + (rect.width - tag_w) * 0.5f);
			const labrador::RectangleF trg_box(tag_x, rect.y + 56.0f, tag_w, 9.0f);
			list.draw_rect(trg_box, palette.accent);
			draw_centered_text(
				list, resources, small_font, trg_box,
				trg_label, contrasting_ink(palette.accent));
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
		const std::string& footer_hint,
		const PackAssets* assets,
		std::string_view stack_summary)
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

		// Art slot (pack PNG art or procedural fallback).
		const labrador::RectangleF art(frame.x + 12.0f, frame.y + 38.0f, frame.width - 24.0f, 104.0f);
		draw_panel(list, art, palette.border, palette.bg, 1.5f);
		const labrador::RectangleF art_inner(
			art.x + 2.0f, art.y + 2.0f, art.width - 4.0f, art.height - 4.0f);
		if (assets == nullptr ||
			!assets->draw_card_art(list, resources, card_art_key(def), art_inner))
		{
			list.draw_rect(
				labrador::RectangleF(art.x + 16.0f, art.y + 16.0f, art.width - 32.0f, art.height - 32.0f),
				accent.premultiplied(0.32f));
			draw_centered_text(
				list, resources, title_font, art,
				rules::to_string(def.type),
				accent);
		}

		// Type & subtypes bar + rarity gem (or TKN label for tokens).
		const labrador::Colour rar_colour = rarity_colour(def.rarity, palette);
		const std::string meta_text =
			truncate_text(resources, mono_font, format_card_meta(def), frame.width - 54.0f);
		list.draw_text(
			mono_font,
			meta_text,
			labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(frame.y + 150.0f)),
			palette.accent);
		if (def.is_token)
		{
			list.draw_text(
				small_font,
				"TKN",
				labrador::Vector2F(std::floor(frame.x + frame.width - 30.0f), std::floor(frame.y + 152.0f)),
				palette.accent);
		}
		else
		{
			draw_rarity_gem(
				list,
				labrador::Vector2F(frame.x + frame.width - 28.0f, frame.y + 157.0f),
				4.0f,
				rar_colour);
			list.draw_text(
				small_font,
				rarity_short_label(def.rarity),
				labrador::Vector2F(std::floor(frame.x + frame.width - 20.0f), std::floor(frame.y + 152.0f)),
				rar_colour);
		}

		// Keyword pills & trigger indicator row.
		float text_y = frame.y + 174.0f;
		const char* trg_label = trigger_badge_label(def);
		if (!def.keywords.empty() || trg_label != nullptr)
		{
			draw_keyword_badges(
				list, resources, small_font, frame.x + 12.0f, text_y, def.keywords, palette);
			if (trg_label != nullptr)
			{
				const float tag_w = (trg_label[3] != '\0') ? 26.0f : 22.0f;
				const labrador::RectangleF trg_box(
					frame.x + frame.width - 12.0f - tag_w, text_y, tag_w, 10.0f);
				list.draw_rect(trg_box, palette.accent);
				draw_centered_text(
					list, resources, small_font, trg_box,
					trg_label, contrasting_ink(palette.accent));
			}
			text_y += 14.0f;
		}

		// Rules box (handles empty or long text cleanly with clipped bounds).
		const labrador::RectangleF rules_box(
			frame.x + 12.0f, text_y, frame.width - 24.0f, 94.0f - (text_y - (frame.y + 174.0f)));
		draw_panel(list, rules_box, palette.border, palette.panel_alt, 1.0f);

		const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
		const labrador::RectangleF text_area(
			rules_box.x + 2.0f,
			rules_box.y + 2.0f,
			std::max(0.0f, rules_box.width - 4.0f),
			std::max(0.0f, rules_box.height - 4.0f));
		labrador::RectangleI new_clip =
			world_rect_to_clip(text_area, list.camera(), list.viewport());
		if (prev_clip.has_value())
		{
			const int cx0 = std::max(prev_clip->x, new_clip.x);
			const int cy0 = std::max(prev_clip->y, new_clip.y);
			const int cx1 = std::min(prev_clip->x + prev_clip->width, new_clip.x + new_clip.width);
			const int cy1 = std::min(prev_clip->y + prev_clip->height, new_clip.y + new_clip.height);
			new_clip = labrador::RectangleI(
				cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
		}
		list.set_clip_rect(new_clip);

		float flavor_reserve = 0.0f;
		if (!wrapped_flavor.empty())
		{
			const float flavor_h = resources.measure_text(small_font, wrapped_flavor).y;
			flavor_reserve = std::min(rules_box.height * 0.42f, flavor_h + 6.0f);
		}

		if (!wrapped_rules.empty())
		{
			list.draw_text(
				mono_font, wrapped_rules,
				labrador::Vector2F(std::floor(rules_box.x + 6.0f), std::floor(rules_box.y + 6.0f)),
				palette.text);
		}
		if (!wrapped_flavor.empty())
		{
			const float flavor_y = wrapped_rules.empty()
				? (rules_box.y + 8.0f)
				: (rules_box.y + rules_box.height - flavor_reserve);
			list.draw_text(
				small_font, wrapped_flavor,
				labrador::Vector2F(std::floor(rules_box.x + 6.0f), std::floor(flavor_y)),
				palette.text_muted);
		}

		if (prev_clip.has_value())
		{
			list.set_clip_rect(*prev_clip);
		}
		else
		{
			list.clear_clip_rect();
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

		if (!stack_summary.empty())
		{
			const float max_sum_w = (def.type == rules::CardType::creature) ? 148.0f : 232.0f;
			list.draw_text(
				small_font,
				truncate_text(resources, small_font, stack_summary, max_sum_w),
				labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(frame.y + 284.0f)),
				palette.accent);
		}
		else if (perm != nullptr)
		{
			float status_x = frame.x + 12.0f;
			if (perm->plus_one_counters > 0)
			{
				const std::string ctr_label =
					"+" + std::to_string(perm->plus_one_counters) + "/+" +
					std::to_string(perm->plus_one_counters);
				const float ctr_w = std::max(34.0f,
					resources.measure_text(small_font, ctr_label).x + 8.0f);
				const labrador::RectangleF ctr_box(status_x, frame.y + 281.0f, ctr_w, 16.0f);
				list.draw_rect(ctr_box, palette.success);
				draw_centered_text(
					list, resources, small_font, ctr_box,
					ctr_label, contrasting_ink(palette.success));
				status_x += ctr_w + 6.0f;
			}
			std::string status;
			if (perm->tapped) status += "TAPPED ";
			if (perm->summoning_sick && !def.keywords.has(rules::Keyword::haste)) status += "SICK";
			if (!status.empty())
			{
				list.draw_text(
					small_font, status,
					labrador::Vector2F(std::floor(status_x), std::floor(frame.y + 284.0f)),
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
