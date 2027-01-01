#include "game/duel_hud.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace manaclub::game
{
	namespace
	{
		bool contains_id(std::span<const int> ids, int id) noexcept
		{
			return std::find(ids.begin(), ids.end(), id) != ids.end();
		}
	}

	const char* duel_phase_short_label(rules::Phase phase) noexcept
	{
		switch (phase)
		{
		case rules::Phase::mulligan: return "MULL";
		case rules::Phase::untap: return "UNTAP";
		case rules::Phase::upkeep: return "UPKP";
		case rules::Phase::draw: return "DRAW";
		case rules::Phase::main_1: return "M1";
		case rules::Phase::combat_attackers: return "ATK";
		case rules::Phase::combat_blockers: return "BLK";
		case rules::Phase::combat_first_strike_damage: return "1ST";
		case rules::Phase::combat_damage: return "DMG";
		case rules::Phase::main_2: return "M2";
		case rules::Phase::end: return "END";
		case rules::Phase::cleanup: return "CLN";
		}
		return "";
	}

	std::vector<DuelLandBadge> compute_duel_land_badges(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int controller,
		int human_player,
		const DuelLayoutRects& layout,
		std::span<const int> auto_tap_preview)
	{
		std::array<int, rules::mana_color_count> total{};
		std::array<int, rules::mana_color_count> untapped{};
		std::array<int, rules::mana_color_count> preview{};

		const bool is_human = (controller == human_player);
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (perm.controller != controller)
			{
				continue;
			}
			const rules::CardDef* def = catalog.find(perm.card_id);
			if (def != nullptr && def->type == rules::CardType::land)
			{
				for (const rules::ManaColor mc : rules::card_mana_colors(*def))
				{
					const std::size_t idx = rules::color_index(mc);
					++total[idx];
					if (!perm.tapped)
					{
						++untapped[idx];
					}
					if (is_human && contains_id(auto_tap_preview, perm.instance_id))
					{
						++preview[idx];
					}
				}
			}
		}

		std::vector<DuelLandBadge> badges;
		const float badge_w = is_human ? 32.0f : 24.0f;
		const float badge_h = is_human ? 26.0f : 20.0f;
		const float gap = is_human ? min_touch_target_gap : 1.0f;
		const float y = is_human ? layout.player_land_y : layout.opp_land_y;
		float x = is_human ? 6.0f : 156.0f;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (total[c] <= 0)
			{
				continue;
			}
			const labrador::RectangleF raw_rect(x, y, badge_w, badge_h);
			badges.push_back(DuelLandBadge{
				static_cast<rules::ManaColor>(c),
				mirror_rect_x(raw_rect, layout.left_handed),
				total[c],
				untapped[c],
				preview[c],
			});
			x += badge_w + gap;
		}
		return badges;
	}

	void draw_duel_top_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const PackAssets* assets,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudTopBarModel& model)
	{
		draw_panel(list, layout.opp_bar, pal.border, pal.panel, 1.5f);

		const labrador::Colour opp_life_col = model.opponent_is_legal_target
			? pal.accent
			: (model.opponent_life_flashing ? pal.danger : pal.border);
		draw_panel(list, layout.opp_life_rect, opp_life_col, pal.bg,
			model.opponent_is_legal_target ? 2.0f : 1.5f);
		draw_centered_text(list, resources, mono_font, layout.opp_life_rect,
			std::to_string(model.opponent_life), pal.accent);

		draw_button(list, resources, small_font, layout.opp_gy_btn_rect,
			"G:" + std::to_string(model.opponent_graveyard_count),
			pal, true, model.show_opp_graveyard);
		draw_panel(list, layout.opp_exile_rect,
			model.opponent_exile_count == 0 ? pal.border : pal.accent,
			pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, small_font, layout.opp_exile_rect,
			"E:" + std::to_string(model.opponent_exile_count),
			model.opponent_exile_count == 0 ? pal.text_muted : pal.accent);

		draw_portrait_box(list, resources, small_font, assets,
			model.opponent_portrait, model.opponent_name,
			layout.opp_portrait_rect, pal, pal.border);

		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, model.opponent_name, layout.opp_name_rect.width, model.camera_scale),
			labrador::Vector2F(layout.opp_name_rect.x, layout.opp_name_rect.y + 1.0f),
			pal.text);

		if (!model.modifier_short_tag.empty())
		{
			draw_panel(list, layout.modifier_badge_rect, pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, layout.modifier_badge_rect,
				truncate_text(resources, small_font, model.modifier_short_tag, layout.modifier_badge_rect.width - 4.0f, model.camera_scale),
				pal.accent);
		}

		draw_button(list, resources, small_font, layout.help_btn_rect, "?", pal, true, model.show_rules_help);
		draw_button(list, resources, small_font, layout.log_btn_rect, "LOG", pal, true, model.show_log_modal);
		draw_button(list, resources, small_font, layout.menu_btn_rect, "MENU", pal, true, model.show_menu_overlay);

		const std::string opp_counts =
			"H:" + std::to_string(model.opponent_hand_count) +
			" L:" + std::to_string(model.opponent_library_count);
		draw_ui_text(list, small_font, opp_counts,
			labrador::Vector2F(layout.opp_counts_rect.x, layout.opp_counts_rect.y + 2.0f),
			pal.text_muted);

		for (const DuelLandBadge& badge : model.opponent_lands)
		{
			const labrador::Colour col = pal.mana_colors[rules::color_index(badge.color)];
			draw_panel(list, badge.rect, col, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, badge.rect,
				std::to_string(badge.untapped) + "/" + std::to_string(badge.total), col);
		}
	}

	void draw_duel_center_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudCenterBarModel& model)
	{
		draw_panel(list, layout.center_bar,
			model.highlight_accent ? pal.accent : pal.border,
			pal.panel_alt, 1.5f);

		const std::string turn_hdr =
			"T" + std::to_string(model.turn_number) + " " +
			(model.player_active ? "YOU" : "OPP") + " " +
			duel_phase_short_label(model.phase);
		draw_ui_text(list, mono_font, turn_hdr,
			labrador::Vector2F(layout.center_text_rect.x, layout.center_text_rect.y),
			pal.accent);

		const labrador::Colour status_col = model.status_is_danger
			? pal.danger
			: (model.highlight_accent ? pal.accent : pal.text);
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, model.status_line, layout.center_text_rect.width, model.camera_scale),
			labrador::Vector2F(layout.center_text_rect.x, layout.center_text_rect.y + 15.0f),
			status_col);

		if (model.stack_size > 0)
		{
			draw_button(list, resources, small_font, layout.stack_badge_rect,
				"STACK:" + std::to_string(model.stack_size),
				pal, true, true, true);
		}
	}

	void draw_duel_land_strip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudLandStripModel& model)
	{
		draw_panel(list, layout.player_land_bar, pal.border, pal.panel_alt, 1.0f);

		for (const DuelLandBadge& badge : model.player_lands)
		{
			const labrador::Colour col = pal.mana_colors[rules::color_index(badge.color)];
			const labrador::Colour border = (badge.preview_tap > 0) ? pal.accent : col;
			const float border_w = (badge.preview_tap > 0 || colorblind_mode()) ? 2.0f : 1.0f;
			if (colorblind_mode())
			{
				list.draw_rect(
					labrador::RectangleF(
						badge.rect.x - 1.0f, badge.rect.y - 1.0f,
						badge.rect.width + 2.0f, badge.rect.height + 2.0f),
					labrador::Colour(248, 246, 240));
			}
			draw_panel(list, badge.rect, border,
				badge.preview_tap > 0 ? col.premultiplied(0.28f) : pal.bg,
				border_w);
			if (colorblind_mode())
			{
				draw_mana_pip(
					list, resources, small_font,
					labrador::Vector2F(badge.rect.x + badge.rect.width * 0.5f, badge.rect.y + 7.5f),
					col, std::string(1, rules::to_char(badge.color)), 4.0f, badge.color);
			}
			else
			{
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(badge.rect.x, badge.rect.y + 1.0f, badge.rect.width, 11.0f),
					std::string(1, rules::to_char(badge.color)), col);
			}
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(badge.rect.x, badge.rect.y + 12.0f, badge.rect.width, 12.0f),
				std::to_string(badge.untapped) + "/" + std::to_string(badge.total),
				pal.text);
		}

		const float center_y = layout.player_land_bar.y + layout.player_land_bar.height * 0.5f;
		if (model.mana_pool != nullptr)
		{
			const rules::ManaPool& pool = *model.mana_pool;
			const int total_mana = pool.total();
			if (total_mana > 0)
			{
				if (total_mana <= 3)
				{
					float px = 196.0f;
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						for (int n = 0; n < pool.colored[c]; ++n)
						{
							const labrador::RectangleF raw_slot(px - 5.0f, center_y - 5.0f, 10.0f, 10.0f);
							const labrador::RectangleF placed = mirror_rect_x(raw_slot, layout.left_handed);
							draw_mana_pip(list, resources, small_font,
								labrador::Vector2F(placed.x + 5.0f, placed.y + 5.0f),
								pal.mana_colors[c],
								std::string(1, rules::to_char(static_cast<rules::ManaColor>(c))),
								5.0f,
								static_cast<rules::ManaColor>(c));
							px += 11.0f;
						}
					}
				}
				else
				{
					struct ManaPill
					{
						labrador::Colour color;
						int count = 0;
						std::string label;
					};
					std::vector<ManaPill> pills;
					pills.reserve(rules::mana_color_count);
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						const int count = pool.colored[c];
						if (count <= 0) continue;
						pills.push_back(ManaPill{
							pal.mana_colors[c],
							count,
							std::to_string(count) + rules::to_char(static_cast<rules::ManaColor>(c)),
						});
					}

					const float area_left = 190.0f;
					const float area_right = model.has_undo ? 231.0f : (logical_width - 6.0f);
					const float pill_w = 19.0f;
					const float pill_h = 12.0f;
					const float gap_x = 2.0f;
					const float gap_y = 2.0f;
					const int max_cols = std::max(
						1, static_cast<int>((area_right - area_left + gap_x) / (pill_w + gap_x)));
					const std::size_t max_slots = static_cast<std::size_t>(max_cols * 2);

					if (pills.size() > max_slots)
					{
						int overflow_mana = 0;
						for (std::size_t i = max_slots - 1; i < pills.size(); ++i)
						{
							overflow_mana += pills[i].count;
						}
						pills.resize(max_slots - 1);
						pills.push_back(ManaPill{
							pal.accent,
							overflow_mana,
							"+" + std::to_string(overflow_mana),
						});
					}

					const int rows = static_cast<int>((pills.size() + static_cast<std::size_t>(max_cols) - 1) /
						static_cast<std::size_t>(max_cols));
					const float total_h = static_cast<float>(rows) * pill_h +
						static_cast<float>(rows - 1) * gap_y;
					const float start_y = std::floor(center_y - total_h * 0.5f);

					for (std::size_t i = 0; i < pills.size(); ++i)
					{
						const int row = static_cast<int>(i) / max_cols;
						const int col = static_cast<int>(i) % max_cols;
						const labrador::RectangleF raw_pill(
							area_left + static_cast<float>(col) * (pill_w + gap_x),
							start_y + static_cast<float>(row) * (pill_h + gap_y),
							pill_w, pill_h);
						const labrador::RectangleF pill_rect = mirror_rect_x(raw_pill, layout.left_handed);
						list.draw_rect(pill_rect, pills[i].color);
						draw_centered_text(list, resources, small_font, pill_rect,
							pills[i].label, contrasting_ink(pills[i].color));
					}
				}
			}
		}

		if (model.has_undo)
		{
			draw_button(list, resources, small_font, layout.undo_tap_rect, "UNDO", pal);
		}
	}

	void draw_duel_player_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudPlayerBarModel& model)
	{
		const labrador::Colour plr_life_col = model.player_is_legal_target
			? pal.accent
			: (model.player_life_flashing ? pal.danger : pal.border);
		draw_panel(list, layout.player_life_rect, plr_life_col, pal.panel,
			model.player_is_legal_target ? 2.0f : 1.5f);
		draw_centered_text(list, resources, mono_font, layout.player_life_rect,
			std::to_string(model.player_life), pal.success);

		draw_ui_text(list, small_font,
			"H:" + std::to_string(model.hand_count) +
			" L:" + std::to_string(model.library_count),
			labrador::Vector2F(layout.player_counts_rect.x, layout.player_counts_rect.y + 7.0f),
			pal.text_muted);

		draw_button(list, resources, small_font, layout.player_sup_btn_rect,
			"SUP:" + std::to_string(model.support_count), pal, true, model.support_active);
		draw_panel(list, layout.player_exile_rect,
			model.exile_count == 0 ? pal.border : pal.accent, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, small_font, layout.player_exile_rect,
			"E:" + std::to_string(model.exile_count),
			model.exile_count == 0 ? pal.text_muted : pal.accent);
		draw_button(list, resources, small_font, layout.player_gy_btn_rect,
			"G:" + std::to_string(model.graveyard_count), pal, true, model.graveyard_active);
		if (model.has_flashback)
		{
			draw_panel(list, layout.player_fb_pill_rect, pal.accent, pal.accent, 1.0f);
			draw_centered_text(list, resources, small_font, layout.player_fb_pill_rect,
				"FB", contrasting_ink(pal.accent));
		}
	}

	void draw_duel_banner_strip(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudBannerModel& model)
	{
		if (model.puzzle_mode)
		{
			const labrador::Colour turns_col = model.puzzle_turns_left <= 1 ? pal.danger : pal.accent;
			draw_panel(list, layout.puzzle_turns_rect, turns_col, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, layout.puzzle_turns_rect,
				"WIN IN " + std::to_string(model.puzzle_turns_left), turns_col);
			draw_button(list, resources, small_font, layout.puzzle_hint_btn, "HINT", pal,
				model.puzzle_has_hint, model.puzzle_hint_open);
			draw_button(list, resources, small_font, layout.puzzle_reset_btn, "RESET", pal, true, false);
			draw_panel(list, layout.puzzle_diff_rect, pal.border, pal.panel_alt, 1.0f);
			draw_centered_text(list, resources, small_font, layout.puzzle_diff_rect,
				model.puzzle_difficulty_label, pal.text_muted);
		}
		else if (model.show_tutorial_banner && !model.tutorial_hint.empty())
		{
			draw_panel(list, layout.tutorial_banner_rect, pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, layout.tutorial_banner_rect,
				truncate_text(resources, small_font, model.tutorial_hint, layout.tutorial_banner_rect.width - 8.0f, model.camera_scale),
				pal.accent);
		}
	}

	void draw_duel_bottom_bar(
		labrador::DrawList& list,
		const labrador::RenderResources& resources,
		labrador::FontHandle mono_font,
		labrador::FontHandle small_font,
		const DuelLayoutRects& layout,
		const PaletteColours& pal,
		const DuelHudBottomBarModel& model)
	{
		draw_panel(list, layout.bottom_bar, pal.border, pal.panel, 1.5f);

		const labrador::RectangleF& left_rect = model.use_cycle_widths
			? layout.cycle_left_btn
			: layout.left_action_btn;
		const labrador::RectangleF& mid_rect = model.use_cycle_widths
			? layout.cycle_mid_btn
			: layout.mid_action_btn;

		if (model.left_visible)
		{
			draw_button(list, resources, small_font, left_rect,
				model.left_label, pal, model.left_enabled, model.left_active);
		}
		if (model.mid_visible)
		{
			draw_button(list, resources, small_font, mid_rect,
				model.mid_label, pal, model.mid_enabled, model.mid_active, model.mid_accent);
		}

		draw_button(list, resources, small_font, layout.ctrl_btn, "CTRL",
			pal, true, model.full_control);
		draw_button(list, resources, mono_font, layout.pass_btn,
			model.primary_label, pal, model.primary_enabled, false, model.primary_accent);
	}
}
