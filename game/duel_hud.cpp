#include "game/duel_hud.h"

#include "game/card_renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace manaclub::game
{
	namespace
	{
		bool contains_id(std::span<const int> ids, int id) noexcept
		{
			return std::find(ids.begin(), ids.end(), id) != ids.end();
		}

		bool phase_matches_pip(rules::Phase phase, std::size_t pip_index) noexcept
		{
			switch (pip_index)
			{
			case 0:
				return phase == rules::Phase::untap ||
					phase == rules::Phase::upkeep ||
					phase == rules::Phase::draw;
			case 1:
				return phase == rules::Phase::main_1;
			case 2:
				return phase == rules::Phase::combat_attackers;
			case 3:
				return phase == rules::Phase::combat_blockers;
			case 4:
				return phase == rules::Phase::combat_first_strike_damage;
			case 5:
				return phase == rules::Phase::combat_damage;
			case 6:
				return phase == rules::Phase::main_2;
			case 7:
				return phase == rules::Phase::end ||
					phase == rules::Phase::cleanup;
			default:
				return false;
			}
		}

		struct AbilityManaYield
		{
			int amount = 0;
			int colorless = 0;
			std::array<int, rules::mana_color_count> colored{};
		};

		AbilityManaYield compute_ability_mana_yield(const rules::ActivatedAbilityDef& ab) noexcept
		{
			AbilityManaYield yield;
			const auto add_eff = [&](const rules::SpellEffect& eff) noexcept
			{
				if (eff.kind != rules::EffectKind::add_mana || eff.amount <= 0)
				{
					return;
				}
				yield.amount += eff.amount;
				if (eff.mana_color.has_value())
				{
					yield.colored[rules::color_index(*eff.mana_color)] += eff.amount;
				}
				else
				{
					yield.colorless += eff.amount;
				}
			};
			if (!ab.effects.empty())
			{
				for (const rules::SpellEffect& eff : ab.effects)
				{
					add_eff(eff);
				}
			}
			else
			{
				add_eff(ab.effect);
			}
			return yield;
		}

		struct ManaSourceSummary
		{
			std::array<int, rules::mana_color_count> total_colored{};
			std::array<int, rules::mana_color_count> untapped_colored{};
			std::array<int, rules::mana_color_count> preview_colored{};
			std::array<bool, rules::mana_color_count> has_dual{};
			std::array<bool, rules::mana_color_count> has_non_land{};
			int total_colorless = 0;
			int untapped_colorless = 0;
			bool colorless_has_dual = false;
			bool colorless_has_non_land = false;
			int total_sources = 0;
			int untapped_sources = 0;
			int non_land_total = 0;
			int non_land_untapped = 0;
			bool has_any_dual = false;
		};

		ManaSourceSummary collect_mana_source_summary(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int controller,
			bool track_preview,
			std::span<const int> auto_tap_preview)
		{
			ManaSourceSummary out;
			const rules::OpenManaSummary open = rules::compute_open_mana(match, catalog, controller);
			out.untapped_sources = open.land_mana + open.non_land_mana;
			out.non_land_untapped = open.non_land_mana;
			const bool sorcery_window =
				!rules::match_over(match) &&
				!rules::needs_trigger_target(match) &&
				!rules::needs_scry_choice(match) &&
				!rules::needs_forced_discard(match) &&
				!rules::needs_forced_sacrifice(match, catalog) &&
				!rules::needs_land_fetch(match) &&
				match.active_player == controller &&
				match.priority_player == controller &&
				match.stack.empty() &&
				(match.phase == rules::Phase::main_1 || match.phase == rules::Phase::main_2);

			for (const rules::Permanent& perm : match.battlefield)
			{
				if (perm.controller != controller)
				{
					continue;
				}
				const rules::CardDef* def = catalog.find(perm.card_id);
				if (def == nullptr)
				{
					continue;
				}

				const bool is_land = (def->type == rules::CardType::land);
				bool land_has_tap_mana = false;
				if (is_land)
				{
					const rules::ManaColorList colors = rules::card_mana_colors(*def);
					if (!colors.empty())
					{
						land_has_tap_mana = true;
						++out.total_sources;
						const bool is_dual = (colors.size() >= 2u);
						const bool in_preview = track_preview && contains_id(auto_tap_preview, perm.instance_id);
						if (is_dual)
						{
							out.has_any_dual = true;
						}
						for (const rules::ManaColor mc : colors)
						{
							const std::size_t idx = rules::color_index(mc);
							++out.total_colored[idx];
							if (!perm.tapped)
							{
								++out.untapped_colored[idx];
							}
							if (is_dual)
							{
								out.has_dual[idx] = true;
							}
							if (in_preview)
							{
								++out.preview_colored[idx];
							}
						}
					}
				}

				bool has_excl = false;
				int excl_best_amount = 0;
				int excl_colorless_cap = 0;
				int excl_open_colorless_cap = 0;
				std::array<int, rules::mana_color_count> excl_colored_cap{};
				std::array<int, rules::mana_color_count> excl_open_colored_cap{};

				for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size() && ab_idx < 32u; ++ab_idx)
				{
					const rules::ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
					if (!rules::is_pure_mana_ability(ab) || !ab.mana_cost.empty())
					{
						continue;
					}
					if (ab.tap && land_has_tap_mana)
					{
						continue;
					}
					const AbilityManaYield yield = compute_ability_mana_yield(ab);
					if (yield.amount <= 0)
					{
						continue;
					}

					if (ab.tap || ab.sacrifice_self)
					{
						has_excl = true;
						excl_best_amount = std::max(excl_best_amount, yield.amount);
						excl_colorless_cap = std::max(excl_colorless_cap, yield.colorless);
						for (std::size_t c = 0; c < rules::mana_color_count; ++c)
						{
							excl_colored_cap[c] = std::max(excl_colored_cap[c], yield.colored[c]);
						}
						const bool ab_cost_free =
							rules::effective_ability_cost(match, catalog, controller, ab, {}, def).empty();
						const bool ab_not_spent =
							!ab.once_per_turn ||
							(perm.activated_mask_this_turn & (std::uint32_t{ 1 } << ab_idx)) == 0u;
						const bool ab_charges_ok =
							ab.charge_cost <= 0 || perm.charge_counters >= ab.charge_cost;
						const bool ab_timing_ok = !ab.sorcery_speed || sorcery_window;
						bool ab_tap_ok = true;
						if (ab.tap)
						{
							ab_tap_ok = !perm.tapped && !land_has_tap_mana;
							if (ab_tap_ok && def->type == rules::CardType::creature && perm.summoning_sick)
							{
								ab_tap_ok = rules::effective_keywords(match, perm, catalog)
									.has(rules::Keyword::haste);
							}
						}
						if (ab_cost_free && ab_not_spent && ab_charges_ok && ab_timing_ok && ab_tap_ok)
						{
							excl_open_colorless_cap = std::max(excl_open_colorless_cap, yield.colorless);
							for (std::size_t c = 0; c < rules::mana_color_count; ++c)
							{
								excl_open_colored_cap[c] = std::max(excl_open_colored_cap[c], yield.colored[c]);
							}
						}
					}
					else
					{
						out.total_sources += yield.amount;
						if (!is_land)
						{
							out.non_land_total += yield.amount;
						}
						if (yield.colorless > 0)
						{
							out.total_colorless += yield.colorless;
							if (!is_land)
							{
								out.colorless_has_non_land = true;
							}
						}
						for (std::size_t c = 0; c < rules::mana_color_count; ++c)
						{
							if (yield.colored[c] <= 0)
							{
								continue;
							}
							out.total_colored[c] += yield.colored[c];
							if (!is_land)
							{
								out.has_non_land[c] = true;
							}
						}
						for (const rules::OpenManaProducer& p : open.producers)
						{
							if (p.permanent_id == perm.instance_id && p.is_ability && p.ability_index == ab_idx)
							{
								out.untapped_colorless += yield.colorless;
								for (std::size_t c = 0; c < rules::mana_color_count; ++c)
								{
									out.untapped_colored[c] += yield.colored[c];
								}
								break;
							}
						}
					}
				}

				if (has_excl)
				{
					out.total_sources += excl_best_amount;
					if (!is_land)
					{
						out.non_land_total += excl_best_amount;
					}
					int cap_sum = excl_colorless_cap;
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						cap_sum += excl_colored_cap[c];
					}
					const bool excl_is_dual = (cap_sum > excl_best_amount);
					if (excl_is_dual)
					{
						out.has_any_dual = true;
					}
					if (excl_colorless_cap > 0)
					{
						out.total_colorless += excl_colorless_cap;
						if (excl_is_dual)
						{
							out.colorless_has_dual = true;
						}
						if (!is_land)
						{
							out.colorless_has_non_land = true;
						}
					}
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						if (excl_colored_cap[c] <= 0)
						{
							continue;
						}
						out.total_colored[c] += excl_colored_cap[c];
						if (excl_is_dual)
						{
							out.has_dual[c] = true;
						}
						if (!is_land)
						{
							out.has_non_land[c] = true;
						}
					}
					out.untapped_colorless += excl_open_colorless_cap;
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						out.untapped_colored[c] += excl_open_colored_cap[c];
					}
				}
			}

			// Clamp untapped <= total in case of unexpected rule/ability overlaps.
			out.untapped_sources = std::min(out.untapped_sources, out.total_sources);
			out.non_land_untapped = std::min(out.non_land_untapped, out.non_land_total);
			out.untapped_colorless = std::min(out.untapped_colorless, out.total_colorless);
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				out.untapped_colored[c] = std::min(out.untapped_colored[c], out.total_colored[c]);
			}
			return out;
		}

		void draw_colorblind_mana_pill(
			labrador::DrawList& list,
			const labrador::RectangleF& rect,
			const labrador::Colour& fill,
			const labrador::Colour& panel_bg,
			std::optional<rules::ManaColor> color_hint,
			bool is_overflow)
		{
			const labrador::Colour dark_outline(8, 10, 14);
			const labrador::Colour hi_ring = contrasting_ink(panel_bg);
			const labrador::Colour ink = contrasting_ink(fill);

			const float x0 = rect.x;
			const float y0 = rect.y;
			const float x1 = rect.x + rect.width;
			const float y1 = rect.y + rect.height;
			const float mx = x0 + rect.width * 0.5f;
			const float my = y0 + rect.height * 0.5f;

			if (is_overflow)
			{
				draw_panel(list, rect, dark_outline, fill, 1.0f);
				list.draw_rect(labrador::RectangleF(x0 + 2.0f, y0 + 1.0f, rect.width - 4.0f, 1.0f), ink);
				list.draw_rect(labrador::RectangleF(x0 + 2.0f, y1 - 2.0f, rect.width - 4.0f, 1.0f), ink);
				return;
			}
			if (!color_hint.has_value())
			{
				// Colorless (C): double-ring frame with 4 corner dots.
				draw_panel(list,
					labrador::RectangleF(x0 - 0.5f, y0 - 0.5f, rect.width + 1.0f, rect.height + 1.0f),
					hi_ring, dark_outline, 1.0f);
				draw_panel(list, rect, dark_outline, fill, 1.0f);
				list.draw_rect(labrador::RectangleF(x0 + 1.0f, y0 + 1.0f, 2.0f, 1.0f), ink);
				list.draw_rect(labrador::RectangleF(x1 - 3.0f, y0 + 1.0f, 2.0f, 1.0f), ink);
				list.draw_rect(labrador::RectangleF(x0 + 1.0f, y1 - 2.0f, 2.0f, 1.0f), ink);
				list.draw_rect(labrador::RectangleF(x1 - 3.0f, y1 - 2.0f, 2.0f, 1.0f), ink);
				return;
			}

			switch (*color_hint)
			{
			case rules::ManaColor::white:
				// W: sun-ray bordered pill (top/bottom cardinal ray ticks).
				list.draw_rect(labrador::RectangleF(mx - 2.5f, y0 - 1.5f, 5.0f, rect.height + 3.0f), hi_ring);
				draw_panel(list, rect, hi_ring, fill, 1.0f);
				list.draw_rect(labrador::RectangleF(x0 + 2.0f, y0 + 1.0f, rect.width - 4.0f, 1.5f), ink);
				break;
			case rules::ManaColor::blue:
			{
				// U: drop-crown silhouette (pointed upper center).
				const std::array<labrador::Vector2F, 5> outer = {{
					{ mx, y0 - 1.5f }, { x1 + 0.5f, y0 + 3.0f }, { x1 + 0.5f, y1 + 0.5f },
					{ x0 - 0.5f, y1 + 0.5f }, { x0 - 0.5f, y0 + 3.0f },
				}};
				const std::array<labrador::Vector2F, 5> inner = {{
					{ mx, y0 }, { x1 - 1.0f, y0 + 3.5f }, { x1 - 1.0f, y1 - 1.0f },
					{ x0 + 1.0f, y1 - 1.0f }, { x0 + 1.0f, y0 + 3.5f },
				}};
				list.draw_polygon(outer, hi_ring);
				list.draw_polygon(inner, fill);
				break;
			}
			case rules::ManaColor::black:
			{
				// B: diamond-beveled chamfered pill with top skull notches.
				const std::array<labrador::Vector2F, 6> outer = {{
					{ x0 + 2.5f, y0 - 0.5f }, { x1 - 2.5f, y0 - 0.5f }, { x1 + 0.5f, my },
					{ x1 - 2.5f, y1 + 0.5f }, { x0 + 2.5f, y1 + 0.5f }, { x0 - 0.5f, my },
				}};
				const std::array<labrador::Vector2F, 6> inner = {{
					{ x0 + 3.0f, y0 + 1.0f }, { x1 - 3.0f, y0 + 1.0f }, { x1 - 1.0f, my },
					{ x1 - 3.0f, y1 - 1.0f }, { x0 + 3.0f, y1 - 1.0f }, { x0 + 1.0f, my },
				}};
				list.draw_polygon(outer, hi_ring);
				list.draw_polygon(inner, fill);
				list.draw_rect(labrador::RectangleF(x0 + 2.5f, y0 + 1.5f, 1.5f, 1.5f), dark_outline);
				list.draw_rect(labrador::RectangleF(x1 - 4.0f, y0 + 1.5f, 1.5f, 1.5f), dark_outline);
				break;
			}
			case rules::ManaColor::red:
			{
				// R: flame-peaked crest along top-left & chevron roof.
				const std::array<labrador::Vector2F, 5> outer = {{
					{ x0 - 0.5f, y1 + 0.5f }, { x0 - 0.5f, y0 + 2.5f }, { x0 + 3.0f, y0 - 1.5f },
					{ x1 + 0.5f, y0 + 2.5f }, { x1 + 0.5f, y1 + 0.5f },
				}};
				const std::array<labrador::Vector2F, 5> inner = {{
					{ x0 + 1.0f, y1 - 1.0f }, { x0 + 1.0f, y0 + 3.0f }, { x0 + 3.0f, y0 + 0.0f },
					{ x1 - 1.0f, y0 + 3.0f }, { x1 - 1.0f, y1 - 1.0f },
				}};
				list.draw_polygon(outer, hi_ring);
				list.draw_polygon(inner, fill);
				break;
			}
			case rules::ManaColor::green:
				// G: left-stem leaf pill with crisp flat-top outline.
				draw_panel(list, rect, hi_ring, fill, 1.0f);
				list.draw_rect(labrador::RectangleF(x0 + 1.0f, y0 + 1.0f, 2.0f, rect.height - 2.0f), ink);
				break;
			}
		}

		std::string format_life_delta_pill(int delta, int projected_life, bool lethal)
		{
			if (lethal)
			{
				return "LETHAL";
			}
			const std::string sign = (delta > 0) ? "+" : "";
			return sign + std::to_string(delta) + "->" + std::to_string(projected_life);
		}

		void draw_projected_life_pill(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			const labrador::RectangleF& rect,
			const PaletteColours& pal,
			int delta,
			int projected_life,
			bool lethal,
			float pulse_time,
			bool reduce_motion)
		{
			if (delta == 0)
			{
				return;
			}
			const bool pulse_on = lethal && (reduce_motion || (std::sin(pulse_time * 9.0f) >= 0.0f));
			const labrador::Colour bg = lethal
				? (pulse_on ? pal.danger : pal.accent)
				: (delta > 0 ? pal.success : pal.danger);
			const labrador::Colour border = (colorblind_mode() || high_contrast_mode())
				? labrador::Colour(8, 10, 14)
				: (lethal ? pal.text : bg);
			draw_panel(list, rect, border, bg, 1.0f);
			draw_centered_text(list, resources, small_font, rect,
				format_life_delta_pill(delta, projected_life, lethal),
				contrasting_ink(bg));
		}

		labrador::RectangleF raw_player_land_strip_rect(
			const labrador::RectangleF& placed,
			bool left_handed) noexcept
		{
			return mirror_rect_x(placed, left_handed);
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

	rules::Phase duel_phase_pip_phase(std::size_t index) noexcept
	{
		switch (index)
		{
		case 0: return rules::Phase::upkeep;
		case 1: return rules::Phase::main_1;
		case 2: return rules::Phase::combat_attackers;
		case 3: return rules::Phase::combat_blockers;
		case 4: return rules::Phase::combat_first_strike_damage;
		case 5: return rules::Phase::combat_damage;
		case 6: return rules::Phase::main_2;
		case 7: return rules::Phase::end;
		default: return rules::Phase::end;
		}
	}

	const char* duel_phase_pip_label(std::size_t index) noexcept
	{
		switch (index)
		{
		case 0: return "UP";
		case 1: return "M1";
		case 2: return "AT";
		case 3: return "BK";
		case 4: return "FS";
		case 5: return "DM";
		case 6: return "M2";
		case 7: return "EN";
		default: return "";
		}
	}

	std::array<labrador::RectangleF, duel_phase_pip_count> duel_phase_pip_rects(
		const DuelLayoutRects& layout) noexcept
	{
		std::array<labrador::RectangleF, duel_phase_pip_count> rects{};
		const bool compressed = (layout.center_bar.height < 32.0f);
		const float pip_w = 16.0f;
		const float pip_h = compressed ? 12.0f : 13.0f;
		const float gap = 1.0f;
		const float y = layout.center_bar.y + (compressed ? 2.0f : 3.0f);
		const float start_x = 80.0f;
		for (std::size_t i = 0; i < duel_phase_pip_count; ++i)
		{
			const labrador::RectangleF raw(
				start_x + static_cast<float>(i) * (pip_w + gap),
				y,
				pip_w,
				pip_h);
			rects[i] = mirror_rect_x(raw, layout.left_handed);
		}
		return rects;
	}

	std::array<labrador::RectangleF, duel_phase_pip_count> duel_phase_pip_hit_rects(
		const DuelLayoutRects& layout) noexcept
	{
		std::array<labrador::RectangleF, duel_phase_pip_count> rects = duel_phase_pip_rects(layout);
		for (labrador::RectangleF& r : rects)
		{
			r.y = layout.center_bar.y + 1.0f;
			r.height = std::max(r.height, 20.0f);
		}
		return rects;
	}

	labrador::RectangleF duel_player_avatar_rect(
		const DuelLayoutRects& layout) noexcept
	{
		const labrador::RectangleF raw(42.0f, layout.player_bar.y + 7.0f, 18.0f, 18.0f);
		return mirror_rect_x(raw, layout.left_handed);
	}

	labrador::RectangleF duel_opp_sup_rect(
		const DuelLayoutRects& layout,
		bool has_modifier) noexcept
	{
		const labrador::RectangleF raw = has_modifier
			? labrador::RectangleF(156.0f, layout.opp_bar.y + 18.0f, 24.0f, 13.0f)
			: labrador::RectangleF(102.0f, layout.opp_bar.y + 18.0f, 52.0f, 14.0f);
		return mirror_rect_x(raw, layout.left_handed);
	}

	labrador::RectangleF duel_puzzle_undo_rect(
		const DuelLayoutRects& layout,
		bool has_undo) noexcept
	{
		if (!has_undo)
		{
			return labrador::RectangleF{};
		}
		const labrador::RectangleF raw(244.0f, layout.banner_strip.y, 40.0f, layout.banner_strip.height);
		return mirror_rect_x(raw, layout.left_handed);
	}

	labrador::RectangleF duel_floating_mana_bounds(
		std::span<const DuelLandBadge> player_lands,
		bool has_any_dual,
		bool has_undo) noexcept
	{
		float badge_right = 6.0f;
		if (!player_lands.empty())
		{
			// Infer unmirrored right edge from badge count and exact spacing rules.
			const std::size_t n = player_lands.size();
			const float badge_w = (n >= 5u) ? 24.0f : 32.0f;
			const float gap = min_touch_target_gap;
			badge_right = 6.0f + static_cast<float>(n) * badge_w +
				static_cast<float>(n - 1u) * gap;
		}
		const float total_chip_space = (has_any_dual && !player_lands.empty()) ? 27.0f : 0.0f;
		const float area_left = std::min(224.0f, badge_right + total_chip_space + 4.0f);
		const float area_right = has_undo ? 231.0f : (logical_width - 6.0f);
		return labrador::RectangleF(area_left, 0.0f, std::max(0.0f, area_right - area_left), 0.0f);
	}

	DuelLandTotals compute_duel_land_totals(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int controller) noexcept
	{
		try
		{
			const ManaSourceSummary summary = collect_mana_source_summary(match, catalog, controller, false, {});
			return DuelLandTotals{
				summary.untapped_sources,
				summary.total_sources,
				summary.has_any_dual,
				summary.non_land_untapped,
				summary.non_land_total,
				summary.untapped_colorless,
				summary.total_colorless,
			};
		}
		catch (...)
		{
			return {};
		}
	}

	std::vector<DuelLandBadge> compute_duel_land_badges(
		const rules::MatchState& match,
		const rules::CardCatalog& catalog,
		int controller,
		int human_player,
		const DuelLayoutRects& layout,
		std::span<const int> auto_tap_preview)
	{
		const bool is_human = (controller == human_player);
		const ManaSourceSummary summary = collect_mana_source_summary(
			match, catalog, controller, is_human, auto_tap_preview);

		std::size_t badge_count = 0;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (summary.total_colored[c] > 0)
			{
				++badge_count;
			}
		}
		if (summary.total_colorless > 0)
		{
			++badge_count;
		}

		std::vector<DuelLandBadge> badges;
		badges.reserve(badge_count);
		const float badge_w = is_human
			? (badge_count >= 5u ? 24.0f : 32.0f)
			: (badge_count >= 6u ? 20.0f : 24.0f);
		const float badge_h = is_human ? 26.0f : 20.0f;
		const float gap = is_human ? min_touch_target_gap : 1.0f;
		const float y = is_human ? layout.player_land_y : layout.opp_land_y;
		float x = is_human ? 6.0f : 156.0f;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (summary.total_colored[c] <= 0)
			{
				continue;
			}
			const labrador::RectangleF raw_rect(x, y, badge_w, badge_h);
			badges.push_back(DuelLandBadge{
				static_cast<rules::ManaColor>(c),
				mirror_rect_x(raw_rect, layout.left_handed),
				summary.total_colored[c],
				summary.untapped_colored[c],
				summary.preview_colored[c],
				summary.has_dual[c],
				false,
				false,
				summary.has_non_land[c],
			});
			x += badge_w + gap;
		}
		if (summary.total_colorless > 0)
		{
			const labrador::RectangleF raw_rect(x, y, badge_w, badge_h);
			badges.push_back(DuelLandBadge{
				rules::ManaColor::white,
				mirror_rect_x(raw_rect, layout.left_handed),
				summary.total_colorless,
				summary.untapped_colorless,
				0,
				summary.colorless_has_dual,
				false,
				true,
				summary.colorless_has_non_land,
			});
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

		const bool lethal_pulse = model.projected_lethal &&
			(model.reduce_motion || std::sin(model.pulse_time * 9.0f) >= 0.0f);
		const labrador::Colour opp_life_col = model.opponent_is_legal_target
			? pal.accent
			: ((model.opponent_life_flashing || lethal_pulse) ? pal.danger : pal.border);
		draw_panel(list, layout.opp_life_rect, opp_life_col, pal.bg,
			(model.opponent_is_legal_target || model.projected_lethal) ? 2.0f : 1.5f);
		draw_centered_text(list, resources, mono_font, layout.opp_life_rect,
			std::to_string(model.opponent_life), pal.accent);

		draw_button(list, resources, small_font, layout.opp_gy_btn_rect,
			"G:" + std::to_string(model.opponent_graveyard_count),
			pal, true, model.show_opp_graveyard);
		draw_button(list, resources, small_font, layout.opp_exile_rect,
			"E:" + std::to_string(model.opponent_exile_count),
			pal, true, model.show_opp_exile, model.opponent_exile_count > 0);

		draw_portrait_box(list, resources, small_font, assets,
			model.opponent_portrait, model.opponent_name,
			layout.opp_portrait_rect, pal, pal.border);
		if (model.opponent_emblem_count > 0)
		{
			const std::string emb_lbl = "E" + std::to_string(model.opponent_emblem_count);
			const labrador::RectangleF emb_rect(
				layout.opp_portrait_rect.x + 1.0f,
				layout.opp_portrait_rect.y + 1.0f,
				std::min(layout.opp_portrait_rect.width - 2.0f, 16.0f),
				9.0f);
			draw_panel(list, emb_rect, labrador::Colour(8, 10, 14), pal.accent, 1.0f);
			draw_centered_text(list, resources, small_font, emb_rect, emb_lbl, contrasting_ink(pal.accent));
		}

		if (model.projected_life_delta != 0)
		{
			const labrador::RectangleF pill_rect = mirror_rect_x(
				labrador::RectangleF(61.0f, layout.opp_bar.y + 45.0f, 40.0f, 11.0f),
				layout.left_handed);
			draw_projected_life_pill(list, resources, small_font, pill_rect, pal,
				model.projected_life_delta, model.projected_life, model.projected_lethal,
				model.pulse_time, model.reduce_motion);
		}

		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, model.opponent_name, layout.opp_name_rect.width, model.camera_scale),
			labrador::Vector2F(layout.opp_name_rect.x, layout.opp_name_rect.y + 1.0f),
			pal.text);

		const bool has_mod = !model.modifier_short_tag.empty();
		if (has_mod)
		{
			draw_panel(list, layout.modifier_badge_rect, pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, layout.modifier_badge_rect,
				truncate_text(resources, small_font, model.modifier_short_tag, layout.modifier_badge_rect.width - 4.0f, model.camera_scale),
				pal.accent);
		}

		const labrador::RectangleF opp_sup_rect = duel_opp_sup_rect(layout, has_mod);
		const std::string opp_sup_lbl = has_mod
			? ("S:" + std::to_string(model.opponent_support_count))
			: ("SUP:" + std::to_string(model.opponent_support_count));
		draw_button(list, resources, small_font, opp_sup_rect, opp_sup_lbl,
			pal, true, model.show_opp_support, model.opponent_support_count > 0);

		draw_button(list, resources, small_font, layout.help_btn_rect, "?", pal, true, model.show_rules_help);
		draw_button(list, resources, small_font, layout.log_btn_rect, "LOG", pal, true, model.show_log_modal);
		draw_button(list, resources, small_font, layout.menu_btn_rect, "MENU", pal, true, model.show_menu_overlay);

		const std::string opp_counts =
			"H:" + std::to_string(model.opponent_hand_count) +
			" L:" + std::to_string(model.opponent_library_count);
		draw_ui_text(list, small_font, opp_counts,
			labrador::Vector2F(layout.opp_counts_rect.x, layout.opp_counts_rect.y + 2.0f),
			pal.text_muted);

		const bool cb = colorblind_mode();
		for (const DuelLandBadge& badge : model.opponent_lands)
		{
			const labrador::Colour col = badge.is_colorless
				? pal.mana_generic
				: pal.mana_colors[rules::color_index(badge.color)];
			const std::string count_lbl =
				std::to_string(badge.untapped) + "/" + std::to_string(badge.total);
			draw_panel(list, badge.rect, col, pal.bg, 1.0f);
			if (cb)
			{
				const std::string badge_lbl = badge.is_colorless
					? std::string("C")
					: std::string(1, rules::to_char(badge.color));
				const std::optional<rules::ManaColor> color_hint = badge.is_colorless
					? std::nullopt
					: std::optional<rules::ManaColor>(badge.color);
				draw_mana_pip(
					list, resources, small_font,
					labrador::Vector2F(badge.rect.x + badge.rect.width * 0.5f, badge.rect.y + 5.0f),
					col, badge_lbl, 3.0f, color_hint);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(
						badge.rect.x, badge.rect.y + 10.0f,
						badge.rect.width, std::max(0.0f, badge.rect.height - 10.0f)),
					count_lbl, pal.text);
			}
			else
			{
				draw_centered_text(list, resources, small_font, badge.rect, count_lbl, col);
			}
			if (badge.has_dual)
			{
				list.draw_rect(
					labrador::RectangleF(badge.rect.x + badge.rect.width - 4.0f, badge.rect.y + 1.0f, 3.0f, 3.0f),
					pal.accent);
			}
			if (badge.has_non_land)
			{
				list.draw_rect(
					labrador::RectangleF(badge.rect.x + 1.0f, badge.rect.y + 1.0f, 2.5f, 2.5f),
					pal.success);
			}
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

		const bool compressed = (layout.center_bar.height < 32.0f);
		const char* owner_lbl = model.spectator_mode
			? (model.player_active ? "S0" : "S1")
			: (model.player_active ? "YOU" : "OPP");
		const std::string turn_hdr =
			"T" + std::to_string(model.turn_number) + " " + owner_lbl;
		const labrador::RectangleF turn_rect = mirror_rect_x(
			labrador::RectangleF(8.0f, layout.center_bar.y + (compressed ? 2.0f : 3.0f), 58.0f, 13.0f),
			layout.left_handed);
		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, turn_hdr, turn_rect.width, model.camera_scale),
			labrador::Vector2F(turn_rect.x, turn_rect.y),
			model.player_active ? pal.accent : pal.mana_colors[1]);

		// Priority indicator beside turn owner label (distinct shapes & colorblind outlines).
		const labrador::Colour prio_col = model.player_has_priority ? pal.success : pal.danger;
		const labrador::RectangleF dot_rect = mirror_rect_x(
			labrador::RectangleF(68.0f, layout.center_bar.y + (compressed ? 5.0f : 6.0f), 6.0f, 6.0f),
			layout.left_handed);
		const bool cb_or_hc = colorblind_mode() || high_contrast_mode();
		const labrador::Colour prio_outline = cb_or_hc ? contrasting_ink(pal.panel_alt) : labrador::Colour(8, 10, 14);
		if (model.player_has_priority)
		{
			// Filled diamond for player priority.
			const float cx = dot_rect.x + dot_rect.width * 0.5f;
			const float cy = dot_rect.y + dot_rect.height * 0.5f;
			const float pad = cb_or_hc ? 1.5f : 0.75f;
			const std::array<labrador::Vector2F, 4> outer = {{
				{ cx, dot_rect.y - pad }, { dot_rect.x + dot_rect.width + pad, cy },
				{ cx, dot_rect.y + dot_rect.height + pad }, { dot_rect.x - pad, cy },
			}};
			const std::array<labrador::Vector2F, 4> inner = {{
				{ cx, dot_rect.y }, { dot_rect.x + dot_rect.width, cy },
				{ cx, dot_rect.y + dot_rect.height }, { dot_rect.x, cy },
			}};
			list.draw_polygon(outer, prio_outline);
			list.draw_polygon(inner, prio_col);
		}
		else
		{
			// Outlined square with inner cutout bar for opponent priority.
			const float pad = cb_or_hc ? 1.0f : 0.5f;
			list.draw_rect(
				labrador::RectangleF(dot_rect.x - pad, dot_rect.y - pad, dot_rect.width + pad * 2.0f, dot_rect.height + pad * 2.0f),
				prio_outline);
			list.draw_rect(dot_rect, prio_col);
			if (cb_or_hc)
			{
				list.draw_rect(
					labrador::RectangleF(dot_rect.x + 1.5f, dot_rect.y + 2.25f, dot_rect.width - 3.0f, 1.5f),
					contrasting_ink(prio_col));
			}
		}

		// Visual 8-pip phase timeline & stop toggles (UP/M1/AT/BK/FS/DM/M2/EN, clear of stack_badge_rect).
		const auto pip_rects = duel_phase_pip_rects(layout);
		for (std::size_t i = 0; i < duel_phase_pip_count; ++i)
		{
			const rules::Phase pip_phase = duel_phase_pip_phase(i);
			const bool is_active = phase_matches_pip(model.phase, i);
			const bool has_stop = model.phase_stops.has_stop(pip_phase, model.player_active);
			const labrador::Colour owner_tint = model.player_active ? pal.accent : pal.mana_colors[1];
			const labrador::Colour bg = is_active ? owner_tint : pal.bg;
			const labrador::Colour border = has_stop
				? pal.danger
				: (is_active ? owner_tint : pal.border);
			const float border_w = (has_stop || is_active) ? 1.5f : 1.0f;
			draw_panel(list, pip_rects[i], border, bg, border_w);
			draw_centered_text(list, resources, small_font, pip_rects[i], duel_phase_pip_label(i),
				is_active ? contrasting_ink(bg) : (has_stop ? pal.danger : pal.text_muted));
			if (has_stop)
			{
				// Crisp stop tick bar at top edge for colorblind-safe visibility.
				list.draw_rect(
					labrador::RectangleF(pip_rects[i].x + 2.0f, pip_rects[i].y, pip_rects[i].width - 4.0f, 2.0f),
					pal.danger);
			}
		}

		const labrador::Colour status_col = model.status_is_danger
			? pal.danger
			: (model.highlight_accent ? pal.accent : pal.text);
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, model.status_line, layout.center_text_rect.width, model.camera_scale),
			labrador::Vector2F(layout.center_text_rect.x, layout.center_bar.y + (compressed ? 16.0f : 19.0f)),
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

		const bool pulse_bright = model.reduce_motion || (std::sin(model.pulse_time * 8.0f) >= 0.0f);
		for (const DuelLandBadge& badge : model.player_lands)
		{
			const labrador::Colour col = badge.is_colorless
				? pal.mana_generic
				: pal.mana_colors[rules::color_index(badge.color)];
			const std::string badge_lbl = badge.is_colorless
				? std::string("C")
				: std::string(1, rules::to_char(badge.color));
			const std::optional<rules::ManaColor> color_hint = badge.is_colorless
				? std::nullopt
				: std::optional<rules::ManaColor>(badge.color);
			const bool is_shortfall = !badge.is_colorless && badge.shortfall_pulse;
			const bool pulsing = is_shortfall && pulse_bright;
			const labrador::Colour border = (badge.preview_tap > 0 || pulsing)
				? (is_shortfall ? pal.danger : pal.accent)
				: col;
			const float border_w = (badge.preview_tap > 0 || is_shortfall || colorblind_mode()) ? 2.0f : 1.0f;
			if (colorblind_mode())
			{
				list.draw_rect(
					labrador::RectangleF(
						badge.rect.x - 1.0f, badge.rect.y - 1.0f,
						badge.rect.width + 2.0f, badge.rect.height + 2.0f),
					labrador::Colour(248, 246, 240));
			}
			draw_panel(list, badge.rect, border,
				badge.preview_tap > 0
					? col.premultiplied(0.28f)
					: (pulsing ? pal.danger.premultiplied(0.22f) : pal.bg),
				border_w);
			if (colorblind_mode())
			{
				draw_mana_pip(
					list, resources, small_font,
					labrador::Vector2F(badge.rect.x + badge.rect.width * 0.5f, badge.rect.y + 7.5f),
					col, badge_lbl, 4.0f, color_hint);
			}
			else
			{
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(badge.rect.x, badge.rect.y + 1.0f, badge.rect.width, 11.0f),
					badge_lbl, col);
			}
			if (badge.has_non_land)
			{
				// Non-land producer marker (top-left pip clear of glyph and '+' marker).
				list.draw_rect(
					labrador::RectangleF(badge.rect.x + 2.0f, badge.rect.y + 2.0f, 3.0f, 3.0f),
					pal.success);
			}
			if (badge.has_dual)
			{
				// Shared-source dual/multi-color producer marker ('+' chip in top-right corner).
				const labrador::RectangleF dual_dot(
					badge.rect.x + badge.rect.width - 7.0f, badge.rect.y + 1.0f, 6.0f, 7.0f);
				list.draw_rect(dual_dot, pal.accent);
				draw_centered_text(list, resources, small_font, dual_dot, "+", contrasting_ink(pal.accent));
			}
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(badge.rect.x, badge.rect.y + 12.0f, badge.rect.width, 12.0f),
				std::to_string(badge.untapped) + "/" + std::to_string(badge.total),
				pal.text);
		}

		// True non-double-counted total open-mana chip when dual lands are present.
		const bool show_undo = model.has_undo && !model.spectator_mode;
		const labrador::RectangleF dyn_bounds = duel_floating_mana_bounds(
			model.player_lands, model.has_any_dual, show_undo);
		if (model.has_any_dual && !model.player_lands.empty())
		{
			const float badge_w = (model.player_lands.size() >= 5u) ? 24.0f : 32.0f;
			const float badge_right = 6.0f +
				static_cast<float>(model.player_lands.size()) * badge_w +
				static_cast<float>(model.player_lands.size() - 1u) * min_touch_target_gap;
			const labrador::RectangleF raw_total(badge_right + 3.0f, layout.player_land_y + 3.0f, 24.0f, 20.0f);
			const labrador::RectangleF total_rect = raw_player_land_strip_rect(raw_total, layout.left_handed);
			draw_panel(list, total_rect, pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, total_rect,
				std::to_string(model.untapped_lands) + "/" + std::to_string(model.total_lands),
				pal.accent);
		}

		const float center_y = layout.player_land_bar.y + layout.player_land_bar.height * 0.5f;
		if (model.mana_pool != nullptr && dyn_bounds.width >= 10.0f)
		{
			const rules::ManaPool& pool = *model.mana_pool;
			const int total_mana = pool.total();
			if (total_mana > 0)
			{
				const float area_left = dyn_bounds.x;
				const float area_right = dyn_bounds.x + dyn_bounds.width;
				if (total_mana <= 3 && dyn_bounds.width >= static_cast<float>(total_mana) * 11.0f)
				{
					float px = std::max(area_left + 5.0f, area_right - static_cast<float>(total_mana) * 11.0f + 5.0f);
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
					for (int n = 0; n < pool.colorless; ++n)
					{
						const labrador::RectangleF raw_slot(px - 5.0f, center_y - 5.0f, 10.0f, 10.0f);
						const labrador::RectangleF placed = mirror_rect_x(raw_slot, layout.left_handed);
						draw_mana_pip(list, resources, small_font,
							labrador::Vector2F(placed.x + 5.0f, placed.y + 5.0f),
							pal.mana_generic, "C", 5.0f, std::nullopt);
						px += 11.0f;
					}
				}
				else
				{
					struct ManaPill
					{
						labrador::Colour color;
						int count = 0;
						std::string label;
						std::optional<rules::ManaColor> color_hint;
						bool is_overflow = false;
					};
					std::array<ManaPill, rules::mana_color_count + 1u> pills{};
					std::size_t pill_count = 0;
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						const int count = pool.colored[c];
						if (count <= 0) continue;
						const auto mc = static_cast<rules::ManaColor>(c);
						pills[pill_count++] = ManaPill{
							pal.mana_colors[c],
							count,
							std::to_string(count) + rules::to_char(mc),
							mc,
							false,
						};
					}
					if (pool.colorless > 0)
					{
						pills[pill_count++] = ManaPill{
							pal.mana_generic,
							pool.colorless,
							std::to_string(pool.colorless) + "C",
							std::nullopt,
							false,
						};
					}

					const float pill_w = (dyn_bounds.width >= 55.0f) ? 18.0f : 17.0f;
					const float pill_h = 12.0f;
					const float gap_x = (colorblind_mode() || high_contrast_mode()) ? 2.0f : 1.0f;
					const float gap_y = 2.0f;
					const int max_cols = std::max(
						1, static_cast<int>((area_right - area_left + gap_x) / (pill_w + gap_x)));
					const std::size_t max_slots = static_cast<std::size_t>(max_cols * 2);

					if (pill_count > max_slots)
					{
						int overflow_mana = 0;
						for (std::size_t i = max_slots - 1; i < pill_count; ++i)
						{
							overflow_mana += pills[i].count;
						}
						pill_count = max_slots;
						pills[max_slots - 1] = ManaPill{
							pal.accent,
							overflow_mana,
							"+" + std::to_string(overflow_mana),
							std::nullopt,
							true,
						};
					}

					const int rows = static_cast<int>((pill_count + static_cast<std::size_t>(max_cols) - 1) /
						static_cast<std::size_t>(max_cols));
					const float total_h = static_cast<float>(rows) * pill_h +
						static_cast<float>(rows - 1) * gap_y;
					const float start_y = std::floor(center_y - total_h * 0.5f);

					for (std::size_t i = 0; i < pill_count; ++i)
					{
						const int row = static_cast<int>(i) / max_cols;
						const int col = static_cast<int>(i) % max_cols;
						const labrador::RectangleF raw_pill(
							area_left + static_cast<float>(col) * (pill_w + gap_x),
							start_y + static_cast<float>(row) * (pill_h + gap_y),
							pill_w, pill_h);
						const labrador::RectangleF pill_rect = mirror_rect_x(raw_pill, layout.left_handed);
						if (colorblind_mode() || high_contrast_mode())
						{
							draw_colorblind_mana_pill(
								list, pill_rect, pills[i].color, pal.panel_alt,
								pills[i].color_hint, pills[i].is_overflow);
						}
						else
						{
							list.draw_rect(pill_rect, pills[i].color);
						}
						draw_centered_text(list, resources, small_font, pill_rect,
							pills[i].label, contrasting_ink(pills[i].color));
					}
				}
			}
		}

		if (show_undo)
		{
			std::string undo_label = "UNDO";
			if (model.undo_kind.has_value() && *model.undo_kind == rules::UndoActionKind::play_land)
			{
				undo_label = "UN:L";
			}
			else if (model.undo_refund_color.has_value())
			{
				undo_label = std::string("UN:") + rules::to_char(*model.undo_refund_color);
			}
			draw_button(list, resources, small_font, layout.undo_tap_rect, undo_label, pal);
			if (model.undo_refund_color.has_value())
			{
				const labrador::Colour refund_col =
					pal.mana_colors[rules::color_index(*model.undo_refund_color)];
				list.draw_rect(
					labrador::RectangleF(
						layout.undo_tap_rect.x + 2.0f,
						layout.undo_tap_rect.y + layout.undo_tap_rect.height - 3.0f,
						layout.undo_tap_rect.width - 4.0f,
						2.0f),
					refund_col);
			}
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
		const bool lethal_pulse = model.projected_lethal &&
			(model.reduce_motion || std::sin(model.pulse_time * 9.0f) >= 0.0f);
		const labrador::Colour plr_life_col = model.player_is_legal_target
			? pal.accent
			: ((model.player_life_flashing || lethal_pulse) ? pal.danger : pal.border);
		draw_panel(list, layout.player_life_rect, plr_life_col, pal.panel,
			(model.player_is_legal_target || model.projected_lethal) ? 2.0f : 1.5f);
		draw_centered_text(list, resources, mono_font, layout.player_life_rect,
			std::to_string(model.player_life), pal.success);

		const bool has_back = !model.equipped_card_back_id.empty();
		const bool has_avatar = !model.equipped_avatar_id.empty() || model.draw_avatar_chip != nullptr;
		const float counts_y = (model.projected_life_delta != 0)
			? (layout.player_counts_rect.y + 12.0f)
			: (layout.player_counts_rect.y + 7.0f);
		const float raw_counts_x = has_avatar ? 62.0f : 42.0f;
		const float raw_counts_right = has_back ? (has_avatar ? 101.0f : 99.0f) : 116.0f;
		const float raw_counts_w = std::max(16.0f, raw_counts_right - raw_counts_x);
		const labrador::RectangleF counts_rect = mirror_rect_x(
			labrador::RectangleF(raw_counts_x, counts_y, raw_counts_w, 12.0f),
			layout.left_handed);
		const std::string counts_text =
			"H:" + std::to_string(model.hand_count) +
			" L:" + std::to_string(model.library_count);
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, counts_text, counts_rect.width, 1.0f),
			labrador::Vector2F(counts_rect.x, counts_rect.y),
			pal.text_muted);

		if (has_avatar)
		{
			const labrador::RectangleF avatar_rect = duel_player_avatar_rect(layout);
			const std::string_view fallback_name = !model.player_name.empty()
				? model.player_name
				: (model.spectator_mode ? std::string_view("S0") : std::string_view("YOU"));
			if (model.draw_avatar_chip != nullptr)
			{
				model.draw_avatar_chip(
					list, resources, small_font, model.assets,
					model.equipped_avatar_id, fallback_name,
					avatar_rect, pal, model.avatar_chip_ctx);
			}
			else
			{
				draw_portrait_box(
					list, resources, small_font, model.assets,
					model.equipped_avatar_id, fallback_name,
					avatar_rect, pal, pal.accent);
			}
		}

		if (model.player_emblem_count > 0)
		{
			const std::string emb_lbl = "E" + std::to_string(model.player_emblem_count);
			const labrador::RectangleF emb_rect = mirror_rect_x(
				labrador::RectangleF(22.0f, layout.player_life_rect.y - 3.0f, 16.0f, 9.0f),
				layout.left_handed);
			draw_panel(list, emb_rect, labrador::Colour(8, 10, 14), pal.accent, 1.0f);
			draw_centered_text(list, resources, small_font, emb_rect, emb_lbl, contrasting_ink(pal.accent));
		}

		if (has_back)
		{
			const labrador::RectangleF raw_back = has_avatar
				? labrador::RectangleF(103.0f, layout.player_bar.y + 7.0f, 12.0f, 18.0f)
				: labrador::RectangleF(42.0f + 74.0f - 15.0f, layout.player_bar.y + 6.0f, 14.0f, 20.0f);
			draw_card_back(list, resources, mirror_rect_x(raw_back, layout.left_handed),
				pal, model.equipped_card_back_id, model.assets);
		}

		if (model.projected_life_delta != 0)
		{
			const labrador::RectangleF pill_rect = mirror_rect_x(
				labrador::RectangleF(
					raw_counts_x,
					layout.player_bar.y + 1.0f,
					has_avatar ? std::max(34.0f, raw_counts_w) : (has_back ? 54.0f : 62.0f),
					11.0f),
				layout.left_handed);
			draw_projected_life_pill(list, resources, small_font, pill_rect, pal,
				model.projected_life_delta, model.projected_life, model.projected_lethal,
				model.pulse_time, model.reduce_motion);
		}

		draw_button(list, resources, small_font, layout.player_sup_btn_rect,
			"SUP:" + std::to_string(model.support_count), pal, true, model.support_active);
		draw_button(list, resources, small_font, layout.player_exile_rect,
			"E:" + std::to_string(model.exile_count), pal, true,
			model.exile_active, model.exile_count > 0);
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
			const labrador::Colour turns_col = model.puzzle_turns_left <= 1
				? (model.puzzle_is_survive ? pal.success : pal.danger)
				: pal.accent;
			draw_panel(list, layout.puzzle_turns_rect, turns_col, pal.bg, 1.0f);
			const std::string turns_lbl = (model.puzzle_is_survive ? "SURVIVE " : "WIN IN ") +
				std::to_string(model.puzzle_turns_left);
			draw_centered_text(list, resources, small_font, layout.puzzle_turns_rect,
				truncate_text(resources, small_font, turns_lbl, layout.puzzle_turns_rect.width - 4.0f, model.camera_scale),
				turns_col);
			const std::string_view hint_lbl = !model.puzzle_hint_label.empty()
				? model.puzzle_hint_label
				: std::string_view("HINT");
			draw_button(list, resources, small_font, layout.puzzle_hint_btn, hint_lbl, pal,
				model.puzzle_has_hint, model.puzzle_hint_open);
			draw_button(list, resources, small_font, layout.puzzle_reset_btn, "RESET", pal, true, false);
			if (model.puzzle_has_undo)
			{
				const labrador::RectangleF diff_rect = mirror_rect_x(
					labrador::RectangleF(208.0f, layout.banner_strip.y, 32.0f, layout.banner_strip.height),
					layout.left_handed);
				draw_panel(list, diff_rect, pal.border, pal.panel_alt, 1.0f);
				draw_centered_text(list, resources, small_font, diff_rect,
					truncate_text(resources, small_font, model.puzzle_difficulty_label, 28.0f, model.camera_scale),
					pal.text_muted);
				const labrador::RectangleF undo_rect = duel_puzzle_undo_rect(layout, true);
				draw_button(list, resources, small_font, undo_rect, "UNDO", pal, true, false, true);
			}
			else
			{
				draw_panel(list, layout.puzzle_diff_rect, pal.border, pal.panel_alt, 1.0f);
				draw_centered_text(list, resources, small_font, layout.puzzle_diff_rect,
					model.puzzle_difficulty_label, pal.text_muted);
			}
		}
		else if (model.show_tutorial_banner && !model.tutorial_hint.empty())
		{
			draw_panel(list, layout.tutorial_banner_rect, pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, layout.tutorial_banner_rect,
				truncate_text(resources, small_font, model.tutorial_hint, layout.tutorial_banner_rect.width - 8.0f, model.camera_scale),
				pal.accent);
		}
		else if (model.show_coach_banner && !model.coach_hint.empty())
		{
			draw_panel(list, layout.tutorial_banner_rect, pal.success, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, layout.tutorial_banner_rect,
				truncate_text(resources, small_font, model.coach_hint, layout.tutorial_banner_rect.width - 8.0f, model.camera_scale),
				pal.success);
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
			if (!model.left_enabled && !model.cast_shortfall_label.empty())
			{
				const float pill_w = std::min(126.0f, std::max(36.0f,
					measure_ui_text(resources, small_font, model.cast_shortfall_label, 1.0f).x + 8.0f));
				const float pill_x = std::clamp(left_rect.x, 2.0f, logical_width - pill_w - 2.0f);
				const labrador::RectangleF pill(pill_x, layout.bottom_bar.y - 12.0f, pill_w, 12.0f);
				draw_panel(list, pill,
					(colorblind_mode() || high_contrast_mode()) ? labrador::Colour(8, 10, 14) : pal.danger,
					pal.danger, 1.0f);
				draw_centered_text(list, resources, small_font, pill,
					model.cast_shortfall_label, contrasting_ink(pal.danger));
			}
		}
		if (model.mid_visible)
		{
			draw_button(list, resources, small_font, mid_rect,
				model.mid_label, pal, model.mid_enabled, model.mid_active, model.mid_accent);
		}

		const std::string_view ctrl_lbl = !model.ctrl_label.empty()
			? model.ctrl_label
			: std::string_view("AUTO");
		draw_button(list, resources, small_font, layout.ctrl_btn, ctrl_lbl,
			pal, true, model.full_control, model.ctrl_accent);
		const labrador::FontHandle primary_font = model.primary_small_font ? small_font : mono_font;
		draw_button(list, resources, primary_font, layout.pass_btn,
			truncate_text(resources, primary_font, model.primary_label, layout.pass_btn.width - 6.0f, 1.0f),
			pal, model.primary_enabled, false, model.primary_accent);
	}
}
