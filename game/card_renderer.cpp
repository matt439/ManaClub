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

		std::string format_land_colors_tag(const rules::CardDef& def)
		{
			const std::vector<rules::ManaColor> colors = rules::card_mana_colors(def);
			std::string tag;
			for (std::size_t i = 0; i < colors.size(); ++i)
			{
				if (i > 0) tag.push_back('/');
				tag.push_back(rules::to_char(colors[i]));
			}
			return tag;
		}

		std::string format_granted_bonuses(const rules::CardDef& def)
		{
			std::string out;
			if (def.grants_power != 0 || def.grants_toughness != 0)
			{
				if (def.grants_power >= 0) out.push_back('+');
				out += std::to_string(def.grants_power);
				out.push_back('/');
				if (def.grants_toughness >= 0) out.push_back('+');
				out += std::to_string(def.grants_toughness);
			}
			auto append_kw = [&out](const char* label)
			{
				if (!out.empty()) out.push_back(' ');
				out += label;
			};
			if (def.grants_keywords.has(rules::Keyword::flying)) append_kw("FLY");
			if (def.grants_keywords.has(rules::Keyword::haste)) append_kw("HST");
			if (def.grants_keywords.has(rules::Keyword::first_strike)) append_kw("FST");
			if (def.grants_keywords.has(rules::Keyword::double_strike)) append_kw("2ST");
			if (def.grants_keywords.has(rules::Keyword::vigilance)) append_kw("VIG");
			if (def.grants_keywords.has(rules::Keyword::deathtouch)) append_kw("DTH");
			if (def.grants_keywords.has(rules::Keyword::trample)) append_kw("TRM");
			if (def.grants_keywords.has(rules::Keyword::lifelink)) append_kw("LFK");
			if (def.grants_keywords.has(rules::Keyword::reach)) append_kw("RCH");
			if (def.grants_keywords.has(rules::Keyword::menace)) append_kw("MEN");
			if (def.grants_keywords.has(rules::Keyword::hexproof)) append_kw("HEX");
			if (def.grants_keywords.has(rules::Keyword::indestructible)) append_kw("IND");
			if (def.grants_keywords.has(rules::Keyword::defender)) append_kw("DEF");
			if (def.grants_keywords.has(rules::Keyword::flash)) append_kw("FLS");
			if (def.grants_keywords.has(rules::Keyword::prowess)) append_kw("PRW");
			if (def.grants_keywords.has(rules::Keyword::cant_attack)) append_kw("!ATK");
			if (def.grants_keywords.has(rules::Keyword::cant_block)) append_kw("!BLK");
			return out;
		}

		std::string short_type_tag(const rules::CardDef& def)
		{
			switch (def.type)
			{
			case rules::CardType::land:
			{
				const std::string tag = format_land_colors_tag(def);
				return !tag.empty() ? ("L +" + tag) : "LAND";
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
				if (rules::is_saga(def)) return "SAGA";
				return def.is_aura ? "AURA" : "ENCH";
			}
			return "";
		}

		labrador::Colour dim_colour(
			const labrador::Colour& base,
			const labrador::Colour& target,
			float factor) noexcept
		{
			return labrador::Colour(
				base.r * factor + target.r * (1.0f - factor),
				base.g * factor + target.g * (1.0f - factor),
				base.b * factor + target.b * (1.0f - factor),
				1.0f);
		}

		bool is_redundant_hand_trigger_badge(
			const rules::CardDef& def,
			const char* trg_label,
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

		std::string format_hand_v3_label(const rules::CardDef& def)
		{
			const std::string add_cost_label = format_additional_cost_label(def.additional_cost);
			int count = 0;
			if (!def.modal_options.empty()) ++count;
			if (def.cycling_cost.has_value()) ++count;
			if (def.flashback_cost.has_value()) ++count;
			if (rules::is_saga(def)) ++count;
			if (!add_cost_label.empty()) ++count;

			if (count == 0)
			{
				return {};
			}
			if (count == 1)
			{
				if (!def.modal_options.empty()) return "MODAL";
				if (def.cycling_cost.has_value()) return "CYCLE " + rules::format_mana_cost(*def.cycling_cost);
				if (def.flashback_cost.has_value()) return "FB " + rules::format_mana_cost(*def.flashback_cost);
				if (rules::is_saga(def)) return format_saga_range_label(def);
				return add_cost_label;
			}

			std::string out;
			auto append = [&out](const std::string& part)
			{
				if (!out.empty()) out.push_back(' ');
				out += part;
			};
			if (!def.modal_options.empty()) append("MOD");
			if (def.cycling_cost.has_value()) append("CYC " + rules::format_mana_cost(*def.cycling_cost));
			if (def.flashback_cost.has_value()) append("FB " + rules::format_mana_cost(*def.flashback_cost));
			if (rules::is_saga(def)) append("SAGA");
			if (def.additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature) append("SAC");
			else if (def.additional_cost.kind == rules::AdditionalCostKind::discard_card) append("DSC");
			return out;
		}

		void draw_land_mana_pips(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			float right_x,
			float center_y,
			const std::vector<rules::ManaColor>& colors,
			const PaletteColours& palette,
			float radius,
			float max_width)
		{
			if (colors.empty())
			{
				return;
			}
			const float step = radius * 2.0f + (colorblind_mode() ? 2.5f : 1.5f);
			const float pip_span = radius * 2.0f + (colorblind_mode() ? 3.0f : 2.0f);
			const std::size_t max_fit = (max_width < 0.0f)
				? colors.size()
				: (max_width < pip_span
					? 1u
					: (1u + static_cast<std::size_t>(std::floor((max_width - pip_span) / step))));

			float px = right_x - radius;
			if (colors.size() <= max_fit)
			{
				for (auto it = colors.rbegin(); it != colors.rend(); ++it)
				{
					draw_mana_pip(
						list, resources, small_font,
						labrador::Vector2F(px, center_y),
						palette.mana_colors[rules::color_index(*it)],
						std::string(1, rules::to_char(*it)),
						radius,
						*it);
					px -= step;
				}
				return;
			}

			if (max_fit <= 1u)
			{
				draw_mana_pip(
					list, resources, small_font,
					labrador::Vector2F(px, center_y),
					palette.mana_generic,
					"+" + std::to_string(colors.size()),
					radius);
				return;
			}

			const std::size_t keep_right = max_fit - 1u;
			const std::size_t omitted = colors.size() - keep_right;
			for (std::size_t i = 0; i < keep_right; ++i)
			{
				const rules::ManaColor mc = colors[colors.size() - 1u - i];
				draw_mana_pip(
					list, resources, small_font,
					labrador::Vector2F(px, center_y),
					palette.mana_colors[rules::color_index(mc)],
					std::string(1, rules::to_char(mc)),
					radius,
					mc);
				px -= step;
			}
			draw_mana_pip(
				list, resources, small_font,
				labrador::Vector2F(px, center_y),
				palette.mana_generic,
				"+" + std::to_string(omitted),
				radius);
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
			if (card.type == rules::CardType::artifact && card.is_equipment)
			{
				line += " - equipment";
			}
			else if (card.type == rules::CardType::enchantment && rules::is_saga(card))
			{
				line += " - " + format_saga_range_label(card);
			}
			else if (card.type == rules::CardType::enchantment && card.is_aura)
			{
				line += " - aura";
			}
			if (!card.subtypes.empty())
			{
				line += " - ";
				for (std::size_t i = 0; i < card.subtypes.size(); ++i)
				{
					if (i > 0) line += " ";
					line += card.subtypes[i];
				}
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
	}

	std::string format_roman_numeral(int value)
	{
		switch (value)
		{
		case 1: return "I";
		case 2: return "II";
		case 3: return "III";
		case 4: return "IV";
		case 5: return "V";
		case 6: return "VI";
		default: return std::to_string(value);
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
			return cost.count > 1
				? ("COST: SAC " + std::to_string(cost.count))
				: "COST: SAC";
		}
		if (cost.kind == rules::AdditionalCostKind::discard_card)
		{
			return cost.count > 1
				? ("COST: DISC " + std::to_string(cost.count))
				: "COST: DISC";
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
			if (def.keywords.has(rules::Keyword::double_strike)) return "2ST";
			if (def.keywords.has(rules::Keyword::flying)) return "FLY";
			if (def.keywords.has(rules::Keyword::deathtouch)) return "DTH";
			if (def.keywords.has(rules::Keyword::first_strike)) return "FST";
			if (def.keywords.has(rules::Keyword::prowess)) return "PRW";
			if (def.keywords.has(rules::Keyword::vigilance)) return "VIG";
			if (def.keywords.has(rules::Keyword::haste)) return "HST";
			if (def.keywords.has(rules::Keyword::trample)) return "TRM";
			if (def.keywords.has(rules::Keyword::lifelink)) return "LFK";
			if (def.keywords.has(rules::Keyword::reach)) return "RCH";
			if (def.keywords.has(rules::Keyword::menace)) return "MEN";
			if (def.keywords.has(rules::Keyword::hexproof)) return "HEX";
			if (def.keywords.has(rules::Keyword::indestructible)) return "IND";
			if (def.keywords.has(rules::Keyword::cant_attack)) return "!ATK";
			if (def.keywords.has(rules::Keyword::cant_block)) return "!BLK";
			if (def.keywords.has(rules::Keyword::defender)) return "DEF";
			if (def.keywords.has(rules::Keyword::flash)) return "FLS";
			if (def.ward_cost > 0) return format_ward_label(def.ward_cost);
			return "CRTR";
		}
		if ((def.type == rules::CardType::artifact && def.is_equipment) ||
			(def.type == rules::CardType::enchantment && def.is_aura))
		{
			const std::string bonus = format_granted_bonuses(def);
			if (!bonus.empty()) return bonus;
			return def.is_equipment ? "EQP" : "AURA";
		}
		const auto effs = rules::resolved_effects(def.effect, def.effects);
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
		{
			return (def.has_x_cost && eff.use_x) ? "X" : std::to_string(eff.amount);
		};
		switch (eff.kind)
		{
		case rules::EffectKind::deal_damage:
			return "DMG " + amount_text();
		case rules::EffectKind::destroy_creature:
			return "KILL";
		case rules::EffectKind::tap_creature:
			return "TAP";
		case rules::EffectKind::buff_until_eot:
			return "+" + std::to_string(eff.power_delta) + "/+" +
				std::to_string(eff.toughness_delta);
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
			if (!def.activated_abilities.empty()) return "ACT";
			if (!def.modal_options.empty()) return "MOD";
			if (def.flashback_cost.has_value()) return "FB";
			if (def.cycling_cost.has_value()) return "CYC";
			if (def.additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature) return "SAC";
			if (def.additional_cost.kind == rules::AdditionalCostKind::discard_card) return "DSC";
			return nullptr;
		}
		std::uint32_t mask = 0;
		for (const rules::TriggerDef& trg : def.triggers)
		{
			mask |= (std::uint32_t{ 1 } << static_cast<std::uint32_t>(trg.event));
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
		case rules::TriggerEvent::when_enters: return "ETB";
		case rules::TriggerEvent::when_dies: return "DIES";
		case rules::TriggerEvent::when_attacks: return "ATK";
		case rules::TriggerEvent::when_deals_combat_damage: return "HIT";
		case rules::TriggerEvent::at_upkeep: return "UPK";
		case rules::TriggerEvent::at_end_step: return "END";
		case rules::TriggerEvent::when_cast_noncreature: return "CST";
		case rules::TriggerEvent::when_gains_life: return "LFE";
		case rules::TriggerEvent::when_any_creature_dies: return "MORT";
		}
		return "TRG";
	}

	std::string format_combat_trade_badge(
		bool self_dies,
		bool opponent_dies,
		int trample_damage)
	{
		if (trample_damage > 0)
		{
			return "TRMP " + std::to_string(trample_damage);
		}
		if (self_dies && opponent_dies)
		{
			return "TRADE";
		}
		if (opponent_dies)
		{
			return "KILL";
		}
		if (self_dies)
		{
			return "DIES";
		}
		return {};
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
		const TokenStackVisual* stack,
		const rules::MatchState* match,
		const rules::CardCatalog* catalog,
		int attached_count,
		bool show_act_badge)
	{
		const float cam_scale = list.camera().scale;
		const labrador::Colour accent = card_accent_colour(def, palette);
		const labrador::Colour base_border = highlight_border(highlight, palette);
		const bool draw_tapped = (stack != nullptr) ? (stack->untapped_count == 0) : perm.tapped;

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

		// Tapped tiles use a crisp unrotated dimmed/inset frame with corner dog-ear
		// and high-contrast TAP badge so contents never protrude past the border.
		const labrador::RectangleF tile_rect = draw_tapped
			? labrador::RectangleF(
				rect.x + 1.0f,
				rect.y + 1.0f,
				std::max(0.0f, rect.width - 2.0f),
				std::max(0.0f, rect.height - 2.0f))
			: rect;
		const labrador::Colour frame_border = (draw_tapped && highlight == TileHighlight::normal)
			? dim_colour(base_border, palette.bg, 0.72f)
			: base_border;
		const labrador::Colour frame_fill = draw_tapped
			? dim_colour(palette.panel, palette.bg, 0.50f)
			: palette.panel;
		const labrador::Colour header_accent = draw_tapped
			? dim_colour(accent, palette.bg, 0.62f)
			: accent;

		if (draw_tapped)
		{
			list.draw_rect(rect, labrador::Colour::black.premultiplied(0.45f));
		}
		draw_panel(list, tile_rect, frame_border, frame_fill, 1.5f);

		// Color header strip.
		list.draw_rect(
			labrador::RectangleF(tile_rect.x + 2.0f, tile_rect.y + 2.0f,
				std::max(0.0f, tile_rect.width - 4.0f), 9.0f),
			header_accent);

		const float dog_ear_size = draw_tapped ? 7.0f : 0.0f;
		const float name_max_w = std::max(0.0f, tile_rect.width - 6.0f - (draw_tapped ? (dog_ear_size - 1.0f) : 0.0f));
		const std::string short_name =
			truncate_text(resources, small_font, def.name, name_max_w, cam_scale);
		draw_ui_text(
			list,
			small_font,
			short_name,
			labrador::Vector2F(std::floor(tile_rect.x + 3.0f), std::floor(tile_rect.y + 2.0f)),
			contrasting_ink(header_accent));

		if (draw_tapped)
		{
			const float rx = tile_rect.x + tile_rect.width;
			const float ry = tile_rect.y;
			const std::array<labrador::Vector2F, 3> cutout = {{
				labrador::Vector2F(rx - dog_ear_size, ry),
				labrador::Vector2F(rx, ry),
				labrador::Vector2F(rx, ry + dog_ear_size),
			}};
			list.draw_polygon(cutout, palette.bg);
			const std::array<labrador::Vector2F, 3> flap = {{
				labrador::Vector2F(rx - dog_ear_size, ry),
				labrador::Vector2F(rx - dog_ear_size, ry + dog_ear_size),
				labrador::Vector2F(rx, ry + dog_ear_size),
			}};
			list.draw_polygon(flap, palette.accent);
		}

		// Art band (pack PNG art or palette-tinted pixel silhouette fallback).
		const labrador::RectangleF art_rect(
			tile_rect.x + 3.0f,
			tile_rect.y + 12.0f,
			std::max(0.0f, tile_rect.width - 6.0f),
			20.0f);
		list.draw_rect(art_rect, palette.bg);
		if (assets == nullptr ||
			!assets->draw_card_art(list, resources, card_art_key(def), art_rect))
		{
			const float sil_w = std::max(0.0f, art_rect.width - 18.0f);
			if (sil_w > 0.0f)
			{
				list.draw_rect(
					labrador::RectangleF(art_rect.x + 9.0f, art_rect.y + 4.0f, sil_w, 12.0f),
					accent.premultiplied(0.45f));
			}
		}
		if (draw_tapped)
		{
			list.draw_rect(art_rect, labrador::Colour::black.premultiplied(0.30f));
		}

		const rules::KeywordFlags eff_kw = (match != nullptr && catalog != nullptr)
			? rules::effective_keywords(*match, perm, *catalog)
			: def.keywords;
		const bool show_sick = (stack != nullptr)
			? (stack->ready_count == 0 && stack->untapped_count > 0 && !eff_kw.has(rules::Keyword::haste))
			: (perm.summoning_sick && !eff_kw.has(rules::Keyword::haste));
		if (show_sick)
		{
			draw_ui_text(
				list,
				small_font,
				"Z",
				labrador::Vector2F(std::floor(art_rect.x + 2.0f), std::floor(art_rect.y + 1.0f)),
				palette.text_muted);
		}

		const int shown_ward = (match != nullptr && catalog != nullptr)
			? rules::effective_ward_cost(*match, perm, *catalog)
			: def.ward_cost;
		float bottom_right_limit = art_rect.x + art_rect.width - 1.0f;
		if (shown_ward > 0 && stack == nullptr)
		{
			const std::string ward_text = format_ward_label(shown_ward);
			const float ww = std::min(
				std::max(0.0f, art_rect.width - 2.0f),
				std::max(28.0f, measure_ui_text(resources, small_font, ward_text, cam_scale).x + 4.0f));
			const labrador::RectangleF ward_box(
				art_rect.x + art_rect.width - ww - 1.0f,
				art_rect.y + art_rect.height - 9.5f,
				ww,
				9.0f);
			if (colorblind_mode())
			{
				draw_panel(list, ward_box, labrador::Colour(8, 10, 14), palette.mana_colors[1], 1.0f);
			}
			else
			{
				list.draw_rect(ward_box, palette.mana_colors[1]);
			}
			draw_centered_text(
				list, resources, small_font, ward_box,
				ward_text, contrasting_ink(palette.mana_colors[1]));
			bottom_right_limit = ward_box.x - 1.5f;
		}

		float top_right_limit = art_rect.x + art_rect.width - 1.0f;
		float top_left_x = art_rect.x + 1.0f + (show_sick ? 7.0f : 0.0f);
		if (stack != nullptr)
		{
			// Prominent xN badge in top-right of art area.
			const std::string count_text = "x" + std::to_string(stack->total_count);
			const float pill_w = std::min(
				std::max(0.0f, art_rect.width - 2.0f),
				std::max(16.0f, measure_ui_text(resources, small_font, count_text, cam_scale).x + 6.0f));
			const labrador::RectangleF count_box(
				art_rect.x + art_rect.width - pill_w - 1.0f,
				art_rect.y + 1.0f,
				pill_w,
				9.5f);
			list.draw_rect(count_box, palette.accent);
			draw_centered_text(
				list, resources, small_font, count_box,
				count_text, contrasting_ink(palette.accent));
			top_right_limit = count_box.x - 1.5f;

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
				const float sw = std::max(16.0f, measure_ui_text(resources, small_font, status_text, cam_scale).x + 5.0f);
				const labrador::RectangleF status_box(
					art_rect.x + 1.0f,
					art_rect.y + art_rect.height - 10.0f,
					std::min(std::max(0.0f, art_rect.width - 2.0f), sw),
					9.5f);
				if (colorblind_mode())
				{
					draw_panel(list, status_box, labrador::Colour(8, 10, 14), status_bg, 1.0f);
				}
				else
				{
					list.draw_rect(status_box, status_bg);
				}
				draw_centered_text(
					list, resources, small_font, status_box,
					status_text, contrasting_ink(status_bg));
			}

			if (draw_tapped)
			{
				const float tap_x = top_left_x;
				const float tap_w = std::min(
					std::max(0.0f, top_right_limit - tap_x),
					std::max(16.0f, measure_ui_text(resources, small_font, "TAP", cam_scale).x + 4.0f));
				if (tap_w >= 12.0f)
				{
					const labrador::RectangleF tap_box(
						tap_x, art_rect.y + 1.0f, tap_w, 9.0f);
					draw_panel(list, tap_box, labrador::Colour(8, 10, 14), palette.accent, 1.0f);
					draw_centered_text(
						list, resources, small_font, tap_box,
						tap_w >= 15.0f ? "TAP" : "T", contrasting_ink(palette.accent));
					top_left_x = tap_box.x + tap_box.width + 1.5f;
				}
			}
		}
		else if (perm.tapped)
		{
			const float max_tap_w = std::max(0.0f, art_rect.x + art_rect.width - 1.0f - top_left_x);
			const float desired_w = std::max(16.0f, measure_ui_text(resources, small_font, "TAP", cam_scale).x + 4.0f);
			const float tap_w = (desired_w <= max_tap_w) ? desired_w : std::min(max_tap_w, 12.0f);
			if (tap_w >= 8.0f)
			{
				const labrador::RectangleF tap_box(
					art_rect.x + art_rect.width - 1.0f - tap_w,
					art_rect.y + 1.0f,
					tap_w,
					9.0f);
				draw_panel(list, tap_box, labrador::Colour(8, 10, 14), palette.accent, 1.0f);
				draw_centered_text(
					list, resources, small_font, tap_box,
					tap_w >= 15.0f ? "TAP" : "T", contrasting_ink(palette.accent));
				top_right_limit = tap_box.x - 1.5f;
			}
		}

		int equip_count = 0;
		int aura_count = 0;
		if (match != nullptr && catalog != nullptr)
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
		float bottom_left_x = art_rect.x + 1.0f;
		const int total_attached = std::max(attached_count, equip_count + aura_count);
		if (total_attached > 0 && stack == nullptr)
		{
			std::string att_text;
			if (equip_count > 0 && aura_count > 0) att_text = "EA" + std::to_string(total_attached);
			else if (equip_count > 0) att_text = equip_count > 1 ? ("E" + std::to_string(equip_count)) : "EQ";
			else if (aura_count > 0) att_text = aura_count > 1 ? ("A" + std::to_string(aura_count)) : "AU";
			else att_text = "+" + std::to_string(total_attached);
			const float max_aw = std::max(0.0f, bottom_right_limit - bottom_left_x);
			const float aw = std::min(max_aw, std::max(14.0f, measure_ui_text(resources, small_font, att_text, cam_scale).x + 4.0f));
			if (aw >= 10.0f)
			{
				const labrador::RectangleF att_box(
					bottom_left_x,
					art_rect.y + art_rect.height - 9.5f,
					aw, 9.0f);
				const labrador::Colour att_bg = equip_count > 0 ? palette.accent : palette.mana_colors[2];
				if (colorblind_mode())
				{
					draw_panel(list, att_box, labrador::Colour(8, 10, 14), att_bg, 1.0f);
				}
				else
				{
					list.draw_rect(att_box, att_bg);
				}
				draw_centered_text(list, resources, small_font, att_box, att_text, contrasting_ink(att_bg));
				bottom_left_x = att_box.x + att_box.width + 1.5f;
			}
		}

		if (show_act_badge && stack == nullptr)
		{
			const float act_w = std::max(18.0f, measure_ui_text(resources, small_font, "ACT", cam_scale).x + 4.0f);
			const float bottom_avail = bottom_right_limit - bottom_left_x;
			if (bottom_avail >= act_w)
			{
				const labrador::RectangleF act_box(
					bottom_left_x, art_rect.y + art_rect.height - 9.5f, act_w, 9.0f);
				draw_panel(list, act_box, labrador::Colour(8, 10, 14), palette.accent, 1.0f);
				draw_centered_text(list, resources, small_font, act_box, "ACT", contrasting_ink(palette.accent));
			}
			else if (top_right_limit - top_left_x >= act_w)
			{
				const labrador::RectangleF act_box(
					top_left_x, art_rect.y + 1.0f, act_w, 9.0f);
				draw_panel(list, act_box, labrador::Colour(8, 10, 14), palette.accent, 1.0f);
				draw_centered_text(list, resources, small_font, act_box, "ACT", contrasting_ink(palette.accent));
			}
			else if (bottom_avail >= 10.0f)
			{
				const labrador::RectangleF act_box(
					bottom_left_x, art_rect.y + art_rect.height - 9.5f, bottom_avail, 9.0f);
				draw_panel(list, act_box, labrador::Colour(8, 10, 14), palette.accent, 1.0f);
				draw_centered_text(list, resources, small_font, act_box, "A", contrasting_ink(palette.accent));
			}
		}

		// Keywords row + optional +1/+1 counter badge (reserve ctr_box bounds before drawing keywords).
		const int shown_counters = (stack != nullptr) ? stack->max_plus_counters : perm.plus_one_counters;
		std::string counter_text;
		std::optional<labrador::RectangleF> ctr_box;
		if (shown_counters > 0)
		{
			counter_text = "+" + std::to_string(shown_counters);
			if (stack != nullptr && stack->has_mixed_stats)
			{
				counter_text += "*";
			}
			const float pill_w = std::min(
				std::max(0.0f, tile_rect.width - 6.0f),
				std::max(15.0f, measure_ui_text(resources, small_font, counter_text, cam_scale).x + 5.0f));
			ctr_box = labrador::RectangleF(
				tile_rect.x + tile_rect.width - 3.0f - pill_w,
				tile_rect.y + 34.0f,
				pill_w,
				9.5f);
		}

		const float kw_x = tile_rect.x + 3.0f;
		const float kw_right = ctr_box.has_value()
			? (ctr_box->x - 1.5f)
			: (tile_rect.x + tile_rect.width - 3.0f);
		draw_keyword_badges(
			list, resources, small_font,
			kw_x, tile_rect.y + 34.0f, eff_kw, palette, std::max(0.0f, kw_right - kw_x));

		if (ctr_box.has_value())
		{
			if (colorblind_mode())
			{
				draw_panel(list, *ctr_box, labrador::Colour(8, 10, 14), palette.accent, 1.0f);
			}
			else
			{
				list.draw_rect(*ctr_box, palette.accent);
			}
			draw_centered_text(
				list, resources, small_font, *ctr_box,
				counter_text, contrasting_ink(palette.accent));
		}

		// P/T box (computed before damage badge so narrow tiles never collide).
		const int eff_p = (match != nullptr && catalog != nullptr)
			? rules::effective_power(*match, perm, *catalog)
			: rules::effective_power(perm, def);
		const int eff_t = (match != nullptr && catalog != nullptr)
			? rules::effective_toughness(*match, perm, *catalog)
			: rules::effective_toughness(perm, def);
		const bool buffed = (shown_counters > 0 || perm.temp_power > 0 || perm.temp_toughness > 0 ||
			eff_p > def.power || eff_t > def.toughness);
		const int shown_damage = (stack != nullptr) ? stack->max_damage : perm.damage;
		const bool hurt = (shown_damage > 0 || perm.temp_toughness < 0 || eff_t < def.toughness);
		const labrador::Colour pt_bg = hurt
			? palette.danger
			: (buffed ? palette.success : palette.panel_alt);
		std::string pt_text = std::to_string(eff_p) + "/" + std::to_string(eff_t);
		if (stack != nullptr && stack->has_mixed_stats && shown_counters == 0)
		{
			pt_text += "*";
		}
		const float pt_w = std::min(
			std::max(0.0f, tile_rect.width - 6.0f),
			std::max(23.0f, measure_ui_text(resources, small_font, pt_text, cam_scale).x + 6.0f));
		const labrador::RectangleF pt_box(
			tile_rect.x + tile_rect.width - 3.0f - pt_w,
			tile_rect.y + tile_rect.height - 14.0f,
			pt_w,
			11.0f);

		// Damage marker badge if damaged.
		if (shown_damage > 0)
		{
			const std::string dmg_text = "-" + std::to_string(shown_damage);
			const float max_dmg_w = std::max(0.0f, pt_box.x - 1.5f - (tile_rect.x + 3.0f));
			if (max_dmg_w >= 10.0f)
			{
				const float measured_w =
					measure_ui_text(resources, small_font, dmg_text, cam_scale).x + 4.0f;
				const float dmg_w = std::min(max_dmg_w, std::max(14.0f, measured_w));
				const labrador::RectangleF dmg_box(
					tile_rect.x + 3.0f, tile_rect.y + tile_rect.height - 14.0f, dmg_w, 11.0f);
				if (colorblind_mode())
				{
					draw_panel(list, dmg_box, labrador::Colour(8, 10, 14), palette.danger, 1.0f);
				}
				else
				{
					list.draw_rect(dmg_box, palette.danger);
				}
				draw_centered_text(list, resources, small_font, dmg_box,
					dmg_text, labrador::Colour::white);
			}
		}

		if (colorblind_mode())
		{
			draw_panel(list, pt_box, labrador::Colour(248, 246, 240), pt_bg, 1.0f);
		}
		else
		{
			list.draw_rect(pt_box, pt_bg);
		}
		draw_centered_text(
			list, resources, small_font, pt_box,
			pt_text,
			contrasting_ink(pt_bg));

		if (flash_alpha > 0.01f)
		{
			list.draw_rect(tile_rect, labrador::Colour::white.premultiplied(flash_alpha));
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
		const float cam_scale = list.camera().scale;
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

		const float mana_max_w = std::max(0.0f, rect.width - 6.0f);
		if (def.type != rules::CardType::land)
		{
			draw_mana_cost(
				list, resources, small_font,
				rect.x + rect.width - 3.0f, rect.y + 8.5f,
				def.cost, palette, 4.0f, mana_max_w, def.has_x_cost);
		}
		else
		{
			draw_land_mana_pips(
				list, resources, small_font,
				rect.x + rect.width - 3.0f, rect.y + 8.5f,
				rules::card_mana_colors(def), palette, 4.2f, mana_max_w);
		}

		// Card name wrapped/truncated.
		const std::string name_line =
			truncate_text(resources, small_font, def.name, rect.width - 6.0f, cam_scale);
		draw_ui_text(
			list,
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

		// Bottom type/P/T pill (computed early so stacked badge rows stay inside bounds).
		const labrador::RectangleF pill(
			rect.x + 3.0f, rect.y + rect.height - 15.0f, rect.width - 6.0f, 12.0f);

		// Stacked badge zone: keywords, trigger tag, ward, and v3.0 tags without mutual suppression.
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
				draw_panel(list, trg_box, labrador::Colour(8, 10, 14), palette.accent, 1.0f);
			}
			else
			{
				list.draw_rect(trg_box, palette.accent);
			}
			draw_centered_text(
				list, resources, small_font, trg_box,
				trg_label, contrasting_ink(palette.accent));
		};

		auto draw_secondary_row = [&](float y)
		{
			if (has_ward && has_v3)
			{
				const std::string short_ward = "W" + std::to_string(def.ward_cost);
				const float ww = std::min(
					inner_w,
					std::max(14.0f, measure_ui_text(resources, small_font, short_ward, cam_scale).x + 4.0f));
				const labrador::RectangleF ward_box(rect.x + 3.0f, y, ww, 9.0f);
				if (colorblind_mode())
				{
					draw_panel(list, ward_box, labrador::Colour(8, 10, 14), palette.mana_colors[1], 1.0f);
				}
				else
				{
					list.draw_rect(ward_box, palette.mana_colors[1]);
				}
				draw_centered_text(
					list, resources, small_font, ward_box,
					short_ward, contrasting_ink(palette.mana_colors[1]));
				const float v3_x = ward_box.x + ward_box.width + 2.0f;
				const float v3_w = std::max(0.0f, (rect.x + rect.width - 3.0f) - v3_x);
				if (v3_w >= 8.0f)
				{
					draw_centered_text(
						list, resources, small_font,
						labrador::RectangleF(v3_x, y, v3_w, 9.5f),
						truncate_text(resources, small_font, hand_v3_label, v3_w, cam_scale),
						palette.accent);
				}
			}
			else if (has_ward)
			{
				draw_centered_text(
					list, resources, small_font,
					labrador::RectangleF(rect.x + 2.0f, y, rect.width - 4.0f, 10.0f),
					truncate_text(resources, small_font, ward_label, rect.width - 4.0f, cam_scale),
					palette.mana_colors[1]);
			}
			else if (has_v3)
			{
				draw_centered_text(
					list, resources, small_font,
					labrador::RectangleF(rect.x + 2.0f, y, rect.width - 4.0f, 10.0f),
					truncate_text(resources, small_font, hand_v3_label, rect.width - 4.0f, cam_scale),
					palette.accent);
			}
		};

		if (has_kw)
		{
			const float tag_w = show_trg
				? std::min(inner_w, std::max(18.0f, measure_ui_text(resources, small_font, trg_label, cam_scale).x + 4.0f))
				: 0.0f;
			const bool has_secondary = has_ward || has_v3;
			const bool trg_inline = show_trg && (!has_two_rows || has_secondary || (inner_w - tag_w - 1.5f) >= 24.0f);
			const float kw_max_w = trg_inline
				? std::max(0.0f, inner_w - tag_w - 1.5f)
				: inner_w;
			draw_keyword_badges(
				list, resources, small_font,
				rect.x + 3.0f, row1_y, def.keywords, palette, kw_max_w);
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
					std::max(18.0f, measure_ui_text(resources, small_font, trg_label, cam_scale).x + 4.0f));
				draw_trg_pill(std::floor(rect.x + (rect.width - tag_w) * 0.5f), row2_y, tag_w);
			}
		}
		else if (show_trg)
		{
			const float tag_w = std::min(
				inner_w,
				std::max(18.0f, measure_ui_text(resources, small_font, trg_label, cam_scale).x + 4.0f));
			draw_trg_pill(std::floor(rect.x + (rect.width - tag_w) * 0.5f), row1_y + 1.0f, tag_w);
		}
		else
		{
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(rect.x + 2.0f, row1_y, rect.width - 4.0f, 12.0f),
				truncate_text(resources, small_font, short_effect_hint(def), rect.width - 4.0f, cam_scale),
				palette.text_muted);
		}

		// Bottom type/P/T pill fill (high-contrast border on lands / colorblind mode).
		const labrador::Colour pill_fill = playable ? palette.success.premultiplied(0.28f) : palette.bg;
		if (colorblind_mode())
		{
			draw_panel(list, pill,
				def.type == rules::CardType::land ? accent : (playable ? palette.success : palette.text),
				pill_fill, 1.0f);
		}
		else
		{
			list.draw_rect(pill, pill_fill);
		}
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
		std::string_view stack_summary,
		const rules::MatchState* match,
		const rules::CardCatalog* catalog,
		std::string_view attached_summary,
		float view_height)
	{
		if (draw_backdrop)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, view_height),
				labrador::Colour::black.premultiplied(0.72f));
		}

		const float cam_scale = list.camera().scale;
		const float frame_y = 76.0f + std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
		const labrador::RectangleF frame(16.0f, frame_y, 256.0f, 326.0f);
		const labrador::Colour accent = card_accent_colour(def, palette);
		draw_panel(list, frame, accent, palette.panel, 2.5f);

		// Card header bar with name & inline mana pips.
		const labrador::RectangleF header(frame.x + 4.0f, frame.y + 4.0f, frame.width - 8.0f, 28.0f);
		list.draw_rect(header, accent);
		const std::string title = truncate_text(resources, mono_font, def.name, 168.0f, cam_scale);
		draw_ui_text(
			list,
			mono_font, title,
			labrador::Vector2F(std::floor(header.x + 6.0f), std::floor(header.y + 7.0f)),
			contrasting_ink(accent));
		const float header_mana_max_w = std::max(0.0f, header.width - 168.0f - 12.0f);
		if (def.type != rules::CardType::land)
		{
			draw_mana_cost(
				list, resources, small_font,
				header.x + header.width - 6.0f, header.y + header.height * 0.5f,
				def.cost, palette, 5.5f, header_mana_max_w, def.has_x_cost);
		}
		else
		{
			draw_land_mana_pips(
				list, resources, small_font,
				header.x + header.width - 6.0f, header.y + header.height * 0.5f,
				rules::card_mana_colors(def), palette, 5.5f, header_mana_max_w);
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
			truncate_text(resources, mono_font, format_card_meta(def), frame.width - 54.0f, cam_scale);
		draw_ui_text(
			list,
			mono_font,
			meta_text,
			labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(frame.y + 150.0f)),
			palette.accent);
		if (def.is_token)
		{
			draw_ui_text(
				list,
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
			draw_ui_text(
				list,
				small_font,
				rarity_short_label(def.rarity),
				labrador::Vector2F(std::floor(frame.x + frame.width - 20.0f), std::floor(frame.y + 152.0f)),
				rar_colour);
		}

		// Keyword pills, ward cost & trigger indicator row.
		float text_y = frame.y + 174.0f;
		const char* trg_label = trigger_badge_label(def);
		const rules::KeywordFlags shown_kw = (perm != nullptr && match != nullptr && catalog != nullptr)
			? rules::effective_keywords(*match, *perm, *catalog)
			: def.keywords;
		const int shown_ward = (perm != nullptr && match != nullptr && catalog != nullptr)
			? rules::effective_ward_cost(*match, *perm, *catalog)
			: def.ward_cost;
		const std::string ward_label = format_ward_label(shown_ward);
		if (!shown_kw.empty() || !ward_label.empty() || trg_label != nullptr)
		{
			float right_x = frame.x + frame.width - 12.0f;
			std::optional<labrador::RectangleF> trg_box;
			if (trg_label != nullptr)
			{
				const float tag_w = std::max(22.0f,
					measure_ui_text(resources, small_font, trg_label, cam_scale).x + 6.0f);
				trg_box = labrador::RectangleF(right_x - tag_w, text_y, tag_w, 10.0f);
				right_x -= tag_w + 3.0f;
			}
			std::optional<labrador::RectangleF> ward_box;
			if (!ward_label.empty())
			{
				const float ww = std::max(34.0f,
					measure_ui_text(resources, small_font, ward_label, cam_scale).x + 6.0f);
				ward_box = labrador::RectangleF(right_x - ww, text_y, ww, 10.0f);
				right_x -= ww + 3.0f;
			}

			const float kw_x = frame.x + 12.0f;
			draw_keyword_badges(
				list, resources, small_font, kw_x, text_y, shown_kw, palette,
				std::max(0.0f, right_x - kw_x));

			if (trg_box.has_value())
			{
				if (colorblind_mode())
				{
					draw_panel(list, *trg_box, labrador::Colour(8, 10, 14), palette.accent, 1.0f);
				}
				else
				{
					list.draw_rect(*trg_box, palette.accent);
				}
				draw_centered_text(
					list, resources, small_font, *trg_box,
					trg_label, contrasting_ink(palette.accent));
			}
			if (ward_box.has_value())
			{
				if (colorblind_mode())
				{
					draw_panel(list, *ward_box, labrador::Colour(8, 10, 14), palette.mana_colors[1], 1.0f);
				}
				else
				{
					list.draw_rect(*ward_box, palette.mana_colors[1]);
				}
				draw_centered_text(
					list, resources, small_font, *ward_box,
					ward_label, contrasting_ink(palette.mana_colors[1]));
			}
			text_y += 14.0f;
		}

		// Optional equipment/aura stat line (equip cost + granted stats/keywords).
		std::string equip_info;
		if (def.type == rules::CardType::artifact && def.is_equipment)
		{
			equip_info = "Equip " + rules::format_mana_cost(def.equip_cost);
			const std::string bonus = format_granted_bonuses(def);
			if (!bonus.empty()) equip_info += " -> " + bonus;
		}
		else if (def.type == rules::CardType::enchantment && def.is_aura)
		{
			const std::string bonus = format_granted_bonuses(def);
			if (!bonus.empty()) equip_info = "Grants " + bonus;
		}
		if (!equip_info.empty())
		{
			draw_ui_text(
				list,
				small_font,
				truncate_text(resources, small_font, equip_info, frame.width - 24.0f, cam_scale),
				labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(text_y)),
				palette.accent);
			text_y += 12.0f;
		}

		// Optional v3.0 mechanic pills (Modal, Cycling, Flashback, Saga, X, Additional Cost).
		{
			std::string v3_info;
			auto append_v3 = [&v3_info](const std::string& part)
			{
				if (part.empty()) return;
				if (!v3_info.empty()) v3_info += " | ";
				v3_info += part;
			};
			if (def.has_x_cost) append_v3("X");
			if (!def.modal_options.empty()) append_v3("MODAL");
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
					append_v3("SAGA " + format_roman_numeral(perm->saga_lore_counters) +
						"/" + format_roman_numeral(max_ch));
				}
				else
				{
					append_v3(format_saga_range_label(def));
				}
			}
			append_v3(format_additional_cost_label(def.additional_cost));
			if (!v3_info.empty())
			{
				draw_ui_text(
					list,
					small_font,
					truncate_text(resources, small_font, v3_info, frame.width - 24.0f, cam_scale),
					labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(text_y)),
					palette.accent);
				text_y += 12.0f;
			}
		}

		// Rules box with separate clip rects for rules and flavor text plus overflow cue.
		const labrador::RectangleF rules_box(
			frame.x + 12.0f,
			text_y,
			frame.width - 24.0f,
			std::max(0.0f, 94.0f - (text_y - (frame.y + 174.0f))));
		draw_panel(list, rules_box, palette.border, palette.panel_alt, 1.0f);

		const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
		auto push_intersected_clip = [&](const labrador::RectangleF& world_rect)
		{
			labrador::RectangleI clip =
				world_rect_to_clip(world_rect, list.camera(), list.viewport());
			if (prev_clip.has_value())
			{
				const int cx0 = std::max(prev_clip->x, clip.x);
				const int cy0 = std::max(prev_clip->y, clip.y);
				const int cx1 = std::min(prev_clip->x + prev_clip->width, clip.x + clip.width);
				const int cy1 = std::min(prev_clip->y + prev_clip->height, clip.y + clip.height);
				clip = labrador::RectangleI(
					cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
			}
			list.set_clip_rect(clip);
		};

		const float inner_x = rules_box.x + 2.0f;
		const float inner_y = rules_box.y + 2.0f;
		const float inner_w = std::max(0.0f, rules_box.width - 4.0f);
		const float inner_h = std::max(0.0f, rules_box.height - 4.0f);

		const float rules_h = wrapped_rules.empty()
			? 0.0f
			: measure_ui_text(resources, mono_font, wrapped_rules, cam_scale).y;
		const float flavor_h = wrapped_flavor.empty()
			? 0.0f
			: measure_ui_text(resources, small_font, wrapped_flavor, cam_scale).y;

		const bool split_flavor = !wrapped_rules.empty() && !wrapped_flavor.empty();
		const float divider_gap = split_flavor ? 2.0f : 0.0f;
		const float flavor_reserve = wrapped_flavor.empty()
			? 0.0f
			: (wrapped_rules.empty()
				? inner_h
				: std::min(inner_h * 0.42f, flavor_h + 6.0f));
		const float rules_area_h = wrapped_rules.empty()
			? 0.0f
			: std::max(0.0f, inner_h - flavor_reserve - divider_gap);

		const labrador::RectangleF rules_area(inner_x, inner_y, inner_w, rules_area_h);
		const labrador::RectangleF flavor_area(
			inner_x,
			inner_y + rules_area_h + divider_gap,
			inner_w,
			std::max(0.0f, flavor_reserve));

		if (!wrapped_rules.empty() && rules_area.height > 0.0f)
		{
			constexpr float rules_pad_top = 4.0f;
			const bool rules_overflow = (rules_pad_top + rules_h) > (rules_area.height + 0.5f);
			const float cue_h = rules_overflow ? std::min(10.0f, rules_area.height) : 0.0f;
			const labrador::RectangleF rules_clip(
				rules_area.x,
				rules_area.y,
				rules_area.width,
				std::max(0.0f, rules_area.height - cue_h));

			push_intersected_clip(rules_clip);
			draw_ui_text(
				list,
				mono_font, wrapped_rules,
				labrador::Vector2F(std::floor(rules_box.x + 6.0f), std::floor(rules_area.y + rules_pad_top)),
				palette.text);

			if (rules_overflow && cue_h > 0.0f)
			{
				const labrador::RectangleF cue_rect(
					rules_area.x,
					rules_area.y + rules_area.height - cue_h,
					rules_area.width,
					cue_h);
				push_intersected_clip(cue_rect);
				list.draw_rect(cue_rect, palette.bg.premultiplied(0.92f));
				list.draw_rect(
					labrador::RectangleF(cue_rect.x, cue_rect.y, cue_rect.width, 1.0f),
					palette.accent.premultiplied(0.55f));
				if (cue_h >= 7.0f)
				{
					draw_centered_text(
						list, resources, small_font, cue_rect,
						"v MORE v", palette.accent);
				}
			}
		}

		if (split_flavor && inner_w > 0.0f)
		{
			if (prev_clip.has_value())
			{
				list.set_clip_rect(*prev_clip);
			}
			else
			{
				list.clear_clip_rect();
			}
			list.draw_rect(
				labrador::RectangleF(inner_x + 4.0f, inner_y + rules_area_h + 0.5f,
					std::max(0.0f, inner_w - 8.0f), 1.0f),
				palette.border.premultiplied(0.5f));
		}

		if (!wrapped_flavor.empty() && flavor_area.height > 0.0f)
		{
			push_intersected_clip(flavor_area);
			const float flavor_draw_y = wrapped_rules.empty()
				? (rules_box.y + 8.0f)
				: (flavor_area.y + 2.0f);
			draw_ui_text(
				list,
				small_font, wrapped_flavor,
				labrador::Vector2F(std::floor(rules_box.x + 6.0f), std::floor(flavor_draw_y)),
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
			const int p = perm != nullptr
				? ((match != nullptr && catalog != nullptr)
					? rules::effective_power(*match, *perm, *catalog)
					: rules::effective_power(*perm, def))
				: def.power;
			const int t = perm != nullptr
				? ((match != nullptr && catalog != nullptr)
					? rules::effective_toughness(*match, *perm, *catalog)
					: rules::effective_toughness(*perm, def))
				: def.toughness;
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
			draw_ui_text(
				list,
				small_font,
				truncate_text(resources, small_font, stack_summary, max_sum_w, cam_scale),
				labrador::Vector2F(std::floor(frame.x + 12.0f), std::floor(frame.y + 284.0f)),
				palette.accent);
		}
		else if (!attached_summary.empty())
		{
			const float max_sum_w = (def.type == rules::CardType::creature) ? 148.0f : 232.0f;
			draw_ui_text(
				list,
				small_font,
				truncate_text(resources, small_font, attached_summary, max_sum_w, cam_scale),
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
					measure_ui_text(resources, small_font, ctr_label, cam_scale).x + 8.0f);
				const labrador::RectangleF ctr_box(status_x, frame.y + 281.0f, ctr_w, 16.0f);
				list.draw_rect(ctr_box, palette.success);
				draw_centered_text(
					list, resources, small_font, ctr_box,
					ctr_label, contrasting_ink(palette.success));
				status_x += ctr_w + 6.0f;
			}
			std::string status;
			if (perm->tapped) status += "TAPPED ";
			if (perm->summoning_sick && !shown_kw.has(rules::Keyword::haste)) status += "SICK";
			if (!status.empty())
			{
				draw_ui_text(
					list,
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
