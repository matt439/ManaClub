#include "game/states/duel_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/audio_manager.h"
#include "game/card_renderer.h"
#include "game/diagnostics_log.h"
#include "game/states/settings_state.h"
#include "game/tutorial_script.h"
#include "rules/ai.h"
#include "world/modifiers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		constexpr int stack_items_per_page = 5;
		constexpr int picker_items_per_page = 6;
		constexpr int ability_picker_items_per_page = 6;
		constexpr int gy_items_per_page = 6;
		constexpr int sup_items_per_page = 6;
		constexpr int log_items_per_page = 8;
		constexpr float ai_step_delay_normal = 0.45f;
		constexpr float ai_step_delay_fast = 0.06f;
		constexpr float auto_pass_delay_normal = 0.14f;
		constexpr float auto_pass_delay_fast = 0.06f;
		constexpr float auto_pass_yield_grace_delay = 0.45f;
		constexpr float phase_banner_duration_normal = 0.75f;
		constexpr float phase_banner_duration_fast = 0.30f;
		constexpr float saga_banner_duration_normal = 0.95f;
		constexpr float saga_banner_duration_fast = 0.45f;
		constexpr float pop_in_duration = 0.25f;
		constexpr float hit_flash_duration = 0.26f;
		constexpr float trigger_pulse_duration = 0.60f;
		constexpr float primary_confirm_duration = 3.0f;
		constexpr float primary_confirm_debounce_duration = 0.18f;
		constexpr int ai_sims_per_tick = 2;
		constexpr std::size_t max_puzzle_undo_steps = 24u;

		constexpr int modal_tab_to_seat(int tab_owner, int human_seat) noexcept
		{
			return (tab_owner == 1) ? (1 - human_seat) : human_seat;
		}

		constexpr int seat_to_modal_tab(int seat, int human_seat) noexcept
		{
			return (seat == human_seat) ? 0 : 1;
		}

		bool is_committed_target_flow_status(TargetFlowStatus status) noexcept
		{
			return status == TargetFlowStatus::committed_spell ||
				status == TargetFlowStatus::committed_flashback ||
				status == TargetFlowStatus::committed_equip ||
				status == TargetFlowStatus::committed_ability ||
				status == TargetFlowStatus::committed_trigger ||
				status == TargetFlowStatus::committed_sacrifice;
		}

		struct DuelAbilityManaYield
		{
			int amount = 0;
			int colorless = 0;
			std::array<int, rules::mana_color_count> colored{};
		};

		DuelAbilityManaYield compute_duel_ability_mana_yield(const rules::ActivatedAbilityDef& ab) noexcept
		{
			DuelAbilityManaYield yield;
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

		struct DuelManaSourcesResult
		{
			std::vector<DuelLandBadge> badges;
			DuelLandTotals totals{};
		};

		DuelManaSourcesResult collect_duel_mana_sources(
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int controller,
			int human_player,
			const DuelLayoutRects& layout,
			std::span<const int> auto_tap_preview)
		{
			const bool is_human = (controller == human_player);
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

			const rules::OpenManaSummary open = rules::compute_open_mana(match, catalog, controller);
			untapped_sources = open.land_mana + open.non_land_mana;
			non_land_untapped = open.non_land_mana;

			auto preview_contains = [&auto_tap_preview](int perm_id) noexcept
			{
				return std::find(auto_tap_preview.begin(), auto_tap_preview.end(), perm_id) != auto_tap_preview.end();
			};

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
						++total_sources;
						const bool is_dual = (colors.size() >= 2u);
						const bool in_preview = is_human && preview_contains(perm.instance_id);
						if (is_dual)
						{
							has_any_dual = true;
						}
						for (const rules::ManaColor mc : colors)
						{
							const std::size_t idx = rules::color_index(mc);
							++total_colored[idx];
							if (!perm.tapped)
							{
								++untapped_colored[idx];
							}
							if (is_dual)
							{
								has_dual[idx] = true;
							}
							if (in_preview)
							{
								++preview_colored[idx];
							}
						}
					}
				}

				const rules::OpenManaProducer* open_excl = nullptr;
				for (const rules::OpenManaProducer& prod : open.producers)
				{
					if (prod.permanent_id != perm.instance_id || !prod.is_ability)
					{
						continue;
					}
					if (prod.ability_index < def->activated_abilities.size())
					{
						const rules::ActivatedAbilityDef& pab = def->activated_abilities[prod.ability_index];
						if (pab.tap || pab.sacrifice_self)
						{
							open_excl = &prod;
							break;
						}
					}
				}

				bool has_excl = false;
				int excl_best_amount = 0;
				int excl_colorless_cap = 0;
				std::array<int, rules::mana_color_count> excl_colored_cap{};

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
					const DuelAbilityManaYield yield = compute_duel_ability_mana_yield(ab);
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
					}
					else
					{
						total_sources += yield.amount;
						if (!is_land)
						{
							non_land_total += yield.amount;
						}
						if (yield.colorless > 0)
						{
							total_colorless += yield.colorless;
							if (!is_land)
							{
								colorless_has_non_land = true;
							}
						}
						for (std::size_t c = 0; c < rules::mana_color_count; ++c)
						{
							if (yield.colored[c] <= 0)
							{
								continue;
							}
							total_colored[c] += yield.colored[c];
							if (!is_land)
							{
								has_non_land[c] = true;
							}
						}
						for (const rules::OpenManaProducer& prod : open.producers)
						{
							if (prod.permanent_id == perm.instance_id && prod.is_ability && prod.ability_index == ab_idx)
							{
								untapped_colorless += yield.colorless;
								for (std::size_t c = 0; c < rules::mana_color_count; ++c)
								{
									untapped_colored[c] += yield.colored[c];
								}
								break;
							}
						}
					}
				}

				if (has_excl)
				{
					total_sources += excl_best_amount;
					if (!is_land)
					{
						non_land_total += excl_best_amount;
					}
					int cap_sum = excl_colorless_cap;
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						cap_sum += excl_colored_cap[c];
					}
					const bool excl_is_dual = (cap_sum > excl_best_amount);
					if (excl_is_dual)
					{
						has_any_dual = true;
					}
					if (excl_colorless_cap > 0)
					{
						total_colorless += excl_colorless_cap;
						if (excl_is_dual)
						{
							colorless_has_dual = true;
						}
						if (!is_land)
						{
							colorless_has_non_land = true;
						}
					}
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						if (excl_colored_cap[c] <= 0)
						{
							continue;
						}
						total_colored[c] += excl_colored_cap[c];
						if (excl_is_dual)
						{
							has_dual[c] = true;
						}
						if (!is_land)
						{
							has_non_land[c] = true;
						}
					}
					if (open_excl != nullptr)
					{
						if (open_excl->colorless_amount > 0)
						{
							untapped_colorless += std::min(excl_colorless_cap, open_excl->colorless_amount);
						}
						for (const rules::ManaColor mc : open_excl->colors)
						{
							const std::size_t idx = rules::color_index(mc);
							untapped_colored[idx] += std::min(excl_colored_cap[idx], open_excl->amount);
						}
					}
				}
			}

			untapped_sources = std::min(untapped_sources, total_sources);
			non_land_untapped = std::min(non_land_untapped, non_land_total);
			untapped_colorless = std::min(untapped_colorless, total_colorless);
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				untapped_colored[c] = std::min(untapped_colored[c], total_colored[c]);
			}

			DuelManaSourcesResult result;
			result.totals = DuelLandTotals{
				untapped_sources,
				total_sources,
				has_any_dual,
				non_land_untapped,
				non_land_total,
				untapped_colorless,
				total_colorless,
			};

			std::size_t badge_count = 0;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (total_colored[c] > 0)
				{
					++badge_count;
				}
			}
			if (total_colorless > 0)
			{
				++badge_count;
			}
			result.badges.reserve(badge_count);
			const float badge_w = is_human
				? (badge_count >= 5u ? 24.0f : 32.0f)
				: (badge_count >= 6u ? 20.0f : 24.0f);
			const float badge_h = is_human ? 26.0f : 20.0f;
			const float gap = is_human ? min_touch_target_gap : 1.0f;
			const float y = is_human ? layout.player_land_y : layout.opp_land_y;
			float x = is_human ? 6.0f : 156.0f;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (total_colored[c] <= 0)
				{
					continue;
				}
				const labrador::RectangleF raw_rect(x, y, badge_w, badge_h);
				result.badges.push_back(DuelLandBadge{
					static_cast<rules::ManaColor>(c),
					mirror_rect_x(raw_rect, layout.left_handed),
					total_colored[c],
					untapped_colored[c],
					preview_colored[c],
					has_dual[c],
					false,
					false,
					has_non_land[c],
				});
				x += badge_w + gap;
			}
			if (total_colorless > 0)
			{
				const labrador::RectangleF raw_rect(x, y, badge_w, badge_h);
				result.badges.push_back(DuelLandBadge{
					rules::ManaColor::white,
					mirror_rect_x(raw_rect, layout.left_handed),
					total_colorless,
					untapped_colorless,
					0,
					colorless_has_dual,
					false,
					true,
					colorless_has_non_land,
				});
			}
			return result;
		}

		rules::DuelModifier single_legacy_duel_modifier(rules::ModifierFlags flags) noexcept
		{
			if (flags.count() != 1)
			{
				return rules::DuelModifier::none;
			}
			if (flags.has(rules::ModifierFlag::pauper)) return rules::DuelModifier::pauper;
			if (flags.has(rules::ModifierFlag::singleton)) return rules::DuelModifier::singleton;
			if (flags.has(rules::ModifierFlag::turbo_mana)) return rules::DuelModifier::turbo_mana;
			if (flags.has(rules::ModifierFlag::fast_start)) return rules::DuelModifier::fast_start;
			if (flags.has(rules::ModifierFlag::emblem_power)) return rules::DuelModifier::emblem_power;
			if (flags.has(rules::ModifierFlag::emblem_draw)) return rules::DuelModifier::emblem_draw;
			return rules::DuelModifier::none;
		}

		struct SpectatorHandChipLayout
		{
			std::size_t visible_count = 0;
			bool has_overflow = false;
			std::size_t overflow_count = 0;
			float start_x = 0.0f;
			float chip_w = 0.0f;
			float chip_gap = 2.0f;
		};

		SpectatorHandChipLayout compute_spectator_hand_chips(
			const labrador::RectangleF& banner_strip,
			std::size_t hand_size) noexcept
		{
			SpectatorHandChipLayout out;
			out.start_x = banner_strip.x + 24.0f;
			if (hand_size == 0u)
			{
				return out;
			}
			const float avail_w = std::max(0.0f, banner_strip.width - 28.0f);
			constexpr float min_chip_w = 18.0f;
			constexpr float max_chip_w = 52.0f;
			constexpr float gap = 2.0f;
			out.chip_gap = gap;
			const float raw_w = std::floor(
				(avail_w - gap * static_cast<float>(hand_size - 1u)) /
				static_cast<float>(hand_size));
			if (raw_w >= min_chip_w)
			{
				out.visible_count = hand_size;
				out.chip_w = std::min(max_chip_w, raw_w);
				return out;
			}
			const std::size_t max_slots = std::max<std::size_t>(
				2u,
				static_cast<std::size_t>(std::floor((avail_w + gap) / (min_chip_w + gap))));
			out.visible_count = std::min(hand_size, max_slots - 1u);
			out.has_overflow = (hand_size > out.visible_count);
			out.overflow_count = hand_size - out.visible_count;
			const std::size_t total_slots = out.visible_count + (out.has_overflow ? 1u : 0u);
			out.chip_w = std::max(1.0f, std::min(max_chip_w, std::floor(
				(avail_w - gap * static_cast<float>(total_slots - 1u)) /
				static_cast<float>(total_slots))));
			return out;
		}

		void draw_duel_avatar_chip(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			const PackAssets* assets,
			std::string_view avatar_id,
			std::string_view fallback_name,
			const labrador::RectangleF& rect,
			const PaletteColours& pal,
			const void* ctx)
		{
			const auto* pack = static_cast<const world::PackData*>(ctx);
			draw_avatar_badge(
				list, resources, small_font, assets, pack,
				avatar_id, rect, pal, pal.accent, fallback_name);
		}

		void draw_ward_shield_badge(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			const labrador::RectangleF& wbox,
			std::string_view ward_label,
			const PaletteColours& pal)
		{
			const labrador::Colour fill = pal.mana_colors[1];
			const labrador::Colour ink = contrasting_ink(fill);
			const labrador::Colour rim(8, 10, 14);
			if (colorblind_mode() || high_contrast_mode())
			{
				// Distinct chamfered shield silhouette (tapered bottom corners + top crest bar).
				list.draw_rect(
					labrador::RectangleF(wbox.x - 1.0f, wbox.y - 1.0f, wbox.width + 2.0f, wbox.height - 1.0f),
					rim);
				list.draw_rect(
					labrador::RectangleF(wbox.x + 1.0f, wbox.y + wbox.height - 2.0f, std::max(4.0f, wbox.width - 2.0f), 3.0f),
					rim);
				list.draw_rect(
					labrador::RectangleF(wbox.x, wbox.y, wbox.width, wbox.height - 2.0f),
					fill);
				list.draw_rect(
					labrador::RectangleF(wbox.x + 2.0f, wbox.y + wbox.height - 2.0f, std::max(2.0f, wbox.width - 4.0f), 2.0f),
					fill);
				// Top shield rim & side ticks distinguish Ward from rectangular pills.
				list.draw_rect(
					labrador::RectangleF(wbox.x + 1.0f, wbox.y, std::max(2.0f, wbox.width - 2.0f), 1.0f),
					ink);
				list.draw_rect(
					labrador::RectangleF(wbox.x + 1.0f, wbox.y + 2.0f, 1.0f, std::max(2.0f, wbox.height - 5.0f)),
					ink);
				list.draw_rect(
					labrador::RectangleF(wbox.x + wbox.width - 2.0f, wbox.y + 2.0f, 1.0f, std::max(2.0f, wbox.height - 5.0f)),
					ink);
			}
			else
			{
				list.draw_rect(
					labrador::RectangleF(wbox.x - 1.0f, wbox.y - 1.0f, wbox.width + 2.0f, wbox.height),
					rim);
				list.draw_rect(
					labrador::RectangleF(wbox.x + 1.0f, wbox.y + wbox.height - 1.0f, std::max(4.0f, wbox.width - 2.0f), 2.0f),
					rim);
				list.draw_rect(
					labrador::RectangleF(wbox.x, wbox.y, wbox.width, wbox.height - 1.0f),
					fill);
				list.draw_rect(
					labrador::RectangleF(wbox.x + 2.0f, wbox.y + wbox.height - 1.0f, std::max(2.0f, wbox.width - 4.0f), 1.0f),
					fill);
			}
			draw_centered_text(list, resources, small_font, wbox, ward_label, ink);
		}

		void draw_double_strike_pill(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			const labrador::RectangleF& bbox,
			float min_y,
			const PaletteColours& pal)
		{
			const bool cb_or_hc = colorblind_mode() || high_contrast_mode();
			const float pill_w = cb_or_hc ? 20.0f : 16.0f;
			const float pill_h = 9.0f;
			const float px = std::clamp(bbox.x + bbox.width - pill_w, 2.0f, logical_width - pill_w - 2.0f);
			const float py = std::max(min_y, bbox.y - pill_h);
			const labrador::RectangleF ds_pill(px, py, pill_w, pill_h);
			const labrador::Colour fill = pal.accent;
			const labrador::Colour ink = contrasting_ink(fill);
			const labrador::Colour rim(8, 10, 14);
			if (cb_or_hc)
			{
				// Distinct stepped diamond/twin-strike silhouette with dark border.
				list.draw_rect(
					labrador::RectangleF(ds_pill.x + 1.0f, ds_pill.y - 1.0f, ds_pill.width - 2.0f, ds_pill.height + 2.0f),
					rim);
				list.draw_rect(
					labrador::RectangleF(ds_pill.x - 1.0f, ds_pill.y + 1.0f, ds_pill.width + 2.0f, ds_pill.height - 2.0f),
					rim);
				list.draw_rect(
					labrador::RectangleF(ds_pill.x + 1.0f, ds_pill.y, ds_pill.width - 2.0f, ds_pill.height),
					fill);
				list.draw_rect(
					labrador::RectangleF(ds_pill.x, ds_pill.y + 1.0f, ds_pill.width, ds_pill.height - 2.0f),
					fill);
				// Twin vertical strike ticks on the left edge representing Double Strike.
				list.draw_rect(labrador::RectangleF(ds_pill.x + 1.0f, ds_pill.y + 2.0f, 1.0f, 2.0f), ink);
				list.draw_rect(labrador::RectangleF(ds_pill.x + 1.0f, ds_pill.y + 5.0f, 1.0f, 2.0f), ink);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(ds_pill.x + 2.0f, ds_pill.y, ds_pill.width - 2.0f, ds_pill.height),
					"2X", ink);
			}
			else
			{
				list.draw_rect(
					labrador::RectangleF(ds_pill.x - 1.0f, ds_pill.y - 1.0f, ds_pill.width + 2.0f, ds_pill.height + 2.0f),
					rim);
				list.draw_rect(ds_pill, fill);
				draw_centered_text(list, resources, small_font, ds_pill, "2X", ink);
			}
		}

		std::string format_mana_shortfall(const rules::ManaShortfall& s)
		{
			if (s.affordable || s.total_short <= 0)
			{
				return {};
			}
			std::string out;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				if (s.colored_short[c] <= 0) continue;
				if (!out.empty()) out.push_back(' ');
				out.push_back('-');
				out += std::to_string(s.colored_short[c]);
				out.push_back(rules::to_char(static_cast<rules::ManaColor>(c)));
			}
			if (s.generic_short > 0)
			{
				if (!out.empty()) out.push_back(' ');
				out.push_back('-');
				out += std::to_string(s.generic_short);
			}
			return out;
		}

		std::string format_cast_block_reason(
			rules::CastBlockReason reason,
			const rules::ManaShortfall& shortfall,
			const rules::CardDef* def,
			const rules::MatchState& match)
		{
			switch (reason)
			{
			case rules::CastBlockReason::none: return {};
			case rules::CastBlockReason::not_your_priority: return "Not your priority";
			case rules::CastBlockReason::pending_choice: return "Finish current choice";
			case rules::CastBlockReason::wrong_timing:
				return !match.stack.empty() ? "Wait for stack" : "Sorcery speed only";
			case rules::CastBlockReason::insufficient_additional_cost:
				if (def != nullptr && def->additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature)
				{
					return "Need creature to sac";
				}
				if (def != nullptr && def->additional_cost.kind == rules::AdditionalCostKind::discard_card)
				{
					return "Need card to discard";
				}
				return "Extra cost unmet";
			case rules::CastBlockReason::no_creature_slot:
				return "Board full (" + std::to_string(match.config.max_creature_slots) + "/" +
					std::to_string(match.config.max_creature_slots) + ")";
			case rules::CastBlockReason::no_support_slot:
				return "Supports full (" + std::to_string(match.config.max_support_slots) + "/" +
					std::to_string(match.config.max_support_slots) + ")";
			case rules::CastBlockReason::no_token_slot:
				return "No slot for tokens";
			case rules::CastBlockReason::no_legal_target:
				if (def != nullptr)
				{
					const auto effs = rules::resolved_effects(def->effect, def->effects);
					for (const auto& e : effs)
					{
						if (e.kind == rules::EffectKind::counter_spell)
						{
							return "No spell to counter";
						}
					}
				}
				return "No legal targets";
			case rules::CastBlockReason::insufficient_mana:
			{
				const std::string sf = format_mana_shortfall(shortfall);
				return sf.empty() ? "Insufficient mana" : ("Short: " + sf);
			}
			case rules::CastBlockReason::match_over: return "Match over";
			case rules::CastBlockReason::is_land: return "Play as land";
			case rules::CastBlockReason::no_flashback: return "No flashback";
			case rules::CastBlockReason::invalid_player:
			case rules::CastBlockReason::invalid_zone_index:
			case rules::CastBlockReason::unknown_card:
				return "Can't cast now";
			}
			return "Can't cast now";
		}

		std::string format_land_play_block_reason(
			const rules::MatchState& match,
			int player)
		{
			if (rules::match_over(match)) return "Match over";
			if (match.priority_player != player) return "Not your priority";
			if (match.active_player != player) return "Your turn only";
			if (match.phase != rules::Phase::main_1 && match.phase != rules::Phase::main_2)
			{
				return "Main phase only";
			}
			if (!match.stack.empty()) return "Wait for stack";
			if (match.players[static_cast<std::size_t>(player)].lands_played_this_turn >= 1)
			{
				return "Land already played";
			}
			return "Can't play land now";
		}

		labrador::RectangleF zone_viewer_toggle_rect(const PagedListModalLayout& layout) noexcept
		{
			return labrador::RectangleF(
				layout.frame.x + layout.frame.width - 54.0f,
				layout.frame.y + 6.0f,
				46.0f,
				22.0f);
		}

		labrador::RectangleF inspector_rem_btn_rect(float view_height) noexcept
		{
			const float frame_y = 76.0f + std::floor(std::max(0.0f, view_height - logical_height) * 0.5f);
			return labrador::RectangleF(214.0f, frame_y - 24.0f, 58.0f, 20.0f);
		}

		struct OwnedPagedSpec
		{
			std::string title;
			std::string subtitle;
			std::string tab_you;
			std::string tab_opp;
			PagedListModalSpec spec{};

			PagedListModalSpec view_spec() const noexcept
			{
				PagedListModalSpec out = this->spec;
				if (!this->title.empty()) out.title = this->title;
				if (!this->subtitle.empty()) out.subtitle = this->subtitle;
				if (!this->tab_you.empty()) out.tab_you_label = this->tab_you;
				if (!this->tab_opp.empty()) out.tab_opp_label = this->tab_opp;
				return out;
			}
		};

		void hash_u64(std::uint64_t& h, std::uint64_t value) noexcept
		{
			h ^= value;
			h *= 1099511628211ULL;
		}

		void hash_int(std::uint64_t& h, int value) noexcept
		{
			hash_u64(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(value)));
		}

		void hash_bool(std::uint64_t& h, bool value) noexcept
		{
			hash_u64(h, value ? 1ULL : 0ULL);
		}

		void hash_float(std::uint64_t& h, float value) noexcept
		{
			hash_int(h, static_cast<int>(std::lround(value * 1000.0f)));
		}

		void hash_string(std::uint64_t& h, std::string_view text) noexcept
		{
			hash_u64(h, static_cast<std::uint64_t>(text.size()));
			for (const unsigned char ch : text)
			{
				hash_u64(h, static_cast<std::uint64_t>(ch));
			}
		}

		std::uint64_t hash_action_log_entries(const std::vector<std::string>& entries) noexcept
		{
			std::uint64_t h = 14695981039346656037ULL;
			hash_u64(h, static_cast<std::uint64_t>(entries.size()));
			for (const std::string& entry : entries)
			{
				hash_string(h, entry);
			}
			return h;
		}

		// Returns the index in `cur` where newly appended entries begin.
		// Sets `out_reset` when `cur` appears truncated, undone, or replaced.
		std::size_t find_new_log_start(
			const std::vector<std::string>& prev,
			const std::vector<std::string>& cur,
			bool& out_reset) noexcept
		{
			out_reset = false;
			if (prev.empty())
			{
				return 0u;
			}
			if (cur.size() < prev.size())
			{
				out_reset = true;
				return cur.size();
			}
			for (std::size_t shift = 0; shift <= prev.size(); ++shift)
			{
				const std::size_t overlap = prev.size() - shift;
				if (overlap > cur.size())
				{
					continue;
				}
				bool match = true;
				for (std::size_t i = 0; i < overlap; ++i)
				{
					if (prev[shift + i] != cur[i])
					{
						match = false;
						break;
					}
				}
				if (match)
				{
					if (overlap == 0u)
					{
						out_reset = true;
						return cur.size();
					}
					return overlap;
				}
			}
			out_reset = true;
			return cur.size();
		}

		void collect_match_card_ids(
			const rules::MatchState& match,
			std::vector<std::string>& out)
		{
			auto add = [&out](const std::string& cid)
			{
				if (!cid.empty())
				{
					out.push_back(cid);
				}
			};
			for (const rules::PlayerState& ps : match.players)
			{
				for (const std::string& cid : ps.library) add(cid);
				for (const std::string& cid : ps.hand) add(cid);
				for (const std::string& cid : ps.graveyard) add(cid);
				for (const std::string& cid : ps.exile) add(cid);
			}
			for (const rules::Permanent& perm : match.battlefield)
			{
				add(perm.card_id);
			}
			for (const rules::StackItem& item : match.stack)
			{
				add(item.card_id);
				add(item.target_card_id);
			}
			for (const rules::PendingTrigger& trig : match.pending_triggers)
			{
				add(trig.source_card_id);
			}
			if (const rules::PendingScry* scry = match.pending_scry())
			{
				for (const std::string& cid : scry->cards) add(cid);
				add(scry->after_target_card_id);
				add(scry->source_card_id);
			}
			else if (const rules::PendingDiscard* disc = match.pending_discard())
			{
				add(disc->after_target_card_id);
				add(disc->source_card_id);
			}
			else if (const rules::PendingSacrifice* sac = match.pending_sacrifice())
			{
				add(sac->after_target_card_id);
				add(sac->source_card_id);
			}
			else if (const rules::PendingLandFetch* fetch = match.pending_land_fetch())
			{
				add(fetch->after_target_card_id);
				add(fetch->source_card_id);
			}
		}

		void hash_spell_effect(std::uint64_t& h, const rules::SpellEffect& eff) noexcept
		{
			hash_int(h, static_cast<int>(eff.kind));
			hash_int(h, eff.amount);
			hash_int(h, eff.power_delta);
			hash_int(h, eff.toughness_delta);
			hash_int(h, static_cast<int>(eff.target));
			hash_string(h, eff.token_card_id);
			hash_bool(h, eff.mana_color.has_value());
			if (eff.mana_color.has_value()) hash_int(h, static_cast<int>(*eff.mana_color));
			hash_bool(h, eff.use_x);
			hash_bool(h, eff.enters_tapped);
			hash_bool(h, eff.haste);
			hash_bool(h, eff.sacrifice_at_end_step);
			hash_u64(h, static_cast<std::uint64_t>(eff.grants_keywords.bits));
		}

		const rules::SpellEffect* pending_trigger_targeting_effect(
			const rules::MatchState& match,
			int human_seat) noexcept
		{
			if (!rules::needs_trigger_target(match) ||
				match.pending_triggers.front().controller != human_seat)
			{
				return nullptr;
			}
			const rules::PendingTrigger& front = match.pending_triggers.front();
			if (rules::effect_requires_target(front.effect))
			{
				return &front.effect;
			}
			for (const rules::SpellEffect& extra : front.extra_effects)
			{
				if (rules::effect_requires_target(extra))
				{
					return &extra;
				}
			}
			return nullptr;
		}

		bool trigger_targets_stack(const rules::MatchState& match, int human_seat) noexcept
		{
			const rules::SpellEffect* eff = pending_trigger_targeting_effect(match, human_seat);
			return eff != nullptr && eff->kind == rules::EffectKind::counter_spell;
		}

		bool trigger_targets_graveyard(const rules::MatchState& match, int human_seat) noexcept
		{
			const rules::SpellEffect* eff = pending_trigger_targeting_effect(match, human_seat);
			return eff != nullptr &&
				(eff->kind == rules::EffectKind::reanimate_creature ||
					eff->kind == rules::EffectKind::return_from_graveyard);
		}

		bool trigger_targets_only_support(const rules::MatchState& match, int human_seat) noexcept
		{
			const rules::SpellEffect* eff = pending_trigger_targeting_effect(match, human_seat);
			return eff != nullptr && eff->kind == rules::EffectKind::destroy_support;
		}

		bool trigger_targets_support(const rules::MatchState& match, int human_seat) noexcept
		{
			const rules::SpellEffect* eff = pending_trigger_targeting_effect(match, human_seat);
			if (eff == nullptr)
			{
				return false;
			}
			if (eff->kind == rules::EffectKind::destroy_support)
			{
				return true;
			}
			if (eff->kind == rules::EffectKind::add_charge_counters &&
				eff->target == rules::EffectTarget::default_target)
			{
				return true;
			}
			if (eff->kind == rules::EffectKind::create_token_copy &&
				(eff->target == rules::EffectTarget::default_target ||
					eff->target == rules::EffectTarget::any))
			{
				return true;
			}
			return false;
		}

		bool is_destroy_support_targeting(
			const DuelTargetFlow& target_flow,
			const rules::MatchState& match,
			const rules::CardCatalog& catalog,
			int human_seat,
			bool is_spectator)
		{
			if (is_spectator)
			{
				return false;
			}
			const PendingCastState& pc = target_flow.state();
			if (pc.active && pc.awaiting_target)
			{
				if (pc.mode == TargetingMode::activated_ability)
				{
					const rules::Permanent* src = rules::find_permanent(match, pc.source_perm_id);
					const rules::CardDef* def = (src != nullptr) ? catalog.find(src->card_id) : nullptr;
					if (def != nullptr && pc.ability_index < def->activated_abilities.size())
					{
						const rules::ActivatedAbilityDef& ab = def->activated_abilities[pc.ability_index];
						const auto effs = rules::resolved_effects(ab.effect, ab.effects);
						for (const rules::SpellEffect& e : effs)
						{
							if (rules::effect_requires_target(e))
							{
								return e.kind == rules::EffectKind::destroy_support;
							}
						}
					}
					return false;
				}
				const rules::CardDef* def = target_flow.active_card_def(match, catalog, human_seat);
				if (def != nullptr)
				{
					const auto effs = target_flow.active_spell_effects(*def);
					for (const rules::SpellEffect& e : effs)
					{
						if (rules::effect_requires_target(e))
						{
							return e.kind == rules::EffectKind::destroy_support;
						}
					}
				}
				return false;
			}
			return trigger_targets_only_support(match, human_seat);
		}

		std::string wrap_ui_text(
			const labrador::RenderResources& resources,
			labrador::FontHandle base_font,
			std::string_view text,
			float max_width,
			float camera_scale)
		{
			return wrap_utf8_text(resources, base_font, text, max_width, camera_scale);
		}

		bool is_harmful_effect_kind(rules::EffectKind kind) noexcept
		{
			switch (kind)
			{
			case rules::EffectKind::deal_damage:
			case rules::EffectKind::destroy_creature:
			case rules::EffectKind::exile_creature:
			case rules::EffectKind::bounce_creature:
			case rules::EffectKind::tap_creature:
			case rules::EffectKind::destroy_support:
			case rules::EffectKind::counter_spell:
			case rules::EffectKind::add_minus_counters:
			case rules::EffectKind::add_stun_counters:
				return true;
			default:
				return false;
			}
		}

		const world::PackData& require_pack(const std::shared_ptr<GameSession>& session)
		{
			if (!session)
			{
				throw std::invalid_argument("DuelState requires a non-null GameSession.");
			}
			return session->pack;
		}

		bool contains_id(const std::vector<int>& ids, int id) noexcept
		{
			return std::find(ids.begin(), ids.end(), id) != ids.end();
		}

		bool contains_target(const std::vector<rules::Target>& targets, const rules::Target& target) noexcept
		{
			return std::find(targets.begin(), targets.end(), target) != targets.end();
		}

		std::string format_seed_hex(std::uint64_t seed)
		{
			constexpr char hex[] = "0123456789ABCDEF";
			const std::uint32_t low = static_cast<std::uint32_t>(seed & 0xFFFFFFu);
			std::string out = "#";
			for (int i = 5; i >= 0; --i)
			{
				out.push_back(hex[(low >> (i * 4)) & 0xFu]);
			}
			return out;
		}

		const char* format_phase_aria_label(rules::Phase phase) noexcept
		{
			switch (phase)
			{
			case rules::Phase::mulligan: return "Opening hand mulligan";
			case rules::Phase::untap: return "Untap step";
			case rules::Phase::upkeep: return "Upkeep step";
			case rules::Phase::draw: return "Draw step";
			case rules::Phase::main_1: return "Main phase 1";
			case rules::Phase::combat_attackers: return "Declare attackers";
			case rules::Phase::combat_blockers: return "Declare blockers";
			case rules::Phase::combat_first_strike_damage: return "First strike damage";
			case rules::Phase::combat_damage: return "Combat damage";
			case rules::Phase::main_2: return "Main phase 2";
			case rules::Phase::end: return "End step";
			case rules::Phase::cleanup: return "Cleanup step";
			}
			return "Phase";
		}

		const char* trigger_tag_text(rules::TriggerEvent event) noexcept
		{
			switch (event)
			{
			case rules::TriggerEvent::when_enters: return "[ETB]";
			case rules::TriggerEvent::when_dies: return "[DIES]";
			case rules::TriggerEvent::when_attacks: return "[ATK]";
			case rules::TriggerEvent::when_deals_combat_damage: return "[HIT]";
			case rules::TriggerEvent::at_upkeep: return "[UPK]";
			case rules::TriggerEvent::at_end_step: return "[END]";
			case rules::TriggerEvent::when_cast_noncreature: return "[CST]";
			case rules::TriggerEvent::when_gains_life: return "[LFE]";
			case rules::TriggerEvent::when_any_creature_dies: return "[MORT]";
			case rules::TriggerEvent::when_land_enters: return "[LND]";
			case rules::TriggerEvent::when_other_creature_enters: return "[ALLY]";
			case rules::TriggerEvent::when_blocks: return "[BLK]";
			case rules::TriggerEvent::when_becomes_blocked: return "[BLKD]";
			case rules::TriggerEvent::when_cast_self: return "[CAST]";
			case rules::TriggerEvent::when_cast_creature: return "[CRTR]";
			case rules::TriggerEvent::when_leaves_battlefield: return "[LTB]";
			}
			return "[TRG]";
		}

		std::string effect_short_summary(const rules::SpellEffect& effect)
		{
			switch (effect.kind)
			{
			case rules::EffectKind::deal_damage:
				return "Dmg " + std::to_string(effect.amount);
			case rules::EffectKind::destroy_creature:
				return "Destroy";
			case rules::EffectKind::tap_creature:
				return "Tap";
			case rules::EffectKind::buff_until_eot:
				return "+" + std::to_string(effect.power_delta) + "/+" +
					std::to_string(effect.toughness_delta) + " EOT";
			case rules::EffectKind::draw_cards:
				return "Draw " + std::to_string(effect.amount);
			case rules::EffectKind::gain_life:
				return "Gain " + std::to_string(effect.amount) + " life";
			case rules::EffectKind::add_plus_counters:
				return "+" + std::to_string(effect.amount) + "/+" +
					std::to_string(effect.amount) + " ctr";
			case rules::EffectKind::create_tokens:
				return "Tokens x" + std::to_string(effect.amount);
			case rules::EffectKind::create_token_copy:
				return "Copy Token";
			case rules::EffectKind::exile_creature:
				return "Exile";
			case rules::EffectKind::counter_spell:
				return "Counter";
			case rules::EffectKind::deal_damage_all:
				return "Dmg All " + std::to_string(effect.amount);
			case rules::EffectKind::destroy_all_creatures:
				return "Wipe Board";
			case rules::EffectKind::bounce_creature:
				return "Bounce";
			case rules::EffectKind::destroy_support:
				return "Destroy Sup";
			case rules::EffectKind::scry:
				return "Scry " + std::to_string(effect.amount);
			case rules::EffectKind::mill:
				return "Mill " + std::to_string(effect.amount);
			case rules::EffectKind::discard_opponent:
				return "Opp Disc " + std::to_string(effect.amount);
			case rules::EffectKind::reanimate_creature:
				return "Reanimate";
			case rules::EffectKind::return_from_graveyard:
				return "Regrow";
			case rules::EffectKind::add_mana:
				return "+Mana " + std::to_string(effect.amount);
			case rules::EffectKind::fight:
				return "Fight";
			case rules::EffectKind::opponent_sacrifices:
				return "Opp Sac " + std::to_string(std::max(1, effect.amount));
			case rules::EffectKind::drain_life:
				return "Drain " + std::to_string(effect.amount);
			case rules::EffectKind::fetch_basic_land:
				return "Fetch Land";
			case rules::EffectKind::prevent_combat_damage:
				return "Prevent Combat Dmg";
			case rules::EffectKind::add_shield_counters:
				return "Shield +" + std::to_string(std::max(1, effect.amount));
			case rules::EffectKind::add_minus_counters:
				return "-" + std::to_string(std::max(1, effect.amount)) + "/-" +
					std::to_string(std::max(1, effect.amount)) + " ctr";
			case rules::EffectKind::add_keyword_counter:
				return "Keyword ctr";
			case rules::EffectKind::add_stun_counters:
				return "Stun +" + std::to_string(std::max(1, effect.amount));
			case rules::EffectKind::add_charge_counters:
				return "Charge +" + std::to_string(std::max(1, effect.amount));
			case rules::EffectKind::none:
				return "";
			}
			return "";
		}

		std::string format_emblem_summary(const rules::EmblemDef& emb)
		{
			std::string out = !emb.label.empty()
				? emb.label
				: (!emb.id.empty() ? emb.id : std::string("Emblem"));
			std::string details;
			auto add_detail = [&details](const std::string& part)
			{
				if (part.empty()) return;
				if (!details.empty()) details += ", ";
				details += part;
			};
			for (const rules::StaticBuffDef& sb : emb.static_buffs)
			{
				std::string buff;
				if (sb.power_delta != 0 || sb.toughness_delta != 0)
				{
					if (sb.power_delta >= 0) buff.push_back('+');
					buff += std::to_string(sb.power_delta);
					buff.push_back('/');
					if (sb.toughness_delta >= 0) buff.push_back('+');
					buff += std::to_string(sb.toughness_delta);
				}
				if (!sb.subtype.empty())
				{
					if (!buff.empty()) buff.push_back(' ');
					buff += sb.subtype;
				}
				if (sb.ward_delta > 0)
				{
					if (!buff.empty()) buff.push_back(' ');
					buff += "W" + std::to_string(sb.ward_delta);
				}
				if (!sb.protection_colors.empty())
				{
					if (!buff.empty()) buff.push_back(' ');
					buff += "PRO";
				}
				add_detail(buff);
			}
			for (const rules::TriggerDef& trg : emb.triggers)
			{
				std::string t = trigger_tag_text(trg.event);
				const std::string eff = effect_short_summary(trg.effect);
				if (!eff.empty())
				{
					t += " ";
					t += eff;
				}
				add_detail(t);
			}
			if (!details.empty())
			{
				out += ": ";
				out += details;
			}
			return out;
		}

		std::string support_bonus_summary(const rules::CardDef& def)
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
			auto add_kw = [&out](const char* kw)
			{
				if (!out.empty()) out.push_back(' ');
				out += kw;
			};
			if (def.grants_keywords.has(rules::Keyword::flying)) add_kw("FLY");
			if (def.grants_keywords.has(rules::Keyword::haste)) add_kw("HST");
			if (def.grants_keywords.has(rules::Keyword::first_strike)) add_kw("FST");
			if (def.grants_keywords.has(rules::Keyword::double_strike)) add_kw("2ST");
			if (def.grants_keywords.has(rules::Keyword::vigilance)) add_kw("VIG");
			if (def.grants_keywords.has(rules::Keyword::deathtouch)) add_kw("DTH");
			if (def.grants_keywords.has(rules::Keyword::trample)) add_kw("TRM");
			if (def.grants_keywords.has(rules::Keyword::lifelink)) add_kw("LFK");
			if (def.grants_keywords.has(rules::Keyword::reach)) add_kw("RCH");
			if (def.grants_keywords.has(rules::Keyword::menace)) add_kw("MEN");
			if (def.grants_keywords.has(rules::Keyword::hexproof)) add_kw("HEX");
			if (def.grants_keywords.has(rules::Keyword::indestructible)) add_kw("IND");
			if (def.grants_keywords.has(rules::Keyword::defender)) add_kw("DEF");
			if (def.grants_keywords.has(rules::Keyword::flash)) add_kw("FLS");
			if (def.grants_keywords.has(rules::Keyword::prowess)) add_kw("PRW");
			if (def.grants_keywords.has(rules::Keyword::cant_attack)) add_kw("!ATK");
			if (def.grants_keywords.has(rules::Keyword::cant_block)) add_kw("!BLK");
			if (!def.grants_protection_colors.empty())
			{
				std::string pro = "PRO ";
				bool first = true;
				for (std::size_t i = 0; i < rules::mana_color_count; ++i)
				{
					const auto mc = static_cast<rules::ManaColor>(i);
					if (!def.grants_protection_colors.has(mc)) continue;
					if (!first) pro.push_back('/');
					pro.push_back(rules::to_char(mc));
					first = false;
				}
				add_kw(pro.c_str());
			}
			return out;
		}

		const char* rarity_letter(rules::CardRarity rarity) noexcept
		{
			switch (rarity)
			{
			case rules::CardRarity::common: return "C";
			case rules::CardRarity::uncommon: return "U";
			case rules::CardRarity::rare: return "R";
			}
			return "C";
		}

		void draw_clipped_text(
			labrador::DrawList& list,
			labrador::FontHandle font,
			std::string_view text,
			const labrador::RectangleF& clip_world,
			const labrador::Vector2F& pos,
			const labrador::Colour& colour)
		{
			const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
			labrador::RectangleI next_clip =
				world_rect_to_clip(clip_world, list.camera(), list.viewport());
			if (prev_clip.has_value())
			{
				const int cx0 = std::max(prev_clip->x, next_clip.x);
				const int cy0 = std::max(prev_clip->y, next_clip.y);
				const int cx1 = std::min(prev_clip->x + prev_clip->width, next_clip.x + next_clip.width);
				const int cy1 = std::min(prev_clip->y + prev_clip->height, next_clip.y + next_clip.height);
				next_clip = labrador::RectangleI(
					cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
			}
			list.set_clip_rect(next_clip);
			draw_ui_text(list, font, text, pos, colour);
			if (prev_clip.has_value())
			{
				list.set_clip_rect(*prev_clip);
			}
			else
			{
				list.clear_clip_rect();
			}
		}

		int pressed_digit_hotkey(const labrador::Keyboard& keyboard) noexcept
		{
			constexpr std::array<labrador::Key, 9> digit_keys = {{
				labrador::Key::digit_1,
				labrador::Key::digit_2,
				labrador::Key::digit_3,
				labrador::Key::digit_4,
				labrador::Key::digit_5,
				labrador::Key::digit_6,
				labrador::Key::digit_7,
				labrador::Key::digit_8,
				labrador::Key::digit_9,
			}};
			for (std::size_t i = 0; i < digit_keys.size(); ++i)
			{
				if (keyboard.pressed(digit_keys[i]))
				{
					return static_cast<int>(i + 1);
				}
			}
			return 0;
		}

		void draw_outline_rect(
			labrador::DrawList& list,
			const labrador::RectangleF& rect,
			const labrador::Colour& colour,
			float thickness)
		{
			const float t = std::max(1.0f, std::floor(thickness));
			list.draw_rect(labrador::RectangleF(rect.x, rect.y, rect.width, t), colour);
			list.draw_rect(labrador::RectangleF(rect.x, rect.y + rect.height - t, rect.width, t), colour);
			list.draw_rect(labrador::RectangleF(rect.x, rect.y, t, rect.height), colour);
			list.draw_rect(labrador::RectangleF(rect.x + rect.width - t, rect.y, t, rect.height), colour);
		}

		void draw_drag_drop_divider(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			float y,
			std::string_view label,
			const labrador::Colour& line_colour,
			const labrador::Colour& bg_tint,
			float tint_top_y,
			bool show_tint,
			float cam_scale = 1.0f)
		{
			const float line_y = std::floor(y);
			if (show_tint && tint_top_y < line_y)
			{
				list.draw_rect(
					labrador::RectangleF(0.0f, tint_top_y, logical_width, line_y - tint_top_y),
					bg_tint);
			}
			constexpr float dash_w = 8.0f;
			constexpr float dash_gap = 4.0f;
			for (float x = 4.0f; x < logical_width - 4.0f; x += dash_w + dash_gap)
			{
				const float seg_w = std::min(dash_w, logical_width - 4.0f - x);
				list.draw_rect(labrador::RectangleF(x, line_y - 1.0f, seg_w, 2.0f), line_colour);
			}
			const float label_w = std::min(
				logical_width - 16.0f,
				std::max(72.0f, measure_ui_text(resources, small_font, label, cam_scale).x + 10.0f));
			const labrador::RectangleF pill(
				std::floor((logical_width - label_w) * 0.5f),
				std::floor(line_y - 6.0f),
				label_w,
				12.0f);
			if (colorblind_mode())
			{
				draw_panel(list, pill, labrador::Colour(8, 10, 14), line_colour, 1.0f);
			}
			else
			{
				list.draw_rect(pill, line_colour);
			}
			draw_centered_text(list, resources, small_font, pill, label, contrasting_ink(line_colour));
		}

		const char* choice_peek_title(ChoiceOverlayKind kind) noexcept
		{
			switch (kind)
			{
			case ChoiceOverlayKind::scry: return "SCRY";
			case ChoiceOverlayKind::land_fetch: return "FETCH BASIC LAND";
			case ChoiceOverlayKind::modal_choice: return "CHOOSE ONE";
			case ChoiceOverlayKind::x_stepper: return "CHOOSE X";
			case ChoiceOverlayKind::none:
				return "";
			}
			return "";
		}

		labrador::RectangleF choice_peek_btn_rect(
			ChoiceOverlayKind kind,
			float view_height,
			float safe_top,
			float safe_bottom) noexcept
		{
			switch (kind)
			{
			case ChoiceOverlayKind::scry:
				return compute_scry_overlay_layout(view_height, safe_top, safe_bottom).peek_btn;
			case ChoiceOverlayKind::land_fetch:
				return compute_land_fetch_layout(view_height, safe_top, safe_bottom).peek_btn;
			case ChoiceOverlayKind::modal_choice:
				return compute_modal_choice_layout(view_height, safe_top, safe_bottom).peek_btn;
			case ChoiceOverlayKind::x_stepper:
				return compute_x_stepper_layout(view_height, safe_top, safe_bottom).peek_btn;
			case ChoiceOverlayKind::none:
				return labrador::RectangleF{};
			}
			return labrador::RectangleF{};
		}

		OwnedPagedSpec build_stack_spec(
			std::size_t stack_size,
			bool counter_mode,
			float view_height,
			float safe_top,
			float safe_bottom,
			float camera_scale,
			bool is_trigger = false)
		{
			OwnedPagedSpec out;
			out.spec.title = counter_mode ? "PICK SPELL TO COUNTER" : "STACK (TOP RESOLVES 1ST)";
			out.spec.empty_text = "Stack is empty";
			out.spec.close_label = (counter_mode && !is_trigger) ? "CANCEL" : "CLOSE";
			out.spec.item_count = stack_size;
			out.spec.per_page = stack_items_per_page;
			out.spec.has_tabs = false;
			out.spec.rows_interactive = true;
			out.spec.frame_width = 256.0f;
			out.spec.frame_height = 336.0f;
			out.spec.row_height = 42.0f;
			out.spec.row_gap = 6.0f;
			out.spec.view_height = view_height;
			out.spec.safe_top = safe_top;
			out.spec.safe_bottom = safe_bottom;
			out.spec.camera_scale = camera_scale;
			return out;
		}

		OwnedPagedSpec build_picker_spec(
			const StackPickerModalData& picker,
			const rules::CardCatalog& catalog,
			float view_height,
			float safe_top,
			float safe_bottom,
			float camera_scale)
		{
			OwnedPagedSpec out;
			if (picker.mode == StackPickerMode::land_tap)
			{
				out.title = "CHOOSE LAND TO TAP";
				out.spec.subtitle = "Pick specific dual/mana source";
			}
			else
			{
				const rules::CardDef* tdef = catalog.find(picker.card_id);
				out.title = "PICK " + (tdef != nullptr ? tdef->name : picker.card_id);
				out.spec.subtitle = "Mixed states in token stack";
			}
			out.spec.close_label = "CANCEL";
			out.spec.item_count = picker.ids.size();
			out.spec.per_page = picker_items_per_page;
			out.spec.has_tabs = false;
			out.spec.rows_interactive = true;
			out.spec.frame_width = 256.0f;
			out.spec.frame_height = 368.0f;
			out.spec.row_height = 36.0f;
			out.spec.row_gap = 6.0f;
			out.spec.view_height = view_height;
			out.spec.safe_top = safe_top;
			out.spec.safe_bottom = safe_bottom;
			out.spec.camera_scale = camera_scale;
			return out;
		}

		OwnedPagedSpec build_graveyard_spec(
			std::size_t you_count,
			std::size_t opp_count,
			int owner,
			float view_height,
			float safe_top,
			float safe_bottom,
			float camera_scale,
			bool show_exile = false,
			bool targeting_gy = false,
			bool is_trigger = false)
		{
			OwnedPagedSpec out;
			if (show_exile && !targeting_gy)
			{
				out.tab_you = "YOU EXL (" + std::to_string(you_count) + ")";
				out.tab_opp = "OPP EXL (" + std::to_string(opp_count) + ")";
				out.spec.title = "EXILE ZONE";
				out.spec.empty_text = "Exile zone is empty";
				out.spec.close_label = "CLOSE";
			}
			else
			{
				out.tab_you = "YOUR GY (" + std::to_string(you_count) + ")";
				out.tab_opp = "OPP GY (" + std::to_string(opp_count) + ")";
				out.spec.title = targeting_gy ? "PICK GY TARGET" : "GRAVEYARD";
				out.spec.empty_text = "Graveyard is empty";
				out.spec.close_label = (targeting_gy && !is_trigger) ? "CANCEL" : "CLOSE";
			}
			out.spec.item_count = (owner == 1) ? opp_count : you_count;
			out.spec.per_page = gy_items_per_page;
			out.spec.has_tabs = true;
			out.spec.rows_interactive = true;
			out.spec.frame_width = 256.0f;
			out.spec.frame_height = 368.0f;
			out.spec.row_height = 35.0f;
			out.spec.row_gap = 4.0f;
			out.spec.view_height = view_height;
			out.spec.safe_top = safe_top;
			out.spec.safe_bottom = safe_bottom;
			out.spec.camera_scale = camera_scale;
			return out;
		}

		std::string format_ability_picker_detail(const rules::ActivatedAbilityDef& ab)
		{
			std::string out;
			if (!ab.mana_cost.empty())
			{
				out += rules::format_mana_cost(ab.mana_cost);
			}
			if (ab.tap)
			{
				if (!out.empty()) out += ", ";
				out += "Tap";
			}
			if (ab.charge_cost > 0)
			{
				if (!out.empty()) out += ", ";
				out += std::to_string(ab.charge_cost) + " CHG";
			}
			if (ab.sacrifice_self)
			{
				if (!out.empty()) out += ", ";
				out += "Sac";
			}
			if (ab.sorcery_speed)
			{
				if (!out.empty()) out += ", ";
				out += "Sorcery";
			}
			const auto effs = rules::resolved_effects(ab.effect, ab.effects);
			if (!effs.empty())
			{
				const std::string eff = effect_short_summary(effs.front());
				if (!eff.empty())
				{
					if (!out.empty()) out += ": ";
					out += eff;
				}
			}
			return out.empty() ? std::string("Activate ability") : out;
		}

		OwnedPagedSpec build_ability_picker_spec(
			std::string_view card_name,
			std::size_t ability_count,
			float view_height,
			float safe_top,
			float safe_bottom,
			float camera_scale)
		{
			OwnedPagedSpec out;
			out.title = "CHOOSE ABILITY";
			out.subtitle = std::string(card_name);
			out.spec.empty_text = "No abilities available";
			out.spec.close_label = "CANCEL";
			out.spec.item_count = ability_count;
			out.spec.per_page = ability_picker_items_per_page;
			out.spec.has_tabs = false;
			out.spec.rows_interactive = true;
			out.spec.frame_width = 256.0f;
			out.spec.frame_height = 368.0f;
			out.spec.row_height = 38.0f;
			out.spec.row_gap = 4.0f;
			out.spec.view_height = view_height;
			out.spec.safe_top = safe_top;
			out.spec.safe_bottom = safe_bottom;
			out.spec.camera_scale = camera_scale;
			return out;
		}

		OwnedPagedSpec build_support_spec(
			std::size_t you_count,
			std::size_t opp_count,
			int owner,
			float view_height,
			float safe_top,
			float safe_bottom,
			float camera_scale,
			bool targeting_sup = false,
			bool is_trigger = false,
			bool support_only = true,
			bool is_destroy_sup = true)
		{
			OwnedPagedSpec out;
			out.tab_you = "YOUR (" + std::to_string(you_count) + ")";
			out.tab_opp = "OPP (" + std::to_string(opp_count) + ")";
			out.spec.title = targeting_sup
				? (is_destroy_sup ? "DESTROY SUPPORT" : "TARGET SUPPORT")
				: "SUPPORTS & EQUIPMENT";
			out.spec.empty_text = "No artifacts or enchantments";
			out.spec.close_label = (targeting_sup && support_only && !is_trigger) ? "CANCEL" : "CLOSE";
			out.spec.item_count = (owner == 1) ? opp_count : you_count;
			out.spec.per_page = sup_items_per_page;
			out.spec.has_tabs = true;
			out.spec.rows_interactive = true;
			out.spec.frame_width = 256.0f;
			out.spec.frame_height = 368.0f;
			out.spec.row_height = 35.0f;
			out.spec.row_gap = 4.0f;
			out.spec.view_height = view_height;
			out.spec.safe_top = safe_top;
			out.spec.safe_bottom = safe_bottom;
			out.spec.camera_scale = camera_scale;
			return out;
		}

		OwnedPagedSpec build_log_spec(
			std::size_t entry_count,
			float view_height,
			float safe_top,
			float safe_bottom,
			float camera_scale)
		{
			OwnedPagedSpec out;
			out.subtitle = "Newest first (" + std::to_string(entry_count) + " entries)";
			out.spec.title = "ACTION LOG";
			out.spec.empty_text = "No actions logged yet";
			out.spec.close_label = "CLOSE";
			out.spec.item_count = entry_count;
			out.spec.per_page = log_items_per_page;
			out.spec.has_tabs = false;
			out.spec.rows_interactive = false;
			out.spec.frame_width = 260.0f;
			out.spec.frame_height = 396.0f;
			out.spec.row_height = 31.0f;
			out.spec.row_gap = 4.0f;
			out.spec.view_height = view_height;
			out.spec.safe_top = safe_top;
			out.spec.safe_bottom = safe_bottom;
			out.spec.camera_scale = camera_scale;
			return out;
		}

		int find_slot_index(const std::vector<DuelCachedSlotData>& slots, int id) noexcept
		{
			for (std::size_t i = 0; i < slots.size(); ++i)
			{
				if (contains_id(slots[i].slot.instance_ids, id))
				{
					return static_cast<int>(i);
				}
			}
			return -1;
		}
	}

	void DuelState::decay_anim_list(std::vector<PermAnim>& list, float dt)
	{
		for (std::size_t i = list.size(); i > 0; --i)
		{
			list[i - 1].timer -= dt;
			if (list[i - 1].timer <= 0.0f)
			{
				list.erase(list.begin() + static_cast<std::ptrdiff_t>(i - 1));
			}
		}
	}

	void DuelState::upsert_anim(std::vector<PermAnim>& list, int instance_id, float duration)
	{
		if (instance_id <= 0)
		{
			return;
		}
		for (PermAnim& anim : list)
		{
			if (anim.instance_id == instance_id)
			{
				anim.timer = duration;
				anim.duration = duration;
				return;
			}
		}
		list.push_back(PermAnim{ instance_id, duration, duration });
	}

	float DuelState::anim_ratio(const std::vector<PermAnim>& list, int instance_id) noexcept
	{
		for (const PermAnim& anim : list)
		{
			if (anim.instance_id == instance_id && anim.duration > 0.0f)
			{
				return std::clamp(anim.timer / anim.duration, 0.0f, 1.0f);
			}
		}
		return 0.0f;
	}

	DuelState::DuelState(
		std::shared_ptr<GameSession> session,
		std::string club_id,
		world::NpcDef npc,
		std::uint64_t initial_seed,
		MatchCompleteCallback on_complete,
		bool tutorial_mode,
		rules::AiDifficulty ai_tier,
		bool boss_bgm,
		bool rematch_mode,
		rules::DuelModifier modifier)
		: session_(std::move(session))
		, club_id_(std::move(club_id))
		, npc_(std::move(npc))
		, seed_(initial_seed)
		, on_complete_(std::move(on_complete))
		, tutorial_mode_(tutorial_mode)
		, modifier_(modifier)
		, modifiers_(rules::ModifierFlags::from_modifier(modifier))
		, ai_tier_(ai_tier)
		, boss_bgm_(boss_bgm)
		, rematch_mode_(rematch_mode)
		, catalog_(require_pack(this->session_).cards)
	{
		this->seat_ai_tiers_ = { ai_tier, ai_tier };
		if (this->tutorial_mode_)
		{
			this->player_deck_name_ = "Practice Deck";
		}
		else
		{
			(void)world::resolve_active_player_deck(
				this->session_->save,
				this->session_->pack,
				&this->player_deck_name_);
		}
	}

	std::unique_ptr<DuelState> DuelState::create_tutorial(
		std::shared_ptr<GameSession> session)
	{
		const TutorialDuelSetup setup = build_tutorial_setup(require_pack(session));
		return std::make_unique<DuelState>(
			std::move(session),
			std::string{},
			setup.tutor_npc,
			setup.seed,
			MatchCompleteCallback{},
			true);
	}

	std::unique_ptr<DuelState> DuelState::create_puzzle(
		std::shared_ptr<GameSession> session,
		world::PuzzleDef puzzle,
		PuzzleCompleteCallback on_solved)
	{
		(void)require_pack(session);
		world::NpcDef pz_npc;
		pz_npc.id = puzzle.id;
		pz_npc.name = puzzle.title;
		pz_npc.title = std::string(world::to_string(puzzle.difficulty));
		pz_npc.greeting = puzzle.description;
		pz_npc.victory_line = "Puzzle Solved!";
		pz_npc.defeat_line = "Try a different line!";
		pz_npc.reward_currency = puzzle.reward_currency;
		pz_npc.ai_tier = puzzle.opponent_ai_tier;

		const bool is_hard = (puzzle.difficulty == world::PuzzleDifficulty::hard);
		auto state = std::make_unique<DuelState>(
			std::move(session),
			std::string{},
			std::move(pz_npc),
			1u,
			MatchCompleteCallback{},
			false,
			puzzle.opponent_ai_tier,
			is_hard,
			false);
		state->on_puzzle_complete_ = std::move(on_solved);
		state->puzzle_mode_ = true;
		state->puzzle_ = std::move(puzzle);
		if (state->puzzle_.is_lesson && state->session_)
		{
			state->academy_preset_ = build_academy_lesson(state->session_->pack, state->puzzle_.id);
			if (state->academy_preset_.has_value())
			{
				state->seed_ = state->academy_preset_->seed;
			}
		}
		state->player_deck_name_ = "Puzzle";
		return state;
	}

	std::unique_ptr<DuelState> DuelState::create_resumed(
		std::shared_ptr<GameSession> session,
		ResumeSnapshot snapshot,
		MatchCompleteCallback on_complete,
		bool show_resumed_toast)
	{
		(void)require_pack(session);
		if (!snapshot.duel_context.has_value() || !snapshot.match_state.has_value())
		{
			throw std::invalid_argument(
				"DuelState::create_resumed requires both duel_context and match_state.");
		}
		const DuelResumeContext& ctx = *snapshot.duel_context;
		const rules::ModifierFlags resumed_mods = snapshot.match_state->config.effective_modifiers();
		const rules::DuelModifier resumed_legacy = single_legacy_duel_modifier(resumed_mods);
		snapshot.match_state->config.modifiers = resumed_mods;
		snapshot.match_state->config.modifier = resumed_legacy;
		auto state = std::make_unique<DuelState>(
			std::move(session),
			ctx.club_id,
			ctx.npc,
			ctx.seed,
			std::move(on_complete),
			false,
			ctx.ai_tier,
			ctx.boss_bgm,
			ctx.rematch_mode,
			resumed_legacy);
		state->resumed_from_snapshot_ = true;
		state->show_resumed_toast_ = show_resumed_toast;
		state->modifiers_ = resumed_mods;
		state->modifier_ = resumed_legacy;
		state->rule_overrides_ = snapshot.match_state->config.overrides;
		state->goldfish_mode_ = snapshot.match_state->config.goldfish_mode;
		state->skirmish_has_sandbox_config_ = true;
		{
			rules::SandboxConfig cfg;
			cfg.deck_0 = ctx.player_deck_cards;
			cfg.deck_1 = ctx.opp_deck_cards;
			cfg.seed = ctx.seed;
			cfg.starting_life = std::max(1, snapshot.match_state->players[0].life);
			cfg.opening_hand_size = static_cast<int>(std::min<std::size_t>(
				7u,
				snapshot.match_state->players[0].hand.size()));
			int lands0 = 0;
			int lands1 = 0;
			for (const rules::Permanent& perm : snapshot.match_state->battlefield)
			{
				const rules::CardDef* def = state->catalog_.find(perm.card_id);
				if (def != nullptr && def->type == rules::CardType::land)
				{
					if (perm.controller == 0) ++lands0;
					else if (perm.controller == 1) ++lands1;
				}
			}
			cfg.starting_lands_0 = lands0;
			cfg.starting_lands_1 = lands1;
			cfg.skip_mulligan = (snapshot.match_state->phase != rules::Phase::mulligan);
			cfg.goldfish_ai = snapshot.match_state->config.goldfish_mode;
			cfg.starting_player = snapshot.match_state->starting_player;
			cfg.max_creature_slots = snapshot.match_state->config.max_creature_slots;
			cfg.max_support_slots = snapshot.match_state->config.max_support_slots;
			cfg.modifiers = snapshot.match_state->config.effective_modifiers();
			cfg.overrides = snapshot.match_state->config.overrides;
			const int default_life = state->modifiers_.has(rules::ModifierFlag::fast_start) ? 15 : 20;
			const auto& sides = snapshot.match_state->config.overrides.sides;
			const bool has_custom_override =
				(sides[0].starting_life.has_value() && *sides[0].starting_life != default_life) ||
				(sides[1].starting_life.has_value() && *sides[1].starting_life != default_life) ||
				(sides[0].starting_hand_size.has_value() && *sides[0].starting_hand_size != 7) ||
				(sides[1].starting_hand_size.has_value() && *sides[1].starting_hand_size != 7) ||
				!sides[0].emblems.empty() ||
				!sides[1].emblems.empty();
			state->skirmish_custom_sandbox_ =
				snapshot.match_state->config.goldfish_mode ||
				snapshot.match_state->starting_player != 0 ||
				snapshot.match_state->players[0].life != default_life ||
				snapshot.match_state->players[1].life != default_life ||
				lands0 != 0 ||
				lands1 != 0 ||
				snapshot.match_state->players[0].hand.size() != 7u ||
				snapshot.match_state->players[1].hand.size() != 7u ||
				has_custom_override;
			state->skirmish_sandbox_config_ = std::move(cfg);
		}
		state->resumed_match_state_ = std::move(snapshot.match_state);
		state->resume_kind_ = ctx.kind;
		state->is_title_defense_ = (ctx.kind == DuelResumeKind::campaign) && ctx.is_title_defense;
		state->resume_round_index_ = ctx.round_index;
		state->resumed_limited_run_ = std::move(snapshot.limited_run);
		state->resumed_tournament_ = std::move(snapshot.tournament);
		state->resumed_cup_modifier_ = snapshot.cup_modifier;
		state->resumed_cup_modifiers_ = snapshot.cup_modifiers;
		if (state->resumed_cup_modifiers_.empty() &&
			state->resumed_cup_modifier_ != rules::DuelModifier::none)
		{
			state->resumed_cup_modifiers_.add(state->resumed_cup_modifier_);
		}
		state->player_deck_name_ = ctx.player_deck_name;
		state->player_deck_cards_ = ctx.player_deck_cards;
		state->opp_deck_cards_ = ctx.opp_deck_cards;
		state->pending_attackers_ = std::move(snapshot.pending_attackers);
		state->pending_blocks_ = std::move(snapshot.pending_blocks);
		return state;
	}

	void DuelState::set_modifier(rules::DuelModifier modifier) noexcept
	{
		this->modifier_ = modifier;
		this->modifiers_ = rules::ModifierFlags::from_modifier(modifier);
		if (this->resumed_match_state_.has_value())
		{
			this->resumed_match_state_->config.modifier = this->modifier_;
			this->resumed_match_state_->config.modifiers = this->modifiers_;
		}
		this->mark_view_cache_dirty();
	}

	void DuelState::set_modifiers(rules::ModifierFlags modifiers) noexcept
	{
		this->modifiers_ = modifiers;
		this->modifier_ = single_legacy_duel_modifier(modifiers);
		if (this->resumed_match_state_.has_value())
		{
			this->resumed_match_state_->config.modifier = this->modifier_;
			this->resumed_match_state_->config.modifiers = this->modifiers_;
		}
		this->mark_view_cache_dirty();
	}

	void DuelState::set_rule_overrides(rules::MatchRuleOverrides overrides) noexcept
	{
		this->rule_overrides_ = std::move(overrides);
		this->mark_view_cache_dirty();
	}

	void DuelState::reset_transient_interaction_state() noexcept
	{
		this->target_flow_.reset();
		this->selected_hand_index_.reset();
		this->pending_attackers_.clear();
		this->pending_blocks_.clear();
		this->pending_blocker_order_.clear();
		this->pending_order_attacker_id_ = -1;
		this->selected_blocker_id_ = -1;
		this->selected_attacker_stack_card_id_.clear();
		this->zone_viewer_show_exile_ = false;
		this->pending_land_tap_color_.reset();
		this->clear_drag();
		this->clear_primary_confirm();
		this->clear_self_target_confirm();
		this->close_ability_picker();
		this->modals_.reset_all();
		this->ai_think_job_.reset();
		this->ai_timer_ = this->current_ai_step_delay();
		this->auto_pass_timer_ = this->current_auto_pass_delay();
		this->cursor_zone_ = CursorZone::hand;
		this->cursor_index_ = 0u;
		this->aria_initialized_ = false;
		this->last_aria_focus_text_.clear();
		this->mark_view_cache_dirty();
	}

	void DuelState::set_seat_is_ai(int seat, bool is_ai) noexcept
	{
		if (seat < 0 || seat > 1)
		{
			return;
		}
		const auto idx = static_cast<std::size_t>(seat);
		const bool prev_is_ai = this->seat_is_ai_[idx];
		const int prev_human = this->human_seat();
		const bool prev_spectator = this->is_spectator_mode();
		this->seat_is_ai_[idx] = is_ai;
		if (!this->is_spectator_mode())
		{
			this->pre_spectator_seat_is_ai_ = this->seat_is_ai_;
			this->spectator_paused_ = false;
			this->spectator_step_requested_ = false;
			this->spectator_peek_hands_ = false;
		}
		if (prev_is_ai != is_ai || prev_spectator != this->is_spectator_mode())
		{
			this->reset_transient_interaction_state();
			if (prev_human != this->human_seat())
			{
				try
				{
					this->sync_feedback_snapshots();
				}
				catch (...)
				{
				}
			}
		}
		this->mark_view_cache_dirty();
	}

	bool DuelState::seat_is_ai(int seat) const noexcept
	{
		return seat >= 0 && seat <= 1 && this->seat_is_ai_[static_cast<std::size_t>(seat)];
	}

	void DuelState::set_seat_ai_tier(int seat, rules::AiDifficulty tier) noexcept
	{
		if (seat < 0 || seat > 1)
		{
			return;
		}
		this->seat_ai_tiers_[static_cast<std::size_t>(seat)] = tier;
		if (seat == 1)
		{
			this->ai_tier_ = tier;
		}
	}

	void DuelState::set_spectator_mode(bool enabled) noexcept
	{
		const int prev_human = this->human_seat();
		const bool prev_spectator = this->is_spectator_mode();
		const std::array<bool, 2> prev_seats = this->seat_is_ai_;
		if (enabled)
		{
			if (!prev_spectator)
			{
				this->pre_spectator_seat_is_ai_ = this->seat_is_ai_;
			}
			this->seat_is_ai_ = { true, true };
		}
		else
		{
			const bool has_human_backup =
				!(this->pre_spectator_seat_is_ai_[0] && this->pre_spectator_seat_is_ai_[1]);
			this->seat_is_ai_ = has_human_backup
				? this->pre_spectator_seat_is_ai_
				: std::array<bool, 2>{ false, true };
		}
		this->spectator_paused_ = false;
		this->spectator_step_requested_ = false;
		this->spectator_speed_ = 1;
		this->spectator_peek_hands_ = false;
		if (prev_seats != this->seat_is_ai_ || prev_spectator != this->is_spectator_mode())
		{
			this->reset_transient_interaction_state();
			if (prev_human != this->human_seat())
			{
				try
				{
					this->sync_feedback_snapshots();
				}
				catch (...)
				{
				}
			}
		}
		this->mark_view_cache_dirty();
	}

	void DuelState::set_spectator_paused(bool paused) noexcept
	{
		this->spectator_paused_ = paused;
		if (!paused)
		{
			this->spectator_step_requested_ = false;
		}
		if (this->session_)
		{
			this->session_->announce_accessibility(paused ? "Spectator paused" : "Spectator resumed", false);
		}
		this->mark_view_cache_dirty();
	}

	void DuelState::cycle_spectator_speed() noexcept
	{
		if (this->spectator_speed_ == 1) this->spectator_speed_ = 2;
		else if (this->spectator_speed_ == 2) this->spectator_speed_ = 4;
		else this->spectator_speed_ = 1;
		if (this->session_)
		{
			this->session_->announce_accessibility(
				"Spectator speed " + std::to_string(this->spectator_speed_) + "x", false);
		}
		this->mark_view_cache_dirty();
	}

	void DuelState::toggle_spectator_peek_hands() noexcept
	{
		this->spectator_peek_hands_ = !this->spectator_peek_hands_;
		if (this->session_)
		{
			this->session_->announce_accessibility(
				this->spectator_peek_hands_ ? "Showing both hands" : "Hands hidden", false);
		}
		this->mark_view_cache_dirty();
	}

	void DuelState::trigger_spectator_step() noexcept
	{
		this->spectator_paused_ = true;
		this->spectator_step_requested_ = true;
		this->ai_timer_ = 0.0f;
		if (this->session_)
		{
			this->session_->announce_accessibility("Stepping one AI action", false);
		}
		this->mark_view_cache_dirty();
	}

	int DuelState::active_ai_seat() const noexcept
	{
		if (rules::match_over(this->match_))
		{
			return -1;
		}
		auto seat_needs_action = [this](int seat) noexcept -> bool
		{
			if (!this->is_ai_seat(seat))
			{
				return false;
			}
			const auto sidx = static_cast<std::size_t>(seat);
			if (this->match_.phase == rules::Phase::mulligan)
			{
				return !this->match_.players[sidx].mulligan_kept ||
					this->match_.players[sidx].bottom_cards_needed > 0;
			}
			if (const auto* scry = this->match_.pending_scry();
				rules::needs_scry_choice(this->match_) && scry != nullptr)
			{
				return scry->player == seat;
			}
			if (const auto* disc = this->match_.pending_discard();
				rules::needs_forced_discard(this->match_) && disc != nullptr)
			{
				return disc->player == seat;
			}
			if (const auto* sac = this->match_.pending_sacrifice();
				rules::needs_forced_sacrifice(this->match_, this->catalog_) && sac != nullptr)
			{
				return sac->player == seat;
			}
			if (const auto* fetch = this->match_.pending_land_fetch();
				rules::needs_land_fetch(this->match_) && fetch != nullptr)
			{
				return fetch->player == seat;
			}
			if (rules::needs_trigger_target(this->match_))
			{
				return this->match_.pending_triggers.front().controller == seat;
			}
			if (rules::needs_attacker_declaration(this->match_))
			{
				return this->match_.active_player == seat;
			}
			if (rules::needs_blocker_declaration(this->match_))
			{
				return (1 - this->match_.active_player) == seat;
			}
			if (rules::needs_blocker_order(this->match_))
			{
				return this->match_.active_player == seat;
			}
			if (rules::needs_cleanup_discard(this->match_))
			{
				return this->match_.active_player == seat;
			}
			return this->match_.priority_player == seat;
		};
		if (seat_needs_action(0)) return 0;
		if (seat_needs_action(1)) return 1;
		return -1;
	}

	bool DuelState::handle_spectator_tap(const labrador::Vector2F& pos)
	{
		const DuelLayoutRects layout = this->current_layout();
		if (contains(layout.left_action_btn, pos))
		{
			if (!rules::match_over(this->match_))
			{
				this->set_spectator_paused(!this->spectator_paused_);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(this->spectator_paused_ ? "Spectator paused" : "Spectator resumed", 1.2f);
			}
			return true;
		}
		if (contains(layout.mid_action_btn, pos))
		{
			if (!rules::match_over(this->match_))
			{
				this->trigger_spectator_step();
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			return true;
		}
		if (contains(layout.ctrl_btn, pos))
		{
			this->cycle_spectator_speed();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Speed " + std::to_string(this->spectator_speed_) + "x", 1.2f);
			return true;
		}
		if (contains(layout.pass_btn, pos))
		{
			this->toggle_spectator_peek_hands();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return true;
		}
		if (this->spectator_peek_hands_)
		{
			// Allow inspecting Seat 1 hand chips along banner_strip.
			const auto& opp_hand = this->match_.players[this->opp_seat_idx()].hand;
			if (!opp_hand.empty() && contains(layout.banner_strip, pos))
			{
				const SpectatorHandChipLayout chips =
					compute_spectator_hand_chips(layout.banner_strip, opp_hand.size());
				float x = chips.start_x;
				for (std::size_t i = 0; i < chips.visible_count; ++i)
				{
					const labrador::RectangleF chip(
						x, layout.banner_strip.y + 2.0f, chips.chip_w, layout.banner_strip.height - 4.0f);
					if (contains(chip, pos))
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->open_inspector(opp_hand[i], -1, "Seat 1 hand", false);
						return true;
					}
					x += chips.chip_w + chips.chip_gap;
				}
				if (chips.has_overflow)
				{
					const labrador::RectangleF ov_chip(
						x, layout.banner_strip.y + 2.0f, chips.chip_w, layout.banner_strip.height - 4.0f);
					if (contains(ov_chip, pos))
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->show_toast(
							"+" + std::to_string(chips.overflow_count) + " more cards in Seat 1 hand",
							1.6f);
						return true;
					}
				}
			}
			if (in_duel_hand_band(layout, pos.y))
			{
				const auto hand_layout = this->compute_hand_layout();
				for (auto it = hand_layout.rbegin(); it != hand_layout.rend(); ++it)
				{
					if (contains(it->rect, pos) &&
						it->hand_index < this->match_.players[this->human_seat_idx()].hand.size())
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->open_inspector(
							this->match_.players[this->human_seat_idx()].hand[it->hand_index],
							-1, "Seat 0 hand", false);
						return true;
					}
				}
			}
		}
		return false;
	}

	void DuelState::update_foil_tilt(
		float dt,
		const PointerSnapshot& ptr,
		const UiInputSnapshot& ui)
	{
		if (this->session_->save.reduce_motion)
		{
			this->foil_tilt_ = labrador::Vector2F::zero;
			return;
		}
		labrador::Vector2F target_tilt = labrador::Vector2F::zero;
		bool has_pointer = false;
		if (ptr.pressed || ptr.held || ptr.dragging)
		{
			this->last_pointer_pos_ = ptr.pos;
			has_pointer = true;
		}
		else if (this->session_->app != nullptr && this->session_->app->mouse() != nullptr &&
			this->camera_.scale > 0.0f && std::isfinite(this->camera_.scale))
		{
			const labrador::Vector2F mouse_world = screen_to_world(
				this->session_->app->mouse()->position(),
				this->camera_,
				this->viewport_);
			if (std::isfinite(mouse_world.x) && std::isfinite(mouse_world.y) &&
				mouse_world.x >= 0.0f && mouse_world.x <= logical_width &&
				mouse_world.y >= 0.0f && mouse_world.y <= this->view_height_)
			{
				this->last_pointer_pos_ = mouse_world;
				has_pointer = true;
			}
		}

		if (ui.show_focus_ring())
		{
			if (const auto r = this->focused_main_rect())
			{
				const float cx = r->x + r->width * 0.5f;
				const float cy = r->y + r->height * 0.5f;
				target_tilt = labrador::Vector2F(
					std::clamp((cx - logical_width * 0.5f) / (logical_width * 0.5f), -1.0f, 1.0f),
					std::clamp((cy - this->view_height_ * 0.5f) / (this->view_height_ * 0.5f), -1.0f, 1.0f));
			}
		}
		else if (has_pointer)
		{
			if (this->modals_.top_kind() == DuelModalKind::inspector)
			{
				const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
				target_tilt = labrador::Vector2F(
					std::clamp((this->last_pointer_pos_.x - 144.0f) / 128.0f, -1.0f, 1.0f),
					std::clamp((this->last_pointer_pos_.y - (frame_y + 163.0f)) / 163.0f, -1.0f, 1.0f));
			}
			else
			{
				target_tilt = labrador::Vector2F(
					std::clamp((this->last_pointer_pos_.x - logical_width * 0.5f) / (logical_width * 0.5f), -1.0f, 1.0f),
					std::clamp((this->last_pointer_pos_.y - this->view_height_ * 0.5f) / (this->view_height_ * 0.5f), -1.0f, 1.0f));
			}
		}

		const float alpha = std::clamp(dt * 12.0f, 0.0f, 1.0f);
		this->foil_tilt_.x += (target_tilt.x - this->foil_tilt_.x) * alpha;
		this->foil_tilt_.y += (target_tilt.y - this->foil_tilt_.y) * alpha;
	}

	std::string DuelState::describe_focus_for_aria() const
	{
		const DuelModalKind top_modal = this->modals_.top_kind();
		const ChoicePromptCursors& pc_cur = this->modals_.prompt_cursors();
		const ChoiceOverlayKind active_choice = this->active_choice_overlay();

		if (top_modal == DuelModalKind::menu)
		{
			const MenuModalData* menu = this->modals_.top_as<MenuModalData>();
			if (menu == nullptr) return {};
			if (menu->confirm_action != MenuConfirmAction::none)
			{
				return menu->confirm_cursor == 0 ? "Confirm action" : "Cancel";
			}
			switch (std::clamp(menu->cursor, 0, 3))
			{
			case 0: return "Menu: Resume";
			case 1: return "Menu: Audio and Settings";
			case 2: return this->puzzle_mode_ ? "Menu: Reset puzzle" : "Menu: Restart duel";
			default: return this->is_spectator_mode() ? "Menu: Leave spectator" : "Menu: Concede";
			}
		}
		if (top_modal == DuelModalKind::inspector)
		{
			if (const InspectorModalData* insp = this->modals_.top_as<InspectorModalData>())
			{
				const rules::CardDef* def = this->catalog_.find(insp->card_id);
				std::string msg = "Card inspector: " + (def != nullptr ? def->name : insp->card_id);
				if (insp->perm_id >= 0)
				{
					const auto ab_list = this->activatable_abilities(insp->perm_id);
					if (ab_list.size() > 1u)
					{
						msg += ", choose ability focused";
					}
					else if (!ab_list.empty())
					{
						msg += ", activate ability focused";
					}
				}
				return msg;
			}
			return "Card inspector";
		}
		if (this->ability_picker_perm_id_ >= 0)
		{
			const PagedListVisibleRange range = compute_paged_list_range(
				this->ability_picker_indices_.size(), ability_picker_items_per_page, this->ability_picker_list_.page);
			if (this->ability_picker_list_.focus == PagedListFocus::close)
			{
				return "Choose ability: Cancel";
			}
			if (this->ability_picker_list_.focus == PagedListFocus::prev)
			{
				return "Choose ability: Previous page";
			}
			if (this->ability_picker_list_.focus == PagedListFocus::next)
			{
				return "Choose ability: Next page";
			}
			if (range.count > 0)
			{
				const std::size_t idx = range.start +
					static_cast<std::size_t>(std::clamp(this->ability_picker_list_.cursor, 0, range.count - 1));
				const rules::Permanent* p = rules::find_permanent(this->match_, this->ability_picker_perm_id_);
				const rules::CardDef* def = (p != nullptr) ? this->catalog_.find(p->card_id) : nullptr;
				if (def != nullptr && idx < this->ability_picker_indices_.size())
				{
					const std::size_t ab_idx = this->ability_picker_indices_[idx];
					if (ab_idx < def->activated_abilities.size())
					{
						const auto& ab = def->activated_abilities[ab_idx];
						return "Choose ability: " + (ab.label.empty() ? format_ability_picker_detail(ab) : ab.label);
					}
				}
			}
			return "Choose ability";
		}
		if (top_modal == DuelModalKind::rules_help)
		{
			if (const RulesHelpModalData* hm = this->modals_.top_as<RulesHelpModalData>())
			{
				const auto labels = rules_help_tab_labels();
				if (hm->cursor < rules_help_tab_count)
				{
					return std::string("Rules help tab: ") + labels[static_cast<std::size_t>(hm->cursor)];
				}
				if (hm->cursor == rules_help_cursor_prev) return "Rules help: Previous page";
				if (hm->cursor == rules_help_cursor_next) return "Rules help: Next page";
				return "Rules help: Close";
			}
		}
		auto describe_paged_focus = [](std::string_view prefix, const PagedListModalState& ls, int per_page, std::size_t item_count, auto&& describe_row) -> std::string
		{
			const PagedListVisibleRange range = compute_paged_list_range(item_count, per_page, ls.page);
			const std::string page_suffix = (range.pages > 1)
				? (", page " + std::to_string(range.page + 1) + " of " + std::to_string(range.pages))
				: std::string{};
			switch (ls.focus)
			{
			case PagedListFocus::tab_you: return std::string(prefix) + ": Your tab" + page_suffix;
			case PagedListFocus::tab_opp: return std::string(prefix) + ": Opponent tab" + page_suffix;
			case PagedListFocus::prev: return std::string(prefix) + ": Previous page" + page_suffix;
			case PagedListFocus::next: return std::string(prefix) + ": Next page" + page_suffix;
			case PagedListFocus::close: return std::string(prefix) + ": Close";
			case PagedListFocus::row:
			{
				if (range.count <= 0)
				{
					return std::string(prefix) + ": Empty";
				}
				const std::size_t offset = range.start + static_cast<std::size_t>(std::clamp(ls.cursor, 0, range.count - 1));
				return describe_row(offset) + page_suffix;
			}
			}
			return std::string(prefix);
		};
		if (top_modal == DuelModalKind::log)
		{
			if (const LogModalData* lm = this->modals_.top_as<LogModalData>())
			{
				const auto& entries = this->match_.action_log;
				return describe_paged_focus("Action log", lm->list, log_items_per_page, entries.size(),
					[&](std::size_t offset) -> std::string
					{
						if (offset >= entries.size()) return "Action log";
						return "Log: " + entries[entries.size() - 1u - offset];
					});
			}
			return "Action log";
		}
		if (top_modal == DuelModalKind::graveyard)
		{
			if (const GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>())
			{
				const bool modal_gy = this->target_flow_.graveyard_target_mode() && this->target_flow_.awaiting_target();
				const bool trigger_gy = !this->is_spectator_mode() && trigger_targets_graveyard(this->match_, this->human_seat());
				const bool targeting_gy = modal_gy || trigger_gy;
				const bool show_exile = this->zone_viewer_show_exile_ && !targeting_gy;
				const int seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
				const auto& ps = this->match_.players[static_cast<std::size_t>(seat)];
				const auto& zone = show_exile ? ps.exile : ps.graveyard;
				const std::string_view title = show_exile ? "Exile zone" : "Graveyard";
				return describe_paged_focus(title, gm->list, gy_items_per_page, zone.size(),
					[&](std::size_t offset) -> std::string
					{
						if (offset >= zone.size()) return std::string(title);
						const std::size_t card_idx = zone.size() - 1u - offset;
						const rules::CardDef* def = this->catalog_.find(zone[card_idx]);
						std::string msg = std::string(title) + ": " + (def != nullptr ? def->name : zone[card_idx]);
						if (!show_exile && !targeting_gy && !this->is_spectator_mode() &&
							seat == this->human_seat() &&
							card_idx < this->view_cache_.player_gy_can_flashback.size() &&
							this->view_cache_.player_gy_can_flashback[card_idx])
						{
							msg += " (flashback)";
						}
						return msg;
					});
			}
			return "Graveyard";
		}
		if (top_modal == DuelModalKind::support)
		{
			if (const SupportModalData* sm = this->modals_.top_as<SupportModalData>())
			{
				const int seat = modal_tab_to_seat(sm->list.owner, this->human_seat());
				const auto& rows = (seat == this->opp_seat())
					? this->view_cache_.opp_support_rows
					: this->view_cache_.player_support_rows;
				return describe_paged_focus("Supports", sm->list, sup_items_per_page, rows.size(),
					[&](std::size_t offset) -> std::string
					{
						if (offset >= rows.size()) return "Supports";
						const DuelCachedSupportRow& row = rows[offset];
						const rules::Permanent* p = rules::find_permanent(this->match_, row.perm_id);
						const rules::CardDef* def = p != nullptr ? this->catalog_.find(p->card_id) : nullptr;
						return "Support: " + (def != nullptr ? def->name : std::string("Card")) + ", " + row.status;
					});
			}
			return "Supports";
		}
		if (top_modal == DuelModalKind::stack_popup)
		{
			if (const StackPopupModalData* sp = this->modals_.top_as<StackPopupModalData>())
			{
				return describe_paged_focus("Stack", sp->list, stack_items_per_page, this->match_.stack.size(),
					[&](std::size_t offset) -> std::string
					{
						if (offset >= this->match_.stack.size()) return "Stack";
						const rules::StackItem& item = this->match_.stack[this->match_.stack.size() - 1u - offset];
						const rules::CardDef* def = this->catalog_.find(item.card_id);
						return "Stack: " + (def != nullptr ? def->name : item.card_id);
					});
			}
			return "Stack";
		}
		if (top_modal == DuelModalKind::stack_picker)
		{
			if (const StackPickerModalData* pm = this->modals_.top_as<StackPickerModalData>())
			{
				return describe_paged_focus("Picker", pm->list, picker_items_per_page, pm->ids.size(),
					[&](std::size_t offset) -> std::string
					{
						if (offset >= pm->ids.size()) return "Picker";
						const int pid = pm->ids[offset];
						const rules::Permanent* p = rules::find_permanent(this->match_, pid);
						const rules::CardDef* def = p != nullptr ? this->catalog_.find(p->card_id) : nullptr;
						return "Pick: " + (def != nullptr ? def->name : ("#" + std::to_string(pid)));
					});
			}
			return "Picker";
		}
		if (rules::match_over(this->match_))
		{
			if (this->skirmish_mode_)
			{
				if (pc_cur.result == 0) return "Result: Retry Seed";
				if (pc_cur.result == 1) return "Result: New Seed";
				return "Result: Skirmish";
			}
			const bool no_rematch = this->is_result_rematch_disabled();
			if (this->has_next_puzzle_result_action())
			{
				const bool is_lesson = this->academy_preset_.has_value();
				if (pc_cur.result == 0)
				{
					return is_lesson ? "Result: Next Lesson" : "Result: Next Puzzle";
				}
				if (!no_rematch && pc_cur.result == 1)
				{
					return "Result: Retry";
				}
				return is_lesson ? "Result: Academy" : "Result: Puzzles";
			}
			if (no_rematch || pc_cur.result != 0)
			{
				if (this->puzzle_mode_)
				{
					return this->academy_preset_.has_value() ? "Result: Academy" : "Result: Puzzles";
				}
				return "Result: Exit";
			}
			return this->puzzle_mode_ ? "Result: Retry" : "Result: Rematch";
		}
		if (active_choice != ChoiceOverlayKind::none && this->modals_.peek_active())
		{
			return "Choice banner: Show modal";
		}
		if (active_choice == ChoiceOverlayKind::scry)
		{
			return pc_cur.scry == 2 ? "Scry: Peek board" : (pc_cur.scry == 0 ? "Scry: Keep on top" : "Scry: Put on bottom");
		}
		if (active_choice == ChoiceOverlayKind::land_fetch)
		{
			if (const auto* fetch = this->match_.pending_land_fetch())
			{
				const int n = static_cast<int>(fetch->available_colors.size());
				if (pc_cur.fetch == n) return "Land fetch: Peek board";
				if (pc_cur.fetch >= 0 && pc_cur.fetch < n)
				{
					return std::string("Fetch basic land: ") + rules::to_char(fetch->available_colors[static_cast<std::size_t>(pc_cur.fetch)]);
				}
			}
		}
		if (active_choice == ChoiceOverlayKind::modal_choice)
		{
			if (const rules::CardDef* def = this->target_flow_.active_card_def(this->match_, this->catalog_, this->human_seat()))
			{
				const int count = static_cast<int>(def->modal_options.size());
				if (pc_cur.modal == count + 1) return "Choice: Peek board";
				if (pc_cur.modal == count) return "Choice: Cancel";
				if (pc_cur.modal >= 0 && pc_cur.modal < count)
				{
					return "Choice: " + def->modal_options[static_cast<std::size_t>(pc_cur.modal)].label;
				}
			}
		}
		if (active_choice == ChoiceOverlayKind::x_stepper)
		{
			switch (pc_cur.x_stepper)
			{
			case DuelModalHost::x_cursor_minus: return "X stepper: Decrease X";
			case DuelModalHost::x_cursor_plus: return "X stepper: Increase X";
			case DuelModalHost::x_cursor_max: return "X stepper: Set X to max";
			case DuelModalHost::x_cursor_cast: return "X stepper: Cast X=" + std::to_string(this->target_flow_.state().chosen_x);
			case DuelModalHost::x_cursor_cancel: return "X stepper: Cancel";
			case DuelModalHost::x_cursor_peek: return "X stepper: Peek board";
			default: break;
			}
		}
		if (this->match_.phase == rules::Phase::mulligan && !this->is_spectator_mode())
		{
			const auto& hand = this->match_.players[this->human_seat_idx()].hand;
			if (pc_cur.mulligan == 0) return "Mulligan: Keep hand";
			if (pc_cur.mulligan == 1) return "Mulligan: Redraw";
			const std::size_t idx = static_cast<std::size_t>(pc_cur.mulligan - 2);
			if (idx < hand.size())
			{
				const rules::CardDef* def = this->catalog_.find(hand[idx]);
				return "Hand card " + std::to_string(idx + 1u) + ": " + (def != nullptr ? def->name : hand[idx]);
			}
		}

		// Main duel board focus zones.
		if (this->cursor_zone_ == CursorZone::hand)
		{
			if (this->is_spectator_mode() && !this->spectator_peek_hands_)
			{
				return "Hand hidden";
			}
			const auto& hand = this->match_.players[this->human_seat_idx()].hand;
			if (!hand.empty())
			{
				const std::size_t idx = std::min(this->cursor_index_, hand.size() - 1u);
				const rules::CardDef* def = this->catalog_.find(hand[idx]);
				std::string msg = "Hand " + std::to_string(idx + 1u) + " of " + std::to_string(hand.size()) + ": ";
				msg += (def != nullptr ? def->name : hand[idx]);
				if (def != nullptr && def->type != rules::CardType::land)
				{
					msg += ", cost " + rules::format_mana_cost(def->cost);
				}
				return msg;
			}
		}
		else if (this->cursor_zone_ == CursorZone::lands)
		{
			const auto badges = this->compute_land_badges(this->human_seat(), this->current_layout());
			if (!badges.empty())
			{
				const std::size_t idx = std::min(this->cursor_index_, badges.size() - 1u);
				const auto& b = badges[idx];
				return std::string("Mana ") + (b.is_colorless ? 'C' : rules::to_char(b.color)) +
					" " + std::to_string(b.untapped) + " of " + std::to_string(b.total) + " open";
			}
		}
		else if (this->cursor_zone_ == CursorZone::player_board || this->cursor_zone_ == CursorZone::opp_board)
		{
			const int ctrl = (this->cursor_zone_ == CursorZone::player_board) ? this->human_seat() : this->opp_seat();
			const DuelLayoutRects layout = this->current_layout();
			const float row_y = (ctrl == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
			const auto slots = this->compute_board_slots(ctrl, row_y);
			const bool player_targetable = this->view_cache_.is_targeting &&
				((ctrl == this->human_seat())
					? this->view_cache_.plr_is_legal_target
					: this->view_cache_.opp_is_legal_target);
			if (player_targetable && this->cursor_index_ >= slots.size())
			{
				return (ctrl == this->human_seat()) ? "Target self" : "Target opponent";
			}
			if (!slots.empty())
			{
				const std::size_t idx = std::min(this->cursor_index_, slots.size() - 1u);
				const BoardSlotItem& slot = slots[idx];
				const int rep = this->representative_perm_id(slot);
				const rules::Permanent* p = rules::find_permanent(this->match_, rep);
				const rules::CardDef* def = this->catalog_.find(slot.card_id);
				std::string msg = (ctrl == this->human_seat()) ? "Your " : "Opponent ";
				msg += (def != nullptr ? def->name : slot.card_id);
				if (p != nullptr && def != nullptr && def->type == rules::CardType::creature)
				{
					msg += " " + std::to_string(rules::effective_power(this->match_, *p, this->catalog_)) + "/" +
						std::to_string(rules::effective_toughness(this->match_, *p, this->catalog_));
					if (p->shield_counters > 0) msg += ", shield " + std::to_string(p->shield_counters);
					if (p->stun_counters > 0) msg += ", stun " + std::to_string(p->stun_counters);
				}
				return msg;
			}
			return {};
		}
		else if (this->cursor_zone_ == CursorZone::controls)
		{
			const ControlList controls = this->build_control_entries();
			if (controls.count == 0u)
			{
				return {};
			}
			const ControlEntry& entry = controls.items[std::min(this->cursor_index_, controls.count - 1u)];
			switch (entry.id)
			{
			case ControlId::primary: return "Control: " + this->view_cache_.primary_label;
			case ControlId::ctrl: return "Control: " + this->view_cache_.ctrl_label;
			case ControlId::left_action: return "Control: " + this->view_cache_.left_label;
			case ControlId::mid_action: return "Control: " + this->view_cache_.mid_label;
			case ControlId::undo_tap: return "Control: Undo last tap";
			case ControlId::puzzle_hint:
				return "Control: " + (this->view_cache_.puzzle_hint_label.empty()
					? std::string("Puzzle clue")
					: this->view_cache_.puzzle_hint_label);
			case ControlId::puzzle_undo:
				return "Control: Undo puzzle step (" + std::to_string(this->puzzle_undo_stack_.size()) + ")";
			case ControlId::puzzle_reset: return "Control: Reset puzzle";
			case ControlId::stack: return "Control: Stack (" + std::to_string(this->match_.stack.size()) + ")";
			case ControlId::supports: return "Control: Supports";
			case ControlId::graveyard: return "Control: Graveyard";
			case ControlId::exile: return "Control: Exile";
			case ControlId::help: return "Control: Rules help";
			case ControlId::log: return "Control: Action log";
			case ControlId::menu: return "Control: Menu";
			case ControlId::phase_pip:
			{
				const bool own_turn = (this->match_.active_player == this->human_seat());
				const rules::Phase pip_phase = duel_phase_pip_phase(entry.sub_index);
				const bool enabled = this->match_.players[this->human_seat_idx()].phase_stops.has_stop(pip_phase, own_turn);
				return std::string("Phase stop ") + duel_phase_pip_label(entry.sub_index) +
					(enabled ? " ON" : " OFF");
			}
			case ControlId::spectator_peek: return "Control: " + this->view_cache_.primary_label;
			case ControlId::spectator_speed: return "Control: " + this->view_cache_.ctrl_label;
			case ControlId::spectator_pause: return this->spectator_paused_ ? "Control: Play" : "Control: Pause";
			case ControlId::spectator_step: return "Control: Step";
			}
		}
		return {};
	}

	void DuelState::announce_modal_state_if_changed()
	{
		if (!this->session_)
		{
			return;
		}
		const DuelModalKind top_modal = this->modals_.top_kind();
		const ChoiceOverlayKind choice = this->active_choice_overlay();
		const bool peek = this->modals_.peek_active();

		const bool modal_gy_target = this->target_flow_.graveyard_target_mode() && this->target_flow_.awaiting_target();
		const bool trigger_gy_target = !this->is_spectator_mode() && trigger_targets_graveyard(this->match_, this->human_seat());
		const bool show_exile_now = (top_modal == DuelModalKind::graveyard) &&
			this->zone_viewer_show_exile_ && !(modal_gy_target || trigger_gy_target);
		const MenuModalData* top_menu = (top_modal == DuelModalKind::menu)
			? this->modals_.find<MenuModalData>()
			: nullptr;
		const MenuConfirmAction menu_confirm_now = (top_menu != nullptr)
			? top_menu->confirm_action
			: MenuConfirmAction::none;

		if (top_modal != this->last_aria_modal_kind_)
		{
			this->last_aria_modal_kind_ = top_modal;
			this->last_aria_zone_exile_ = show_exile_now;
			this->last_aria_menu_confirm_ = menu_confirm_now;
			switch (top_modal)
			{
			case DuelModalKind::menu:
				if (menu_confirm_now == MenuConfirmAction::puzzle_reset)
				{
					this->session_->announce_accessibility("Confirm reset puzzle?", false);
				}
				else if (menu_confirm_now == MenuConfirmAction::restart)
				{
					this->session_->announce_accessibility("Confirm restart duel?", false);
				}
				else if (menu_confirm_now == MenuConfirmAction::concede)
				{
					this->session_->announce_accessibility("Confirm concede duel?", false);
				}
				else
				{
					this->session_->announce_accessibility("Duel menu opened", false);
				}
				break;
			case DuelModalKind::rules_help:
				if (const RulesHelpModalData* hm = this->modals_.find<RulesHelpModalData>())
				{
					const auto labels = rules_help_tab_labels();
					this->last_aria_help_tab_ = hm->tab;
					this->last_aria_help_page_ = hm->page;
					this->session_->announce_accessibility(
						std::string("Rules help opened, ") + labels[static_cast<std::size_t>(std::clamp(hm->tab, 0, rules_help_tab_count - 1))] + " tab",
						false);
				}
				break;
			case DuelModalKind::log:
				this->session_->announce_accessibility("Action log opened", false);
				break;
			case DuelModalKind::graveyard:
				this->session_->announce_accessibility(
					show_exile_now ? "Exile zone opened" : "Graveyard opened", false);
				break;
			case DuelModalKind::support:
				this->session_->announce_accessibility("Supports and equipment opened", false);
				break;
			case DuelModalKind::stack_popup:
				this->session_->announce_accessibility("Stack viewer opened", false);
				break;
			case DuelModalKind::stack_picker:
				this->session_->announce_accessibility("Choose permanent or land", false);
				break;
			case DuelModalKind::inspector:
				// Detailed inspector announcement is emitted by open_inspector().
				break;
			case DuelModalKind::none:
				break;
			}
		}
		else if (top_modal == DuelModalKind::graveyard)
		{
			if (show_exile_now != this->last_aria_zone_exile_)
			{
				this->last_aria_zone_exile_ = show_exile_now;
				this->session_->announce_accessibility(
					show_exile_now ? "Switched to Exile zone" : "Switched to Graveyard", false);
			}
		}
		else if (top_modal == DuelModalKind::menu)
		{
			if (menu_confirm_now != this->last_aria_menu_confirm_)
			{
				const MenuConfirmAction prev_confirm = this->last_aria_menu_confirm_;
				this->last_aria_menu_confirm_ = menu_confirm_now;
				if (menu_confirm_now == MenuConfirmAction::puzzle_reset)
				{
					this->session_->announce_accessibility("Confirm reset puzzle?", false);
				}
				else if (menu_confirm_now == MenuConfirmAction::restart)
				{
					this->session_->announce_accessibility("Confirm restart duel?", false);
				}
				else if (menu_confirm_now == MenuConfirmAction::concede)
				{
					this->session_->announce_accessibility("Confirm concede duel?", false);
				}
				else if (prev_confirm != MenuConfirmAction::none)
				{
					this->session_->announce_accessibility("Confirmation cancelled, duel menu", false);
				}
			}
		}
		else if (top_modal == DuelModalKind::rules_help)
		{
			if (const RulesHelpModalData* hm = this->modals_.find<RulesHelpModalData>())
			{
				if (hm->tab != this->last_aria_help_tab_ || hm->page != this->last_aria_help_page_)
				{
					this->last_aria_help_tab_ = hm->tab;
					this->last_aria_help_page_ = hm->page;
					const auto labels = rules_help_tab_labels();
					const int pages = rules_help_pages_for_tab(hm->tab, this->active_mode_row_count());
					this->session_->announce_accessibility(
						std::string("Rules help: ") + labels[static_cast<std::size_t>(std::clamp(hm->tab, 0, rules_help_tab_count - 1))] +
							" tab, page " + std::to_string(hm->page + 1) + " of " + std::to_string(pages),
						false);
				}
			}
		}

		if (choice != this->last_aria_choice_overlay_)
		{
			this->last_aria_choice_overlay_ = choice;
			switch (choice)
			{
			case ChoiceOverlayKind::scry:
				this->session_->announce_accessibility("Scry choice: keep on top or put on bottom", false);
				break;
			case ChoiceOverlayKind::land_fetch:
				this->session_->announce_accessibility("Choose a basic land color to fetch", false);
				break;
			case ChoiceOverlayKind::modal_choice:
				this->session_->announce_accessibility("Choose one mode for spell", false);
				break;
			case ChoiceOverlayKind::x_stepper:
				this->session_->announce_accessibility("Choose value of X", false);
				break;
			case ChoiceOverlayKind::none:
				break;
			}
		}

		if (peek != this->last_aria_peek_ && choice != ChoiceOverlayKind::none)
		{
			this->last_aria_peek_ = peek;
			this->session_->announce_accessibility(
				peek ? "Peeking at board" : "Returned to choice overlay", false);
		}
		else if (choice == ChoiceOverlayKind::none)
		{
			this->last_aria_peek_ = false;
		}
	}

	void DuelState::announce_aria_if_needed(bool nav_moved)
	{
		if (!this->session_)
		{
			return;
		}
		if (!this->aria_initialized_)
		{
			this->aria_initialized_ = true;
			this->last_aria_turn_ = this->match_.turn_number;
			this->last_aria_active_player_ = this->match_.active_player;
			this->last_aria_phase_ = this->match_.phase;
			this->last_aria_priority_player_ = this->match_.priority_player;
			this->last_aria_modal_kind_ = this->modals_.top_kind();
			this->last_aria_choice_overlay_ = this->active_choice_overlay();
			this->last_aria_peek_ = this->modals_.peek_active();
			this->last_aria_zone_exile_ = (this->last_aria_modal_kind_ == DuelModalKind::graveyard) && this->zone_viewer_show_exile_;
			if (const MenuModalData* init_menu = (this->last_aria_modal_kind_ == DuelModalKind::menu)
				? this->modals_.find<MenuModalData>()
				: nullptr)
			{
				this->last_aria_menu_confirm_ = init_menu->confirm_action;
			}
			else
			{
				this->last_aria_menu_confirm_ = MenuConfirmAction::none;
			}
			if (this->is_spectator_mode())
			{
				this->session_->announce_accessibility(
					"Spectating " + this->player_deck_name_ + " versus " + this->npc_.name, false);
			}
			else if (this->puzzle_mode_)
			{
				this->session_->announce_accessibility(
					"Puzzle " + this->puzzle_.title + ": " +
					(this->puzzle_.goal == rules::PuzzleGoal::survive ? "survive " : "win in ") +
					std::to_string(this->puzzle_.turn_limit) + " turns", false);
			}
			else
			{
				this->session_->announce_accessibility("Duel started versus " + this->npc_.name, false);
			}
			return;
		}

		if (this->match_.turn_number != this->last_aria_turn_ ||
			this->match_.active_player != this->last_aria_active_player_ ||
			this->match_.phase != this->last_aria_phase_ ||
			this->match_.priority_player != this->last_aria_priority_player_)
		{
			const bool turn_changed = (this->match_.turn_number != this->last_aria_turn_ ||
				this->match_.active_player != this->last_aria_active_player_);
			this->last_aria_turn_ = this->match_.turn_number;
			this->last_aria_active_player_ = this->match_.active_player;
			this->last_aria_phase_ = this->match_.phase;
			this->last_aria_priority_player_ = this->match_.priority_player;

			if (!rules::match_over(this->match_))
			{
				const char* owner_lbl = this->is_spectator_mode()
					? (this->match_.active_player == 0 ? "Seat 0" : "Seat 1")
					: (this->match_.active_player == this->human_seat() ? "Your" : "Opponent");
				std::string msg;
				if (turn_changed)
				{
					msg = "Turn " + std::to_string(this->match_.turn_number) + ", " +
						owner_lbl + " turn, " + format_phase_aria_label(this->match_.phase);
				}
				else
				{
					msg = format_phase_aria_label(this->match_.phase);
				}
				const bool urgent_combat = !this->is_spectator_mode() &&
					((this->match_.phase == rules::Phase::combat_blockers &&
						this->match_.active_player == this->opp_seat()) ||
					(this->human_needs_forced_sacrifice() || this->human_needs_forced_discard()));
				this->session_->announce_accessibility(msg, urgent_combat);
			}
		}

		this->announce_modal_state_if_changed();

		if (nav_moved && this->session_->last_ui_input().show_focus_ring())
		{
			const std::string focus_desc = this->describe_focus_for_aria();
			if (!focus_desc.empty() && focus_desc != this->last_aria_focus_text_)
			{
				this->last_aria_focus_text_ = focus_desc;
				this->session_->announce_accessibility(focus_desc, false);
			}
		}
	}

	void DuelState::announce_inspector_card(
		const rules::CardDef& def,
		const rules::Permanent* perm,
		std::string_view stack_summary,
		std::string_view attached_summary) const
	{
		if (!this->session_)
		{
			return;
		}
		std::string out = def.name;
		if (def.type != rules::CardType::land)
		{
			out += ", cost " + rules::format_mana_cost(def.cost);
		}
		out += ", ";
		out += rules::to_string(def.type);
		if (def.type == rules::CardType::creature)
		{
			const int p = perm != nullptr
				? rules::effective_power(this->match_, *perm, this->catalog_)
				: def.power;
			const int t = perm != nullptr
				? rules::effective_toughness(this->match_, *perm, this->catalog_)
				: def.toughness;
			out += " " + std::to_string(p) + "/" + std::to_string(t);
		}
		if (perm != nullptr)
		{
			if (perm->plus_one_counters > 0) out += ", plus " + std::to_string(perm->plus_one_counters);
			if (perm->minus_one_counters > 0) out += ", minus " + std::to_string(perm->minus_one_counters);
			if (perm->shield_counters > 0) out += ", shield " + std::to_string(perm->shield_counters);
			if (perm->stun_counters > 0) out += ", stun " + std::to_string(perm->stun_counters);
			if (perm->charge_counters > 0) out += ", charge " + std::to_string(perm->charge_counters);
			if (perm->damage > 0) out += ", damage " + std::to_string(perm->damage);
			if (perm->tapped) out += ", tapped";
		}
		if (!stack_summary.empty())
		{
			out += ", ";
			out.append(stack_summary);
		}
		if (!attached_summary.empty())
		{
			out += ", ";
			out.append(attached_summary);
		}
		if (!def.rules_text.empty())
		{
			out += ". " + def.rules_text;
		}
		this->session_->announce_accessibility(out, false);
	}

	void DuelState::set_left_handed(bool left_handed) noexcept
	{
		this->left_handed_ = left_handed;
		this->mark_view_cache_dirty();
	}

	void DuelState::set_resume_context(
		DuelResumeKind kind,
		int round_index,
		std::optional<world::LimitedRunState> limited_run)
	{
		this->resume_kind_ = kind;
		this->resume_round_index_ = round_index;
		this->resumed_limited_run_ = std::move(limited_run);
		if (kind != DuelResumeKind::tournament)
		{
			this->resumed_tournament_.reset();
			this->resumed_cup_modifier_ = rules::DuelModifier::none;
			this->resumed_cup_modifiers_.clear();
		}
	}

	float DuelState::current_ai_step_delay() const noexcept
	{
		return (this->session_ && this->session_->save.ai_speed == world::AiSpeed::fast)
			? ai_step_delay_fast
			: ai_step_delay_normal;
	}

	float DuelState::current_auto_pass_delay() const noexcept
	{
		return (this->session_ && this->session_->save.ai_speed == world::AiSpeed::fast)
			? auto_pass_delay_fast
			: auto_pass_delay_normal;
	}

	float DuelState::current_phase_banner_duration() const noexcept
	{
		return (this->session_ && this->session_->save.ai_speed == world::AiSpeed::fast)
			? phase_banner_duration_fast
			: phase_banner_duration_normal;
	}

	bool DuelState::can_checkpoint_resume() const noexcept
	{
		return this->session_ &&
			this->session_->enable_saves &&
			!this->tutorial_mode_ &&
			!this->puzzle_mode_ &&
			!this->skirmish_mode_ &&
			!this->is_spectator_mode() &&
			!this->result_recorded_ &&
			!rules::match_over(this->match_);
	}

	void DuelState::checkpoint_resume_state()
	{
		if (!this->can_checkpoint_resume())
		{
			return;
		}
		try
		{
			ResumeSnapshot snap;
			snap.schema_version = current_resume_schema_version;
			snap.pack_id = this->session_->pack.id;
			DuelResumeContext ctx;
			ctx.kind = this->resume_kind_;
			ctx.club_id = this->club_id_;
			ctx.npc = this->npc_;
			ctx.seed = this->seed_;
			ctx.ai_tier = this->ai_tier_;
			ctx.boss_bgm = this->boss_bgm_;
			ctx.rematch_mode = this->rematch_mode_;
			ctx.is_title_defense = (this->resume_kind_ == DuelResumeKind::campaign) && this->is_title_defense_;
			ctx.round_index = this->resume_round_index_;
			ctx.player_deck_name = this->player_deck_name_;
			ctx.player_deck_cards = this->player_deck_cards_;
			ctx.opp_deck_cards = this->opp_deck_cards_;
			snap.duel_context = std::move(ctx);
			snap.match_state = this->match_;
			snap.limited_run = this->resumed_limited_run_;
			snap.tournament = this->resumed_tournament_;
			snap.cup_modifier = this->resumed_cup_modifier_;
			snap.cup_modifiers = this->resumed_cup_modifiers_;
			if (rules::needs_attacker_declaration(this->match_) &&
				this->match_.active_player == this->human_seat())
			{
				snap.pending_attackers = this->pending_attackers_;
			}
			if (rules::needs_blocker_declaration(this->match_) &&
				(1 - this->match_.active_player) == this->human_seat())
			{
				snap.pending_blocks = this->pending_blocks_;
			}
			save_resume_snapshot(snap);
		}
		catch (const std::exception& ex)
		{
			record_diagnostics_line(
				std::string("DuelState::checkpoint_resume_state failed: ") + ex.what());
			this->show_toast("Warning: checkpoint save failed", 2.4f);
		}
		catch (...)
		{
			record_diagnostics_line(
				"DuelState::checkpoint_resume_state failed: unknown exception.");
			this->show_toast("Warning: checkpoint save failed", 2.4f);
		}
	}

	void DuelState::clear_duel_resume_checkpoint()
	{
		if (!this->session_ || !this->session_->enable_saves ||
			this->tutorial_mode_ || this->puzzle_mode_ || this->skirmish_mode_)
		{
			return;
		}
		try
		{
			if (this->resumed_limited_run_.has_value() || this->resumed_tournament_.has_value())
			{
				ResumeSnapshot snap;
				snap.schema_version = current_resume_schema_version;
				snap.pack_id = this->session_->pack.id;
				snap.limited_run = this->resumed_limited_run_;
				snap.tournament = this->resumed_tournament_;
				snap.cup_modifier = this->resumed_cup_modifier_;
				snap.cup_modifiers = this->resumed_cup_modifiers_;
				save_resume_snapshot(snap);
			}
			else
			{
				clear_resume_snapshot(this->session_->pack.id);
			}
		}
		catch (const std::exception& ex)
		{
			record_diagnostics_line(
				std::string("DuelState::clear_duel_resume_checkpoint failed: ") + ex.what());
		}
		catch (...)
		{
			record_diagnostics_line(
				"DuelState::clear_duel_resume_checkpoint failed: unknown exception.");
		}
	}

	void DuelState::enforce_puzzle_turn_limit()
	{
		if (!this->puzzle_mode_)
		{
			return;
		}
		if (apply_puzzle_turn_limit(
				this->match_,
				this->puzzle_.goal,
				this->puzzle_.turn_limit,
				this->human_seat()))
		{
			this->check_match_finished();
		}
	}

	void DuelState::request_duel_bgm()
	{
		if (!this->session_)
		{
			return;
		}
		if (this->puzzle_mode_)
		{
			this->session_->audio.request_bgm(BgmTrack::puzzle);
			return;
		}
		const BgmTrack fallback = this->boss_bgm_ ? BgmTrack::boss : BgmTrack::duel;
		const world::PackData& pack = this->session_->pack;
		const PackAssets& assets = this->session_->assets;

		for (const world::RivalArcDef& arc : pack.rival_arcs)
		{
			if (arc.id != this->npc_.id)
			{
				continue;
			}
			for (const world::RivalStageDef& stage : arc.stages)
			{
				if (stage.deck_id == this->npc_.deck_id ||
					(!this->npc_.duel_bgm.empty() && stage.duel_bgm == this->npc_.duel_bgm))
				{
					this->session_->audio.request_music(
						assets.rival_stage_duel_bgm(stage),
						fallback,
						assets.rival_stage_duel_bgm_stem(stage));
					return;
				}
			}
		}

		if (const world::ClubDef* club = world::find_club(pack, this->club_id_))
		{
			for (const world::NpcDef& npc : club->npcs)
			{
				if (npc.id == this->npc_.id)
				{
					this->session_->audio.request_music(
						assets.npc_duel_bgm(*club, npc),
						fallback,
						assets.npc_duel_bgm_stem(*club, npc));
					return;
				}
			}
			this->session_->audio.request_music(
				assets.club_duel_bgm(*club),
				fallback,
				assets.club_duel_bgm_stem(*club));
			return;
		}

		if (!this->npc_.duel_bgm.empty())
		{
			const auto custom = assets.music_for_stem(this->npc_.duel_bgm);
			if (custom.valid() || assets.is_lazy_music_pending(this->npc_.duel_bgm))
			{
				this->session_->audio.request_music(custom, fallback, this->npc_.duel_bgm);
				return;
			}
		}

		this->session_->audio.request_bgm(fallback);
	}

	void DuelState::init()
	{
		this->exit_or_push_queued_ = false;
		this->seen_reload_generation_ = this->session_ ? this->session_->reload_generation() : 0u;
		this->pack_reloaded_since_match_start_ = false;
		this->set_left_handed(this->session_->save.left_handed_hud);
		this->refresh_view();
		if (this->puzzle_mode_)
		{
			const labrador::RenderResources* resources = this->session_->app->render_resources();
			this->puzzle_hints_ = world::resolved_puzzle_hints(this->puzzle_);
			this->puzzle_hints_large_text_ = !large_text_mode();
			if (resources != nullptr)
			{
				this->sync_puzzle_hint_cache(*resources);
			}
			this->puzzle_hint_level_ = 0;
			this->puzzle_undo_stack_.clear();
			this->puzzle_action_count_ = 0;
		}
		if (this->resumed_from_snapshot_ && this->resumed_match_state_.has_value())
		{
			this->match_ = std::move(*this->resumed_match_state_);
			this->resumed_match_state_.reset();
			// Sanitize resumed combat selections against live phase and legality rules.
			if (!rules::needs_attacker_declaration(this->match_) ||
				this->match_.active_player != this->human_seat() ||
				this->is_spectator_mode())
			{
				this->pending_attackers_.clear();
			}
			else
			{
				std::vector<int> clean_attackers;
				clean_attackers.reserve(this->pending_attackers_.size());
				for (const int id : this->pending_attackers_)
				{
					if (contains_id(clean_attackers, id)) continue;
					const rules::Permanent* p = rules::find_permanent(this->match_, id);
					if (p != nullptr &&
						p->controller == this->human_seat() &&
						rules::can_attack(this->match_, *p, this->catalog_))
					{
						clean_attackers.push_back(id);
					}
				}
				this->pending_attackers_ = std::move(clean_attackers);
			}
			if (!rules::needs_blocker_declaration(this->match_) ||
				(1 - this->match_.active_player) != this->human_seat() ||
				this->is_spectator_mode())
			{
				this->pending_blocks_.clear();
			}
			else
			{
				std::vector<rules::BlockAssignment> clean_blocks;
				std::vector<int> seen_blockers;
				clean_blocks.reserve(this->pending_blocks_.size());
				seen_blockers.reserve(this->pending_blocks_.size());
				for (const rules::BlockAssignment& b : this->pending_blocks_)
				{
					if (contains_id(seen_blockers, b.blocker_id)) continue;
					if (!contains_id(this->match_.combat.attackers, b.attacker_id)) continue;
					const rules::Permanent* blk = rules::find_permanent(this->match_, b.blocker_id);
					const rules::Permanent* atk = rules::find_permanent(this->match_, b.attacker_id);
					if (blk != nullptr &&
						atk != nullptr &&
						blk->controller == this->human_seat() &&
						rules::can_block(this->match_, *blk, *atk, this->catalog_))
					{
						seen_blockers.push_back(b.blocker_id);
						clean_blocks.push_back(b);
					}
				}
				this->pending_blocks_ = std::move(clean_blocks);
			}
			this->ai_think_job_.reset();
			this->ai_timer_ = this->current_ai_step_delay();
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->sync_feedback_snapshots();
			this->show_toast(
				this->is_spectator_mode()
					? "Spectating AI vs AI"
					: (this->show_resumed_toast_
						? "Duel resumed"
						: (this->match_.phase == rules::Phase::mulligan
							? "Keep or Mulligan"
							: "Duel started")),
				1.8f);
			this->check_match_finished();
		}
		else
		{
			this->start_match(this->seed_);
		}
		this->vfx_.reset();
		this->clear_drag();
		this->session_->stop_rumble();
		this->transition_.start_fade_in(
			this->session_->palette.bg, 0.15f, this->session_->save.reduce_motion);
		this->telemetry_reported_ = false;
		this->last_seen_phase_ = this->match_.phase;
		this->request_duel_bgm();
		this->mark_view_cache_dirty();
		this->refresh_view_cache();
	}

	void DuelState::sync_pack_reload()
	{
		if (!this->session_)
		{
			return;
		}
		const std::uint64_t cur_gen = this->session_->reload_generation();
		if (cur_gen == this->seen_reload_generation_)
		{
			return;
		}
		this->seen_reload_generation_ = cur_gen;
		this->pack_reloaded_since_match_start_ = true;

		// Rebuild catalog from the reloaded pack while retaining definitions for
		// any in-flight card IDs still referenced by the active match.
		rules::CardCatalog rebuilt(this->session_->pack.cards);
		std::vector<std::string> inflight_ids;
		collect_match_card_ids(this->match_, inflight_ids);
		if (!this->selected_attacker_stack_card_id_.empty())
		{
			inflight_ids.push_back(this->selected_attacker_stack_card_id_);
		}
		if (!this->drag_card_id_.empty())
		{
			inflight_ids.push_back(this->drag_card_id_);
		}
		for (const std::string& cid : inflight_ids)
		{
			if (rebuilt.find(cid) == nullptr)
			{
				if (const rules::CardDef* prev_def = this->catalog_.find(cid))
				{
					rebuilt.add(*prev_def);
				}
			}
		}
		this->catalog_ = std::move(rebuilt);

		if (this->puzzle_mode_)
		{
			if (const world::PuzzleDef* updated_pz =
				world::find_puzzle(this->session_->pack, this->puzzle_.id))
			{
				this->puzzle_ = *updated_pz;
				this->npc_.name = this->puzzle_.title;
				this->npc_.title = std::string(world::to_string(this->puzzle_.difficulty));
				this->npc_.greeting = this->puzzle_.description;
				this->npc_.reward_currency = this->puzzle_.reward_currency;
				this->npc_.ai_tier = this->puzzle_.opponent_ai_tier;
				this->puzzle_hints_ = world::resolved_puzzle_hints(this->puzzle_);
				this->puzzle_hints_camera_scale_ = -1.0f;
				if (this->puzzle_hint_level_ > this->puzzle_hints_.size())
				{
					this->puzzle_hint_level_ = this->puzzle_hints_.size();
				}
				if (this->puzzle_.is_lesson)
				{
					this->academy_preset_ = build_academy_lesson(
						this->session_->pack, this->puzzle_.id);
				}
			}
		}
		else if (!this->tutorial_mode_)
		{
			auto apply_updated_npc = [this](const world::NpcDef& updated)
			{
				const std::string kept_deck = this->npc_.deck_id;
				const auto kept_tier = this->npc_.ai_tier;
				this->npc_ = updated;
				if (this->rematch_mode_ || this->is_title_defense_)
				{
					this->npc_.deck_id = kept_deck;
					this->npc_.ai_tier = kept_tier;
				}
			};
			bool found_npc = false;
			if (const world::ClubDef* club = world::find_club(this->session_->pack, this->club_id_))
			{
				for (const world::NpcDef& candidate : club->npcs)
				{
					if (candidate.id == this->npc_.id)
					{
						apply_updated_npc(candidate);
						found_npc = true;
						break;
					}
				}
			}
			if (!found_npc)
			{
				for (const world::ClubDef& club : this->session_->pack.clubs)
				{
					for (const world::NpcDef& candidate : club.npcs)
					{
						if (candidate.id == this->npc_.id)
						{
							apply_updated_npc(candidate);
							found_npc = true;
							break;
						}
					}
					if (found_npc) break;
				}
			}
		}

		if (InspectorModalData* insp = this->modals_.find<InspectorModalData>())
		{
			const rules::CardDef* def = this->catalog_.find(insp->card_id);
			const labrador::RenderResources* resources =
				this->session_->app ? this->session_->app->render_resources() : nullptr;
			if (def == nullptr)
			{
				this->close_inspector();
			}
			else if (resources != nullptr)
			{
				insp->attached_summary = (insp->perm_id >= 0)
					? this->format_attached_summary(insp->perm_id)
					: std::string{};
				insp->wrapped_rules = wrap_ui_text(
					*resources, route_accessible_font(this->session_->mono_font),
					def->rules_text, 218.0f, this->camera_.scale);
				insp->wrapped_flavor = wrap_ui_text(
					*resources, route_accessible_font(this->session_->small_font),
					def->flavor_text, 218.0f, this->camera_.scale);
				this->clamp_inspector_scroll();
			}
		}

		this->coach_hint_cache_key_.valid = false;
		this->cached_coach_hint_.clear();
		this->view_cache_.wrapped_log_lines.clear();
		this->view_cache_.wrapped_log_source.clear();
		this->view_cache_.scry_card_id.clear();
		this->result_quote_camera_scale_ = 0.0f;
		this->refresh_view();
		if (!rules::match_over(this->match_))
		{
			this->request_duel_bgm();
		}
		this->mark_view_cache_dirty();
	}

	bool DuelState::sync_forced_prompt_cursor() noexcept
	{
		if (this->is_spectator_mode() ||
			!this->modals_.empty() ||
			this->ability_picker_perm_id_ >= 0 ||
			rules::match_over(this->match_))
		{
			return false;
		}
		if (this->human_needs_forced_sacrifice() || this->target_flow_.awaiting_sac_perm())
		{
			if (this->cursor_zone_ != CursorZone::player_board)
			{
				this->cursor_zone_ = CursorZone::player_board;
				this->cursor_index_ = 0u;
				this->mark_view_cache_dirty();
				return true;
			}
			return false;
		}
		if (this->human_needs_forced_discard() || this->target_flow_.awaiting_discard_hand())
		{
			if (this->cursor_zone_ != CursorZone::hand)
			{
				this->cursor_zone_ = CursorZone::hand;
				this->cursor_index_ = 0u;
				this->mark_view_cache_dirty();
				return true;
			}
			return false;
		}
		return false;
	}

	std::vector<rules::BlockAssignment> DuelState::filter_illegal_menace_single_blocks(
		const std::vector<rules::BlockAssignment>& blocks) const
	{
		std::vector<rules::BlockAssignment> filtered;
		filtered.reserve(blocks.size());
		for (const rules::BlockAssignment& b : blocks)
		{
			const rules::Permanent* atk = rules::find_permanent(this->match_, b.attacker_id);
			if (atk != nullptr &&
				rules::effective_keywords(this->match_, *atk, this->catalog_).has(rules::Keyword::menace))
			{
				int blk_count = 0;
				for (const rules::BlockAssignment& other : blocks)
				{
					if (other.attacker_id == b.attacker_id)
					{
						++blk_count;
					}
				}
				if (blk_count == 1)
				{
					continue;
				}
			}
			filtered.push_back(b);
		}
		return filtered;
	}

	void DuelState::on_activated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(false);
		}
	}

	void DuelState::on_deactivated()
	{
		if (this->session_ != nullptr)
		{
			this->session_->set_focus_muted(true);
		}
	}

	void DuelState::on_resume()
	{
		this->exit_or_push_queued_ = false;
		this->sync_pack_reload();
		this->set_left_handed(this->session_->save.left_handed_hud);
		this->refresh_view();
		this->session_->stop_rumble();
		if (!rules::match_over(this->match_))
		{
			this->request_duel_bgm();
		}
		this->mark_view_cache_dirty();
		this->refresh_view_cache();
	}

	bool DuelState::human_needs_scry() const noexcept
	{
		if (this->is_spectator_mode()) return false;
		const rules::PendingScry* scry = this->match_.pending_scry();
		return rules::needs_scry_choice(this->match_) && scry != nullptr && scry->player == this->human_seat();
	}

	bool DuelState::human_needs_forced_discard() const noexcept
	{
		if (this->is_spectator_mode()) return false;
		const rules::PendingDiscard* discard = this->match_.pending_discard();
		return rules::needs_forced_discard(this->match_) && discard != nullptr && discard->player == this->human_seat();
	}

	bool DuelState::human_needs_forced_sacrifice() const noexcept
	{
		if (this->is_spectator_mode()) return false;
		const rules::PendingSacrifice* sacrifice = this->match_.pending_sacrifice();
		return rules::needs_forced_sacrifice(this->match_, this->catalog_) &&
			sacrifice != nullptr &&
			sacrifice->player == this->human_seat();
	}

	bool DuelState::human_needs_land_fetch() const noexcept
	{
		if (this->is_spectator_mode()) return false;
		const rules::PendingLandFetch* fetch = this->match_.pending_land_fetch();
		return rules::needs_land_fetch(this->match_) && fetch != nullptr && fetch->player == this->human_seat();
	}

	ChoiceOverlayKind DuelState::active_choice_overlay() const noexcept
	{
		if (rules::match_over(this->match_) || this->is_spectator_mode())
		{
			return ChoiceOverlayKind::none;
		}
		if (this->human_needs_scry())
		{
			return ChoiceOverlayKind::scry;
		}
		if (this->human_needs_land_fetch())
		{
			return ChoiceOverlayKind::land_fetch;
		}
		if (this->target_flow_.awaiting_mode())
		{
			return ChoiceOverlayKind::modal_choice;
		}
		if (this->target_flow_.awaiting_x())
		{
			return ChoiceOverlayKind::x_stepper;
		}
		return ChoiceOverlayKind::none;
	}

	bool DuelState::is_bracket_or_limited_mode() const noexcept
	{
		return this->resume_kind_ == DuelResumeKind::tournament ||
			this->resume_kind_ == DuelResumeKind::limited;
	}

	bool DuelState::is_rival_arc_duel() const noexcept
	{
		return this->session_ &&
			!this->puzzle_mode_ &&
			!this->tutorial_mode_ &&
			!this->skirmish_mode_ &&
			this->resume_kind_ == DuelResumeKind::campaign &&
			world::find_rival_arc(this->session_->pack, this->npc_.id) != nullptr;
	}

	bool DuelState::is_result_rematch_disabled() const noexcept
	{
		return !this->allow_rematch_ ||
			this->is_bracket_or_limited_mode() ||
			this->is_title_defense_ ||
			this->is_rival_arc_duel();
	}

	std::optional<std::size_t> DuelState::next_pack_puzzle_index() const noexcept
	{
		if (!this->puzzle_mode_ || this->puzzle_.is_lesson ||
			this->academy_preset_.has_value() || !this->session_)
		{
			return std::nullopt;
		}
		const auto& puzzles = this->session_->pack.puzzles;
		for (std::size_t i = 0; i < puzzles.size(); ++i)
		{
			if (puzzles[i].id == this->puzzle_.id)
			{
				return (i + 1u < puzzles.size()) ? std::optional<std::size_t>(i + 1u) : std::nullopt;
			}
		}
		return std::nullopt;
	}

	std::optional<AcademyLessonId> DuelState::next_academy_lesson_id() const noexcept
	{
		if (!this->puzzle_mode_ || !this->academy_preset_.has_value())
		{
			return std::nullopt;
		}
		const auto& ids = all_academy_lesson_ids();
		for (std::size_t i = 0; i < ids.size(); ++i)
		{
			if (ids[i] == this->academy_preset_->id)
			{
				return (i + 1u < ids.size()) ? std::optional<AcademyLessonId>(ids[i + 1u]) : std::nullopt;
			}
		}
		return std::nullopt;
	}

	bool DuelState::has_next_puzzle_result_action() const noexcept
	{
		if (!this->puzzle_mode_ || this->is_spectator_mode() ||
			!this->match_.winner.has_value() || *this->match_.winner != this->human_seat())
		{
			return false;
		}
		return this->next_pack_puzzle_index().has_value() ||
			this->next_academy_lesson_id().has_value();
	}

	void DuelState::advance_to_next_puzzle_or_lesson()
	{
		if (!this->puzzle_mode_ || !this->session_)
		{
			return;
		}
		if (const auto next_lesson = this->next_academy_lesson_id())
		{
			AcademyLessonPreset preset = build_academy_lesson(this->session_->pack, *next_lesson);
			this->puzzle_ = preset.puzzle_def;
			this->seed_ = preset.seed;
			this->academy_preset_ = std::move(preset);
		}
		else if (const auto next_idx = this->next_pack_puzzle_index())
		{
			this->puzzle_ = this->session_->pack.puzzles[*next_idx];
			this->academy_preset_.reset();
			this->seed_ = 1u;
		}
		else
		{
			return;
		}

		// Drop the initial puzzle/lesson callback so its captured ID and par
		// count cannot be applied to chained puzzles/lessons; check_match_finished()
		// records subsequent completions directly against the active ID.
		this->on_puzzle_complete_ = {};

		this->npc_.id = this->puzzle_.id;
		this->npc_.name = this->puzzle_.title;
		this->npc_.title = std::string(world::to_string(this->puzzle_.difficulty));
		this->npc_.greeting = this->puzzle_.description;
		this->npc_.reward_currency = this->puzzle_.reward_currency;
		this->npc_.ai_tier = this->puzzle_.opponent_ai_tier;
		this->ai_tier_ = this->puzzle_.opponent_ai_tier;
		this->seat_ai_tiers_ = { this->ai_tier_, this->ai_tier_ };
		this->boss_bgm_ = (this->puzzle_.difficulty == world::PuzzleDifficulty::hard);

		this->puzzle_hints_ = world::resolved_puzzle_hints(this->puzzle_);
		this->puzzle_wrapped_hints_.clear();
		this->puzzle_wrapped_hint_.clear();
		this->puzzle_hint_level_ = 0;
		this->puzzle_hints_camera_scale_ = -1.0f;
		if (this->session_->app != nullptr)
		{
			if (const labrador::RenderResources* resources = this->session_->app->render_resources())
			{
				this->sync_puzzle_hint_cache(*resources);
			}
		}

		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->start_match(this->seed_);
	}

	bool DuelState::is_support_targeting_active() const noexcept
	{
		if (this->is_spectator_mode())
		{
			return false;
		}
		return (this->target_flow_.support_target_mode() && this->target_flow_.awaiting_target()) ||
			trigger_targets_support(this->match_, this->human_seat());
	}

	labrador::RectangleF DuelState::result_exit_btn_rect() const noexcept
	{
		const ResultOverlayLayout res =
			compute_result_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		return (this->is_result_rematch_disabled() || this->skirmish_mode_) ? res.solo_exit_btn : res.hall_btn;
	}

	std::optional<std::size_t> DuelState::first_activatable_ability(int perm_id) const noexcept
	{
		if (this->is_spectator_mode())
		{
			return std::nullopt;
		}
		const rules::Permanent* perm = rules::find_permanent(this->match_, perm_id);
		if (perm == nullptr || perm->controller != this->human_seat())
		{
			return std::nullopt;
		}
		const rules::CardDef* def = this->catalog_.find(perm->card_id);
		if (def == nullptr)
		{
			return std::nullopt;
		}
		for (std::size_t i = 0; i < def->activated_abilities.size(); ++i)
		{
			if (rules::can_activate_ability(this->match_, this->catalog_, this->human_seat(), perm_id, i))
			{
				return i;
			}
		}
		return std::nullopt;
	}

	std::vector<std::size_t> DuelState::activatable_abilities(int perm_id) const
	{
		std::vector<std::size_t> out;
		if (this->is_spectator_mode())
		{
			return out;
		}
		const rules::Permanent* perm = rules::find_permanent(this->match_, perm_id);
		if (perm == nullptr || perm->controller != this->human_seat())
		{
			return out;
		}
		const rules::CardDef* def = this->catalog_.find(perm->card_id);
		if (def == nullptr)
		{
			return out;
		}
		out.reserve(def->activated_abilities.size());
		for (std::size_t i = 0; i < def->activated_abilities.size(); ++i)
		{
			if (rules::can_activate_ability(this->match_, this->catalog_, this->human_seat(), perm_id, i))
			{
				out.push_back(i);
			}
		}
		return out;
	}

	bool DuelState::open_ability_picker(int perm_id, std::vector<std::size_t> indices)
	{
		if (indices.empty())
		{
			return false;
		}
		this->clear_primary_confirm();
		this->modals_.close_kind(DuelModalKind::inspector);
		this->modals_.close_kind(DuelModalKind::support);
		this->ability_picker_perm_id_ = perm_id;
		this->ability_picker_indices_ = std::move(indices);
		this->ability_picker_list_ = {};
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
		return true;
	}

	void DuelState::close_ability_picker() noexcept
	{
		if (this->ability_picker_perm_id_ < 0 && this->ability_picker_indices_.empty())
		{
			return;
		}
		this->ability_picker_perm_id_ = -1;
		this->ability_picker_indices_.clear();
		this->ability_picker_list_ = {};
		this->mark_view_cache_dirty();
	}

	bool DuelState::activate_or_pick_ability(int perm_id)
	{
		std::vector<std::size_t> indices = this->activatable_abilities(perm_id);
		if (indices.empty())
		{
			return false;
		}
		if (indices.size() == 1u)
		{
			return this->try_activate_human_ability(perm_id, indices.front());
		}
		return this->open_ability_picker(perm_id, std::move(indices));
	}

	void DuelState::clear_self_target_confirm() noexcept
	{
		this->self_target_confirm_armed_ = false;
		this->self_target_confirm_timer_ = 0.0f;
		this->self_target_confirm_debounce_timer_ = 0.0f;
		this->self_target_confirm_target_ = {};
	}

	bool DuelState::needs_self_target_confirm(const rules::Target& target) const noexcept
	{
		const PendingCastState& pc = this->target_flow_.state();
		if (!pc.active || !pc.awaiting_target)
		{
			return false;
		}
		if (pc.mode == TargetingMode::forced_sacrifice ||
			pc.mode == TargetingMode::equip_ability)
		{
			return false;
		}
		bool is_own_target = false;
		if (target.kind == rules::TargetKind::player && target.id == this->human_seat())
		{
			is_own_target = true;
		}
		else if (target.kind == rules::TargetKind::permanent)
		{
			const rules::Permanent* perm = rules::find_permanent(this->match_, target.id);
			is_own_target = (perm != nullptr && perm->controller == this->human_seat());
		}
		else if (target.kind == rules::TargetKind::stack_item)
		{
			for (const rules::StackItem& item : this->match_.stack)
			{
				if (item.stack_id == target.id)
				{
					is_own_target = (item.controller == this->human_seat());
					break;
				}
			}
		}
		if (!is_own_target)
		{
			return false;
		}
		if (pc.mode == TargetingMode::activated_ability)
		{
			const rules::Permanent* src = rules::find_permanent(this->match_, pc.source_perm_id);
			const rules::CardDef* def = src != nullptr ? this->catalog_.find(src->card_id) : nullptr;
			if (def == nullptr || pc.ability_index >= def->activated_abilities.size())
			{
				return false;
			}
			const auto effs = rules::resolved_effects(
				def->activated_abilities[pc.ability_index].effect,
				def->activated_abilities[pc.ability_index].effects);
			for (const rules::SpellEffect& e : effs)
			{
				if (is_harmful_effect_kind(e.kind))
				{
					return true;
				}
			}
			return false;
		}
		const rules::CardDef* def = this->target_flow_.active_card_def(
			this->match_, this->catalog_, this->human_seat());
		if (def == nullptr)
		{
			return false;
		}
		const bool picking_fight_second =
			pc.primary_target.kind != rules::TargetKind::none &&
			rules::spell_requires_secondary_target(*def);
		if (picking_fight_second)
		{
			return true;
		}
		if (def->type == rules::CardType::enchantment && def->is_aura)
		{
			return false;
		}
		const std::vector<rules::SpellEffect> effs = this->target_flow_.active_spell_effects(*def);
		for (const rules::SpellEffect& e : effs)
		{
			if (is_harmful_effect_kind(e.kind))
			{
				return true;
			}
		}
		return false;
	}

	void DuelState::set_safe_area_insets(float safe_top, float safe_bottom) noexcept
	{
		this->safe_top_ = std::max(0.0f, safe_top);
		this->safe_bottom_ = std::max(0.0f, safe_bottom);
		this->mark_view_cache_dirty();
	}

	DuelLayoutRects DuelState::current_layout() const noexcept
	{
		return compute_duel_layout_rects(
			this->view_height_,
			this->safe_top_,
			this->safe_bottom_,
			this->left_handed_);
	}

	std::vector<BoardSlotHit> DuelState::to_slot_hits(
		const std::vector<BoardSlotItem>& slots) const
	{
		std::vector<BoardSlotHit> hits;
		hits.reserve(slots.size());
		for (const BoardSlotItem& slot : slots)
		{
			hits.push_back(BoardSlotHit{
				slot.is_token_stack,
				slot.card_id,
				slot.instance_ids,
				slot.rect,
			});
		}
		return hits;
	}

	void DuelState::apply_target_flow_result(const TargetFlowResult& res)
	{
		if (res.close_graveyard_modal)
		{
			this->zone_viewer_show_exile_ = false;
			this->modals_.close_kind(DuelModalKind::graveyard);
		}
		if (res.close_support_modal)
		{
			this->modals_.close_kind(DuelModalKind::support);
		}
		if (res.close_stack_popup)
		{
			this->modals_.close_kind(DuelModalKind::stack_popup);
		}
		if (res.clear_hand_selection)
		{
			this->selected_hand_index_.reset();
		}
		if (res.flash_perm_id > 0 && !this->session_->save.reduce_motion)
		{
			upsert_anim(this->perm_flashes_, res.flash_perm_id, hit_flash_duration);
		}
		if (!res.toast.empty())
		{
			this->show_toast(res.toast, res.toast_duration);
		}
		this->mark_view_cache_dirty();

		switch (res.status)
		{
		case TargetFlowStatus::noop:
			return;
		case TargetFlowStatus::advanced:
			if (this->target_flow_.awaiting_x())
			{
				this->zone_viewer_show_exile_ = false;
				this->modals_.close_kind(DuelModalKind::graveyard);
				this->modals_.close_kind(DuelModalKind::support);
				this->modals_.close_kind(DuelModalKind::stack_popup);
			}
			(void)this->sync_forced_prompt_cursor();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		case TargetFlowStatus::open_stack_popup:
			this->modals_.open_stack_popup();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		case TargetFlowStatus::open_graveyard_picker:
			this->zone_viewer_show_exile_ = false;
			this->modals_.open_graveyard(0);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		case TargetFlowStatus::open_support_picker:
			this->modals_.open_support(res.support_picker_tab);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		case TargetFlowStatus::needs_stack_picker:
			this->open_stack_picker(
				res.stack_picker_mode,
				res.stack_picker_card_id,
				res.stack_picker_ids);
			return;
		case TargetFlowStatus::committed_spell:
		case TargetFlowStatus::committed_equip:
			this->session_->audio.play_sfx(SfxId::spell_cast);
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::committed_flashback:
			this->session_->audio.play_sfx(SfxId::flashback_echo);
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::committed_ability:
			this->session_->audio.play_sfx(SfxId::ability_activate);
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::committed_trigger:
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::committed_sacrifice:
			this->session_->audio.play_sfx(SfxId::creature_die);
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::cancelled:
		case TargetFlowStatus::invalid_target:
		case TargetFlowStatus::ward_mana_shortfall:
		case TargetFlowStatus::failed:
			if (res.status == TargetFlowStatus::cancelled)
			{
				if (const StackPickerModalData* sp = this->modals_.find<StackPickerModalData>();
					sp != nullptr && sp->mode != StackPickerMode::land_tap)
				{
					this->close_stack_picker();
				}
			}
			this->session_->audio.play_sfx(SfxId::ui_back);
			if (res.status != TargetFlowStatus::cancelled && !res.toast.empty())
			{
				this->session_->announce_accessibility(res.toast, true);
			}
			break;
		}

		if (res.trigger_ai_delay)
		{
			this->ai_timer_ = this->current_ai_step_delay();
		}
		if (res.checkpoint_needed)
		{
			this->checkpoint_resume_state();
		}
		if (res.check_match_over)
		{
			this->check_match_finished();
		}
		(void)this->sync_forced_prompt_cursor();
	}

	void DuelState::dispatch_target_tap(const labrador::Vector2F& pos)
	{
		const DuelLayoutRects layout = this->current_layout();
		const auto opp_hits = this->to_slot_hits(
			this->compute_board_slots(this->opp_seat(), layout.opp_creature_y));
		const auto plr_hits = this->to_slot_hits(
			this->compute_board_slots(this->human_seat(), layout.player_creature_y));
		const TargetingMode mode = this->target_flow_.active_mode(this->match_, this->human_seat());
		if (mode != TargetingMode::none)
		{
			const std::vector<rules::Target> legal = this->target_flow_.legal_targets(
				this->match_, this->catalog_, this->human_seat());
			const bool allow_player_targets =
				mode != TargetingMode::equip_ability &&
				mode != TargetingMode::forced_sacrifice;
			if (allow_player_targets && contains(layout.opp_life_rect, pos))
			{
				const rules::Target cand{ rules::TargetKind::player, this->opp_seat() };
				if (contains_target(legal, cand))
				{
					this->dispatch_target_choice(cand);
					return;
				}
			}
			else if (allow_player_targets && contains(layout.player_life_rect, pos))
			{
				const rules::Target cand{ rules::TargetKind::player, this->human_seat() };
				if (contains_target(legal, cand))
				{
					this->dispatch_target_choice(cand);
					return;
				}
			}
			else
			{
				const BoardSlotHit* hit_slot = nullptr;
				if (mode != TargetingMode::equip_ability && mode != TargetingMode::forced_sacrifice)
				{
					for (const BoardSlotHit& slot : opp_hits)
					{
						if (contains(slot.rect, pos))
						{
							hit_slot = &slot;
							break;
						}
					}
				}
				if (hit_slot == nullptr)
				{
					for (const BoardSlotHit& slot : plr_hits)
					{
						if (contains(slot.rect, pos))
						{
							hit_slot = &slot;
							break;
						}
					}
				}
				if (hit_slot != nullptr)
				{
					std::vector<int> legal_ids;
					for (const int id : hit_slot->instance_ids)
					{
						const rules::Target cand{ rules::TargetKind::permanent, id };
						if (contains_target(legal, cand))
						{
							legal_ids.push_back(id);
						}
					}
					const bool needs_picker = hit_slot->is_token_stack &&
						legal_ids.size() > 1 &&
						DuelTargetFlow::tokens_have_mixed_state(
							this->match_, legal_ids, this->pending_blocks_);
					if (!legal_ids.empty() && !needs_picker)
					{
						this->dispatch_target_choice(
							rules::Target{ rules::TargetKind::permanent, legal_ids.front() });
						return;
					}
				}
			}
		}
		if (this->puzzle_mode_)
		{
			const rules::MatchState pre_state = this->match_;
			const TargetFlowResult res = this->target_flow_.resolve_target_tap(
				this->match_, this->catalog_, this->human_seat(),
				pos, layout, opp_hits, plr_hits, this->pending_blocks_);
			if (is_committed_target_flow_status(res.status))
			{
				this->record_puzzle_action_snapshot(pre_state);
			}
			this->apply_target_flow_result(res);
			return;
		}
		this->apply_target_flow_result(this->target_flow_.resolve_target_tap(
			this->match_, this->catalog_, this->human_seat(),
			pos, layout, opp_hits, plr_hits, this->pending_blocks_));
	}

	void DuelState::dispatch_target_choice(const rules::Target& target)
	{
		if (this->needs_self_target_confirm(target))
		{
			const bool already_armed =
				this->self_target_confirm_armed_ &&
				this->self_target_confirm_timer_ > 0.0f &&
				this->self_target_confirm_target_ == target;
			if (!already_armed)
			{
				this->self_target_confirm_armed_ = true;
				this->self_target_confirm_timer_ = primary_confirm_duration;
				this->self_target_confirm_debounce_timer_ = primary_confirm_debounce_duration;
				this->self_target_confirm_target_ = target;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("Own target! Tap again to confirm", 2.6f);
				return;
			}
			if (this->self_target_confirm_debounce_timer_ > 0.0f)
			{
				return;
			}
		}
		this->clear_self_target_confirm();
		if (this->puzzle_mode_)
		{
			const rules::MatchState pre_state = this->match_;
			const TargetFlowResult res = this->target_flow_.resolve_target_choice(
				this->match_, this->catalog_, this->human_seat(), target);
			if (is_committed_target_flow_status(res.status))
			{
				this->record_puzzle_action_snapshot(pre_state);
			}
			this->apply_target_flow_result(res);
			return;
		}
		this->apply_target_flow_result(this->target_flow_.resolve_target_choice(
			this->match_, this->catalog_, this->human_seat(), target));
	}

	bool DuelState::handle_choice_peek_tap(const labrador::Vector2F& pos, ChoiceOverlayKind kind)
	{
		if (kind == ChoiceOverlayKind::none)
		{
			return false;
		}
		if (this->modals_.peek_active())
		{
			const ChoicePeekBannerLayout bl = compute_choice_peek_banner_layout(this->current_layout());
			if (contains(bl.banner, pos))
			{
				this->modals_.set_peek(false, false);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
				return true;
			}
			return true; // swallow board taps while peeking
		}
		const labrador::RectangleF peek_btn =
			choice_peek_btn_rect(kind, this->view_height_, this->safe_top_, this->safe_bottom_);
		if (contains(peek_btn, pos))
		{
			this->modals_.set_peek(true, false);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
		return false;
	}

	void DuelState::handle_land_fetch_tap(const labrador::Vector2F& pos)
	{
		if (!this->human_needs_land_fetch())
		{
			return;
		}
		if (this->handle_choice_peek_tap(pos, ChoiceOverlayKind::land_fetch))
		{
			return;
		}
		if (!this->modals_.peek_active() && contains(this->current_layout().menu_btn_rect, pos))
		{
			this->clear_primary_confirm();
			this->clear_drag();
			this->session_->stop_rumble();
			this->modals_.open_menu(MenuConfirmAction::none, 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return;
		}
		const rules::PendingLandFetch* fetch = this->match_.pending_land_fetch();
		if (fetch == nullptr || fetch->available_colors.empty())
		{
			return;
		}
		const auto& colors = fetch->available_colors;
		const LandFetchLayout fl =
			compute_land_fetch_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		const int n = static_cast<int>(colors.size());
		for (int i = 0; i < n; ++i)
		{
			if (!contains(fl.pip_rect(i, n), pos))
			{
				continue;
			}
			const rules::ManaColor mc = colors[static_cast<std::size_t>(i)];
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::resolve_land_fetch(this->match_, this->catalog_, this->human_seat(), mc))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::land_tap);
				this->show_toast(std::string("Fetched ") + rules::to_char(mc) + " land (tapped)");
				this->ai_timer_ = this->current_ai_step_delay();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
				this->check_match_finished();
				this->mark_view_cache_dirty();
			}
			return;
		}
	}

	void DuelState::sync_puzzle_hint_cache(const labrador::RenderResources& resources)
	{
		const bool large_txt = large_text_mode();
		const float cam_scale = this->camera_.scale;
		if (this->puzzle_wrapped_hints_.size() == this->puzzle_hints_.size() &&
			this->puzzle_hints_large_text_ == large_txt &&
			std::abs(this->puzzle_hints_camera_scale_ - cam_scale) <= 0.001f)
		{
			return;
		}
		this->puzzle_hints_large_text_ = large_txt;
		this->puzzle_hints_camera_scale_ = cam_scale;
		const labrador::FontHandle hint_font = route_accessible_font(this->session_->small_font);
		this->puzzle_wrapped_hints_.clear();
		this->puzzle_wrapped_hints_.reserve(this->puzzle_hints_.size());
		for (const std::string& clue : this->puzzle_hints_)
		{
			this->puzzle_wrapped_hints_.push_back(
				wrap_ui_text(resources, hint_font, clue, 236.0f, cam_scale));
		}
		this->puzzle_wrapped_hint_ = this->puzzle_wrapped_hints_.empty()
			? std::string{}
			: this->puzzle_wrapped_hints_.front();
	}

	void DuelState::toggle_puzzle_hint()
	{
		if (this->puzzle_hints_.empty())
		{
			return;
		}
		if (!this->show_puzzle_hint_)
		{
			this->show_puzzle_hint_ = true;
			this->puzzle_hint_level_ = std::max<std::size_t>(1u, this->puzzle_hint_level_);
		}
		else if (this->puzzle_hint_level_ < this->puzzle_hints_.size())
		{
			++this->puzzle_hint_level_;
		}
		else
		{
			this->show_puzzle_hint_ = false;
			this->puzzle_hint_level_ = 0u;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
	}

	bool DuelState::handle_puzzle_hud_tap(const labrador::Vector2F& pos)
	{
		if (!this->puzzle_mode_)
		{
			return false;
		}
		const DuelLayoutRects layout = this->current_layout();
		if (this->show_puzzle_hint_ && contains(layout.puzzle_hint_overlay, pos))
		{
			this->show_puzzle_hint_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return true;
		}
		if (contains(layout.puzzle_hint_btn, pos))
		{
			this->toggle_puzzle_hint();
			return true;
		}
		if (!this->puzzle_undo_stack_.empty() &&
			contains(duel_puzzle_undo_rect(layout, true), pos))
		{
			(void)this->pop_puzzle_undo_snapshot();
			return true;
		}
		if (contains(layout.puzzle_reset_btn, pos))
		{
			this->modals_.open_menu(MenuConfirmAction::puzzle_reset, 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
		return false;
	}

	void DuelState::handle_scry_tap(const labrador::Vector2F& pos)
	{
		if (!this->human_needs_scry())
		{
			return;
		}
		if (this->handle_choice_peek_tap(pos, ChoiceOverlayKind::scry))
		{
			return;
		}
		if (!this->modals_.peek_active() && contains(this->current_layout().menu_btn_rect, pos))
		{
			this->clear_primary_confirm();
			this->clear_drag();
			this->session_->stop_rumble();
			this->modals_.open_menu(MenuConfirmAction::none, 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return;
		}
		const ScryOverlayLayout sl =
			compute_scry_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		if (contains(sl.keep_btn, pos))
		{
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::resolve_scry_choice(this->match_, this->catalog_, this->human_seat(), false))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::scry_chime);
				this->show_toast("Kept on top!");
				this->ai_timer_ = this->current_ai_step_delay();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->enforce_puzzle_turn_limit();
				this->checkpoint_resume_state();
				this->check_match_finished();
				this->mark_view_cache_dirty();
			}
		}
		else if (contains(sl.bottom_btn, pos))
		{
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::resolve_scry_choice(this->match_, this->catalog_, this->human_seat(), true))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::scry_chime, 0.85f, -0.15f);
				this->show_toast("Sent to bottom");
				this->ai_timer_ = this->current_ai_step_delay();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->enforce_puzzle_turn_limit();
				this->checkpoint_resume_state();
				this->check_match_finished();
				this->mark_view_cache_dirty();
			}
		}
	}

	bool DuelState::try_activate_human_ability(int perm_id, std::size_t ab_idx)
	{
		if (this->is_spectator_mode() ||
			this->target_flow_.state().active ||
			this->human_needs_trigger_target())
		{
			return false;
		}
		const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
		const TargetFlowResult res = this->target_flow_.begin_ability(
			this->match_, this->catalog_, this->human_seat(), perm_id, ab_idx);
		if (res.status == TargetFlowStatus::noop)
		{
			return false;
		}
		if (is_committed_target_flow_status(res.status))
		{
			this->record_puzzle_action_snapshot(pre_state);
		}
		if (res.status == TargetFlowStatus::committed_ability ||
			res.status == TargetFlowStatus::advanced)
		{
			this->selected_hand_index_.reset();
			this->pending_land_tap_color_.reset();
			this->modals_.close_kind(DuelModalKind::stack_popup);
			this->modals_.close_kind(DuelModalKind::stack_picker);
		}
		this->apply_target_flow_result(res);
		return res.status == TargetFlowStatus::committed_ability ||
			res.status == TargetFlowStatus::advanced;
	}

	void DuelState::refresh_view()
	{
		const PortraitView view = this->session_->portrait_view();
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
		this->mark_view_cache_dirty();
	}

	DuelState::MatchFeedbackStamp DuelState::compute_feedback_stamp() const noexcept
	{
		MatchFeedbackStamp stamp;
		stamp.valid = true;
		stamp.next_command_seq = this->match_.next_command_seq;
		stamp.turn_number = this->match_.turn_number;
		stamp.active_player = this->match_.active_player;
		stamp.priority_player = this->match_.priority_player;
		stamp.phase = this->match_.phase;
		const auto& p_hum = this->match_.players[this->human_seat_idx()];
		const auto& p_opp = this->match_.players[this->opp_seat_idx()];
		stamp.human_life = p_hum.life;
		stamp.opp_life = p_opp.life;
		stamp.human_hand = p_hum.hand.size();
		stamp.opp_hand = p_opp.hand.size();
		stamp.human_lib = p_hum.library.size();
		stamp.opp_lib = p_opp.library.size();
		stamp.human_gy = p_hum.graveyard.size();
		stamp.opp_gy = p_opp.graveyard.size();
		stamp.human_exile = p_hum.exile.size();
		stamp.opp_exile = p_opp.exile.size();
		stamp.stack_size = this->match_.stack.size();
		stamp.pending_triggers = this->match_.pending_triggers.size();
		stamp.battlefield_size = this->match_.battlefield.size();
		stamp.action_log_size = this->match_.action_log.size();
		stamp.action_log_hash = hash_action_log_entries(this->match_.action_log);
		stamp.attackers_size = this->match_.combat.attackers.size();
		stamp.blocks_size = this->match_.combat.blocks.size();
		stamp.human_saga_chapters = this->match_.stats.total_saga_chapters[this->human_seat_idx()];
		stamp.opp_saga_chapters = this->match_.stats.total_saga_chapters[this->opp_seat_idx()];
		int dmg_sum = 0;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			dmg_sum += perm.damage;
		}
		stamp.total_perm_damage = dmg_sum;
		return stamp;
	}

	void DuelState::sync_feedback_snapshots()
	{
		this->last_player_life_ = this->match_.players[this->human_seat_idx()].life;
		this->last_opp_life_ = this->match_.players[this->opp_seat_idx()].life;
		this->last_player_hand_size_ = this->match_.players[this->human_seat_idx()].hand.size();
		this->last_opp_hand_size_ = this->match_.players[this->opp_seat_idx()].hand.size();
		this->last_player_lib_size_ = this->match_.players[this->human_seat_idx()].library.size();
		this->last_opp_lib_size_ = this->match_.players[this->opp_seat_idx()].library.size();
		this->last_player_gy_size_ = this->match_.players[this->human_seat_idx()].graveyard.size();
		this->last_opp_gy_size_ = this->match_.players[this->opp_seat_idx()].graveyard.size();
		this->last_player_exile_size_ = this->match_.players[this->human_seat_idx()].exile.size();
		this->last_opp_exile_size_ = this->match_.players[this->opp_seat_idx()].exile.size();
		this->was_mulligan_phase_ = (this->match_.phase == rules::Phase::mulligan);
		this->last_pending_trigger_count_ = this->match_.pending_triggers.size();
		this->last_player_saga_chapters_ = this->match_.stats.total_saga_chapters[this->human_seat_idx()];
		this->last_opp_saga_chapters_ = this->match_.stats.total_saga_chapters[this->opp_seat_idx()];

		this->last_stack_ids_.clear();
		this->last_stack_items_.clear();
		this->last_seen_trigger_stack_id_ = 0;
		for (const rules::StackItem& item : this->match_.stack)
		{
			this->last_stack_ids_.push_back(item.stack_id);
			this->last_stack_items_.push_back(StackItemSnapshot{
				item.stack_id,
				item.controller,
				item.card_id,
				item.kind,
				item.target,
				item.source_permanent_id,
				item.saga_chapter,
			});
			if (item.kind == rules::StackItemKind::triggered_ability &&
				item.stack_id > this->last_seen_trigger_stack_id_)
			{
				this->last_seen_trigger_stack_id_ = item.stack_id;
			}
		}
		this->last_attackers_ = this->match_.combat.attackers;
		this->last_blocks_ = this->match_.combat.blocks;
		this->last_action_log_size_ = this->match_.action_log.size();
		this->last_action_log_entries_ = this->match_.action_log;

		const DuelLayoutRects layout = this->current_layout();
		const auto human_slots = this->compute_board_slots(this->human_seat(), layout.player_creature_y);
		const auto opp_slots = this->compute_board_slots(this->opp_seat(), layout.opp_creature_y);
		auto slot_center_from = [&](int controller, int perm_id) noexcept -> labrador::Vector2F
		{
			const float row_y = (controller == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
			const auto& row_slots = (controller == this->human_seat()) ? human_slots : opp_slots;
			for (const BoardSlotItem& slot : row_slots)
			{
				if (contains_id(slot.instance_ids, perm_id))
				{
					return labrador::Vector2F(
						slot.rect.x + slot.rect.width * 0.5f,
						slot.rect.y + slot.rect.height * 0.5f);
				}
			}
			return labrador::Vector2F(logical_width * 0.5f, row_y + 30.0f);
		};

		this->last_seen_perm_ids_.clear();
		this->last_seen_creature_ids_.clear();
		this->last_perm_damages_.clear();
		this->last_perm_snapshots_.clear();
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			this->last_seen_perm_ids_.push_back(perm.instance_id);
			this->last_perm_damages_.push_back(PermDamageSnapshot{ perm.instance_id, perm.damage });
			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			const bool is_creature = (def != nullptr && def->type == rules::CardType::creature);
			if (is_creature)
			{
				this->last_seen_creature_ids_.push_back(perm.instance_id);
			}
			this->last_perm_snapshots_.push_back(PermSnapshot{
				perm.instance_id,
				perm.controller,
				perm.card_id,
				perm.damage,
				is_creature,
				slot_center_from(perm.controller, perm.instance_id),
			});
		}
		this->last_feedback_stamp_ = this->compute_feedback_stamp();
	}

	void DuelState::observe_match_feedback()
	{
		const MatchFeedbackStamp cur_stamp = this->compute_feedback_stamp();
		if (this->last_feedback_stamp_.valid && cur_stamp == this->last_feedback_stamp_)
		{
			return;
		}
		this->last_feedback_stamp_ = cur_stamp;

		bool play_hit = false;
		bool play_draw = false;
		bool play_die = false;
		bool play_trigger = false;
		bool play_saga = false;
		bool any_combat_hit = false;
		bool any_lethal_hit = false;

		const bool reduce_motion = this->session_->save.reduce_motion;
		const PaletteColours& pal = this->session_->palette;
		const DuelLayoutRects layout = this->current_layout();

		auto rect_center = [](const labrador::RectangleF& r) noexcept
		{
			return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
		};
		const labrador::Vector2F plr_deck_pos(
			layout.player_counts_rect.x + 24.0f,
			layout.player_counts_rect.y + layout.player_counts_rect.height * 0.5f);
		const labrador::Vector2F opp_deck_pos(
			layout.opp_counts_rect.x + 30.0f,
			layout.opp_counts_rect.y + layout.opp_counts_rect.height * 0.5f);
		const labrador::Vector2F plr_hand_pos = rect_center(layout.hand_area);
		const labrador::Vector2F opp_hand_pos(
			layout.opp_counts_rect.x + 12.0f,
			layout.opp_counts_rect.y + layout.opp_counts_rect.height * 0.5f);
		const labrador::Vector2F plr_gy_pos = rect_center(layout.player_gy_btn_rect);
		const labrador::Vector2F opp_gy_pos = rect_center(layout.opp_gy_btn_rect);
		const labrador::Vector2F plr_exile_pos = rect_center(layout.player_exile_rect);
		const labrador::Vector2F opp_exile_pos = rect_center(layout.opp_exile_rect);
		const labrador::Vector2F stack_pos = rect_center(layout.stack_badge_rect);
		const float plr_life_fx_x = layout.left_handed
			? (layout.player_life_rect.x - 18.0f)
			: (layout.player_life_rect.x + layout.player_life_rect.width + 18.0f);
		const labrador::Vector2F plr_life_fx(
			std::clamp(plr_life_fx_x, 12.0f, logical_width - 12.0f),
			layout.player_life_rect.y + layout.player_life_rect.height * 0.5f);
		const labrador::Vector2F opp_life_fx(
			layout.opp_life_rect.x + layout.opp_life_rect.width * 0.5f,
			layout.opp_life_rect.y + layout.opp_life_rect.height * 0.5f);

		const int cur_p_life = this->match_.players[this->human_seat_idx()].life;
		const int cur_o_life = this->match_.players[this->opp_seat_idx()].life;
		const bool combat_dmg_transition =
			(this->last_seen_phase_ == rules::Phase::combat_first_strike_damage ||
				this->last_seen_phase_ == rules::Phase::combat_damage ||
				this->match_.phase == rules::Phase::combat_first_strike_damage ||
				this->match_.phase == rules::Phase::combat_damage ||
				(this->last_seen_phase_ == rules::Phase::combat_attackers && !this->last_attackers_.empty()) ||
				(this->last_seen_phase_ == rules::Phase::combat_blockers && !this->last_attackers_.empty()));
		bool new_log_has_lifelink = false;
		bool new_log_has_counter = false;
		bool new_log_has_bounce = false;
		bool log_appended = false;
		{
			bool log_reset = false;
			const std::size_t new_start = find_new_log_start(
				this->last_action_log_entries_, this->match_.action_log, log_reset);
			if (!log_reset && new_start < this->match_.action_log.size())
			{
				log_appended = true;
				for (std::size_t i = new_start; i < this->match_.action_log.size(); ++i)
				{
					const std::string& entry = this->match_.action_log[i];
					if (entry.find("(lifelink)") != std::string::npos)
					{
						new_log_has_lifelink = true;
					}
					if (entry.find(" counters ") != std::string::npos)
					{
						new_log_has_counter = true;
					}
					if (entry.find(" bounces ") != std::string::npos ||
						entry.find(" returned to hand") != std::string::npos)
					{
						new_log_has_bounce = true;
					}
				}
			}
			this->last_action_log_size_ = this->match_.action_log.size();
			this->last_action_log_entries_ = this->match_.action_log;
		}

		auto prev_perm_center = [&](int perm_id) -> std::optional<labrador::Vector2F>
		{
			for (const PermSnapshot& snap : this->last_perm_snapshots_)
			{
				if (snap.instance_id == perm_id)
				{
					return snap.last_center;
				}
			}
			return std::nullopt;
		};
		auto find_lifelink_center = [&](int controller) -> labrador::Vector2F
		{
			for (const int atk_id : this->last_attackers_)
			{
				for (const PermSnapshot& snap : this->last_perm_snapshots_)
				{
					if (snap.instance_id == atk_id && snap.controller == controller)
					{
						if (const rules::CardDef* d = this->catalog_.find(snap.card_id);
							d != nullptr && d->keywords.has(rules::Keyword::lifelink))
						{
							return snap.last_center;
						}
					}
				}
			}
			for (const rules::BlockAssignment& b : this->last_blocks_)
			{
				for (const PermSnapshot& snap : this->last_perm_snapshots_)
				{
					if (snap.instance_id == b.blocker_id && snap.controller == controller)
					{
						if (const rules::CardDef* d = this->catalog_.find(snap.card_id);
							d != nullptr && d->keywords.has(rules::Keyword::lifelink))
						{
							return snap.last_center;
						}
					}
				}
			}
			return stack_pos;
		};
		auto find_damage_source_pos = [&]() -> labrador::Vector2F
		{
			if (!this->last_stack_items_.empty())
			{
				const StackItemSnapshot& top = this->last_stack_items_.back();
				if (top.source_permanent_id > 0)
				{
					if (const auto pt = prev_perm_center(top.source_permanent_id))
					{
						return *pt;
					}
				}
			}
			return stack_pos;
		};

		if (cur_p_life != this->last_player_life_)
		{
			const int delta = cur_p_life - this->last_player_life_;
			if (!reduce_motion)
			{
				this->player_life_flash_ = 0.75f;
			}
			this->vfx_.spawn_floating_text(
				labrador::Vector2F(plr_life_fx.x, plr_life_fx.y - 6.0f),
				(delta > 0 ? "+" : "") + std::to_string(delta),
				delta > 0 ? pal.success : pal.danger);
			if (delta < 0)
			{
				play_hit = true;
				any_combat_hit = true;
				this->vfx_.trigger_shake(std::min(5.0f, 1.5f + static_cast<float>(-delta) * 0.5f), 0.22f, reduce_motion);
				this->vfx_.spawn_burst(plr_life_fx, pal.danger, 8, 52.0f, reduce_motion);
				this->vfx_.spawn_clash_ring(plr_life_fx, pal.danger, 0.24f, 24.0f, reduce_motion);
				if (!combat_dmg_transition)
				{
					this->vfx_.spawn_damage_stream(
						find_damage_source_pos(), plr_life_fx, pal.danger,
						std::clamp(-delta, 1, 4), reduce_motion);
				}
				if (this->session_)
				{
					const std::string who = this->is_spectator_mode() ? "Seat 0" : "You";
					this->session_->announce_accessibility(
						who + " lost " + std::to_string(-delta) + " life, " + std::to_string(cur_p_life) + " remaining",
						!this->is_spectator_mode());
				}
			}
			else
			{
				this->vfx_.spawn_burst(plr_life_fx, pal.success, 6, 40.0f, reduce_motion);
				if (new_log_has_lifelink)
				{
					this->vfx_.spawn_lifelink_stream(
						find_lifelink_center(this->human_seat()), plr_life_fx, pal.success,
						std::clamp(delta, 2, 4), reduce_motion);
				}
				else
				{
					this->vfx_.spawn_projectile_stream(
						stack_pos, plr_life_fx, pal.success,
						std::clamp(delta, 1, 3), 0.28f, 4.5f, 0.055f, reduce_motion);
				}
				if (this->session_)
				{
					const std::string who = this->is_spectator_mode() ? "Seat 0" : "You";
					this->session_->announce_accessibility(
						who + " gained " + std::to_string(delta) + " life, " + std::to_string(cur_p_life) + " total",
						false);
				}
			}
			this->last_player_life_ = cur_p_life;
		}
		if (cur_o_life != this->last_opp_life_)
		{
			const int delta = cur_o_life - this->last_opp_life_;
			if (!reduce_motion)
			{
				this->opp_life_flash_ = 0.75f;
			}
			this->vfx_.spawn_floating_text(
				labrador::Vector2F(opp_life_fx.x, opp_life_fx.y - 2.0f),
				(delta > 0 ? "+" : "") + std::to_string(delta),
				delta > 0 ? pal.success : pal.danger);
			if (delta < 0)
			{
				play_hit = true;
				any_combat_hit = true;
				this->vfx_.trigger_shake(std::min(5.0f, 1.5f + static_cast<float>(-delta) * 0.5f), 0.22f, reduce_motion);
				this->vfx_.spawn_burst(opp_life_fx, pal.danger, 8, 52.0f, reduce_motion);
				this->vfx_.spawn_clash_ring(opp_life_fx, pal.danger, 0.24f, 24.0f, reduce_motion);
				if (!combat_dmg_transition)
				{
					this->vfx_.spawn_damage_stream(
						find_damage_source_pos(), opp_life_fx, pal.danger,
						std::clamp(-delta, 1, 4), reduce_motion);
				}
				if (this->session_)
				{
					const std::string who = this->is_spectator_mode() ? "Seat 1" : this->npc_.name;
					this->session_->announce_accessibility(
						who + " lost " + std::to_string(-delta) + " life, " + std::to_string(cur_o_life) + " remaining",
						false);
				}
			}
			else
			{
				this->vfx_.spawn_burst(opp_life_fx, pal.success, 6, 40.0f, reduce_motion);
				if (new_log_has_lifelink)
				{
					this->vfx_.spawn_lifelink_stream(
						find_lifelink_center(this->opp_seat()), opp_life_fx, pal.success,
						std::clamp(delta, 2, 4), reduce_motion);
				}
				else
				{
					this->vfx_.spawn_projectile_stream(
						stack_pos, opp_life_fx, pal.success,
						std::clamp(delta, 1, 3), 0.28f, 4.5f, 0.055f, reduce_motion);
				}
				if (this->session_)
				{
					const std::string who = this->is_spectator_mode() ? "Seat 1" : this->npc_.name;
					this->session_->announce_accessibility(
						who + " gained " + std::to_string(delta) + " life, " + std::to_string(cur_o_life) + " total",
						false);
				}
			}
			this->last_opp_life_ = cur_o_life;
		}
		if (this->match_.phase != this->last_seen_phase_)
		{
			const bool leaving_combat_dmg =
				(this->last_seen_phase_ == rules::Phase::combat_attackers ||
					this->last_seen_phase_ == rules::Phase::combat_blockers ||
					this->last_seen_phase_ == rules::Phase::combat_first_strike_damage ||
					this->last_seen_phase_ == rules::Phase::combat_damage) &&
				(this->match_.phase == rules::Phase::main_2 ||
					this->match_.phase == rules::Phase::combat_damage);
			if (leaving_combat_dmg && !this->last_attackers_.empty())
			{
				for (const int atk_id : this->last_attackers_)
				{
					const auto atk_pt = prev_perm_center(atk_id);
					if (!atk_pt.has_value()) continue;
					int atk_ctrl = this->human_seat();
					for (const PermSnapshot& snap : this->last_perm_snapshots_)
					{
						if (snap.instance_id == atk_id) { atk_ctrl = snap.controller; break; }
					}
					bool had_blocker = false;
					for (const rules::BlockAssignment& b : this->last_blocks_)
					{
						if (b.attacker_id != atk_id) continue;
						had_blocker = true;
						if (const auto blk_pt = prev_perm_center(b.blocker_id))
						{
							this->vfx_.spawn_combat_lunge(atk_id, *atk_pt, *blk_pt, 12.0f, 0.22f, reduce_motion);
							this->vfx_.spawn_combat_lunge(b.blocker_id, *blk_pt, *atk_pt, 10.0f, 0.22f, reduce_motion);
						}
					}
					if (!had_blocker)
					{
						const labrador::Vector2F face_pt = (atk_ctrl == this->human_seat()) ? opp_life_fx : plr_life_fx;
						this->vfx_.spawn_combat_lunge(atk_id, *atk_pt, face_pt, 14.0f, 0.24f, reduce_motion);
					}
				}
			}
			this->last_seen_phase_ = this->match_.phase;
			this->clear_drag();
			if (!rules::needs_attacker_declaration(this->match_))
			{
				this->pending_attackers_.clear();
				this->selected_attacker_stack_card_id_.clear();
			}
			if (!rules::needs_blocker_declaration(this->match_))
			{
				this->pending_blocks_.clear();
				this->selected_blocker_id_ = -1;
			}
			if (!rules::needs_blocker_order(this->match_))
			{
				this->pending_blocker_order_.clear();
				this->pending_order_attacker_id_ = -1;
			}
			const float banner_dur = this->current_phase_banner_duration();
			if (this->match_.phase == rules::Phase::combat_attackers)
			{
				this->vfx_.show_phase_banner("DECLARE ATTACKERS", pal.danger, banner_dur);
			}
			else if (this->match_.phase == rules::Phase::combat_blockers)
			{
				this->vfx_.show_phase_banner("DECLARE BLOCKERS", pal.mana_colors[1], banner_dur);
			}
			this->checkpoint_resume_state();
		}

		const bool is_mull = (this->match_.phase == rules::Phase::mulligan);
		const std::size_t cur_hand = this->match_.players[this->human_seat_idx()].hand.size();
		const std::size_t cur_opp_hand = this->match_.players[this->opp_seat_idx()].hand.size();
		const std::size_t cur_p_lib = this->match_.players[this->human_seat_idx()].library.size();
		const std::size_t cur_o_lib = this->match_.players[this->opp_seat_idx()].library.size();
		const std::size_t cur_p_gy = this->match_.players[this->human_seat_idx()].graveyard.size();
		const std::size_t cur_o_gy = this->match_.players[this->opp_seat_idx()].graveyard.size();
		const std::size_t cur_p_ex = this->match_.players[this->human_seat_idx()].exile.size();
		const std::size_t cur_o_ex = this->match_.players[this->opp_seat_idx()].exile.size();

		const bool p_hand_grew = (cur_hand > this->last_player_hand_size_);
		const bool o_hand_grew = (cur_opp_hand > this->last_opp_hand_size_);
		const bool p_lib_shrank = (cur_p_lib < this->last_player_lib_size_);
		const bool o_lib_shrank = (cur_o_lib < this->last_opp_lib_size_);
		const bool p_gy_grew = (cur_p_gy > this->last_player_gy_size_);
		const bool o_gy_grew = (cur_o_gy > this->last_opp_gy_size_);
		const bool p_ex_grew = (cur_p_ex > this->last_player_exile_size_);
		const bool o_ex_grew = (cur_o_ex > this->last_opp_exile_size_);
		const bool p_hand_shrank = (cur_hand < this->last_player_hand_size_);
		const bool o_hand_shrank = (cur_opp_hand < this->last_opp_hand_size_);
		const bool stack_shrank = (this->match_.stack.size() < this->last_stack_ids_.size());

		if (!is_mull && !this->was_mulligan_phase_)
		{
			if (p_hand_grew && (!new_log_has_bounce || p_lib_shrank))
			{
				play_draw = true;
				const std::size_t drawn = std::min<std::size_t>(3, cur_hand - this->last_player_hand_size_);
				for (std::size_t i = 0; i < drawn; ++i)
				{
					const std::size_t idx = cur_hand - drawn + i;
					const std::string& cid = this->match_.players[this->human_seat_idx()].hand[idx];
					this->vfx_.spawn_card_flight(
						plr_deck_pos,
						labrador::Vector2F(plr_hand_pos.x + (static_cast<float>(i) - 0.5f) * 10.0f, plr_hand_pos.y),
						this->flight_colour_for_card(cid),
						this->flight_label_for_card(cid),
						0.22f,
						22.0f,
						reduce_motion);
				}
			}
			if (o_hand_grew && (!new_log_has_bounce || o_lib_shrank))
			{
				const std::size_t drawn = std::min<std::size_t>(3, cur_opp_hand - this->last_opp_hand_size_);
				for (std::size_t i = 0; i < drawn; ++i)
				{
					this->vfx_.spawn_card_flight(
						opp_deck_pos,
						opp_hand_pos,
						pal.border,
						"",
						0.20f,
						12.0f,
						reduce_motion);
				}
			}
		}
		this->was_mulligan_phase_ = is_mull;
		this->last_player_hand_size_ = cur_hand;
		this->last_opp_hand_size_ = cur_opp_hand;
		this->last_player_lib_size_ = cur_p_lib;
		this->last_opp_lib_size_ = cur_o_lib;

		std::vector<int>& cur_stack_ids = this->scratch_stack_ids_;
		std::vector<StackItemSnapshot>& cur_stack_items = this->scratch_stack_items_;
		cur_stack_ids.clear();
		cur_stack_items.clear();
		cur_stack_ids.reserve(this->match_.stack.size());
		cur_stack_items.reserve(this->match_.stack.size());
		int max_trigger_stack_id = this->last_seen_trigger_stack_id_;
		int spell_flights = 0;
		for (const rules::StackItem& item : this->match_.stack)
		{
			cur_stack_ids.push_back(item.stack_id);
			cur_stack_items.push_back(StackItemSnapshot{
				item.stack_id,
				item.controller,
				item.card_id,
				item.kind,
				item.target,
				item.source_permanent_id,
				item.saga_chapter,
			});
			const bool is_new_item = !contains_id(this->last_stack_ids_, item.stack_id);
			if (is_new_item && item.kind == rules::StackItemKind::spell && spell_flights < 3)
			{
				++spell_flights;
				const labrador::Vector2F src = item.from_flashback
					? (item.controller == this->human_seat() ? plr_gy_pos : opp_gy_pos)
					: (item.controller == this->human_seat() ? plr_hand_pos : opp_hand_pos);
				this->vfx_.spawn_card_flight(
					src,
					stack_pos,
					item.from_flashback ? pal.accent : this->flight_colour_for_card(item.card_id),
					this->flight_label_for_card(item.card_id),
					0.22f,
					20.0f,
					reduce_motion);
			}
			if (item.kind == rules::StackItemKind::triggered_ability &&
				item.stack_id > this->last_seen_trigger_stack_id_)
			{
				play_trigger = true;
				if (item.stack_id > max_trigger_stack_id)
				{
					max_trigger_stack_id = item.stack_id;
				}
				if (item.source_permanent_id > 0 && !reduce_motion)
				{
					upsert_anim(this->trigger_pulses_, item.source_permanent_id, trigger_pulse_duration);
				}
			}
		}

		// Detect countered spells via action log OR disappearing spell targeted by a counter spell.
		bool counter_detected = new_log_has_counter;
		if (!counter_detected && !log_appended && stack_shrank)
		{
			for (const StackItemSnapshot& prev_item : this->last_stack_items_)
			{
				if (prev_item.target.kind == rules::TargetKind::stack_item &&
					!contains_id(cur_stack_ids, prev_item.stack_id) &&
					!contains_id(cur_stack_ids, prev_item.target.id))
				{
					const rules::CardDef* sdef = this->catalog_.find(prev_item.card_id);
					if (sdef != nullptr)
					{
						for (const rules::SpellEffect& eff : rules::resolved_effects(sdef->effect, sdef->effects))
						{
							if (eff.kind == rules::EffectKind::counter_spell)
							{
								counter_detected = true;
								break;
							}
						}
					}
				}
				if (counter_detected) break;
			}
		}
		if (counter_detected)
		{
			this->vfx_.spawn_counter_shatter(stack_pos, reduce_motion, 0.38f);
			this->session_->audio.play_sfx(SfxId::ui_back);
		}

		this->last_stack_ids_.swap(cur_stack_ids);
		this->last_stack_items_.swap(cur_stack_items);
		this->last_seen_trigger_stack_id_ = max_trigger_stack_id;

		std::vector<int>& cur_perm_ids = this->scratch_perm_ids_;
		std::vector<int>& cur_creature_ids = this->scratch_creature_ids_;
		std::vector<PermDamageSnapshot>& cur_damages = this->scratch_perm_damages_;
		std::vector<PermSnapshot>& cur_snapshots = this->scratch_perm_snapshots_;
		cur_perm_ids.clear();
		cur_creature_ids.clear();
		cur_damages.clear();
		cur_snapshots.clear();
		cur_perm_ids.reserve(this->match_.battlefield.size());
		cur_damages.reserve(this->match_.battlefield.size());
		cur_snapshots.reserve(this->match_.battlefield.size());
		const auto human_slots = this->compute_board_slots(this->human_seat(), layout.player_creature_y);
		const auto opp_slots = this->compute_board_slots(this->opp_seat(), layout.opp_creature_y);
		auto slot_center_from = [&](int controller, int perm_id) noexcept -> labrador::Vector2F
		{
			const float row_y = (controller == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
			const auto& row_slots = (controller == this->human_seat()) ? human_slots : opp_slots;
			for (const BoardSlotItem& slot : row_slots)
			{
				if (contains_id(slot.instance_ids, perm_id))
				{
					return labrador::Vector2F(
						slot.rect.x + slot.rect.width * 0.5f,
						slot.rect.y + slot.rect.height * 0.5f);
				}
			}
			return labrador::Vector2F(logical_width * 0.5f, row_y + 30.0f);
		};
		int etb_flights = 0;

		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			cur_perm_ids.push_back(perm.instance_id);
			cur_damages.push_back(PermDamageSnapshot{ perm.instance_id, perm.damage });

			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			const bool is_creature = (def != nullptr && def->type == rules::CardType::creature);
			const labrador::Vector2F slot_center =
				slot_center_from(perm.controller, perm.instance_id);
			const bool is_new_perm = !contains_id(this->last_seen_perm_ids_, perm.instance_id);
			if (is_creature)
			{
				cur_creature_ids.push_back(perm.instance_id);
				if (is_new_perm && !reduce_motion)
				{
					upsert_anim(this->perm_pop_ins_, perm.instance_id, pop_in_duration);
				}
			}
			if (is_new_perm && etb_flights < 4)
			{
				++etb_flights;
				const labrador::Vector2F from =
					(perm.controller == this->human_seat()) ? plr_hand_pos : opp_hand_pos;
				const labrador::Vector2F to =
					(def != nullptr && def->type == rules::CardType::land)
						? (perm.controller == this->human_seat()
							? labrador::Vector2F(90.0f, layout.player_land_y + 13.0f)
							: labrador::Vector2F(176.0f, layout.opp_land_y + 10.0f))
						: slot_center;
				this->vfx_.spawn_card_flight(
					from,
					to,
					this->flight_colour_for_card(perm.card_id),
					this->flight_label_for_card(perm.card_id),
					0.22f,
					18.0f,
					reduce_motion);
			}

			for (const PermDamageSnapshot& prev : this->last_perm_damages_)
			{
				if (prev.instance_id == perm.instance_id && perm.damage > prev.damage)
				{
					if (!reduce_motion)
					{
						upsert_anim(this->perm_flashes_, perm.instance_id, hit_flash_duration);
					}
					play_hit = true;
					any_combat_hit = true;
					const int eff_tough = is_creature
						? rules::effective_toughness(this->match_, perm, this->catalog_)
						: 999;
					const bool lethal_hit = is_creature && (perm.damage >= eff_tough);
					if (lethal_hit)
					{
						any_lethal_hit = true;
					}
					this->vfx_.spawn_clash_ring(
						slot_center,
						lethal_hit ? pal.accent : pal.danger,
						0.24f,
						lethal_hit ? 30.0f : 22.0f,
						reduce_motion);
					if (!combat_dmg_transition)
					{
						this->vfx_.spawn_damage_stream(
							find_damage_source_pos(), slot_center, pal.danger,
							std::clamp(perm.damage - prev.damage, 1, 3), reduce_motion);
					}
					break;
				}
			}

			cur_snapshots.push_back(PermSnapshot{
				perm.instance_id,
				perm.controller,
				perm.card_id,
				perm.damage,
				is_creature,
				slot_center,
			});
		}

		int exit_flights = 0;
		bool p_perm_exited = false;
		bool o_perm_exited = false;
		for (const PermSnapshot& snap : this->last_perm_snapshots_)
		{
			if (contains_id(cur_perm_ids, snap.instance_id))
			{
				continue;
			}
			const bool is_human_ctrl = (snap.controller == this->human_seat());
			if (is_human_ctrl) p_perm_exited = true;
			else o_perm_exited = true;

			const bool to_exile = is_human_ctrl ? p_ex_grew : o_ex_grew;
			const bool to_gy = is_human_ctrl ? p_gy_grew : o_gy_grew;
			const bool to_hand = (new_log_has_bounce && !to_gy && !to_exile) ||
				(!to_gy && !to_exile && (is_human_ctrl ? p_hand_grew : o_hand_grew));
			if (to_exile)
			{
				play_die = snap.is_creature || play_die;
				this->vfx_.spawn_exile_implosion(snap.last_center, 0.36f, reduce_motion);
			}
			else if (to_hand)
			{
				if (exit_flights < 4)
				{
					++exit_flights;
					this->vfx_.spawn_card_flight(
						snap.last_center,
						is_human_ctrl ? plr_hand_pos : opp_hand_pos,
						this->flight_colour_for_card(snap.card_id),
						this->flight_label_for_card(snap.card_id),
						0.22f,
						16.0f,
						reduce_motion);
				}
			}
			else if (snap.is_creature || to_gy)
			{
				if (snap.is_creature)
				{
					play_die = true;
					any_lethal_hit = true;
				}
				this->vfx_.spawn_death_burst(snap.last_center, reduce_motion);
			}
			if (exit_flights < 4 && (to_exile || to_gy))
			{
				++exit_flights;
				const labrador::Vector2F dest = to_exile
					? (is_human_ctrl ? plr_exile_pos : opp_exile_pos)
					: (is_human_ctrl ? plr_gy_pos : opp_gy_pos);
				this->vfx_.spawn_card_flight(
					snap.last_center,
					dest,
					to_exile ? pal.accent : this->flight_colour_for_card(snap.card_id),
					this->flight_label_for_card(snap.card_id),
					0.22f,
					16.0f,
					reduce_motion);
			}
		}

		if (p_ex_grew && !p_perm_exited && !this->match_.players[this->human_seat_idx()].exile.empty())
		{
			const std::string& cid = this->match_.players[this->human_seat_idx()].exile.back();
			this->vfx_.spawn_exile_implosion(plr_exile_pos, 0.36f, reduce_motion);
			this->vfx_.spawn_card_flight(
				stack_shrank ? stack_pos : plr_hand_pos,
				plr_exile_pos,
				pal.accent,
				this->flight_label_for_card(cid),
				0.22f,
				18.0f,
				reduce_motion);
		}
		else if (p_gy_grew && !p_perm_exited && !this->match_.players[this->human_seat_idx()].graveyard.empty())
		{
			const std::string& cid = this->match_.players[this->human_seat_idx()].graveyard.back();
			const labrador::Vector2F src = (stack_shrank || !p_hand_shrank) ? stack_pos : plr_hand_pos;
			this->vfx_.spawn_card_flight(
				src,
				plr_gy_pos,
				this->flight_colour_for_card(cid),
				this->flight_label_for_card(cid),
				0.22f,
				16.0f,
				reduce_motion);
		}
		if (o_ex_grew && !o_perm_exited && !this->match_.players[this->opp_seat_idx()].exile.empty())
		{
			const std::string& cid = this->match_.players[this->opp_seat_idx()].exile.back();
			this->vfx_.spawn_exile_implosion(opp_exile_pos, 0.36f, reduce_motion);
			this->vfx_.spawn_card_flight(
				stack_shrank ? stack_pos : opp_hand_pos,
				opp_exile_pos,
				pal.accent,
				this->flight_label_for_card(cid),
				0.22f,
				16.0f,
				reduce_motion);
		}
		else if (o_gy_grew && !o_perm_exited && !this->match_.players[this->opp_seat_idx()].graveyard.empty())
		{
			const std::string& cid = this->match_.players[this->opp_seat_idx()].graveyard.back();
			const labrador::Vector2F src = (stack_shrank || !o_hand_shrank) ? stack_pos : opp_hand_pos;
			this->vfx_.spawn_card_flight(
				src,
				opp_gy_pos,
				this->flight_colour_for_card(cid),
				this->flight_label_for_card(cid),
				0.22f,
				14.0f,
				reduce_motion);
		}

		this->last_player_gy_size_ = cur_p_gy;
		this->last_opp_gy_size_ = cur_o_gy;
		this->last_player_exile_size_ = cur_p_ex;
		this->last_opp_exile_size_ = cur_o_ex;
		this->last_seen_perm_ids_.swap(cur_perm_ids);
		this->last_seen_creature_ids_.swap(cur_creature_ids);
		this->last_perm_damages_.swap(cur_damages);
		this->last_perm_snapshots_.swap(cur_snapshots);
		this->last_attackers_ = this->match_.combat.attackers;
		this->last_blocks_ = this->match_.combat.blocks;

		const std::size_t cur_pending = this->match_.pending_triggers.size();
		if (cur_pending > this->last_pending_trigger_count_)
		{
			play_trigger = true;
			const auto& newest = this->match_.pending_triggers.back();
			if (newest.source_permanent_id > 0 && !reduce_motion)
			{
				upsert_anim(this->trigger_pulses_, newest.source_permanent_id, trigger_pulse_duration);
			}
		}
		this->last_pending_trigger_count_ = cur_pending;

		if (this->match_.stats.total_saga_chapters[this->human_seat_idx()] > this->last_player_saga_chapters_ ||
			this->match_.stats.total_saga_chapters[this->opp_seat_idx()] > this->last_opp_saga_chapters_)
		{
			const bool player_saga =
				this->match_.stats.total_saga_chapters[this->human_seat_idx()] > this->last_player_saga_chapters_;
			this->last_player_saga_chapters_ = this->match_.stats.total_saga_chapters[this->human_seat_idx()];
			this->last_opp_saga_chapters_ = this->match_.stats.total_saga_chapters[this->opp_seat_idx()];
			int latest_chapter = 0;
			int saga_ctrl = player_saga ? this->human_seat() : this->opp_seat();
			for (auto it = this->match_.stack.rbegin(); it != this->match_.stack.rend(); ++it)
			{
				if (it->saga_chapter > 0)
				{
					latest_chapter = it->saga_chapter;
					saga_ctrl = it->controller;
					break;
				}
			}
			const std::string roman = (latest_chapter > 0)
				? format_roman_numeral(latest_chapter)
				: std::string("I");
			const std::string banner = (latest_chapter > 0)
				? ("SAGA CH. " + roman)
				: "SAGA CHAPTER";
			const float saga_dur = (this->session_ && this->session_->save.ai_speed == world::AiSpeed::fast)
				? saga_banner_duration_fast
				: saga_banner_duration_normal;
			const labrador::RectangleF sup_rect = (saga_ctrl == this->human_seat())
				? layout.player_sup_btn_rect
				: duel_opp_sup_rect(layout, !this->view_cache_.modifier_short_tag.empty());
			const labrador::Vector2F saga_center(
				std::clamp(sup_rect.x + sup_rect.width * 0.5f, 36.0f, logical_width - 36.0f),
				std::clamp(sup_rect.y + sup_rect.height * 0.5f, 32.0f, this->view_height_ - 48.0f));
			this->vfx_.spawn_saga_flip(
				saga_center, roman,
				labrador::Colour(238, 226, 192), pal.accent,
				0.44f, reduce_motion);
			this->vfx_.show_phase_banner(banner, pal.accent, saga_dur);
			play_saga = true;
		}

		if (play_saga) this->session_->audio.play_sfx(SfxId::saga_chime);
		if (play_trigger) this->session_->audio.play_sfx(SfxId::trigger_chime);
		if (play_hit) this->session_->audio.play_sfx(SfxId::hit_damage);
		if (play_die) this->session_->audio.play_sfx(SfxId::creature_die);
		if (play_draw) this->session_->audio.play_sfx(SfxId::card_draw);
		if (any_lethal_hit)
		{
			this->session_->trigger_rumble(0.45f, 0.28f, 0.12f);
		}
		else if (any_combat_hit)
		{
			this->session_->trigger_rumble(0.28f, 0.16f, 0.08f);
		}
	}

	void DuelState::start_match(std::uint64_t seed)
	{
		this->resumed_from_snapshot_ = false;
		this->resumed_match_state_.reset();
		this->show_puzzle_hint_ = false;
		this->ai_think_job_.reset();

		if (this->puzzle_mode_)
		{
			rules::PuzzleSpec spec = this->academy_preset_.has_value()
				? this->academy_preset_->spec
				: world::to_rules_puzzle_spec(this->puzzle_);
			spec.seed = this->seed_;
			spec.max_creature_slots = std::max(1, this->session_->pack.max_creature_slots);
			spec.max_support_slots = std::max(1, this->session_->pack.max_support_slots);
			this->match_ = rules::create_puzzle_match(spec, this->catalog_);
			this->player_deck_name_ = "Puzzle";
			this->player_deck_cards_.clear();
			this->opp_deck_cards_.clear();
		}
		else if (this->tutorial_mode_)
		{
			TutorialDuelSetup setup;
			this->match_ = create_tutorial_match(this->session_->pack, setup);
			this->npc_ = setup.tutor_npc;
			this->player_deck_name_ = "Practice Deck";
			this->seed_ = setup.seed;
			if (this->match_.players[0].hand.empty() && this->match_.players[0].library.empty())
			{
				const std::vector<std::string> d0 = world::resolve_active_player_deck(
					this->session_->save,
					this->session_->pack,
					&this->player_deck_name_);
				const world::DeckDef* npc_deck =
					world::find_deck(this->session_->pack, this->npc_.deck_id);
				const std::vector<std::string> d1 =
					npc_deck != nullptr ? world::expand_deck(*npc_deck) : d0;
				this->match_ = rules::create_match_with_mulligan(
					d0, d1, seed, this->human_seat(),
					this->session_->pack.max_creature_slots,
					this->session_->pack.max_support_slots);
			}
		}
		else
		{
			if (this->pack_reloaded_since_match_start_ &&
				!this->resumed_from_snapshot_ &&
				!this->is_custom_sandbox_skirmish())
			{
				this->player_deck_cards_.clear();
				this->opp_deck_cards_.clear();
			}
			const std::vector<std::string> d0 = !this->player_deck_cards_.empty()
				? this->player_deck_cards_
				: world::resolve_active_player_deck(
					this->session_->save,
					this->session_->pack,
					&this->player_deck_name_);
			std::vector<std::string> d1 = this->opp_deck_cards_;
			if (d1.empty())
			{
				const world::DeckDef* npc_deck = world::find_deck(this->session_->pack, this->npc_.deck_id);
				d1 = npc_deck != nullptr ? world::expand_deck(*npc_deck) : std::vector<std::string>{};
			}
			this->player_deck_cards_ = d0;
			this->opp_deck_cards_ = d1;

			if (this->skirmish_mode_ && this->skirmish_has_sandbox_config_)
			{
				rules::SandboxConfig cfg = this->skirmish_sandbox_config_;
				cfg.deck_0 = d0;
				cfg.deck_1 = d1;
				cfg.seed = seed;
				cfg.modifiers = this->modifiers_;
				cfg.overrides = this->rule_overrides_;
				cfg.goldfish_ai = this->goldfish_mode_;
				this->match_ = rules::create_sandbox_match(cfg, this->catalog_);
				this->match_.config.modifier = this->modifier_;
			}
			else
			{
				this->match_ = rules::create_match_with_mulligan(
					d0, d1, seed, this->human_seat(),
					this->session_->pack.max_creature_slots,
					this->session_->pack.max_support_slots,
					this->modifiers_,
					this->rule_overrides_);
				this->match_.config.modifier = this->modifier_;
				this->match_.config.goldfish_mode = this->goldfish_mode_;
			}
		}
		this->spectator_paused_ = false;
		this->spectator_step_requested_ = false;
		this->aria_initialized_ = false;
		this->last_aria_focus_text_.clear();
		this->selected_hand_index_.reset();
		this->target_flow_.reset();
		this->pending_attackers_.clear();
		this->pending_blocks_.clear();
		this->pending_blocker_order_.clear();
		this->pending_order_attacker_id_ = -1;
		this->zone_viewer_show_exile_ = false;
		this->pending_land_tap_color_.reset();
		this->puzzle_hint_level_ = 0;
		this->puzzle_undo_stack_.clear();
		this->puzzle_action_count_ = 0;
		this->selected_blocker_id_ = -1;
		this->selected_attacker_stack_card_id_.clear();
		this->clear_drag();
		this->session_->stop_rumble();
		this->modals_.reset_all();
		this->clear_primary_confirm();
		this->clear_self_target_confirm();
		this->close_ability_picker();
		this->ai_timer_ = this->current_ai_step_delay();
		this->auto_pass_timer_ = this->current_auto_pass_delay();
		this->player_life_flash_ = 0.0f;
		this->opp_life_flash_ = 0.0f;
		this->perm_flashes_.clear();
		this->perm_pop_ins_.clear();
		this->trigger_pulses_.clear();
		this->result_recorded_ = false;
		this->match_conceded_ = false;
		this->telemetry_reported_ = false;
		this->last_seen_phase_ = this->match_.phase;
		this->vfx_.reset();
		this->last_reward_ = {};
		this->last_progression_ = {};
		this->result_wrapped_quote_.clear();
		this->result_bonus_pack_name_.clear();
		this->view_cache_.wrapped_log_lines.clear();
		this->view_cache_.wrapped_log_source.clear();
		this->last_action_log_entries_.clear();
		this->coach_hint_cache_key_.valid = false;
		this->cached_coach_hint_.clear();
		this->pack_reloaded_since_match_start_ = false;
		this->sync_feedback_snapshots();
		this->mark_view_cache_dirty();
		if (this->puzzle_mode_)
		{
			if (this->academy_preset_.has_value() && !this->academy_preset_->fallback_note.empty())
			{
				this->show_toast(this->academy_preset_->fallback_note, 3.2f);
			}
			else
			{
				const std::string verb = (this->puzzle_.goal == rules::PuzzleGoal::survive)
					? "Survive "
					: "Win in ";
				this->show_toast(
					verb + std::to_string(this->puzzle_.turn_limit) + " turn(s)!", 2.4f);
			}
		}
		else if (this->is_spectator_mode())
		{
			this->show_toast("Spectating AI vs AI", 2.0f);
		}
		else
		{
			this->show_toast(
				this->match_.phase == rules::Phase::mulligan
					? "Keep or Mulligan"
					: "Duel started",
				2.0f);
			this->checkpoint_resume_state();
		}
	}

	void DuelState::leave_to_club_hall()
	{
		if (this->exit_or_push_queued_)
		{
			return;
		}
		this->exit_or_push_queued_ = true;
		this->clear_drag();
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
	}

	void DuelState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
		this->mark_view_cache_dirty();
	}

	bool DuelState::is_custom_sandbox_skirmish() const noexcept
	{
		if (!this->skirmish_mode_)
		{
			return false;
		}
		const int default_life = this->modifiers_.has(rules::ModifierFlag::fast_start) ? 15 : 20;
		const auto& sides = this->rule_overrides_.sides;
		const bool has_custom_override =
			(sides[0].starting_life.has_value() && *sides[0].starting_life != default_life) ||
			(sides[1].starting_life.has_value() && *sides[1].starting_life != default_life) ||
			(sides[0].starting_hand_size.has_value() && *sides[0].starting_hand_size != 7) ||
			(sides[1].starting_hand_size.has_value() && *sides[1].starting_hand_size != 7) ||
			!sides[0].emblems.empty() ||
			!sides[1].emblems.empty();
		return this->skirmish_custom_sandbox_ ||
			this->goldfish_mode_ ||
			this->match_.config.goldfish_mode ||
			this->match_.starting_player != 0 ||
			has_custom_override ||
			(this->skirmish_has_sandbox_config_ &&
				(this->skirmish_sandbox_config_.goldfish_ai ||
					this->skirmish_sandbox_config_.starting_life != default_life ||
					this->skirmish_sandbox_config_.starting_lands_0 != 0 ||
					this->skirmish_sandbox_config_.starting_lands_1 != 0 ||
					this->skirmish_sandbox_config_.opening_hand_size != 7 ||
					this->skirmish_sandbox_config_.starting_player != 0));
	}

	void DuelState::check_match_finished()
	{
		if (this->result_recorded_ || !rules::match_over(this->match_))
		{
			return;
		}
		this->result_recorded_ = true;
		this->ai_think_job_.reset();
		int outcome = 0;
		if (this->match_.winner.has_value())
		{
			outcome = (*this->match_.winner == this->human_seat()) ? 1 : -1;
		}
		const bool puzzle_was_already_solved = this->puzzle_mode_ && this->session_ &&
			world::is_puzzle_solved(this->session_->save, this->puzzle_.id);
		world::DuelTelemetry tel;
		if (!this->is_spectator_mode() && !this->tutorial_mode_ && this->session_)
		{
			tel.damage_dealt = this->match_.stats.total_damage_dealt[this->human_seat_idx()];
			tel.spells_cast = this->match_.stats.total_spells_cast[this->human_seat_idx()];
			tel.creatures_summoned = this->match_.stats.total_creatures_summoned[this->human_seat_idx()];
			tel.final_player_life = this->match_.players[this->human_seat_idx()].life;
			tel.mono_color_deck = !this->puzzle_mode_ &&
				world::is_deck_mono_color(this->player_deck_cards_, this->session_->pack);
			tel.cyclings = this->match_.stats.total_cyclings[this->human_seat_idx()];
			tel.flashbacks = this->match_.stats.total_flashbacks[this->human_seat_idx()];
			tel.saga_chapters = this->match_.stats.total_saga_chapters[this->human_seat_idx()];
			tel.modifiers = this->match_.config.effective_modifiers();
			tel.modifier = single_legacy_duel_modifier(tel.modifiers);
			tel.club_id = this->club_id_;
			tel.npc_id = this->puzzle_mode_ ? std::string{} : this->npc_.id;
			tel.puzzle_id = this->puzzle_mode_ ? this->puzzle_.id : std::string{};
			tel.is_puzzle = this->puzzle_mode_;
			tel.is_skirmish = this->skirmish_mode_;
			tel.is_cup = (this->resume_kind_ == DuelResumeKind::tournament);
			tel.is_limited = (this->resume_kind_ == DuelResumeKind::limited);
		}
		const bool suppress_skirmish_progression =
			this->skirmish_mode_ &&
			(this->is_custom_sandbox_skirmish() || this->match_conceded_);
		if (this->is_spectator_mode())
		{
			if (this->session_)
			{
				const std::string outcome_msg = this->match_.is_draw
					? "Spectator match ended in a draw"
					: (outcome > 0
						? "Spectator match over: Seat 0 wins"
						: "Spectator match over: Seat 1 wins");
				this->session_->announce_accessibility(outcome_msg, true);
			}
			// Disable bounty/stat/achievement/quest/reward farming in AI-vs-AI spectator mode.
		}
		else if (this->puzzle_mode_)
		{
			if (this->on_puzzle_complete_)
			{
				this->last_reward_ = this->on_puzzle_complete_(outcome, this->puzzle_action_count_);
			}
			else if (this->on_complete_with_telemetry_)
			{
				this->last_reward_ = this->on_complete_with_telemetry_(outcome, tel);
			}
			else if (this->on_complete_)
			{
				this->last_reward_ = this->on_complete_(outcome);
			}
			else if (outcome > 0 && this->session_)
			{
				if (this->puzzle_.is_lesson || this->academy_preset_.has_value())
				{
					const std::string& lesson_id = this->academy_preset_.has_value()
						? this->academy_preset_->lesson_id
						: this->puzzle_.id;
					const bool already_done =
						world::is_lesson_completed(this->session_->save, lesson_id);
					const int earned =
						world::mark_lesson_completed(this->session_->save, lesson_id);
					if (this->session_->has_existing_save)
					{
						this->session_->persist_save();
					}
					this->last_reward_.currency_earned = earned;
					this->last_reward_.first_npc_win = !already_done;
				}
				else
				{
					const bool already_solved =
						world::is_puzzle_solved(this->session_->save, this->puzzle_.id);
					const int earned = world::mark_puzzle_solved(
						this->session_->save, this->session_->pack,
						this->puzzle_.id, this->puzzle_action_count_);
					this->session_->persist_save();
					this->last_reward_.currency_earned = earned;
					this->last_reward_.first_npc_win = !already_solved;
				}
			}
		}
		else if (!this->tutorial_mode_ && !suppress_skirmish_progression)
		{
			if (this->on_complete_with_telemetry_)
			{
				this->last_reward_ = this->on_complete_with_telemetry_(outcome, tel);
			}
			else if (this->on_complete_)
			{
				this->last_reward_ = this->on_complete_(outcome);
			}
		}
		if (!this->is_spectator_mode() && this->session_)
		{
			const std::string res_msg = this->match_.is_draw
				? ("Draw versus " + this->npc_.name)
				: (outcome > 0
					? ("Victory versus " + this->npc_.name)
					: ("Defeat versus " + this->npc_.name));
			this->session_->announce_accessibility(res_msg, true);
		}
		if (this->session_ &&
			!this->is_spectator_mode() &&
			!this->tutorial_mode_ &&
			!this->puzzle_mode_ &&
			!this->skirmish_mode_ &&
			this->resume_kind_ == DuelResumeKind::campaign)
		{
			if (outcome < 0)
			{
				this->session_->set_last_lost_npc_id(this->npc_.id);
			}
			else if (outcome > 0 && this->session_->get_last_lost_npc_id() == this->npc_.id)
			{
				this->session_->clear_last_lost_npc_id();
			}
		}
		const bool substantive_activity =
			tel.damage_dealt > 0 || tel.spells_cast > 0 ||
			tel.creatures_summoned > 0 || tel.cyclings > 0 ||
			tel.flashbacks > 0 || tel.saga_chapters > 0;
		const bool suppress_concede_progression =
			this->match_conceded_ && !substantive_activity;
		const bool suppress_puzzle_progression =
			this->puzzle_mode_ &&
			(this->puzzle_.is_lesson || puzzle_was_already_solved || outcome <= 0 || this->match_conceded_);
		if (!this->is_spectator_mode() &&
			!this->tutorial_mode_ &&
			!suppress_concede_progression &&
			!suppress_skirmish_progression &&
			!suppress_puzzle_progression &&
			!this->telemetry_reported_)
		{
			this->telemetry_reported_ = true;

			if (this->on_telemetry_)
			{
				this->on_telemetry_(tel);
			}

			world::BountyMatchReport report;
			report.won = (outcome > 0);
			report.is_puzzle = this->puzzle_mode_;
			report.is_skirmish = this->skirmish_mode_;
			report.is_cup = (this->resume_kind_ == DuelResumeKind::tournament);
			report.is_limited = (this->resume_kind_ == DuelResumeKind::limited);
			report.is_rematch = this->rematch_mode_;
			report.mono_color_deck = tel.mono_color_deck;
			report.final_player_life = tel.final_player_life;
			report.spells_cast = tel.spells_cast;
			report.creatures_summoned = tel.creatures_summoned;
			report.damage_dealt = tel.damage_dealt;
			report.cyclings = tel.cyclings;
			report.flashbacks = tel.flashbacks;
			report.saga_chapters = tel.saga_chapters;
			report.modifiers = tel.modifiers;
			report.modifier = tel.modifier;
			report.club_id = this->club_id_;
			report.npc_id = this->puzzle_mode_ ? std::string{} : this->npc_.id;
			report.puzzle_id = this->puzzle_mode_ ? this->puzzle_.id : std::string{};
			report.defeated_npc_ids = this->session_->save.defeated_npc_ids;
			report.earned_badge_club_ids = this->session_->save.earned_badge_club_ids;
			report.solved_puzzle_ids = this->session_->save.solved_puzzle_ids;
			if (!this->puzzle_mode_)
			{
				for (const std::string& cid : this->player_deck_cards_)
				{
					const rules::CardDef* cdef = this->catalog_.find(cid);
					if (cdef == nullptr)
					{
						continue;
					}
					const rules::ManaColorFlags cflags = rules::card_color_flags(*cdef);
					for (std::size_t ci = 0; ci < rules::mana_color_count; ++ci)
					{
						const auto mc = static_cast<rules::ManaColor>(ci);
						if (cflags.has(mc))
						{
							report.deck_colors[ci] = true;
						}
					}
					if (cdef->color.has_value())
					{
						report.deck_colors[static_cast<std::size_t>(*cdef->color)] = true;
					}
					for (const rules::ManaColor mc : rules::card_mana_colors(*cdef))
					{
						report.deck_colors[static_cast<std::size_t>(mc)] = true;
					}
					for (const std::string& st : cdef->subtypes)
					{
						if (std::find(
							report.deck_subtypes.begin(),
							report.deck_subtypes.end(),
							st) == report.deck_subtypes.end())
						{
							report.deck_subtypes.push_back(st);
						}
					}
				}
			}

			this->last_progression_ = world::apply_post_duel_progression(
				this->session_->save,
				this->session_->pack,
				report,
				outcome > 0);
			this->session_->persist_save();

			const bool has_ach = !this->last_progression_.achievements.newly_unlocked_ids.empty();
			const bool has_bounty = (this->last_progression_.bounties.completed_count > 0);
			const bool has_quest = !this->last_progression_.quests.newly_completed_ids.empty();
			std::string prog_toast;
			if (has_ach)
			{
				const std::string& first_id = this->last_progression_.achievements.newly_unlocked_ids.front();
				const world::AchievementDef* adef =
					world::find_achievement(first_id, this->session_->pack.pack_achievements);
				const std::string name = adef != nullptr ? adef->name : first_id;
				prog_toast = (has_bounty || has_quest) ? ("Ach: " + name) : ("Achievement: " + name);
			}
			if (has_quest)
			{
				const std::string& qid = this->last_progression_.quests.newly_completed_ids.front();
				const world::QuestDef* qdef = world::find_quest(this->session_->pack, qid);
				const std::string qname = qdef != nullptr ? qdef->title : qid;
				if (!prog_toast.empty()) prog_toast += " | ";
				prog_toast += "Quest: " + qname;
			}
			if (has_bounty)
			{
				if (!prog_toast.empty())
				{
					prog_toast += " | Bounty ready";
				}
				else
				{
					prog_toast = "Bounty ready! Claim at Bounty Board (+" +
						std::to_string(this->last_progression_.bounties.total_reward_currency) + ")";
				}
			}
			if (!prog_toast.empty())
			{
				this->show_toast(prog_toast, (has_ach && (has_bounty || has_quest)) ? 3.8f : 3.4f);
			}
		}
		else if (this->puzzle_mode_ &&
			puzzle_was_already_solved &&
			!this->puzzle_.is_lesson &&
			outcome > 0 &&
			!this->match_conceded_ &&
			!this->is_spectator_mode() &&
			!this->tutorial_mode_ &&
			!this->telemetry_reported_ &&
			this->session_)
		{
			// Allow re-solving an already-solved puzzle to progress only matching
			// active solve_puzzle bounties while keeping Coins, stats, reroll,
			// quests, achievements, and non-puzzle bounties suppressed.
			this->telemetry_reported_ = true;
			world::BountyUpdateResult bounty_res;
			bool any_progressed = false;
			for (world::ActiveBounty& bounty : this->session_->save.active_bounties)
			{
				if (bounty.completed)
				{
					continue;
				}
				const bool matches_solve_puzzle = bounty.predicate.has_value()
					? (bounty.predicate->metric == world::PredicateMetric::solve_puzzle &&
						(bounty.predicate->puzzle_id.empty() ||
							bounty.predicate->puzzle_id == this->puzzle_.id))
					: (bounty.kind == world::BountyKind::solve_puzzle);
				if (!matches_solve_puzzle)
				{
					continue;
				}
				const int target = std::max(1, bounty.target_value);
				const int next_progress = std::min(target, bounty.progress + 1);
				if (next_progress != bounty.progress)
				{
					bounty.progress = next_progress;
					any_progressed = true;
				}
				if (bounty.progress >= target)
				{
					bounty.completed = true;
					any_progressed = true;
					++bounty_res.completed_count;
					bounty_res.total_reward_currency += std::max(0, bounty.reward_currency);
					bounty_res.completed_labels.push_back(bounty.label);
				}
			}
			if (any_progressed)
			{
				this->last_progression_.bounties = bounty_res;
				this->session_->persist_save();
				if (bounty_res.completed_count > 0)
				{
					this->show_toast(
						"Bounty ready! Claim at Bounty Board (+" +
							std::to_string(bounty_res.total_reward_currency) + ")",
						3.4f);
				}
			}
		}

		if ((this->resume_kind_ == DuelResumeKind::limited ||
			this->resume_kind_ == DuelResumeKind::tournament) &&
			(this->on_complete_ || this->on_complete_with_telemetry_))
		{
			this->resumed_limited_run_.reset();
			this->resumed_tournament_.reset();
			this->resumed_cup_modifier_ = rules::DuelModifier::none;
			this->resumed_cup_modifiers_.clear();
		}
		else
		{
			this->resumed_limited_run_.reset();
			this->resumed_tournament_.reset();
			this->resumed_cup_modifier_ = rules::DuelModifier::none;
			this->resumed_cup_modifiers_.clear();
			this->clear_duel_resume_checkpoint();
		}

		const labrador::RenderResources* resources = this->session_->app->render_resources();
		const std::string& line = (outcome > 0)
			? this->npc_.victory_line
			: ((outcome < 0) ? this->npc_.defeat_line : std::string{});
		this->result_quote_large_text_ = large_text_mode();
		this->result_quote_camera_scale_ = this->camera_.scale;
		const labrador::FontHandle quote_font = route_accessible_font(this->session_->small_font);
		this->result_wrapped_quote_ = line.empty()
			? std::string{}
			: wrap_ui_text(*resources, quote_font, line, 218.0f, this->camera_.scale);

		this->result_bonus_pack_name_.clear();
		if (this->last_reward_.bonus_booster_id.has_value())
		{
			if (const world::BoosterDef* booster = world::find_booster(
				this->session_->pack, *this->last_reward_.bonus_booster_id))
			{
				this->result_bonus_pack_name_ = booster->name;
			}
			else
			{
				this->result_bonus_pack_name_ = *this->last_reward_.bonus_booster_id;
			}
		}

		const bool unlocked_ach = !this->last_progression_.achievements.newly_unlocked_ids.empty();
		const bool done_bounty = (this->last_progression_.bounties.completed_count > 0);
		if (outcome > 0)
		{
			this->session_->trigger_rumble(0.50f, 0.35f, 0.18f);
			if (this->puzzle_mode_) this->session_->audio.play_sfx(SfxId::puzzle_clear_jingle);
			else if (unlocked_ach) this->session_->audio.play_sfx(SfxId::achievement_fanfare);
			else if (done_bounty) this->session_->audio.play_sfx(SfxId::bounty_complete);
			else if (this->last_reward_.new_badge_name.has_value()) this->session_->audio.play_sfx(SfxId::badge_jingle);
			else this->session_->audio.play_sfx(SfxId::victory_fanfare);
		}
		else if (unlocked_ach) this->session_->audio.play_sfx(SfxId::achievement_fanfare);
		else if (done_bounty) this->session_->audio.play_sfx(SfxId::bounty_complete);
		else if (outcome < 0) this->session_->audio.play_sfx(SfxId::defeat_sting);

		this->target_flow_.reset();
		this->selected_hand_index_.reset();
		this->selected_attacker_stack_card_id_.clear();
		this->clear_drag();
		this->show_puzzle_hint_ = false;
		this->modals_.reset_all();
		this->clear_primary_confirm();
		this->mark_view_cache_dirty();
	}

	void DuelState::open_inspector(
		const std::string& card_id,
		int perm_id,
		std::string stack_summary,
		bool allow_foil)
	{
		const rules::CardDef* def = this->catalog_.find(card_id);
		if (def == nullptr)
		{
			return;
		}
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		InspectorModalData data;
		data.card_id = card_id;
		data.perm_id = perm_id;
		data.stack_summary = std::move(stack_summary);
		data.attached_summary = (perm_id >= 0)
			? this->format_attached_summary(perm_id)
			: std::string{};
		data.wrapped_rules = wrap_ui_text(
			*resources, route_accessible_font(this->session_->mono_font), def->rules_text, 218.0f, this->camera_.scale);
		data.wrapped_flavor = wrap_ui_text(
			*resources, route_accessible_font(this->session_->small_font), def->flavor_text, 218.0f, this->camera_.scale);
		this->inspector_scroll_ = 0.0f;
		this->inspector_show_reminders_ = true;
		this->inspector_allow_foil_ = allow_foil;
		const rules::Permanent* insp_perm = (data.perm_id >= 0)
			? rules::find_permanent(this->match_, data.perm_id)
			: nullptr;
		this->announce_inspector_card(*def, insp_perm, data.stack_summary, data.attached_summary);
		this->modals_.open_inspector(std::move(data));
		this->mark_view_cache_dirty();
	}

	void DuelState::clamp_inspector_scroll()
	{
		const InspectorModalData* insp = this->modals_.find<InspectorModalData>();
		if (insp == nullptr)
		{
			this->inspector_scroll_ = 0.0f;
			return;
		}
		const rules::CardDef* def = this->catalog_.find(insp->card_id);
		if (def == nullptr)
		{
			this->inspector_scroll_ = 0.0f;
			return;
		}
		const rules::Permanent* perm = (insp->perm_id >= 0)
			? rules::find_permanent(this->match_, insp->perm_id)
			: nullptr;
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const float max_scroll = compute_inspector_rules_max_scroll(
			resources,
			this->session_->mono_font,
			this->session_->small_font,
			*def,
			perm,
			insp->wrapped_rules,
			insp->wrapped_flavor,
			&this->match_,
			&this->catalog_,
			this->inspector_show_reminders_,
			this->camera_.scale,
			this->view_height_);
		this->inspector_scroll_ = std::clamp(this->inspector_scroll_, 0.0f, max_scroll);
	}

	void DuelState::close_inspector()
	{
		this->modals_.close_kind(DuelModalKind::inspector);
		this->mark_view_cache_dirty();
	}

	void DuelState::open_stack_picker(
		StackPickerMode mode,
		const std::string& card_id,
		std::vector<int> ids)
	{
		this->modals_.open_stack_picker(mode, card_id, std::move(ids));
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
	}

	void DuelState::close_stack_picker()
	{
		this->modals_.close_kind(DuelModalKind::stack_picker);
		this->mark_view_cache_dirty();
	}

	void DuelState::open_graveyard_modal(int owner)
	{
		this->clear_primary_confirm();
		this->zone_viewer_show_exile_ = false;
		this->modals_.open_graveyard(seat_to_modal_tab(owner, this->human_seat()));
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
	}

	void DuelState::open_exile_modal(int owner)
	{
		this->clear_primary_confirm();
		this->zone_viewer_show_exile_ = true;
		this->modals_.open_graveyard(seat_to_modal_tab(owner, this->human_seat()));
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
	}

	void DuelState::open_land_tap_picker(rules::ManaColor color)
	{
		if (this->is_spectator_mode())
		{
			return;
		}
		std::vector<int> ids;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.controller != this->human_seat() || perm.tapped)
			{
				continue;
			}
			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			if (def != nullptr && def->type == rules::CardType::land &&
				rules::card_produces_color(*def, color))
			{
				ids.push_back(perm.instance_id);
			}
		}
		if (ids.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("All lands of color tapped");
			return;
		}
		if (ids.size() == 1u)
		{
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::tap_land_for_mana(this->match_, this->catalog_, this->human_seat(), ids.front(), color))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::land_tap);
				this->show_toast(std::string("Floated +") + rules::to_char(color));
				this->mark_view_cache_dirty();
			}
			return;
		}
		this->pending_land_tap_color_ = color;
		this->open_stack_picker(StackPickerMode::land_tap, {}, std::move(ids));
	}

	void DuelState::cycle_auto_pass_mode()
	{
		if (this->is_spectator_mode())
		{
			return;
		}
		this->clear_primary_confirm();
		const rules::AutoPassMode cur = this->match_.players[this->human_seat_idx()].auto_pass_mode;
		rules::AutoPassMode next = rules::AutoPassMode::smart_auto;
		const char* msg = "Auto-Pass ON";
		if (cur == rules::AutoPassMode::smart_auto)
		{
			next = rules::AutoPassMode::hold_priority_once;
			msg = "Hold Priority (1x)";
		}
		else if (cur == rules::AutoPassMode::hold_priority_once)
		{
			next = rules::AutoPassMode::pass_to_end;
			msg = "Yield to End";
		}
		else
		{
			next = rules::AutoPassMode::smart_auto;
			msg = "Auto-Pass ON";
		}
		rules::set_auto_pass_mode(this->match_, this->human_seat(), next);
		this->auto_pass_timer_ = (next == rules::AutoPassMode::pass_to_end)
			? std::max(this->current_auto_pass_delay(), auto_pass_yield_grace_delay)
			: this->current_auto_pass_delay();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast(msg);
		this->mark_view_cache_dirty();
	}

	bool DuelState::handle_phase_pip_tap(const labrador::Vector2F& pos)
	{
		if (this->is_spectator_mode())
		{
			return false;
		}
		const DuelLayoutRects layout = this->current_layout();
		const auto hits = duel_phase_pip_hit_rects(layout);
		const bool own_turn = (this->match_.active_player == this->human_seat());
		for (std::size_t i = 0; i < duel_phase_pip_count; ++i)
		{
			if (!contains(hits[i], pos))
			{
				continue;
			}
			const rules::Phase pip_phase = duel_phase_pip_phase(i);
			rules::toggle_phase_stop(this->match_, this->human_seat(), pip_phase, own_turn);
			const bool enabled = this->match_.players[this->human_seat_idx()].phase_stops.has_stop(pip_phase, own_turn);
			this->session_->audio.play_sfx(enabled ? SfxId::ui_tap : SfxId::ui_back);
			this->show_toast(
				std::string(enabled ? "Stop ON: " : "Stop OFF: ") +
				(own_turn ? "YOUR " : "OPP ") + duel_phase_pip_label(i));
			this->checkpoint_resume_state();
			this->mark_view_cache_dirty();
			return true;
		}
		return false;
	}

	void DuelState::sync_pending_blocker_order()
	{
		if (!rules::needs_blocker_order(this->match_) ||
			this->match_.active_player != this->human_seat() ||
			this->match_.combat.unordered_attackers.empty())
		{
			this->pending_blocker_order_.clear();
			this->pending_order_attacker_id_ = -1;
			return;
		}
		const int atk_id = this->match_.combat.unordered_attackers.front();
		if (this->pending_order_attacker_id_ == atk_id && !this->pending_blocker_order_.empty())
		{
			return;
		}
		this->pending_order_attacker_id_ = atk_id;
		this->pending_blocker_order_.clear();
		for (const rules::BlockAssignment& b : this->match_.combat.blocks)
		{
			if (b.attacker_id == atk_id)
			{
				this->pending_blocker_order_.push_back(b.blocker_id);
			}
		}
	}

	bool DuelState::handle_blocker_order_tap(const labrador::Vector2F& pos)
	{
		if (!rules::needs_blocker_order(this->match_) ||
			this->match_.active_player != this->human_seat())
		{
			return false;
		}
		this->sync_pending_blocker_order();
		if (this->pending_blocker_order_.size() < 2u)
		{
			return false;
		}
		const DuelLayoutRects layout = this->current_layout();
		for (const BoardSlotItem& slot : this->compute_board_slots(this->opp_seat(), layout.opp_creature_y))
		{
			if (!contains(slot.rect, pos))
			{
				continue;
			}
			for (const int id : slot.instance_ids)
			{
				auto it = std::find(this->pending_blocker_order_.begin(),
					this->pending_blocker_order_.end(), id);
				if (it == this->pending_blocker_order_.end())
				{
					continue;
				}
				const std::size_t idx = static_cast<std::size_t>(it - this->pending_blocker_order_.begin());
				if (this->pending_blocker_order_.size() == 2u)
				{
					std::swap(this->pending_blocker_order_[0], this->pending_blocker_order_[1]);
				}
				else if (idx == 0u)
				{
					std::rotate(this->pending_blocker_order_.begin(),
						this->pending_blocker_order_.begin() + 1,
						this->pending_blocker_order_.end());
				}
				else
				{
					std::swap(this->pending_blocker_order_[idx], this->pending_blocker_order_[idx - 1u]);
				}
				std::string msg = "Order: ";
				for (std::size_t i = 0; i < this->pending_blocker_order_.size(); ++i)
				{
					if (i > 0u) msg += ", ";
					const rules::Permanent* p = rules::find_permanent(
						this->match_, this->pending_blocker_order_[i]);
					const rules::CardDef* d = p != nullptr ? this->catalog_.find(p->card_id) : nullptr;
					msg += "#" + std::to_string(i + 1u) + " " +
						(d != nullptr ? d->name : std::to_string(this->pending_blocker_order_[i]));
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(msg, 2.2f);
				this->mark_view_cache_dirty();
				return true;
			}
		}
		return false;
	}

	void DuelState::record_puzzle_action_snapshot(const rules::MatchState& pre_state)
	{
		if (!this->puzzle_mode_ || rules::match_over(pre_state))
		{
			return;
		}
		if (this->puzzle_undo_stack_.size() >= max_puzzle_undo_steps)
		{
			this->puzzle_undo_stack_.erase(this->puzzle_undo_stack_.begin());
		}
		this->puzzle_undo_stack_.push_back(pre_state);
		++this->puzzle_action_count_;
	}

	void DuelState::push_puzzle_undo_snapshot()
	{
		this->record_puzzle_action_snapshot(this->match_);
	}

	bool DuelState::pop_puzzle_undo_snapshot()
	{
		if (!this->puzzle_mode_ || this->puzzle_undo_stack_.empty())
		{
			return false;
		}
		this->match_ = std::move(this->puzzle_undo_stack_.back());
		this->puzzle_undo_stack_.pop_back();
		this->puzzle_action_count_ = std::max(0, this->puzzle_action_count_ - 1);
		this->target_flow_.reset();
		this->selected_hand_index_.reset();
		this->pending_attackers_.clear();
		this->pending_blocks_.clear();
		this->pending_blocker_order_.clear();
		this->pending_order_attacker_id_ = -1;
		this->selected_blocker_id_ = -1;
		this->selected_attacker_stack_card_id_.clear();
		this->ai_think_job_.reset();
		this->clear_drag();
		this->clear_primary_confirm();
		this->clear_self_target_confirm();
		this->sync_feedback_snapshots();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Undid step (" + std::to_string(this->puzzle_undo_stack_.size()) + " left)");
		this->mark_view_cache_dirty();
		return true;
	}

	std::string DuelState::compute_coach_hint() const
	{
		if (!this->session_ || !this->session_->save.casual_assist ||
			this->is_spectator_mode() ||
			this->puzzle_mode_ || this->tutorial_mode_ ||
			rules::match_over(this->match_) ||
			this->match_.phase == rules::Phase::mulligan)
		{
			return {};
		}
		const bool human_acts =
			(rules::needs_attacker_declaration(this->match_) && this->match_.active_player == this->human_seat()) ||
			(rules::needs_blocker_declaration(this->match_) && (1 - this->match_.active_player) == this->human_seat()) ||
			(rules::needs_blocker_order(this->match_) && this->match_.active_player == this->human_seat()) ||
			(rules::needs_cleanup_discard(this->match_) && this->match_.active_player == this->human_seat()) ||
			(!rules::needs_attacker_declaration(this->match_) &&
				!rules::needs_blocker_declaration(this->match_) &&
				!rules::needs_blocker_order(this->match_) &&
				!rules::needs_cleanup_discard(this->match_) &&
				!rules::needs_scry_choice(this->match_) &&
				!rules::needs_forced_discard(this->match_) &&
				!rules::needs_forced_sacrifice(this->match_, this->catalog_) &&
				!rules::needs_land_fetch(this->match_) &&
				!rules::needs_trigger_target(this->match_) &&
				this->match_.priority_player == this->human_seat());
		if (!human_acts)
		{
			return {};
		}
		const rules::AiDecision dec = rules::choose_ai_action(
			this->match_, this->catalog_, this->human_seat(), rules::AiDifficulty::veteran);
		if (!dec.summary.empty())
		{
			return "COACH: " + dec.summary;
		}
		if (dec.kind == rules::AiActionKind::pass)
		{
			return "COACH: Pass priority";
		}
		return {};
	}

	void DuelState::open_support_modal(int owner)
	{
		this->clear_primary_confirm();
		this->modals_.open_support(seat_to_modal_tab(owner, this->human_seat()));
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
	}

	void DuelState::open_log_modal()
	{
		this->clear_primary_confirm();
		this->modals_.open_log();
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
	}

	bool DuelState::can_toggle_utility_modal() const noexcept
	{
		const bool counter_stack_open =
			this->modals_.has(DuelModalKind::stack_popup) &&
			this->target_flow_.counter_target_mode();
		const bool gy_target_open =
			this->modals_.has(DuelModalKind::graveyard) &&
			this->target_flow_.graveyard_target_mode();
		const bool sup_target_open =
			this->modals_.has(DuelModalKind::support) &&
			this->target_flow_.support_target_mode();
		return !rules::match_over(this->match_) &&
			!this->modals_.has(DuelModalKind::menu) &&
			!this->modals_.has(DuelModalKind::inspector) &&
			!this->human_needs_scry() &&
			!this->human_needs_land_fetch() &&
			!this->human_needs_forced_sacrifice() &&
			!this->human_needs_forced_discard() &&
			!this->target_flow_.awaits_modal_overlay() &&
			!this->target_flow_.awaiting_sac_perm() &&
			!this->target_flow_.awaiting_discard_hand() &&
			this->ability_picker_perm_id_ < 0 &&
			!this->modals_.has(DuelModalKind::stack_picker) &&
			!counter_stack_open &&
			!gy_target_open &&
			!sup_target_open;
	}

	void DuelState::toggle_rules_help(int initial_tab)
	{
		this->clear_primary_confirm();
		if (initial_tab < 0 && this->modals_.has(DuelModalKind::rules_help))
		{
			this->modals_.close_kind(DuelModalKind::rules_help);
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->mark_view_cache_dirty();
			return;
		}
		RulesHelpModalData& hm = this->modals_.open_rules_help();
		if (initial_tab >= 0 && initial_tab < rules_help_tab_count)
		{
			hm.tab = initial_tab;
			hm.cursor = initial_tab;
			hm.page = 0;
		}
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->mark_view_cache_dirty();
	}

	void DuelState::close_top_modal()
	{
		switch (this->modals_.top_kind())
		{
		case DuelModalKind::inspector:
			this->close_inspector();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		case DuelModalKind::menu:
		{
			MenuModalData* menu = this->modals_.top_as<MenuModalData>();
			if (menu != nullptr && menu->confirm_action != MenuConfirmAction::none)
			{
				const bool was_puzzle_reset = (menu->confirm_action == MenuConfirmAction::puzzle_reset);
				menu->confirm_action = MenuConfirmAction::none;
				menu->confirm_cursor = 1;
				if (was_puzzle_reset)
				{
					this->modals_.pop();
				}
			}
			else
			{
				this->modals_.pop();
			}
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->mark_view_cache_dirty();
			return;
		}
		case DuelModalKind::rules_help:
		case DuelModalKind::log:
			this->modals_.pop();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->mark_view_cache_dirty();
			return;
		case DuelModalKind::stack_picker:
			this->pending_land_tap_color_.reset();
			this->modals_.pop();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->mark_view_cache_dirty();
			return;
		case DuelModalKind::support:
			this->modals_.pop();
			if (this->target_flow_.support_only_target_mode())
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			return;
		case DuelModalKind::graveyard:
			this->zone_viewer_show_exile_ = false;
			this->modals_.pop();
			if (this->target_flow_.graveyard_target_mode())
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			return;
		case DuelModalKind::stack_popup:
			this->modals_.pop();
			if (this->target_flow_.counter_target_mode())
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Counter cancelled"));
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			return;
		case DuelModalKind::none:
			if (this->ability_picker_perm_id_ >= 0)
			{
				this->close_ability_picker();
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (this->modals_.peek_active())
			{
				this->modals_.set_peek(false, false);
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			else if (this->target_flow_.state().active)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			}
			return;
		}
	}

	bool DuelState::human_needs_trigger_target() const noexcept
	{
		if (this->is_spectator_mode()) return false;
		return this->target_flow_.active_mode(this->match_, this->human_seat()) == TargetingMode::trigger_target;
	}

	bool DuelState::ai_needs_trigger_target() const noexcept
	{
		return rules::needs_trigger_target(this->match_) &&
			this->match_.pending_triggers.front().controller == this->opp_seat();
	}

	std::vector<int> DuelState::support_perm_ids_for(int controller) const
	{
		struct SupportGroup
		{
			bool is_token_stack = false;
			std::string card_id;
			std::vector<int> instance_ids;
		};
		std::vector<SupportGroup> groups;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.controller != controller)
			{
				continue;
			}
			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			if (def == nullptr ||
				(def->type != rules::CardType::artifact &&
					def->type != rules::CardType::enchantment))
			{
				continue;
			}
			if (perm.is_token && def->type == rules::CardType::artifact)
			{
				bool merged = false;
				for (SupportGroup& grp : groups)
				{
					if (grp.is_token_stack && grp.card_id == perm.card_id)
					{
						grp.instance_ids.push_back(perm.instance_id);
						merged = true;
						break;
					}
				}
				if (!merged)
				{
					groups.push_back(SupportGroup{ true, perm.card_id, { perm.instance_id } });
				}
			}
			else
			{
				groups.push_back(SupportGroup{ false, perm.card_id, { perm.instance_id } });
			}
		}

		const bool targeting_sup = this->is_support_targeting_active();
		const std::vector<rules::Target> legal = targeting_sup
			? this->target_flow_.legal_targets(this->match_, this->catalog_, this->human_seat())
			: std::vector<rules::Target>{};

		std::vector<int> ids;
		ids.reserve(groups.size());
		for (const SupportGroup& grp : groups)
		{
			int best_id = grp.instance_ids.front();
			if (grp.is_token_stack && grp.instance_ids.size() > 1u)
			{
				int best_score = -1;
				for (const int pid : grp.instance_ids)
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, pid);
					if (p == nullptr) continue;
					int score = 0;
					if (targeting_sup &&
						contains_target(legal, rules::Target{ rules::TargetKind::permanent, pid }))
					{
						score += 1000;
					}
					if (controller == this->human_seat() &&
						this->first_activatable_ability(pid).has_value())
					{
						score += 100;
					}
					if (!p->tapped)
					{
						score += 10;
					}
					if (score > best_score || (score == best_score && pid < best_id))
					{
						best_score = score;
						best_id = pid;
					}
				}
			}
			ids.push_back(best_id);
		}
		return ids;
	}

	int DuelState::attached_count_for(int perm_id) const noexcept
	{
		int count = 0;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.attached_to == perm_id)
			{
				++count;
			}
		}
		return count;
	}

	std::string DuelState::format_attached_summary(int perm_id) const
	{
		const rules::Permanent* self = rules::find_permanent(this->match_, perm_id);
		if (self == nullptr)
		{
			return {};
		}
		if (self->attached_to != 0)
		{
			const rules::Permanent* host = rules::find_permanent(this->match_, self->attached_to);
			const rules::CardDef* hdef = host != nullptr ? this->catalog_.find(host->card_id) : nullptr;
			if (hdef != nullptr)
			{
				return "On: " + hdef->name;
			}
			return "On: #" + std::to_string(self->attached_to);
		}
		std::string names;
		for (const rules::Permanent& other : this->match_.battlefield)
		{
			if (other.attached_to != perm_id)
			{
				continue;
			}
			const rules::CardDef* odef = this->catalog_.find(other.card_id);
			if (!names.empty())
			{
				names += ", ";
			}
			names += (odef != nullptr ? odef->name : other.card_id);
		}
		if (!names.empty())
		{
			return "Attached: " + names;
		}
		return {};
	}

	std::string DuelState::format_stack_target_line(const rules::StackItem& item) const
	{
		std::string detail;
		if ((item.kind == rules::StackItemKind::triggered_ability ||
			item.kind == rules::StackItemKind::activated_ability) &&
			item.source_permanent_id > 0)
		{
			detail += "Src#" + std::to_string(item.source_permanent_id);
		}

		if (item.target.kind == rules::TargetKind::player)
		{
			if (!detail.empty()) detail += " -> ";
			detail += (item.target.id == this->human_seat()) ? "Target: You" : "Target: Opp";
		}
		else if (item.target.kind == rules::TargetKind::permanent)
		{
			if (!detail.empty()) detail += " -> ";
			const rules::Permanent* perm = rules::find_permanent(this->match_, item.target.id);
			const rules::CardDef* tdef = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
			detail += "Target: " + (tdef != nullptr ? tdef->name : ("#" + std::to_string(item.target.id)));
		}
		else if (item.target.kind == rules::TargetKind::stack_item)
		{
			if (!detail.empty()) detail += " -> ";
			std::string spell_name = "Spell#" + std::to_string(item.target.id);
			for (const rules::StackItem& s : this->match_.stack)
			{
				if (s.stack_id == item.target.id)
				{
					const rules::CardDef* sdef = this->catalog_.find(s.card_id);
					if (sdef != nullptr)
					{
						spell_name += " (" + sdef->name + ")";
					}
					break;
				}
			}
			detail += "Target: " + spell_name;
		}
		else if (item.target.kind == rules::TargetKind::graveyard_card)
		{
			if (!detail.empty()) detail += " -> ";
			std::string gy_label = "GY#" + std::to_string(item.target.id);
			for (int p = 0; p < 2; ++p)
			{
				const auto& ps = this->match_.players[static_cast<std::size_t>(p)];
				for (std::size_t i = 0; i < ps.graveyard_ids.size() && i < ps.graveyard.size(); ++i)
				{
					if (ps.graveyard_ids[i] == item.target.id)
					{
						const rules::CardDef* gdef = this->catalog_.find(ps.graveyard[i]);
						gy_label = gdef != nullptr ? gdef->name : ps.graveyard[i];
						break;
					}
				}
			}
			detail += "Target: " + gy_label;
		}
		else if (item.kind == rules::StackItemKind::triggered_ability)
		{
			const std::string eff = effect_short_summary(item.trigger_effect);
			if (!eff.empty())
			{
				if (!detail.empty()) detail += " | ";
				detail += eff;
			}
		}
		else if (item.kind == rules::StackItemKind::activated_ability)
		{
			if (item.ability_index >= 0)
			{
				const rules::CardDef* sdef = this->catalog_.find(item.card_id);
				const std::size_t ab_idx = static_cast<std::size_t>(item.ability_index);
				std::string ab_desc;
				if (sdef != nullptr && ab_idx < sdef->activated_abilities.size())
				{
					const rules::ActivatedAbilityDef& ab = sdef->activated_abilities[ab_idx];
					ab_desc = !ab.label.empty() ? ab.label : effect_short_summary(ab.effect);
					if (ab_desc.empty() && !ab.effects.empty())
					{
						ab_desc = effect_short_summary(ab.effects.front());
					}
				}
				if (ab_desc.empty())
				{
					ab_desc = effect_short_summary(item.trigger_effect);
				}
				if (!ab_desc.empty())
				{
					if (!detail.empty()) detail += " | ";
					detail += ab_desc;
				}
			}
			else
			{
				if (!detail.empty()) detail += " | ";
				detail += "Equip";
			}
		}
		else
		{
			const rules::CardDef* sdef = this->catalog_.find(item.card_id);
			if (sdef != nullptr && sdef->type != rules::CardType::creature)
			{
				if (item.chosen_mode >= 0 &&
					static_cast<std::size_t>(item.chosen_mode) < sdef->modal_options.size())
				{
					const rules::ModalOption& opt =
						sdef->modal_options[static_cast<std::size_t>(item.chosen_mode)];
					detail = !opt.label.empty() ? opt.label : effect_short_summary(opt.effect);
					if (detail.empty() && !opt.effects.empty())
					{
						detail = effect_short_summary(opt.effects.front());
					}
				}
				else
				{
					detail = effect_short_summary(sdef->effect);
					if (detail.empty() && !sdef->effects.empty())
					{
						detail = effect_short_summary(sdef->effects.front());
					}
				}
			}
		}
		if (item.secondary_target.kind == rules::TargetKind::player)
		{
			if (!detail.empty()) detail += " | ";
			detail += (item.secondary_target.id == this->human_seat()) ? "2nd: You" : "2nd: Opp";
		}
		else if (item.secondary_target.kind == rules::TargetKind::permanent)
		{
			if (!detail.empty()) detail += " | ";
			const rules::Permanent* perm2 = rules::find_permanent(this->match_, item.secondary_target.id);
			const rules::CardDef* tdef2 = perm2 != nullptr ? this->catalog_.find(perm2->card_id) : nullptr;
			detail += "2nd: " + (tdef2 != nullptr ? tdef2->name : ("#" + std::to_string(item.secondary_target.id)));
		}
		return detail;
	}

	std::vector<DuelState::CardLayoutItem> DuelState::compute_hand_layout() const
	{
		std::vector<CardLayoutItem> items;
		const auto& hand = this->match_.players[this->human_seat_idx()].hand;
		const std::vector<labrador::RectangleF> rects = compute_duel_hand_rects(
			hand.size(),
			this->view_height_,
			this->selected_hand_index_,
			this->safe_top_,
			this->safe_bottom_);
		items.reserve(rects.size());
		for (std::size_t i = 0; i < rects.size(); ++i)
		{
			items.push_back(CardLayoutItem{ i, rects[i] });
		}
		return items;
	}

	std::vector<labrador::RectangleF> DuelState::compute_slot_frames(float y) const
	{
		return compute_duel_slot_frames(
			y,
			this->match_.config.max_creature_slots,
			this->current_layout().slot_height);
	}

	std::vector<DuelState::BoardSlotItem> DuelState::compute_board_slots(
		int controller,
		float y) const
	{
		std::vector<BoardSlotItem> slots;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.controller != controller)
			{
				continue;
			}
			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			if (def == nullptr || def->type != rules::CardType::creature)
			{
				continue;
			}
			if (perm.is_token)
			{
				bool merged = false;
				for (BoardSlotItem& slot : slots)
				{
					if (slot.is_token_stack && slot.card_id == perm.card_id)
					{
						slot.instance_ids.push_back(perm.instance_id);
						merged = true;
						break;
					}
				}
				if (!merged)
				{
					BoardSlotItem slot;
					slot.is_token_stack = true;
					slot.card_id = perm.card_id;
					slot.instance_ids.push_back(perm.instance_id);
					slots.push_back(std::move(slot));
				}
			}
			else
			{
				BoardSlotItem slot;
				slot.is_token_stack = false;
				slot.card_id = perm.card_id;
				slot.instance_ids.push_back(perm.instance_id);
				slots.push_back(std::move(slot));
			}
		}

		const std::vector<labrador::RectangleF> frames = this->compute_slot_frames(y);
		if (slots.size() > frames.size())
		{
			slots.resize(frames.size());
		}

		for (std::size_t i = 0; i < slots.size(); ++i)
		{
			labrador::RectangleF rect = frames[i];
			bool committed_atk = false;
			bool pending_atk = false;
			for (const int perm_id : slots[i].instance_ids)
			{
				if (contains_id(this->match_.combat.attackers, perm_id))
				{
					committed_atk = true;
					break;
				}
				if (controller == this->human_seat() && contains_id(this->pending_attackers_, perm_id))
				{
					pending_atk = true;
				}
			}
			if (committed_atk)
			{
				rect.y += (controller == this->human_seat()) ? -6.0f : 6.0f;
			}
			else if (pending_atk)
			{
				rect.y += -3.0f;
			}
			slots[i].rect = rect;
		}
		return slots;
	}

	TokenStackVisual DuelState::summarize_token_stack(const BoardSlotItem& slot) const
	{
		TokenStackVisual vis;
		vis.total_count = static_cast<int>(slot.instance_ids.size());
		if (slot.instance_ids.empty())
		{
			return vis;
		}
		const auto& active_blocks = this->pending_blocks_.empty()
			? this->match_.combat.blocks
			: this->pending_blocks_;

		for (const int id : slot.instance_ids)
		{
			const rules::Permanent* perm = rules::find_permanent(this->match_, id);
			if (perm == nullptr)
			{
				continue;
			}
			if (!perm->tapped)
			{
				++vis.untapped_count;
				const bool has_haste =
					rules::effective_keywords(this->match_, *perm, this->catalog_)
						.has(rules::Keyword::haste);
				if (!perm->summoning_sick || has_haste)
				{
					++vis.ready_count;
				}
			}
			if (contains_id(this->match_.combat.attackers, id) ||
				contains_id(this->pending_attackers_, id))
			{
				++vis.attacking_count;
			}
			bool is_blk = false;
			bool is_blocked = contains_id(this->match_.combat.blocked_attackers, id);
			for (const auto& b : active_blocks)
			{
				if (b.blocker_id == id) is_blk = true;
				if (b.attacker_id == id) is_blocked = true;
			}
			if (is_blk) ++vis.blocking_count;
			if (is_blocked) ++vis.blocked_count;
			vis.max_plus_counters = std::max(vis.max_plus_counters, perm->plus_one_counters);
			vis.max_damage = std::max(vis.max_damage, perm->damage);
		}
		vis.has_mixed_stats = false;
		if (slot.instance_ids.size() > 1)
		{
			const rules::Permanent* first = rules::find_permanent(this->match_, slot.instance_ids.front());
			if (first != nullptr)
			{
				for (std::size_t i = 1; i < slot.instance_ids.size(); ++i)
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, slot.instance_ids[i]);
					if (p == nullptr) continue;
					if (p->damage != first->damage ||
						p->plus_one_counters != first->plus_one_counters ||
						p->minus_one_counters != first->minus_one_counters ||
						p->shield_counters != first->shield_counters ||
						p->keyword_counters != first->keyword_counters ||
						p->stun_counters != first->stun_counters ||
						p->charge_counters != first->charge_counters ||
						p->temp_power != first->temp_power ||
						p->temp_toughness != first->temp_toughness)
					{
						vis.has_mixed_stats = true;
						break;
					}
				}
			}
		}
		return vis;
	}

	int DuelState::representative_perm_id(const BoardSlotItem& slot) const noexcept
	{
		if (slot.instance_ids.empty())
		{
			return -1;
		}
		int best_id = slot.instance_ids.front();
		int best_score = -1;
		for (const int id : slot.instance_ids)
		{
			const rules::Permanent* perm = rules::find_permanent(this->match_, id);
			if (perm == nullptr) continue;
			const int score = perm->plus_one_counters * 10 + perm->minus_one_counters * 10 +
				perm->shield_counters * 12 + perm->stun_counters * 8 + perm->charge_counters * 6 +
				(perm->keyword_counters.empty() ? 0 : 10) +
				perm->temp_power * 4 + perm->temp_toughness * 4 + perm->damage;
			if (score > best_score)
			{
				best_score = score;
				best_id = id;
			}
		}
		return best_id;
	}

	std::string DuelState::format_token_stack_summary(const BoardSlotItem& slot) const
	{
		const TokenStackVisual vis = this->summarize_token_stack(slot);
		std::string s = "x" + std::to_string(vis.total_count) +
			" | " + std::to_string(vis.ready_count) + " rdy";
		if (vis.attacking_count > 0)
		{
			s += " | " + std::to_string(vis.attacking_count) + " atk";
		}
		else if (vis.blocking_count > 0)
		{
			s += " | " + std::to_string(vis.blocking_count) + " blk";
		}
		else if (vis.untapped_count < vis.total_count)
		{
			s += " | " + std::to_string(vis.total_count - vis.untapped_count) + " tap";
		}
		return s;
	}

	std::vector<int> DuelState::eligible_stack_attackers(const std::string& card_id) const
	{
		std::vector<int> eligible;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.controller == this->human_seat() &&
				perm.is_token &&
				perm.card_id == card_id &&
				rules::can_attack(this->match_, perm, this->catalog_))
			{
				eligible.push_back(perm.instance_id);
			}
		}
		std::sort(eligible.begin(), eligible.end(),
			[this](int a, int b) noexcept
			{
				const rules::Permanent* pa = rules::find_permanent(this->match_, a);
				const rules::Permanent* pb = rules::find_permanent(this->match_, b);
				const int pw_a = (pa != nullptr) ? rules::effective_power(this->match_, *pa, this->catalog_) : 0;
				const int pw_b = (pb != nullptr) ? rules::effective_power(this->match_, *pb, this->catalog_) : 0;
				if (pw_a != pw_b) return pw_a > pw_b;
				return a < b;
			});
		return eligible;
	}

	void DuelState::adjust_attacker_stack(
		const std::string& card_id,
		int delta,
		bool toggle_all)
	{
		const std::vector<int> eligible = this->eligible_stack_attackers(card_id);
		if (eligible.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Tokens can't attack");
			return;
		}
		int current = 0;
		for (const int id : eligible)
		{
			if (contains_id(this->pending_attackers_, id)) ++current;
		}

		int next = current;
		const int max_n = static_cast<int>(eligible.size());
		if (toggle_all) next = (current == max_n) ? 0 : max_n;
		else if (delta > 0) next = (current >= max_n) ? 0 : (current + delta);
		else if (delta < 0) next = std::max(0, current + delta);

		this->pending_attackers_.erase(
			std::remove_if(this->pending_attackers_.begin(), this->pending_attackers_.end(),
				[&eligible](int id) { return contains_id(eligible, id); }),
			this->pending_attackers_.end());
		for (int i = 0; i < next && i < max_n; ++i)
		{
			this->pending_attackers_.push_back(eligible[static_cast<std::size_t>(i)]);
		}

		const rules::CardDef* def = this->catalog_.find(card_id);
		const std::string label = def != nullptr ? def->name : card_id;
		this->session_->audio.play_sfx(next >= current ? SfxId::ui_tap : SfxId::ui_back);
		this->show_toast("Attacking: " + std::to_string(next) + "/" +
			std::to_string(max_n) + " " + label);
		this->mark_view_cache_dirty();
	}

	std::vector<DuelState::CombatTradeBadge> DuelState::compute_combat_trade_badges(
		const std::vector<rules::BlockAssignment>& active_blocks) const
	{
		std::vector<CombatTradeBadge> badges;
		if (this->match_.phase != rules::Phase::combat_blockers ||
			this->match_.combat.attackers.empty())
		{
			return badges;
		}
		const auto preview_blocks = this->filter_illegal_menace_single_blocks(active_blocks);
		const auto previews = rules::preview_combat_outcomes(
			this->match_, this->catalog_, this->match_.combat.attackers, preview_blocks);
		for (const rules::CombatOutcomePreview& pv : previews)
		{
			if (pv.blocker_ids.empty())
			{
				continue;
			}
			const bool kills_any = !pv.dead_blocker_ids.empty();
			const std::string atk_label = format_combat_trade_badge(
				pv.attacker_dies, kills_any, pv.trample_damage_to_player);
			if (!atk_label.empty())
			{
				const rules::Permanent* atk_perm = rules::find_permanent(this->match_, pv.attacker_id);
				const bool human_atk = (atk_perm != nullptr && atk_perm->controller == this->human_seat());
				const bool is_trmp = (pv.trample_damage_to_player > 0);
				const bool is_trade = !is_trmp && pv.attacker_dies && kills_any;
				const bool is_good = (!is_trade && !is_trmp)
					? (human_atk ? kills_any : pv.attacker_dies)
					: (is_trmp && human_atk);
				const bool is_danger = (!is_trade && !is_good);
				badges.push_back(CombatTradeBadge{
					pv.attacker_id, atk_label, is_danger, is_trade, is_good, is_trmp,
					pv.attacker_dies, kills_any, pv.trample_damage_to_player, pv.has_double_strike,
				});
			}

			for (const int blk_id : pv.blocker_ids)
			{
				const bool blk_dies = contains_id(pv.dead_blocker_ids, blk_id);
				const std::string blk_label = format_combat_trade_badge(
					blk_dies, pv.attacker_dies, 0);
				if (!blk_label.empty())
				{
					const rules::Permanent* blk_perm = rules::find_permanent(this->match_, blk_id);
					const bool human_blk = (blk_perm != nullptr && blk_perm->controller == this->human_seat());
					const bool is_trade = blk_dies && pv.attacker_dies;
					const bool is_good = !is_trade && (human_blk ? pv.attacker_dies : blk_dies);
					const bool is_danger = !is_trade && !is_good;
					badges.push_back(CombatTradeBadge{
						blk_id, blk_label, is_danger, is_trade, is_good, false,
						blk_dies, pv.attacker_dies, 0, false,
					});
				}
			}
		}
		return badges;
	}

	std::vector<DuelLandBadge> DuelState::compute_land_badges(
		int controller,
		const DuelLayoutRects& layout) const
	{
		const std::vector<int> auto_preview = (controller == this->human_seat())
			? this->target_flow_.auto_tap_preview(
				this->match_, this->catalog_, this->human_seat(), this->selected_hand_index_)
			: std::vector<int>{};
		return compute_duel_land_badges(
			this->match_, this->catalog_, controller, this->human_seat(), layout, auto_preview);
	}

	void DuelState::clear_primary_confirm() noexcept
	{
		this->primary_confirm_armed_ = false;
		this->primary_confirm_timer_ = 0.0f;
		this->primary_confirm_debounce_timer_ = 0.0f;
	}

	bool DuelState::primary_action_has_playable_land() const noexcept
	{
		if (this->match_.active_player != this->human_seat() ||
			this->match_.priority_player != this->human_seat() ||
			!this->match_.stack.empty() ||
			(this->match_.phase != rules::Phase::main_1 &&
				this->match_.phase != rules::Phase::main_2))
		{
			return false;
		}
		const auto& p0 = this->match_.players[this->human_seat_idx()];
		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			if (rules::can_play_land(this->match_, this->catalog_, this->human_seat(), i))
			{
				return true;
			}
		}
		return false;
	}

	int DuelState::incoming_unblocked_damage() const noexcept
	{
		if (!rules::needs_blocker_declaration(this->match_) ||
			this->match_.active_player == this->human_seat() ||
			this->match_.combat.attackers.empty())
		{
			return 0;
		}
		const auto preview_blocks = this->filter_illegal_menace_single_blocks(this->pending_blocks_);
		const auto outcomes = rules::preview_combat_outcomes(
			this->match_, this->catalog_, this->match_.combat.attackers, preview_blocks);
		int dmg = 0;
		for (const rules::CombatOutcomePreview& o : outcomes)
		{
			dmg += o.unblocked_damage_to_player + o.trample_damage_to_player;
		}
		return dmg;
	}

	bool DuelState::has_instant_priority_play() const noexcept
	{
		if (this->match_.priority_player != this->human_seat())
		{
			return false;
		}
		if (this->match_.active_player == this->human_seat() &&
			this->match_.stack.empty() &&
			(this->match_.phase == rules::Phase::main_1 ||
				this->match_.phase == rules::Phase::main_2))
		{
			return false;
		}
		const auto& p0 = this->match_.players[this->human_seat_idx()];
		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			if (rules::can_cast_card(this->match_, this->catalog_, this->human_seat(), i))
			{
				return true;
			}
		}
		return false;
	}

	bool DuelState::primary_action_needs_confirm() const noexcept
	{
		if (rules::match_over(this->match_) ||
			this->human_needs_trigger_target() ||
			this->target_flow_.state().active ||
			this->match_.phase == rules::Phase::mulligan)
		{
			return false;
		}
		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			if (!this->pending_attackers_.empty())
			{
				return false;
			}
			for (const rules::Permanent& perm : this->match_.battlefield)
			{
				if (perm.controller == this->human_seat() &&
					rules::can_attack(this->match_, perm, this->catalog_))
				{
					return true;
				}
			}
			return false;
		}
		if (rules::needs_blocker_declaration(this->match_) &&
			this->match_.active_player != this->human_seat())
		{
			if (this->pending_blocks_.empty() && !this->match_.combat.attackers.empty())
			{
				return true;
			}
			const int inc = this->incoming_unblocked_damage();
			if (inc > 0 && inc >= this->match_.players[this->human_seat_idx()].life)
			{
				return true;
			}
			return false;
		}
		if (rules::needs_cleanup_discard(this->match_))
		{
			return false;
		}
		if ((this->match_.phase == rules::Phase::main_1 ||
			this->match_.phase == rules::Phase::main_2) &&
			this->match_.active_player == this->human_seat() &&
			this->match_.priority_player == this->human_seat() &&
			this->match_.stack.empty())
		{
			const auto& p0 = this->match_.players[this->human_seat_idx()];
			if (p0.mana_pool.total() > 0) return true;
			if (this->primary_action_has_playable_land()) return true;
			for (std::size_t i = 0; i < p0.hand.size(); ++i)
			{
				if (rules::can_cast_card(this->match_, this->catalog_, this->human_seat(), i))
				{
					return true;
				}
			}
			if (this->has_flashback_in_graveyard()) return true;
		}
		else if (this->has_instant_priority_play())
		{
			return true;
		}
		return false;
	}

	bool DuelState::primary_confirm_active() const noexcept
	{
		return this->primary_confirm_armed_ &&
			this->primary_confirm_phase_ == this->match_.phase &&
			this->primary_confirm_turn_ == this->match_.turn_number &&
			this->primary_confirm_stack_size_ == this->match_.stack.size() &&
			this->primary_confirm_pending_attackers_ == this->pending_attackers_.size() &&
			this->primary_confirm_pending_blocks_ == this->pending_blocks_.size() &&
			this->primary_confirm_priority_player_ == this->match_.priority_player &&
			this->primary_action_needs_confirm();
	}

	std::string DuelState::primary_button_label() const
	{
		if (this->primary_confirm_active()) return "SURE?";
		if (rules::match_over(this->match_)) return "DONE";
		if (this->human_needs_trigger_target()) return "TARGET";
		if (this->target_flow_.state().active) return "CANCEL";
		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			return this->pending_attackers_.empty() ? "NO ATK" : "ATTACK";
		}
		if (rules::needs_blocker_declaration(this->match_) &&
			(1 - this->match_.active_player) == this->human_seat())
		{
			return this->pending_blocks_.empty() ? "NO BLK" : "BLOCK";
		}
		if (rules::needs_blocker_order(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			return "ORDER";
		}
		if (rules::needs_cleanup_discard(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			return "DISCARD";
		}
		if (!this->match_.stack.empty()) return "RESOLVE";
		if (this->match_.phase == rules::Phase::end &&
			this->match_.active_player == this->human_seat())
		{
			return "END";
		}
		return "PASS";
	}

	bool DuelState::primary_button_enabled() const
	{
		if (rules::match_over(this->match_)) return false;
		if (this->human_needs_trigger_target()) return false;
		if (this->target_flow_.state().active) return true;
		if (this->match_.phase == rules::Phase::mulligan) return false;
		if (rules::needs_attacker_declaration(this->match_))
		{
			return this->match_.active_player == this->human_seat();
		}
		if (rules::needs_blocker_declaration(this->match_))
		{
			return (1 - this->match_.active_player) == this->human_seat();
		}
		if (rules::needs_blocker_order(this->match_))
		{
			return this->match_.active_player == this->human_seat();
		}
		if (rules::needs_cleanup_discard(this->match_))
		{
			return this->match_.active_player == this->human_seat() &&
				this->selected_hand_index_.has_value();
		}
		return this->match_.priority_player == this->human_seat();
	}

	bool DuelState::has_flashback_in_graveyard() const noexcept
	{
		const auto& gy = this->match_.players[this->human_seat_idx()].graveyard;
		for (std::size_t i = 0; i < gy.size(); ++i)
		{
			if (rules::can_cast_flashback(this->match_, this->catalog_, this->human_seat(), i))
			{
				return true;
			}
		}
		return false;
	}

	void DuelState::try_cycle_selected_card()
	{
		if (this->is_spectator_mode() || !this->selected_hand_index_.has_value())
		{
			return;
		}
		if (this->target_flow_.state().active)
		{
			this->apply_target_flow_result(this->target_flow_.cancel("Targeting cancelled"));
			if (!this->selected_hand_index_.has_value())
			{
				return;
			}
		}
		const std::size_t idx = *this->selected_hand_index_;
		const auto& hand = this->match_.players[this->human_seat_idx()].hand;
		if (idx >= hand.size())
		{
			return;
		}
		const rules::CardDef* def = this->catalog_.find(hand[idx]);
		if (def == nullptr || !def->cycling_cost.has_value())
		{
			return;
		}
		const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
		if (rules::cycle_card(this->match_, this->catalog_, this->human_seat(), idx))
		{
			this->record_puzzle_action_snapshot(pre_state);
			this->clear_primary_confirm();
			this->session_->audio.play_sfx(SfxId::cycling_swoosh);
			this->show_toast("Cycled " + def->name);
			this->selected_hand_index_.reset();
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->checkpoint_resume_state();
			this->check_match_finished();
			this->mark_view_cache_dirty();
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Can't cycle right now");
		}
	}

	void DuelState::handle_modal_picker_tap(const labrador::Vector2F& pos)
	{
		if (this->handle_choice_peek_tap(pos, ChoiceOverlayKind::modal_choice))
		{
			return;
		}
		const rules::CardDef* def = this->target_flow_.active_card_def(
			this->match_, this->catalog_, this->human_seat());
		if (def == nullptr || def->modal_options.empty())
		{
			this->apply_target_flow_result(this->target_flow_.cancel());
			return;
		}
		const ModalChoiceLayout ml =
			compute_modal_choice_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		if (contains(ml.cancel_btn, pos) || !contains(ml.frame, pos))
		{
			this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			return;
		}
		const int count = static_cast<int>(def->modal_options.size());
		for (int i = 0; i < count; ++i)
		{
			if (contains(ml.option_rect(i, count), pos))
			{
				const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
				const TargetFlowResult res = this->target_flow_.select_modal_mode(
					this->match_, this->catalog_, this->human_seat(), i);
				if (is_committed_target_flow_status(res.status))
				{
					this->record_puzzle_action_snapshot(pre_state);
				}
				if (res.status == TargetFlowStatus::advanced)
				{
					this->session_->audio.play_sfx(SfxId::modal_select);
					if (!res.toast.empty())
					{
						this->show_toast(res.toast, res.toast_duration);
					}
					this->mark_view_cache_dirty();
					return;
				}
				this->apply_target_flow_result(res);
				return;
			}
		}
	}

	void DuelState::handle_x_stepper_tap(const labrador::Vector2F& pos)
	{
		if (this->handle_choice_peek_tap(pos, ChoiceOverlayKind::x_stepper))
		{
			return;
		}
		const XStepperLayout xl =
			compute_x_stepper_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		if (contains(xl.cancel_btn, pos) || !contains(xl.frame, pos))
		{
			this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			return;
		}
		if (contains(xl.minus_btn, pos))
		{
			this->target_flow_.adjust_x(-1);
			this->modals_.prompt_cursors().x_stepper = DuelModalHost::x_cursor_minus;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return;
		}
		if (contains(xl.plus_btn, pos))
		{
			this->target_flow_.adjust_x(1);
			this->modals_.prompt_cursors().x_stepper = DuelModalHost::x_cursor_plus;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return;
		}
		if (contains(xl.max_btn, pos))
		{
			this->target_flow_.set_x_to_max();
			this->modals_.prompt_cursors().x_stepper = DuelModalHost::x_cursor_max;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return;
		}
		if (contains(xl.cast_btn, pos))
		{
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			const TargetFlowResult res =
				this->target_flow_.confirm_x(this->match_, this->catalog_, this->human_seat());
			if (is_committed_target_flow_status(res.status))
			{
				this->record_puzzle_action_snapshot(pre_state);
			}
			this->apply_target_flow_result(res);
		}
	}

	void DuelState::handle_additional_cost_sac_tap(const labrador::Vector2F& pos)
	{
		const DuelLayoutRects layout = this->current_layout();
		const auto plr_slots = this->compute_board_slots(this->human_seat(), layout.player_creature_y);
		for (const BoardSlotItem& slot : plr_slots)
		{
			if (!contains(slot.rect, pos) || slot.instance_ids.empty())
			{
				continue;
			}
			if (slot.is_token_stack &&
				slot.instance_ids.size() > 1 &&
				DuelTargetFlow::tokens_have_mixed_state(this->match_, slot.instance_ids, this->pending_blocks_))
			{
				this->open_stack_picker(
					StackPickerMode::sacrifice_target, slot.card_id, slot.instance_ids);
				return;
			}
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			const TargetFlowResult res = this->target_flow_.select_additional_cost_sac(
				this->match_, this->catalog_, this->human_seat(), slot.instance_ids.front());
			if (is_committed_target_flow_status(res.status))
			{
				this->record_puzzle_action_snapshot(pre_state);
			}
			this->apply_target_flow_result(res);
			return;
		}
		this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
	}

	std::optional<std::size_t> DuelState::hit_test_hand_card(
		const std::vector<CardLayoutItem>& layout,
		const labrador::Vector2F& pos) const noexcept
	{
		if (this->selected_hand_index_.has_value())
		{
			for (const CardLayoutItem& item : layout)
			{
				if (item.hand_index == *this->selected_hand_index_ && contains(item.rect, pos))
				{
					return item.hand_index;
				}
			}
		}
		for (auto it = layout.rbegin(); it != layout.rend(); ++it)
		{
			if (contains(it->rect, pos))
			{
				return it->hand_index;
			}
		}
		return std::nullopt;
	}

	void DuelState::commit_additional_cost_discard(std::size_t hand_index)
	{
		const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
		const TargetFlowResult res = this->target_flow_.select_additional_cost_discard(
			this->match_, this->catalog_, this->human_seat(), hand_index);
		if (is_committed_target_flow_status(res.status))
		{
			this->record_puzzle_action_snapshot(pre_state);
		}
		this->apply_target_flow_result(res);
	}

	bool DuelState::execute_forced_discard(std::size_t hand_index)
	{
		const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
		if (!rules::resolve_forced_discard(this->match_, this->catalog_, this->human_seat(), hand_index))
		{
			return false;
		}
		const auto& hand = this->match_.players[this->human_seat_idx()].hand;
		if (this->selected_hand_index_.has_value())
		{
			if (*this->selected_hand_index_ == hand_index || hand.empty())
			{
				this->selected_hand_index_.reset();
			}
			else if (*this->selected_hand_index_ > hand_index)
			{
				--(*this->selected_hand_index_);
			}
			else if (*this->selected_hand_index_ >= hand.size())
			{
				this->selected_hand_index_.reset();
			}
		}
		if (this->cursor_zone_ == CursorZone::hand)
		{
			if (hand.empty()) this->cursor_index_ = 0u;
			else if (this->cursor_index_ >= hand.size()) this->cursor_index_ = hand.size() - 1u;
		}
		this->record_puzzle_action_snapshot(pre_state);
		this->session_->audio.play_sfx(SfxId::card_flip);
		this->show_toast("Card discarded");
		this->ai_timer_ = this->current_ai_step_delay();
		this->auto_pass_timer_ = this->current_auto_pass_delay();
		this->enforce_puzzle_turn_limit();
		this->checkpoint_resume_state();
		this->check_match_finished();
		this->mark_view_cache_dirty();
		return true;
	}

	void DuelState::handle_additional_cost_discard_tap(const labrador::Vector2F& pos)
	{
		const auto layout = this->compute_hand_layout();
		if (const std::optional<std::size_t> hit = this->hit_test_hand_card(layout, pos))
		{
			this->commit_additional_cost_discard(*hit);
			return;
		}
		this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
	}

	void DuelState::try_play_or_begin_targeting(std::size_t hand_index)
	{
		if (this->is_spectator_mode())
		{
			return;
		}
		if (this->human_needs_trigger_target())
		{
			this->show_toast("Pick trigger target first");
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		const auto& hand = this->match_.players[this->human_seat_idx()].hand;
		if (hand_index >= hand.size())
		{
			return;
		}
		const rules::CardDef* def = this->catalog_.find(hand[hand_index]);
		if (def == nullptr)
		{
			return;
		}

		if (def->type == rules::CardType::land)
		{
			if (!rules::can_play_land(this->match_, this->catalog_, this->human_seat(), hand_index))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast(format_land_play_block_reason(this->match_, this->human_seat()));
				return;
			}
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::play_land(this->match_, this->catalog_, this->human_seat(), hand_index, *def))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->clear_primary_confirm();
				this->session_->audio.play_sfx(SfxId::land_tap);
				this->show_toast("Played " + def->name);
				this->selected_hand_index_.reset();
				this->checkpoint_resume_state();
				this->mark_view_cache_dirty();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast(format_land_play_block_reason(this->match_, this->human_seat()));
			}
			return;
		}

		const rules::CastBlockReason block_reason =
			rules::diagnose_cast_block(this->match_, this->catalog_, this->human_seat(), hand_index, false);
		if (block_reason != rules::CastBlockReason::none)
		{
			const rules::ManaShortfall shortfall = (block_reason == rules::CastBlockReason::insufficient_mana)
				? rules::compute_cast_mana_shortfall(
					this->match_, this->catalog_, this->human_seat(), hand_index, false)
				: rules::ManaShortfall{};
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast(format_cast_block_reason(block_reason, shortfall, def, this->match_), 2.2f);
			return;
		}

		this->clear_primary_confirm();
		if (this->puzzle_mode_)
		{
			const rules::MatchState pre_state = this->match_;
			const TargetFlowResult res = this->target_flow_.begin_cast_from_hand(
				this->match_, this->catalog_, this->human_seat(), hand_index);
			if (is_committed_target_flow_status(res.status))
			{
				this->record_puzzle_action_snapshot(pre_state);
			}
			this->apply_target_flow_result(res);
			return;
		}
		this->apply_target_flow_result(this->target_flow_.begin_cast_from_hand(
			this->match_, this->catalog_, this->human_seat(), hand_index));
	}

	void DuelState::trigger_primary_action()
	{
		if (this->is_spectator_mode() || this->human_needs_trigger_target())
		{
			return;
		}
		if (this->target_flow_.state().active)
		{
			this->clear_primary_confirm();
			const TargetingMode mode = this->target_flow_.state().mode;
			const char* msg = "Cast cancelled";
			if (mode == TargetingMode::activated_ability) msg = "Ability cancelled";
			else if (mode == TargetingMode::equip_ability) msg = "Equip cancelled";
			else if (this->target_flow_.awaiting_target()) msg = "Targeting cancelled";
			this->apply_target_flow_result(this->target_flow_.cancel(msg));
			return;
		}

		if (this->primary_action_needs_confirm())
		{
			if (this->primary_confirm_active())
			{
				if (this->primary_confirm_debounce_timer_ > 0.0f)
				{
					return;
				}
			}
			else
			{
				this->primary_confirm_armed_ = true;
				this->primary_confirm_timer_ = primary_confirm_duration;
				this->primary_confirm_debounce_timer_ = primary_confirm_debounce_duration;
				this->primary_confirm_phase_ = this->match_.phase;
				this->primary_confirm_turn_ = this->match_.turn_number;
				this->primary_confirm_stack_size_ = this->match_.stack.size();
				this->primary_confirm_pending_attackers_ = this->pending_attackers_.size();
				this->primary_confirm_pending_blocks_ = this->pending_blocks_.size();
				this->primary_confirm_priority_player_ = this->match_.priority_player;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				if (rules::needs_attacker_declaration(this->match_) &&
					this->match_.active_player == this->human_seat())
				{
					this->show_toast("Tap SURE? to skip attack", 2.4f);
				}
				else if (rules::needs_blocker_declaration(this->match_) &&
					this->match_.active_player != this->human_seat())
				{
					const int inc = this->incoming_unblocked_damage();
					if (inc > 0 && inc >= this->match_.players[this->human_seat_idx()].life)
					{
						this->show_toast("Lethal dmg! Tap SURE? to pass", 2.6f);
					}
					else
					{
						this->show_toast("No blockers! Tap SURE? to pass", 2.4f);
					}
				}
				else if (this->match_.players[this->human_seat_idx()].mana_pool.total() > 0)
				{
					this->show_toast("Floating mana! Tap SURE? to pass", 2.4f);
				}
				else if (this->primary_action_has_playable_land())
				{
					this->show_toast("Land playable! Tap SURE? to pass", 2.4f);
				}
				else if (this->has_instant_priority_play())
				{
					this->show_toast("Instant playable! Tap SURE? to pass", 2.4f);
				}
				else
				{
					this->show_toast("Spells playable! Tap SURE? to pass", 2.4f);
				}
				this->mark_view_cache_dirty();
				return;
			}
		}
		this->clear_primary_confirm();

		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			const std::size_t n = this->pending_attackers_.size();
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::declare_attackers(this->match_, this->catalog_, this->human_seat(), this->pending_attackers_))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(n == 0 ? "No attackers" : "Attacking with " + std::to_string(n));
				this->pending_attackers_.clear();
				this->selected_attacker_stack_card_id_.clear();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
				this->mark_view_cache_dirty();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Invalid attackers", 2.0f);
				this->mark_view_cache_dirty();
			}
			return;
		}

		if (rules::needs_blocker_declaration(this->match_) &&
			(1 - this->match_.active_player) == this->human_seat())
		{
			const std::size_t n = this->pending_blocks_.size();
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::declare_blockers(this->match_, this->catalog_, this->human_seat(), this->pending_blocks_))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(n == 0 ? "No blockers" : "Assigned " + std::to_string(n) + " block(s)");
				this->pending_blocks_.clear();
				this->selected_blocker_id_ = -1;
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
				this->mark_view_cache_dirty();
			}
			else
			{
				bool menace_single = false;
				for (const int atk_id : this->match_.combat.attackers)
				{
					const rules::Permanent* atk = rules::find_permanent(this->match_, atk_id);
					if (atk == nullptr ||
						!rules::effective_keywords(this->match_, *atk, this->catalog_).has(rules::Keyword::menace))
					{
						continue;
					}
					int blk_count = 0;
					for (const rules::BlockAssignment& b : this->pending_blocks_)
					{
						if (b.attacker_id == atk_id)
						{
							++blk_count;
						}
					}
					if (blk_count == 1)
					{
						menace_single = true;
						break;
					}
				}
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast(
					menace_single ? "Menace needs 2+ blockers" : "Invalid blockers",
					2.2f);
				this->mark_view_cache_dirty();
			}
			return;
		}

		if (rules::needs_blocker_order(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			this->sync_pending_blocker_order();
			const int atk_id = this->pending_order_attacker_id_;
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (atk_id > 0 && rules::order_blockers(
				this->match_, this->catalog_, this->human_seat(), atk_id, this->pending_blocker_order_))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("Blocker order set");
				this->pending_blocker_order_.clear();
				this->pending_order_attacker_id_ = -1;
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
				this->mark_view_cache_dirty();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Invalid blocker order", 2.0f);
				this->mark_view_cache_dirty();
			}
			return;
		}

		if (rules::needs_cleanup_discard(this->match_) &&
			this->match_.active_player == this->human_seat() &&
			this->selected_hand_index_.has_value())
		{
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::discard_card(this->match_, this->catalog_, this->human_seat(), *this->selected_hand_index_))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->selected_hand_index_.reset();
				this->show_toast("Discarded card");
				this->ai_timer_ = this->current_ai_step_delay();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->enforce_puzzle_turn_limit();
				this->checkpoint_resume_state();
				this->check_match_finished();
				this->mark_view_cache_dirty();
			}
			return;
		}

		if (this->match_.priority_player == this->human_seat())
		{
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::pass_priority(this->match_, this->catalog_, this->human_seat()))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->selected_hand_index_.reset();
				this->ai_timer_ = this->current_ai_step_delay();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->enforce_puzzle_turn_limit();
				this->checkpoint_resume_state();
				this->check_match_finished();
				this->mark_view_cache_dirty();
			}
		}
	}

	bool DuelState::try_tap_or_activate_mana_badge(const DuelLandBadge& badge)
	{
		if (this->is_spectator_mode())
		{
			return false;
		}
		if (!badge.is_colorless)
		{
			int chosen_land_id = -1;
			for (const rules::Permanent& perm : this->match_.battlefield)
			{
				if (perm.controller == this->human_seat() && !perm.tapped)
				{
					const rules::CardDef* def = this->catalog_.find(perm.card_id);
					if (def != nullptr && def->type == rules::CardType::land &&
						rules::card_produces_color(*def, badge.color))
					{
						if (def->produces_colors.empty())
						{
							chosen_land_id = perm.instance_id;
							break;
						}
						if (chosen_land_id < 0)
						{
							chosen_land_id = perm.instance_id;
						}
					}
				}
			}
			if (chosen_land_id >= 0)
			{
				const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
				if (rules::tap_land_for_mana(this->match_, this->catalog_, this->human_seat(), chosen_land_id, badge.color))
				{
					this->record_puzzle_action_snapshot(pre_state);
					this->session_->audio.play_sfx(SfxId::land_tap);
					this->show_toast(std::string("Floated +") + rules::to_char(badge.color));
					this->mark_view_cache_dirty();
					return true;
				}
			}
		}

		// Fall back to matching non-land mana producer (prefer non-sacrifice over sacrifice,
		// and mono-color over multi-color producers so specialists are tapped before rainbows).
		const rules::OpenManaSummary open =
			rules::compute_open_mana(this->match_, this->catalog_, this->human_seat());
		const rules::OpenManaProducer* chosen = nullptr;
		std::size_t chosen_ability_index = 0u;
		std::size_t chosen_color_count = std::numeric_limits<std::size_t>::max();
		auto resolve_producer_ability = [&](const rules::OpenManaProducer& prod) noexcept -> std::optional<std::size_t>
		{
			const std::optional<std::size_t> indexed = badge.is_colorless
				? prod.colorless_ability_index
				: prod.color_ability_indices[rules::color_index(badge.color)];
			if (indexed.has_value() &&
				rules::can_activate_ability(this->match_, this->catalog_, this->human_seat(), prod.permanent_id, *indexed))
			{
				return indexed;
			}
			const rules::Permanent* perm = rules::find_permanent(this->match_, prod.permanent_id);
			const rules::CardDef* def = (perm != nullptr) ? this->catalog_.find(perm->card_id) : nullptr;
			if (def == nullptr)
			{
				return std::nullopt;
			}
			for (std::size_t i = 0; i < def->activated_abilities.size(); ++i)
			{
				const rules::ActivatedAbilityDef& ab = def->activated_abilities[i];
				if (!rules::is_pure_mana_ability(ab) || !ab.mana_cost.empty())
				{
					continue;
				}
				const DuelAbilityManaYield yield = compute_duel_ability_mana_yield(ab);
				const bool yields = badge.is_colorless
					? (yield.colorless > 0)
					: (yield.colored[rules::color_index(badge.color)] > 0);
				if (yields &&
					rules::can_activate_ability(this->match_, this->catalog_, this->human_seat(), prod.permanent_id, i))
				{
					return i;
				}
			}
			return std::nullopt;
		};
		for (const rules::OpenManaProducer& prod : open.producers)
		{
			if (!prod.is_ability) continue;
			const bool matches = badge.is_colorless
				? (prod.colorless_amount > 0)
				: (std::find(prod.colors.begin(), prod.colors.end(), badge.color) != prod.colors.end());
			if (!matches) continue;
			const std::optional<std::size_t> ab_idx = resolve_producer_ability(prod);
			if (!ab_idx.has_value()) continue;
			const std::size_t col_count = prod.colors.size() + (prod.colorless_amount > 0 ? 1u : 0u);
			bool better = (chosen == nullptr);
			if (!better && chosen->requires_sacrifice != prod.requires_sacrifice)
			{
				better = !prod.requires_sacrifice;
			}
			else if (!better && col_count < chosen_color_count)
			{
				better = true;
			}
			if (better)
			{
				chosen = &prod;
				chosen_ability_index = *ab_idx;
				chosen_color_count = col_count;
			}
		}
		if (chosen != nullptr)
		{
			const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
			if (rules::activate_ability(
				this->match_, this->catalog_, this->human_seat(),
				chosen->permanent_id, chosen_ability_index))
			{
				this->record_puzzle_action_snapshot(pre_state);
				this->session_->audio.play_sfx(SfxId::land_tap);
				const char sym = badge.is_colorless ? 'C' : rules::to_char(badge.color);
				this->show_toast(std::string("Floated +") + sym);
				this->mark_view_cache_dirty();
				return true;
			}
		}
		return false;
	}

	void DuelState::handle_board_tap(const labrador::Vector2F& pos)
	{
		this->clear_primary_confirm();
		const DuelLayoutRects layout = this->current_layout();

		if (rules::can_undo_safely(this->match_, this->human_seat()) &&
			contains(layout.undo_tap_rect, pos))
		{
			const std::optional<rules::UndoActionKind> kind =
				rules::next_undo_action_kind(this->match_, this->human_seat());
			if (rules::undo_last_action(this->match_, this->catalog_, this->human_seat()))
			{
				if (this->puzzle_mode_)
				{
					if (!this->puzzle_undo_stack_.empty())
					{
						this->puzzle_undo_stack_.pop_back();
					}
					this->puzzle_action_count_ = std::max(0, this->puzzle_action_count_ - 1);
				}
				this->session_->audio.play_sfx(SfxId::ui_back);
				if (kind.has_value() && *kind == rules::UndoActionKind::play_land)
				{
					this->show_toast("Returned land to hand");
				}
				else if (kind.has_value() && *kind == rules::UndoActionKind::mana_ability)
				{
					this->show_toast("Undid mana ability");
				}
				else
				{
					this->show_toast("Untapped land");
				}
				this->checkpoint_resume_state();
				this->mark_view_cache_dirty();
			}
			return;
		}

		if (this->handle_blocker_order_tap(pos))
		{
			return;
		}

		for (const DuelLandBadge& badge : this->compute_land_badges(this->human_seat(), layout))
		{
			if (contains(badge.rect, pos))
			{
				if (!this->try_tap_or_activate_mana_badge(badge))
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast(badge.is_colorless
						? "No colorless mana ready"
						: "All sources of color used");
				}
				return;
			}
		}

		for (const BoardSlotItem& slot : this->compute_board_slots(this->human_seat(), layout.player_creature_y))
		{
			if (!contains(slot.rect, pos) || slot.instance_ids.empty())
			{
				continue;
			}
			if (rules::needs_attacker_declaration(this->match_) &&
				this->match_.active_player == this->human_seat())
			{
				if (slot.is_token_stack)
				{
					const std::vector<int> eligible = this->eligible_stack_attackers(slot.card_id);
					if (eligible.empty())
					{
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast("Tokens can't attack");
						return;
					}
					if (eligible.size() == 1)
					{
						this->selected_attacker_stack_card_id_.clear();
						const int id = eligible.front();
						auto it = std::find(this->pending_attackers_.begin(), this->pending_attackers_.end(), id);
						if (it != this->pending_attackers_.end())
						{
							this->pending_attackers_.erase(it);
							this->session_->audio.play_sfx(SfxId::ui_back);
						}
						else
						{
							this->pending_attackers_.push_back(id);
							this->session_->audio.play_sfx(SfxId::ui_tap);
						}
						this->mark_view_cache_dirty();
						this->checkpoint_resume_state();
					}
					else
					{
						this->selected_attacker_stack_card_id_ = slot.card_id;
						this->adjust_attacker_stack(slot.card_id, 1, false);
						this->checkpoint_resume_state();
					}
					return;
				}
				this->selected_attacker_stack_card_id_.clear();
				const rules::Permanent* perm = rules::find_permanent(this->match_, slot.instance_ids.front());
				if (perm == nullptr) return;
				auto it = std::find(this->pending_attackers_.begin(), this->pending_attackers_.end(), perm->instance_id);
				if (it != this->pending_attackers_.end())
				{
					this->pending_attackers_.erase(it);
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
				else if (rules::can_attack(this->match_, *perm, this->catalog_))
				{
					this->pending_attackers_.push_back(perm->instance_id);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Creature can't attack");
				}
				this->checkpoint_resume_state();
				this->mark_view_cache_dirty();
				return;
			}
			if (rules::needs_blocker_declaration(this->match_) &&
				(1 - this->match_.active_player) == this->human_seat())
			{
				if (slot.is_token_stack)
				{
					auto is_assigned = [this](int id) noexcept
					{
						for (const auto& b : this->pending_blocks_)
						{
							if (b.blocker_id == id) return true;
						}
						return false;
					};
					std::vector<int> unassigned;
					for (const int id : slot.instance_ids)
					{
						const rules::Permanent* p = rules::find_permanent(this->match_, id);
						if (p != nullptr && !p->tapped && !is_assigned(id))
						{
							unassigned.push_back(id);
						}
					}
					if (!unassigned.empty())
					{
						this->selected_blocker_id_ = unassigned.front();
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->show_toast("Tap attacker (" + std::to_string(unassigned.size()) + " left)", 2.0f);
					}
					else
					{
						const std::size_t before = this->pending_blocks_.size();
						this->pending_blocks_.erase(
							std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
								[&slot](const rules::BlockAssignment& b)
								{
									return contains_id(slot.instance_ids, b.blocker_id);
								}),
							this->pending_blocks_.end());
						this->selected_blocker_id_ = -1;
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast(
							this->pending_blocks_.size() < before
								? "Cleared stack blocks"
								: "No untapped tokens");
					}
					this->mark_view_cache_dirty();
					return;
				}
				const int perm_id = slot.instance_ids.front();
				if (this->selected_blocker_id_ == perm_id)
				{
					this->pending_blocks_.erase(
						std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
							[id = perm_id](const rules::BlockAssignment& b) { return b.blocker_id == id; }),
						this->pending_blocks_.end());
					this->selected_blocker_id_ = -1;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
				else
				{
					this->selected_blocker_id_ = perm_id;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast("Tap attacker to block", 2.0f);
				}
				this->mark_view_cache_dirty();
				return;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(
				slot.card_id,
				this->representative_perm_id(slot),
				slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
			return;
		}

		for (const BoardSlotItem& slot : this->compute_board_slots(this->opp_seat(), layout.opp_creature_y))
		{
			if (!contains(slot.rect, pos) || slot.instance_ids.empty())
			{
				continue;
			}
			if (rules::needs_blocker_declaration(this->match_) &&
				(1 - this->match_.active_player) == this->human_seat() &&
				this->selected_blocker_id_ >= 0)
			{
				const rules::Permanent* blk = rules::find_permanent(this->match_, this->selected_blocker_id_);
				if (blk == nullptr)
				{
					this->selected_blocker_id_ = -1;
					this->mark_view_cache_dirty();
					return;
				}
				int chosen_atk_id = -1;
				int fewest_blockers = 1000000;
				int attacking_in_stack = 0;
				for (const int atk_id : slot.instance_ids)
				{
					const rules::Permanent* atk = rules::find_permanent(this->match_, atk_id);
					if (atk == nullptr) continue;
					if (contains_id(this->match_.combat.attackers, atk_id)) ++attacking_in_stack;
					if (!rules::can_block(this->match_, *blk, *atk, this->catalog_)) continue;
					int blk_count = 0;
					for (const auto& b : this->pending_blocks_)
					{
						if (b.attacker_id == atk_id && b.blocker_id != blk->instance_id) ++blk_count;
					}
					if (blk_count < fewest_blockers)
					{
						fewest_blockers = blk_count;
						chosen_atk_id = atk_id;
					}
				}
				if (chosen_atk_id >= 0)
				{
					this->pending_blocks_.erase(
						std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
							[id = blk->instance_id](const rules::BlockAssignment& b) { return b.blocker_id == id; }),
						this->pending_blocks_.end());
					this->pending_blocks_.push_back(rules::BlockAssignment{ blk->instance_id, chosen_atk_id });
					this->selected_blocker_id_ = -1;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					if (slot.is_token_stack && attacking_in_stack > 1)
					{
						int blocked_in_stack = 0;
						for (const int atk_id : slot.instance_ids)
						{
							for (const auto& b : this->pending_blocks_)
							{
								if (b.attacker_id == atk_id) { ++blocked_in_stack; break; }
							}
						}
						const rules::CardDef* def = this->catalog_.find(slot.card_id);
						this->show_toast("Blocking " + std::to_string(blocked_in_stack) + "/" +
							std::to_string(attacking_in_stack) + " " +
							(def != nullptr ? def->name : slot.card_id));
					}
					else
					{
						this->show_toast("Block assigned");
					}
					this->checkpoint_resume_state();
					this->mark_view_cache_dirty();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Illegal block");
				}
				return;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(
				slot.card_id,
				this->representative_perm_id(slot),
				slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
			return;
		}
	}

	void DuelState::handle_hand_tap(const labrador::Vector2F& pos)
	{
		const std::vector<CardLayoutItem> layout = this->compute_hand_layout();
		const std::optional<std::size_t> hit_index = this->hit_test_hand_card(layout, pos);
		if (!hit_index.has_value())
		{
			return;
		}
		labrador::RectangleF hit_rect{};
		for (const CardLayoutItem& item : layout)
		{
			if (item.hand_index == *hit_index)
			{
				hit_rect = item.rect;
				break;
			}
		}
		if (this->selected_hand_index_.has_value() && *this->selected_hand_index_ == *hit_index)
		{
			if (this->match_.players[this->human_seat_idx()].hand.size() >= 7u)
			{
				float min_other_y = hit_rect.y + hit_rect.height;
				bool any_overlapping_below = false;
				for (const CardLayoutItem& item : layout)
				{
					if (item.hand_index == *hit_index) continue;
					const bool x_overlaps =
						item.rect.x < (hit_rect.x + hit_rect.width) &&
						hit_rect.x < (item.rect.x + item.rect.width);
					if (x_overlaps && item.rect.y >= hit_rect.y && item.rect.y < min_other_y)
					{
						min_other_y = item.rect.y;
						any_overlapping_below = true;
					}
				}
				if (any_overlapping_below)
				{
					const float upper_body_bottom = std::max(hit_rect.y + 16.0f, min_other_y);
					if (pos.y > upper_body_bottom)
					{
						this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
						this->show_toast("Tap upper card, PLAY, or drag up", 1.8f);
						return;
					}
				}
			}
			if (rules::needs_cleanup_discard(this->match_) &&
				this->match_.active_player == this->human_seat())
			{
				this->trigger_primary_action();
			}
			else
			{
				this->try_play_or_begin_targeting(*hit_index);
			}
		}
		else
		{
			this->clear_primary_confirm();
			this->selected_hand_index_ = *hit_index;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
		}
	}

	bool DuelState::inspect_card_at(const labrador::Vector2F& pos)
	{
		const bool can_inspect_hands = !this->is_spectator_mode() || this->spectator_peek_hands_;
		if (this->match_.phase == rules::Phase::mulligan)
		{
			if (this->is_spectator_mode())
			{
				return false;
			}
			const MulliganOverlayLayout ml =
				compute_mulligan_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			const auto& hand = this->match_.players[this->human_seat_idx()].hand;
			for (std::size_t i = 0; i < hand.size(); ++i)
			{
				if (contains(ml.card_rect(i, hand.size()), pos))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(hand[i]);
					return true;
				}
			}
			return false;
		}
		if (can_inspect_hands)
		{
			const std::vector<CardLayoutItem> hand_layout = this->compute_hand_layout();
			if (const std::optional<std::size_t> hit_index = this->hit_test_hand_card(hand_layout, pos))
			{
				if (*hit_index < this->match_.players[this->human_seat_idx()].hand.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(this->match_.players[this->human_seat_idx()].hand[*hit_index]);
					return true;
				}
			}
		}
		const DuelLayoutRects layout = this->current_layout();
		for (const BoardSlotItem& slot : this->compute_board_slots(this->human_seat(), layout.player_creature_y))
		{
			if (contains(slot.rect, pos) && !slot.instance_ids.empty())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					slot.card_id,
					this->representative_perm_id(slot),
					slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
				return true;
			}
		}
		for (const BoardSlotItem& slot : this->compute_board_slots(this->opp_seat(), layout.opp_creature_y))
		{
			if (contains(slot.rect, pos) && !slot.instance_ids.empty())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					slot.card_id,
					this->representative_perm_id(slot),
					slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
				return true;
			}
		}
		return false;
	}

	bool DuelState::inspect_focused_target()
	{
		if (this->modals_.has(DuelModalKind::inspector))
		{
			this->close_inspector();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return true;
		}
		if (this->modals_.has(DuelModalKind::menu) ||
			rules::match_over(this->match_) ||
			this->modals_.has(DuelModalKind::rules_help) ||
			this->modals_.has(DuelModalKind::log))
		{
			return false;
		}
		if (const GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>())
		{
			const bool modal_gy = this->target_flow_.graveyard_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_gy = !this->is_spectator_mode() &&
				trigger_targets_graveyard(this->match_, this->human_seat());
			const bool targeting_gy = modal_gy || trigger_gy;
			const bool show_exile = this->zone_viewer_show_exile_ && !targeting_gy;
			const int seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
			const auto& ps = this->match_.players[static_cast<std::size_t>(seat)];
			const auto& zone = show_exile ? ps.exile : ps.graveyard;
			const PagedListVisibleRange range = compute_paged_list_range(zone.size(), gy_items_per_page, gm->list.page);
			if (range.count > 0)
			{
				const std::size_t offset = range.start +
					static_cast<std::size_t>(std::clamp(gm->list.cursor, 0, range.count - 1));
				if (offset < zone.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(
						zone[zone.size() - 1u - offset], -1, {},
						seat == this->human_seat());
					return true;
				}
			}
			return false;
		}
		if (const SupportModalData* sm = this->modals_.top_as<SupportModalData>())
		{
			const int seat = modal_tab_to_seat(sm->list.owner, this->human_seat());
			const auto ids = this->support_perm_ids_for(seat);
			const PagedListVisibleRange range = compute_paged_list_range(ids.size(), sup_items_per_page, sm->list.page);
			if (range.count > 0)
			{
				const int pid = ids[range.start +
					static_cast<std::size_t>(std::clamp(sm->list.cursor, 0, range.count - 1))];
				if (const rules::Permanent* p = rules::find_permanent(this->match_, pid))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, pid);
					return true;
				}
			}
			return false;
		}
		if (const StackPickerModalData* pm = this->modals_.top_as<StackPickerModalData>())
		{
			const PagedListVisibleRange range = compute_paged_list_range(pm->ids.size(), picker_items_per_page, pm->list.page);
			if (range.count > 0)
			{
				const int pid = pm->ids[range.start +
					static_cast<std::size_t>(std::clamp(pm->list.cursor, 0, range.count - 1))];
				if (const rules::Permanent* p = rules::find_permanent(this->match_, pid))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, pid);
					return true;
				}
			}
			return false;
		}
		if (const StackPopupModalData* sp = this->modals_.top_as<StackPopupModalData>())
		{
			const PagedListVisibleRange range = compute_paged_list_range(this->match_.stack.size(), stack_items_per_page, sp->list.page);
			if (range.count > 0)
			{
				const std::size_t offset = range.start +
					static_cast<std::size_t>(std::clamp(sp->list.cursor, 0, range.count - 1));
				const std::size_t idx = this->match_.stack.size() - 1u - offset;
				const rules::StackItem& item = this->match_.stack[idx];
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					item.card_id, item.source_permanent_id, {},
					item.controller == this->human_seat());
				return true;
			}
			return false;
		}
		if (this->match_.phase == rules::Phase::mulligan)
		{
			if (this->is_spectator_mode())
			{
				return false;
			}
			const auto& hand = this->match_.players[this->human_seat_idx()].hand;
			const int mc = this->modals_.prompt_cursors().mulligan;
			if (mc >= 2)
			{
				const std::size_t idx = static_cast<std::size_t>(mc - 2);
				if (idx < hand.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(hand[idx]);
					return true;
				}
			}
			return false;
		}

		auto inspect_board_cursor = [this]() -> bool
		{
			if (this->cursor_zone_ != CursorZone::player_board &&
				this->cursor_zone_ != CursorZone::opp_board)
			{
				return false;
			}
			const DuelLayoutRects layout = this->current_layout();
			const int ctrl = (this->cursor_zone_ == CursorZone::player_board) ? this->human_seat() : this->opp_seat();
			const float row_y = (ctrl == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
			const auto slots = this->compute_board_slots(ctrl, row_y);
			if (this->cursor_index_ < slots.size())
			{
				const BoardSlotItem& slot = slots[this->cursor_index_];
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					slot.card_id,
					this->representative_perm_id(slot),
					slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
				return true;
			}
			return false;
		};

		const bool can_inspect_hand = !this->is_spectator_mode() || this->spectator_peek_hands_;
		const bool nav_focus = this->session_->last_ui_input().show_focus_ring();
		if (nav_focus && inspect_board_cursor()) return true;
		const auto& hand = this->match_.players[this->human_seat_idx()].hand;
		if (can_inspect_hand && this->selected_hand_index_.has_value() && *this->selected_hand_index_ < hand.size())
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(hand[*this->selected_hand_index_]);
			return true;
		}
		if (inspect_board_cursor()) return true;
		if (can_inspect_hand && this->cursor_zone_ == CursorZone::hand && this->cursor_index_ < hand.size())
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(hand[this->cursor_index_]);
			return true;
		}
		return false;
	}

	bool DuelState::handle_digit_hotkey(int digit)
	{
		if (this->is_spectator_mode() || digit < 1 || digit > 9)
		{
			return false;
		}
		const std::size_t idx = static_cast<std::size_t>(digit - 1);
		if (this->modals_.has(DuelModalKind::inspector) ||
			this->modals_.has(DuelModalKind::menu) ||
			rules::match_over(this->match_) ||
			this->modals_.has(DuelModalKind::rules_help) ||
			this->modals_.has(DuelModalKind::log) ||
			this->human_needs_scry() ||
			this->target_flow_.awaiting_x())
		{
			return false;
		}

		auto rect_center = [](const labrador::RectangleF& r) noexcept
		{
			return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
		};

		if (this->target_flow_.awaiting_mode() && !this->modals_.peek_active())
		{
			const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, this->human_seat());
			if (def != nullptr && idx < def->modal_options.size())
			{
				const ModalChoiceLayout ml =
					compute_modal_choice_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				this->modals_.prompt_cursors().modal = static_cast<int>(idx);
				this->handle_modal_picker_tap(
					rect_center(ml.option_rect(static_cast<int>(idx), static_cast<int>(def->modal_options.size()))));
				return true;
			}
			return false;
		}
		if (this->human_needs_land_fetch() && !this->modals_.peek_active())
		{
			const rules::PendingLandFetch* fetch = this->match_.pending_land_fetch();
			if (fetch == nullptr)
			{
				return false;
			}
			const auto& colors = fetch->available_colors;
			if (idx < colors.size())
			{
				const LandFetchLayout fl =
					compute_land_fetch_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				this->modals_.prompt_cursors().fetch = static_cast<int>(idx);
				this->handle_land_fetch_tap(
					rect_center(fl.pip_rect(static_cast<int>(idx), static_cast<int>(colors.size()))));
				return true;
			}
			return false;
		}
		if (StackPickerModalData* pm = this->modals_.top_as<StackPickerModalData>())
		{
			const PagedListVisibleRange range = compute_paged_list_range(pm->ids.size(), picker_items_per_page, pm->list.page);
			if (idx < static_cast<std::size_t>(range.count))
			{
				pm->list.cursor = static_cast<int>(idx);
				pm->list.focus = PagedListFocus::row;
				this->apply_stack_picker_action(PagedListAction{
					PagedListActionKind::row_selected, range.start + idx, 0, pm->list.page,
				});
				return true;
			}
			return false;
		}
		if (StackPopupModalData* sp = this->modals_.top_as<StackPopupModalData>())
		{
			const PagedListVisibleRange range = compute_paged_list_range(this->match_.stack.size(), stack_items_per_page, sp->list.page);
			if (idx < static_cast<std::size_t>(range.count))
			{
				sp->list.cursor = static_cast<int>(idx);
				sp->list.focus = PagedListFocus::row;
				if (this->target_flow_.counter_target_mode() ||
					(!this->is_spectator_mode() && trigger_targets_stack(this->match_, this->human_seat())))
				{
					this->apply_stack_popup_action(PagedListAction{
						PagedListActionKind::row_selected, range.start + idx, 0, sp->list.page,
					});
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				return true;
			}
			return false;
		}
		if (GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>())
		{
			const bool modal_gy = this->target_flow_.graveyard_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_gy = !this->is_spectator_mode() &&
				trigger_targets_graveyard(this->match_, this->human_seat());
			const bool targeting_gy = modal_gy || trigger_gy;
			const bool show_exile = this->zone_viewer_show_exile_ && !targeting_gy;
			const int seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
			const auto& ps = this->match_.players[static_cast<std::size_t>(seat)];
			const auto& zone = show_exile ? ps.exile : ps.graveyard;
			const PagedListVisibleRange range = compute_paged_list_range(zone.size(), gy_items_per_page, gm->list.page);
			if (idx < static_cast<std::size_t>(range.count))
			{
				gm->list.cursor = static_cast<int>(idx);
				gm->list.focus = PagedListFocus::row;
				const std::size_t offset = range.start + idx;
				if (offset >= zone.size()) return false;
				const std::size_t card_idx = zone.size() - 1u - offset;
				// Digit hotkeys in the graveyard/exile modal inspect safely rather than
				// immediately casting flashback without an explicit click/confirm.
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(zone[card_idx], -1, {}, seat == this->human_seat());
				return true;
			}
			return false;
		}
		if (this->ability_picker_perm_id_ >= 0 && this->modals_.empty())
		{
			const PagedListVisibleRange range = compute_paged_list_range(
				this->ability_picker_indices_.size(),
				ability_picker_items_per_page,
				this->ability_picker_list_.page);
			if (idx < static_cast<std::size_t>(range.count))
			{
				this->ability_picker_list_.cursor = static_cast<int>(idx);
				this->ability_picker_list_.focus = PagedListFocus::row;
				this->apply_ability_picker_action(PagedListAction{
					PagedListActionKind::row_selected,
					range.start + idx,
					0,
					this->ability_picker_list_.page,
				});
				return true;
			}
			return false;
		}
		if (SupportModalData* sm = this->modals_.top_as<SupportModalData>())
		{
			const int seat = modal_tab_to_seat(sm->list.owner, this->human_seat());
			const auto ids = this->support_perm_ids_for(seat);
			const PagedListVisibleRange range = compute_paged_list_range(ids.size(), sup_items_per_page, sm->list.page);
			if (idx < static_cast<std::size_t>(range.count))
			{
				sm->list.cursor = static_cast<int>(idx);
				sm->list.focus = PagedListFocus::row;
				this->apply_support_action(PagedListAction{
					PagedListActionKind::row_selected, range.start + idx, sm->list.owner, sm->list.page,
				});
				return true;
			}
			return false;
		}
		if (this->target_flow_.awaiting_sac_perm() || this->human_needs_forced_sacrifice())
		{
			const DuelLayoutRects layout = this->current_layout();
			const auto slots = this->compute_board_slots(this->human_seat(), layout.player_creature_y);
			if (idx < slots.size())
			{
				this->cursor_zone_ = CursorZone::player_board;
				this->cursor_index_ = idx;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return true;
			}
			return false;
		}
		const auto& hand = this->match_.players[this->human_seat_idx()].hand;
		if (this->match_.phase == rules::Phase::mulligan)
		{
			if (idx < hand.size())
			{
				this->modals_.prompt_cursors().mulligan = 2 + static_cast<int>(idx);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return true;
			}
			return false;
		}
		if (this->human_needs_forced_discard())
		{
			return false;
		}
		if (idx < hand.size())
		{
			this->clear_primary_confirm();
			this->cursor_zone_ = CursorZone::hand;
			this->cursor_index_ = idx;
			this->selected_hand_index_ = idx;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return true;
		}
		return false;
	}

	void DuelState::handle_right_click(const labrador::Vector2F& pos)
	{
		if (this->drag_kind_ != DragKind::none)
		{
			this->clear_drag();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (!this->modals_.empty())
		{
			this->close_top_modal();
			return;
		}
		if (this->ability_picker_perm_id_ >= 0)
		{
			this->close_top_modal();
			return;
		}
		if (this->modals_.peek_active())
		{
			this->modals_.set_peek(false, false);
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->mark_view_cache_dirty();
			return;
		}
		if (this->puzzle_mode_ && this->show_puzzle_hint_)
		{
			this->show_puzzle_hint_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (this->target_flow_.state().active && !this->human_needs_trigger_target())
		{
			this->close_top_modal();
			return;
		}
		if (rules::match_over(this->match_) ||
			this->human_needs_scry() ||
			this->human_needs_land_fetch() ||
			this->human_needs_forced_sacrifice() ||
			this->human_needs_forced_discard() ||
			this->human_needs_trigger_target())
		{
			return;
		}
		if (this->inspect_card_at(pos))
		{
			return;
		}
		if (this->primary_confirm_armed_)
		{
			this->clear_primary_confirm();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->mark_view_cache_dirty();
			return;
		}
		if (this->selected_hand_index_.has_value())
		{
			this->selected_hand_index_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->mark_view_cache_dirty();
		}
	}

	void DuelState::handle_long_press(const labrador::Vector2F& pos)
	{
		if (!this->is_spectator_mode())
		{
			const DuelLayoutRects layout = this->current_layout();
			for (const DuelLandBadge& badge : this->compute_land_badges(this->human_seat(), layout))
			{
				if (contains(badge.rect, pos))
				{
					if (badge.is_colorless)
					{
						this->open_support_modal(this->human_seat());
					}
					else
					{
						this->open_land_tap_picker(badge.color);
					}
					return;
				}
			}
		}
		(void)this->inspect_card_at(pos);
	}

	void DuelState::clear_drag() noexcept
	{
		if (this->drag_kind_ == DragKind::none &&
			!this->drag_hover_target_.has_value() &&
			this->drag_hover_attacker_id_ < 0 &&
			this->drag_card_id_.empty() &&
			this->drag_legal_targets_.empty())
		{
			return;
		}
		this->drag_kind_ = DragKind::none;
		this->drag_hand_index_ = 0;
		this->drag_perm_id_ = -1;
		this->drag_card_id_.clear();
		this->drag_origin_ = labrador::Vector2F::zero;
		this->drag_pos_ = labrador::Vector2F::zero;
		this->drag_hover_target_.reset();
		this->drag_hover_attacker_id_ = -1;
		this->drag_legal_targets_.clear();
		this->mark_view_cache_dirty();
	}

	labrador::Vector2F DuelState::board_slot_center_for(int controller, int perm_id) const
	{
		const DuelLayoutRects layout = this->current_layout();
		const float row_y = (controller == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
		for (const BoardSlotItem& slot : this->compute_board_slots(controller, row_y))
		{
			if (contains_id(slot.instance_ids, perm_id))
			{
				return labrador::Vector2F(
					slot.rect.x + slot.rect.width * 0.5f,
					slot.rect.y + slot.rect.height * 0.5f);
			}
		}
		return labrador::Vector2F(logical_width * 0.5f, row_y + 30.0f);
	}

	labrador::Colour DuelState::flight_colour_for_card(const std::string& card_id) const noexcept
	{
		const rules::CardDef* def = this->catalog_.find(card_id);
		if (def == nullptr)
		{
			return this->session_->palette.border;
		}
		return card_accent_colour(*def, this->session_->palette);
	}

	std::string DuelState::flight_label_for_card(const std::string& card_id) const
	{
		const rules::CardDef* def = this->catalog_.find(card_id);
		if (def == nullptr || def->name.empty())
		{
			return "";
		}
		std::string label;
		for (const char ch : def->name)
		{
			if (ch == ' ') continue;
			label.push_back((ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - 'a' + 'A') : ch);
			if (label.size() >= 3) break;
		}
		return label;
	}

	bool DuelState::hand_card_needs_drag_target(std::size_t hand_index) const noexcept
	{
		return this->target_flow_.hand_card_needs_drag_target(
			this->match_, this->catalog_, this->human_seat(), hand_index);
	}

	std::optional<rules::Target> DuelState::hit_test_legal_target(
		const labrador::Vector2F& pos,
		const std::vector<rules::Target>& legal) const
	{
		const DuelLayoutRects layout = this->current_layout();
		const auto opp_hits = this->to_slot_hits(
			this->compute_board_slots(this->opp_seat(), layout.opp_creature_y));
		const auto plr_hits = this->to_slot_hits(
			this->compute_board_slots(this->human_seat(), layout.player_creature_y));
		return DuelTargetFlow::hit_test_legal_target(
			pos, layout, opp_hits, plr_hits, legal, this->human_seat());
	}

	std::optional<rules::Target> DuelState::hit_test_legal_target_cached(
		const labrador::Vector2F& pos,
		const std::vector<rules::Target>& legal) const
	{
		if (!this->view_cache_.valid)
		{
			return this->hit_test_legal_target(pos, legal);
		}
		std::vector<BoardSlotHit> opp_hits;
		opp_hits.reserve(this->view_cache_.opp_slots.size());
		for (const DuelCachedSlotData& data : this->view_cache_.opp_slots)
		{
			opp_hits.push_back(BoardSlotHit{
				data.slot.is_token_stack,
				data.slot.card_id,
				data.slot.instance_ids,
				data.slot.rect,
			});
		}
		std::vector<BoardSlotHit> plr_hits;
		plr_hits.reserve(this->view_cache_.plr_slots.size());
		for (const DuelCachedSlotData& data : this->view_cache_.plr_slots)
		{
			plr_hits.push_back(BoardSlotHit{
				data.slot.is_token_stack,
				data.slot.card_id,
				data.slot.instance_ids,
				data.slot.rect,
			});
		}
		return DuelTargetFlow::hit_test_legal_target(
			pos, this->view_cache_.layout, opp_hits, plr_hits, legal, this->human_seat());
	}

	int DuelState::hit_test_blockable_attacker(
		const labrador::Vector2F& pos,
		int blocker_id) const
	{
		const rules::Permanent* blk = rules::find_permanent(this->match_, blocker_id);
		if (blk == nullptr)
		{
			return -1;
		}
		auto test_slot = [&](const BoardSlotItem& slot) -> int
		{
			if (!contains(slot.rect, pos)) return -1;
			int chosen_atk_id = -1;
			int fewest_blockers = 1000000;
			for (const int atk_id : slot.instance_ids)
			{
				const rules::Permanent* atk = rules::find_permanent(this->match_, atk_id);
				if (atk == nullptr || !rules::can_block(this->match_, *blk, *atk, this->catalog_))
				{
					continue;
				}
				int blk_count = 0;
				for (const auto& b : this->pending_blocks_)
				{
					if (b.attacker_id == atk_id && b.blocker_id != blocker_id) ++blk_count;
				}
				if (blk_count < fewest_blockers)
				{
					fewest_blockers = blk_count;
					chosen_atk_id = atk_id;
				}
			}
			return chosen_atk_id;
		};
		if (this->view_cache_.valid)
		{
			for (const DuelCachedSlotData& data : this->view_cache_.opp_slots)
			{
				const int chosen = test_slot(data.slot);
				if (chosen >= 0) return chosen;
			}
			return -1;
		}
		const DuelLayoutRects layout = this->current_layout();
		for (const BoardSlotItem& slot : this->compute_board_slots(this->opp_seat(), layout.opp_creature_y))
		{
			const int chosen = test_slot(slot);
			if (chosen >= 0) return chosen;
		}
		return -1;
	}

	void DuelState::handle_drag_started(const PointerSnapshot& ptr)
	{
		this->clear_drag();
		if (this->session_->save.tap_only_mode ||
			this->target_flow_.is_busy(this->match_, this->human_seat()))
		{
			return;
		}

		const DuelLayoutRects layout = this->current_layout();

		if (in_duel_hand_band(layout, ptr.press_pos.y))
		{
			const std::vector<CardLayoutItem> hand_layout = this->compute_hand_layout();
			const std::optional<std::size_t> hit_index = this->hit_test_hand_card(hand_layout, ptr.press_pos);
			if (hit_index.has_value())
			{
				for (const CardLayoutItem& item : hand_layout)
				{
					if (item.hand_index == *hit_index)
					{
						this->drag_origin_ = labrador::Vector2F(
							item.rect.x + item.rect.width * 0.5f,
							item.rect.y + item.rect.height * 0.5f);
						break;
					}
				}
			}
			if (hit_index.has_value() &&
				*hit_index < this->match_.players[this->human_seat_idx()].hand.size())
			{
				this->drag_kind_ = DragKind::hand_card;
				this->drag_hand_index_ = *hit_index;
				this->drag_card_id_ = this->match_.players[this->human_seat_idx()].hand[*hit_index];
				this->drag_pos_ = ptr.pos;
				this->drag_legal_targets_.clear();
				if (this->hand_card_needs_drag_target(*hit_index))
				{
					this->drag_legal_targets_ = this->target_flow_.legal_targets(
						this->match_, this->catalog_, this->human_seat(), *hit_index);
				}
				this->selected_hand_index_ = *hit_index;
				this->mark_view_cache_dirty();
				this->handle_drag_move(ptr);
			}
			return;
		}

		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			for (const BoardSlotItem& slot : this->compute_board_slots(this->human_seat(), layout.player_creature_y))
			{
				if (!contains(slot.rect, ptr.press_pos) || slot.instance_ids.empty()) continue;
				int chosen_id = -1;
				if (slot.is_token_stack)
				{
					const auto eligible = this->eligible_stack_attackers(slot.card_id);
					if (!eligible.empty()) chosen_id = eligible.front();
				}
				else
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, slot.instance_ids.front());
					if (p != nullptr && rules::can_attack(this->match_, *p, this->catalog_)) chosen_id = p->instance_id;
				}
				if (chosen_id >= 0)
				{
					this->drag_kind_ = DragKind::attacker;
					this->drag_perm_id_ = chosen_id;
					this->drag_card_id_ = slot.card_id;
					this->drag_origin_ = labrador::Vector2F(
						slot.rect.x + slot.rect.width * 0.5f, slot.rect.y + 4.0f);
					this->drag_pos_ = ptr.pos;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					this->mark_view_cache_dirty();
				}
				return;
			}
		}

		if (rules::needs_blocker_declaration(this->match_) &&
			(1 - this->match_.active_player) == this->human_seat())
		{
			auto is_assigned = [this](int id) noexcept
			{
				for (const auto& b : this->pending_blocks_)
				{
					if (b.blocker_id == id) return true;
				}
				return false;
			};
			for (const BoardSlotItem& slot : this->compute_board_slots(this->human_seat(), layout.player_creature_y))
			{
				if (!contains(slot.rect, ptr.press_pos) || slot.instance_ids.empty()) continue;
				int chosen_id = -1;
				if (slot.is_token_stack)
				{
					for (const int id : slot.instance_ids)
					{
						const rules::Permanent* p = rules::find_permanent(this->match_, id);
						if (p != nullptr && !p->tapped && !is_assigned(id)) { chosen_id = id; break; }
					}
					if (chosen_id < 0)
					{
						for (const int id : slot.instance_ids)
						{
							const rules::Permanent* p = rules::find_permanent(this->match_, id);
							if (p != nullptr && !p->tapped) { chosen_id = id; break; }
						}
					}
				}
				else
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, slot.instance_ids.front());
					if (p != nullptr && !p->tapped) chosen_id = p->instance_id;
				}
				if (chosen_id >= 0)
				{
					this->drag_kind_ = DragKind::blocker;
					this->drag_perm_id_ = chosen_id;
					this->drag_card_id_ = slot.card_id;
					this->drag_origin_ = labrador::Vector2F(
						slot.rect.x + slot.rect.width * 0.5f, slot.rect.y + 4.0f);
					this->drag_pos_ = ptr.pos;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					this->handle_drag_move(ptr);
				}
				return;
			}
		}
	}

	void DuelState::handle_drag_move(const PointerSnapshot& ptr)
	{
		this->drag_pos_ = ptr.pos;
		const std::optional<rules::Target> prev_target = this->drag_hover_target_;
		const int prev_attacker = this->drag_hover_attacker_id_;
		this->drag_hover_target_.reset();
		this->drag_hover_attacker_id_ = -1;

		if (this->drag_kind_ == DragKind::hand_card)
		{
			if (!this->drag_legal_targets_.empty())
			{
				this->drag_hover_target_ =
					this->hit_test_legal_target_cached(ptr.pos, this->drag_legal_targets_);
			}
		}
		else if (this->drag_kind_ == DragKind::blocker)
		{
			this->drag_hover_attacker_id_ =
				this->hit_test_blockable_attacker(ptr.pos, this->drag_perm_id_);
		}
		if (this->drag_hover_target_ != prev_target ||
			this->drag_hover_attacker_id_ != prev_attacker)
		{
			this->mark_view_cache_dirty();
		}
	}

	void DuelState::handle_drag_released(const PointerSnapshot& ptr)
	{
		const DragKind kind = this->drag_kind_;
		const std::size_t hand_idx = this->drag_hand_index_;
		const int perm_id = this->drag_perm_id_;
		const std::string card_id = this->drag_card_id_;
		this->clear_drag();

		const DuelLayoutRects layout = this->current_layout();
		const bool over_hand = in_duel_hand_band(layout, ptr.pos.y);

		if (kind == DragKind::hand_card)
		{
			const auto& hand = this->match_.players[this->human_seat_idx()].hand;
			if (hand_idx >= hand.size() || over_hand) return;
			const rules::CardDef* def = this->catalog_.find(hand[hand_idx]);
			if (def == nullptr) return;
			if (this->hand_card_needs_drag_target(hand_idx))
			{
				const std::vector<rules::Target> legal = this->target_flow_.legal_targets(
					this->match_, this->catalog_, this->human_seat(), hand_idx);
				const std::optional<rules::Target> target = this->hit_test_legal_target(ptr.pos, legal);
				if (!target.has_value() || !contains_target(legal, *target))
				{
					this->session_->audio.play_sfx(SfxId::ui_back, 0.5f);
					return;
				}
				this->clear_primary_confirm();
				const TargetFlowResult start = this->target_flow_.begin_cast_from_hand(
					this->match_, this->catalog_, this->human_seat(), hand_idx);
				if (start.status != TargetFlowStatus::advanced || !this->target_flow_.awaiting_target())
				{
					this->apply_target_flow_result(start);
					return;
				}
				this->dispatch_target_tap(ptr.pos);
				return;
			}
			if (ptr.pos.y < layout.hand_area.y)
			{
				this->try_play_or_begin_targeting(hand_idx);
			}
			return;
		}

		if (kind == DragKind::attacker)
		{
			if (!rules::needs_attacker_declaration(this->match_) ||
				this->match_.active_player != this->human_seat() ||
				ptr.pos.y >= layout.drag_attack_threshold_y)
			{
				return;
			}
			const auto eligible = this->eligible_stack_attackers(card_id);
			if (eligible.size() > 1)
			{
				this->clear_primary_confirm();
				this->selected_attacker_stack_card_id_ = card_id;
				this->adjust_attacker_stack(card_id, 1, false);
				this->checkpoint_resume_state();
				return;
			}
			auto it = std::find(this->pending_attackers_.begin(), this->pending_attackers_.end(), perm_id);
			if (it != this->pending_attackers_.end())
			{
				this->clear_primary_confirm();
				this->pending_attackers_.erase(it);
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else
			{
				const rules::Permanent* p = rules::find_permanent(this->match_, perm_id);
				if (p != nullptr && rules::can_attack(this->match_, *p, this->catalog_))
				{
					this->clear_primary_confirm();
					this->pending_attackers_.push_back(perm_id);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
			}
			this->checkpoint_resume_state();
			this->mark_view_cache_dirty();
			return;
		}

		if (kind == DragKind::blocker)
		{
			if (!rules::needs_blocker_declaration(this->match_) ||
				(1 - this->match_.active_player) != this->human_seat())
			{
				return;
			}
			const int chosen_atk = this->hit_test_blockable_attacker(ptr.pos, perm_id);
			if (chosen_atk < 0) return;
			this->clear_primary_confirm();
			this->pending_blocks_.erase(
				std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
					[perm_id](const rules::BlockAssignment& b) { return b.blocker_id == perm_id; }),
				this->pending_blocks_.end());
			this->pending_blocks_.push_back(rules::BlockAssignment{ perm_id, chosen_atk });
			this->selected_blocker_id_ = -1;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Block assigned");
			this->checkpoint_resume_state();
			this->mark_view_cache_dirty();
		}
	}

	void DuelState::handle_mulligan_tap(const labrador::Vector2F& pos)
	{
		if (contains(this->current_layout().menu_btn_rect, pos))
		{
			this->modals_.open_menu();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return;
		}

		auto& p0 = this->match_.players[this->human_seat_idx()];
		const MulliganOverlayLayout ml =
			compute_mulligan_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		if (!p0.mulligan_kept)
		{
			if (contains(ml.keep_btn, pos))
			{
				rules::keep_hand(this->match_, this->human_seat());
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(p0.bottom_cards_needed > 0
					? "Bottom " + std::to_string(p0.bottom_cards_needed) + " card(s)"
					: "Waiting for opponent...");
				this->checkpoint_resume_state();
				this->mark_view_cache_dirty();
				return;
			}
			if (contains(ml.redraw_btn, pos))
			{
				if (rules::mulligan_hand(this->match_, this->human_seat()))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast("Mulligan #" + std::to_string(p0.mulligans_taken));
					this->checkpoint_resume_state();
					this->mark_view_cache_dirty();
				}
				return;
			}
		}

		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			if (contains(ml.card_rect(i, p0.hand.size()), pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				if (p0.mulligan_kept && p0.bottom_cards_needed > 0)
				{
					rules::put_hand_card_on_bottom(this->match_, this->human_seat(), i);
					if (p0.bottom_cards_needed > 0)
					{
						this->show_toast("Bottom " + std::to_string(p0.bottom_cards_needed) + " more");
					}
					else
					{
						this->show_toast("Hand ready!");
					}
					this->checkpoint_resume_state();
					this->mark_view_cache_dirty();
				}
				else
				{
					this->open_inspector(p0.hand[i]);
				}
				return;
			}
		}
	}

	void DuelState::apply_stack_popup_action(const PagedListAction& action)
	{
		switch (action.kind)
		{
		case PagedListActionKind::closed:
			this->modals_.close_kind(DuelModalKind::stack_popup);
			if (this->target_flow_.counter_target_mode())
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Counter cancelled"));
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			break;
		case PagedListActionKind::page_changed:
		case PagedListActionKind::cursor_moved:
			this->session_->audio.play_sfx(SfxId::ui_tap);
			break;
		case PagedListActionKind::row_inspect:
			if (action.item_index < this->match_.stack.size())
			{
				const std::size_t idx = this->match_.stack.size() - 1u - action.item_index;
				const rules::StackItem& item = this->match_.stack[idx];
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					item.card_id, item.source_permanent_id, {},
					item.controller == this->human_seat());
			}
			break;
		case PagedListActionKind::row_selected:
		{
			const bool modal_counter_target =
				this->target_flow_.counter_target_mode() && this->target_flow_.awaiting_target();
			const bool trigger_stack_target =
				!this->is_spectator_mode() && trigger_targets_stack(this->match_, this->human_seat());
			if (modal_counter_target || trigger_stack_target)
			{
				if (action.item_index < this->match_.stack.size())
				{
					const std::size_t idx = this->match_.stack.size() - 1u - action.item_index;
					const rules::StackItem& item = this->match_.stack[idx];
					const rules::Target tgt{ rules::TargetKind::stack_item, item.stack_id };
					if (trigger_stack_target)
					{
						const auto legal = this->target_flow_.legal_targets(
							this->match_, this->catalog_, this->human_seat());
						if (!contains_target(legal, tgt))
						{
							this->session_->audio.play_sfx(SfxId::ui_back);
							this->show_toast(item.kind != rules::StackItemKind::spell
								? "Can only counter spells"
								: "Not a legal target");
							return;
						}
					}
					else if (item.kind != rules::StackItemKind::spell)
					{
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast("Can only counter spells");
						return;
					}
					this->dispatch_target_choice(tgt);
				}
			}
			else
			{
				this->modals_.close_kind(DuelModalKind::stack_popup);
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			break;
		}
		case PagedListActionKind::none:
		case PagedListActionKind::tab_changed:
			break;
		}
	}

	void DuelState::apply_stack_picker_action(const PagedListAction& action)
	{
		StackPickerModalData* pm = this->modals_.top_as<StackPickerModalData>();
		switch (action.kind)
		{
		case PagedListActionKind::closed:
			this->pending_land_tap_color_.reset();
			this->close_stack_picker();
			this->session_->audio.play_sfx(SfxId::ui_back);
			break;
		case PagedListActionKind::page_changed:
		case PagedListActionKind::cursor_moved:
			this->session_->audio.play_sfx(SfxId::ui_tap);
			break;
		case PagedListActionKind::row_inspect:
			if (pm != nullptr && action.item_index < pm->ids.size())
			{
				const int pid = pm->ids[action.item_index];
				if (const rules::Permanent* p = rules::find_permanent(this->match_, pid))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, pid);
				}
			}
			break;
		case PagedListActionKind::row_selected:
			if (pm != nullptr && action.item_index < pm->ids.size())
			{
				const int chosen_id = pm->ids[action.item_index];
				const StackPickerMode mode = pm->mode;
				const std::optional<rules::ManaColor> tap_color = this->pending_land_tap_color_;
				this->pending_land_tap_color_.reset();
				this->close_stack_picker();
				if (this->is_spectator_mode())
				{
					return;
				}
				if (mode == StackPickerMode::land_tap && tap_color.has_value())
				{
					const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
					if (rules::tap_land_for_mana(this->match_, this->catalog_, this->human_seat(), chosen_id, *tap_color))
					{
						this->record_puzzle_action_snapshot(pre_state);
						this->session_->audio.play_sfx(SfxId::land_tap);
						this->show_toast(std::string("Floated +") + rules::to_char(*tap_color));
						this->checkpoint_resume_state();
						this->mark_view_cache_dirty();
					}
					else
					{
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast("Can't tap that land");
					}
					return;
				}
				if (mode == StackPickerMode::sacrifice_target && this->target_flow_.awaiting_sac_perm())
				{
					const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
					const TargetFlowResult res = this->target_flow_.select_additional_cost_sac(
						this->match_, this->catalog_, this->human_seat(), chosen_id);
					if (is_committed_target_flow_status(res.status))
					{
						this->record_puzzle_action_snapshot(pre_state);
					}
					this->apply_target_flow_result(res);
					return;
				}
				this->dispatch_target_choice(rules::Target{ rules::TargetKind::permanent, chosen_id });
			}
			break;
		case PagedListActionKind::none:
		case PagedListActionKind::tab_changed:
			break;
		}
	}

	void DuelState::apply_ability_picker_action(const PagedListAction& action)
	{
		switch (action.kind)
		{
		case PagedListActionKind::closed:
			this->close_ability_picker();
			this->session_->audio.play_sfx(SfxId::ui_back);
			break;
		case PagedListActionKind::page_changed:
		case PagedListActionKind::cursor_moved:
			this->session_->audio.play_sfx(SfxId::ui_tap);
			break;
		case PagedListActionKind::row_inspect:
			if (const rules::Permanent* p = rules::find_permanent(this->match_, this->ability_picker_perm_id_))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(p->card_id, this->ability_picker_perm_id_);
			}
			break;
		case PagedListActionKind::row_selected:
			if (action.item_index < this->ability_picker_indices_.size())
			{
				const int perm_id = this->ability_picker_perm_id_;
				const std::size_t ab_idx = this->ability_picker_indices_[action.item_index];
				this->close_ability_picker();
				if (!this->is_spectator_mode())
				{
					(void)this->try_activate_human_ability(perm_id, ab_idx);
				}
			}
			break;
		case PagedListActionKind::none:
		case PagedListActionKind::tab_changed:
			break;
		}
	}

	void DuelState::handle_ability_picker_tap(const labrador::Vector2F& pos)
	{
		if (this->ability_picker_perm_id_ < 0)
		{
			return;
		}
		const rules::Permanent* p = rules::find_permanent(this->match_, this->ability_picker_perm_id_);
		const rules::CardDef* def = (p != nullptr) ? this->catalog_.find(p->card_id) : nullptr;
		if (p == nullptr || def == nullptr)
		{
			this->close_ability_picker();
			return;
		}
		const OwnedPagedSpec owned = build_ability_picker_spec(
			def->name,
			this->ability_picker_indices_.size(),
			this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale);
		const PagedListAction action = handle_paged_list_tap(
			owned.view_spec(), this->ability_picker_list_, pos);
		this->apply_ability_picker_action(action);
	}

	void DuelState::apply_graveyard_action(const PagedListAction& action)
	{
		GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>();
		const bool modal_gy_target = this->target_flow_.graveyard_target_mode() &&
			this->target_flow_.awaiting_target();
		const bool trigger_gy_target = !this->is_spectator_mode() &&
			trigger_targets_graveyard(this->match_, this->human_seat());
		const bool targeting_gy = modal_gy_target || trigger_gy_target;
		switch (action.kind)
		{
		case PagedListActionKind::closed:
			this->zone_viewer_show_exile_ = false;
			this->modals_.close_kind(DuelModalKind::graveyard);
			if (modal_gy_target)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			break;
		case PagedListActionKind::tab_changed:
		case PagedListActionKind::page_changed:
		case PagedListActionKind::cursor_moved:
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			break;
		case PagedListActionKind::row_inspect:
			if (gm != nullptr)
			{
				const int seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
				const auto& ps = this->match_.players[static_cast<std::size_t>(seat)];
				const auto& zone = (this->zone_viewer_show_exile_ && !targeting_gy) ? ps.exile : ps.graveyard;
				if (action.item_index < zone.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(
						zone[zone.size() - 1u - action.item_index], -1, {},
						seat == this->human_seat());
				}
			}
			break;
		case PagedListActionKind::row_selected:
			if (gm != nullptr)
			{
				const int seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
				const auto& ps = this->match_.players[static_cast<std::size_t>(seat)];
				if (this->zone_viewer_show_exile_ && !targeting_gy)
				{
					if (action.item_index < ps.exile.size())
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->open_inspector(
							ps.exile[ps.exile.size() - 1u - action.item_index], -1, {},
							seat == this->human_seat());
					}
					return;
				}
				const auto& gy = ps.graveyard;
				if (action.item_index < gy.size())
				{
					const std::size_t card_idx = gy.size() - 1u - action.item_index;
					if (targeting_gy && !this->is_spectator_mode())
					{
						if (card_idx < ps.graveyard_ids.size())
						{
							const rules::Target tgt{ rules::TargetKind::graveyard_card, ps.graveyard_ids[card_idx] };
							const auto legal = this->target_flow_.legal_targets(
								this->match_, this->catalog_, this->human_seat());
							if (contains_target(legal, tgt))
							{
								this->zone_viewer_show_exile_ = false;
								this->modals_.close_kind(DuelModalKind::graveyard);
								this->dispatch_target_choice(tgt);
								return;
							}
						}
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast("Not a legal target");
						return;
					}
					if (!this->is_spectator_mode() &&
						seat == this->human_seat() &&
						rules::can_cast_flashback(this->match_, this->catalog_, this->human_seat(), card_idx))
					{
						const rules::MatchState pre_state = this->puzzle_mode_ ? this->match_ : rules::MatchState{};
						const TargetFlowResult res = this->target_flow_.begin_flashback_from_graveyard(
							this->match_, this->catalog_, this->human_seat(), card_idx);
						if (is_committed_target_flow_status(res.status))
						{
							this->record_puzzle_action_snapshot(pre_state);
						}
						this->apply_target_flow_result(res);
						return;
					}
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(gy[card_idx], -1, {}, seat == this->human_seat());
				}
			}
			break;
		case PagedListActionKind::none:
			break;
		}
	}

	void DuelState::apply_support_action(const PagedListAction& action)
	{
		SupportModalData* sm = this->modals_.top_as<SupportModalData>();
		const bool modal_sup_target = this->target_flow_.support_target_mode() &&
			this->target_flow_.awaiting_target();
		const bool trigger_sup_target = !this->is_spectator_mode() &&
			trigger_targets_support(this->match_, this->human_seat());
		const bool targeting_sup = modal_sup_target || trigger_sup_target;
		const bool cancel_on_close =
			(modal_sup_target && this->target_flow_.support_only_target_mode());
		switch (action.kind)
		{
		case PagedListActionKind::closed:
			this->modals_.close_kind(DuelModalKind::support);
			if (cancel_on_close)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			break;
		case PagedListActionKind::tab_changed:
		case PagedListActionKind::page_changed:
		case PagedListActionKind::cursor_moved:
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			break;
		case PagedListActionKind::row_inspect:
			if (sm != nullptr)
			{
				const int owner_seat = modal_tab_to_seat(sm->list.owner, this->human_seat());
				const auto ids = this->support_perm_ids_for(owner_seat);
				if (action.item_index < ids.size())
				{
					const int pid = ids[action.item_index];
					if (const rules::Permanent* p = rules::find_permanent(this->match_, pid))
					{
						std::string stack_summary;
						const auto& cached_rows = (owner_seat == this->opp_seat())
							? this->view_cache_.opp_support_rows
							: this->view_cache_.player_support_rows;
						if (action.item_index < cached_rows.size() &&
							cached_rows[action.item_index].is_token_stack &&
							cached_rows[action.item_index].instance_ids.size() > 1u)
						{
							const auto& crow = cached_rows[action.item_index];
							stack_summary = "x" + std::to_string(crow.instance_ids.size()) +
								" | " + std::to_string(crow.ready_count) + " rdy";
							if (crow.tapped_count > 0)
							{
								stack_summary += " | " + std::to_string(crow.tapped_count) + " tap";
							}
						}
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->open_inspector(p->card_id, pid, std::move(stack_summary));
					}
				}
			}
			break;
		case PagedListActionKind::row_selected:
			if (sm != nullptr)
			{
				const int owner = modal_tab_to_seat(sm->list.owner, this->human_seat());
				const auto ids = this->support_perm_ids_for(owner);
				if (action.item_index >= ids.size()) return;
				const int perm_id = ids[action.item_index];
				if (targeting_sup && !this->is_spectator_mode())
				{
					const rules::Target tgt{ rules::TargetKind::permanent, perm_id };
					const auto legal = this->target_flow_.legal_targets(
						this->match_, this->catalog_, this->human_seat());
					if (contains_target(legal, tgt))
					{
						if (this->needs_self_target_confirm(tgt))
						{
							const bool already_armed =
								this->self_target_confirm_armed_ &&
								this->self_target_confirm_timer_ > 0.0f &&
								this->self_target_confirm_target_ == tgt;
							if (!already_armed)
							{
								this->self_target_confirm_armed_ = true;
								this->self_target_confirm_timer_ = primary_confirm_duration;
								this->self_target_confirm_debounce_timer_ = primary_confirm_debounce_duration;
								this->self_target_confirm_target_ = tgt;
								this->session_->audio.play_sfx(SfxId::ui_tap);
								this->show_toast("Own support! Tap again to confirm", 2.6f);
								return;
							}
							if (this->self_target_confirm_debounce_timer_ > 0.0f)
							{
								return;
							}
						}
						this->modals_.close_kind(DuelModalKind::support);
						this->dispatch_target_choice(tgt);
						return;
					}
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Not a legal target");
					return;
				}
				const rules::Permanent* perm = rules::find_permanent(this->match_, perm_id);
				const rules::CardDef* def = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
				if (perm == nullptr || def == nullptr) return;
				if (owner == this->human_seat() && !this->is_spectator_mode())
				{
					if (this->activate_or_pick_ability(perm_id))
					{
						return;
					}
					if (def->type == rules::CardType::artifact && def->is_equipment)
					{
						const TargetFlowResult equip_res = this->target_flow_.begin_equip(
							this->match_, this->catalog_, this->human_seat(), perm_id);
						if (equip_res.status == TargetFlowStatus::advanced)
						{
							this->apply_target_flow_result(equip_res);
							return;
						}
					}
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(perm->card_id, perm_id);
			}
			break;
		case PagedListActionKind::none:
			break;
		}
	}

	void DuelState::apply_log_action(const PagedListAction& action)
	{
		switch (action.kind)
		{
		case PagedListActionKind::closed:
			this->modals_.close_kind(DuelModalKind::log);
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->mark_view_cache_dirty();
			break;
		case PagedListActionKind::page_changed:
		case PagedListActionKind::cursor_moved:
			this->session_->audio.play_sfx(SfxId::ui_tap);
			break;
		case PagedListActionKind::none:
		case PagedListActionKind::row_selected:
		case PagedListActionKind::row_inspect:
		case PagedListActionKind::tab_changed:
			break;
		}
	}

	void DuelState::handle_stack_popup_tap(const labrador::Vector2F& pos)
	{
		StackPopupModalData* sp = this->modals_.top_as<StackPopupModalData>();
		if (sp == nullptr) return;
		const bool trigger_stack = !this->is_spectator_mode() &&
			trigger_targets_stack(this->match_, this->human_seat());
		const OwnedPagedSpec owned = build_stack_spec(
			this->match_.stack.size(),
			this->target_flow_.counter_target_mode() || trigger_stack,
			this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale,
			trigger_stack && !this->target_flow_.counter_target_mode());
		const PagedListAction action = handle_paged_list_tap(owned.view_spec(), sp->list, pos);
		this->apply_stack_popup_action(action);
	}

	void DuelState::handle_stack_picker_tap(const labrador::Vector2F& pos)
	{
		StackPickerModalData* pm = this->modals_.top_as<StackPickerModalData>();
		if (pm == nullptr) return;
		const OwnedPagedSpec owned = build_picker_spec(
			*pm, this->catalog_,
			this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale);
		const PagedListAction action = handle_paged_list_tap(owned.view_spec(), pm->list, pos);
		this->apply_stack_picker_action(action);
	}

	void DuelState::handle_graveyard_tap(const labrador::Vector2F& pos)
	{
		GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>();
		if (gm == nullptr) return;
		const bool modal_gy = this->target_flow_.graveyard_target_mode() &&
			this->target_flow_.awaiting_target();
		const bool trigger_gy = !this->is_spectator_mode() &&
			trigger_targets_graveyard(this->match_, this->human_seat());
		const bool targeting_gy = modal_gy || trigger_gy;
		const bool show_exile = this->zone_viewer_show_exile_ && !targeting_gy;
		const std::size_t you_n = show_exile
			? this->match_.players[this->human_seat_idx()].exile.size()
			: this->match_.players[this->human_seat_idx()].graveyard.size();
		const std::size_t opp_n = show_exile
			? this->match_.players[this->opp_seat_idx()].exile.size()
			: this->match_.players[this->opp_seat_idx()].graveyard.size();
		const OwnedPagedSpec owned = build_graveyard_spec(
			you_n, opp_n, gm->list.owner,
			this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale,
			show_exile, targeting_gy, trigger_gy && !modal_gy);
		const PagedListModalSpec spec = owned.view_spec();
		if (!targeting_gy)
		{
			const PagedListModalLayout ll = compute_paged_list_layout(spec);
			if (contains(zone_viewer_toggle_rect(ll), pos))
			{
				this->zone_viewer_show_exile_ = !this->zone_viewer_show_exile_;
				gm->list.page = 0;
				gm->list.cursor = 0;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
				return;
			}
		}
		const PagedListAction action = handle_paged_list_tap(spec, gm->list, pos);
		this->apply_graveyard_action(action);
	}

	void DuelState::handle_support_tap(const labrador::Vector2F& pos)
	{
		SupportModalData* sm = this->modals_.top_as<SupportModalData>();
		if (sm == nullptr) return;
		const bool modal_sup = this->target_flow_.support_target_mode() &&
			this->target_flow_.awaiting_target();
		const bool trigger_sup = !this->is_spectator_mode() &&
			trigger_targets_support(this->match_, this->human_seat());
		const bool targeting_sup = modal_sup || trigger_sup;
		const bool support_only = modal_sup
			? this->target_flow_.support_only_target_mode()
			: trigger_targets_only_support(this->match_, this->human_seat());
		const bool is_destroy_sup = targeting_sup &&
			is_destroy_support_targeting(
				this->target_flow_, this->match_, this->catalog_,
				this->human_seat(), this->is_spectator_mode());
		const std::size_t you_n = this->support_perm_ids_for(this->human_seat()).size();
		const std::size_t opp_n = this->support_perm_ids_for(this->opp_seat()).size();
		const OwnedPagedSpec owned = build_support_spec(
			you_n, opp_n, sm->list.owner,
			this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale,
			targeting_sup, trigger_sup && !modal_sup, support_only, is_destroy_sup);
		const PagedListAction action = handle_paged_list_tap(owned.view_spec(), sm->list, pos);
		this->apply_support_action(action);
	}

	void DuelState::handle_log_tap(const labrador::Vector2F& pos)
	{
		LogModalData* lm = this->modals_.top_as<LogModalData>();
		if (lm == nullptr) return;
		const OwnedPagedSpec owned = build_log_spec(
			this->match_.action_log.size(),
			this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale);
		const PagedListAction action = handle_paged_list_tap(owned.view_spec(), lm->list, pos);
		this->apply_log_action(action);
	}

	void DuelState::handle_modal_wheel(float wheel_delta)
	{
		if (std::abs(wheel_delta) <= 0.001f)
		{
			return;
		}
		if (this->modals_.top_kind() == DuelModalKind::inspector)
		{
			this->inspector_scroll_ += (wheel_delta > 0.0f) ? -18.0f : 18.0f;
			this->clamp_inspector_scroll();
			return;
		}
		if (this->ability_picker_perm_id_ >= 0 && this->modals_.empty())
		{
			const rules::Permanent* p = rules::find_permanent(this->match_, this->ability_picker_perm_id_);
			const rules::CardDef* def = (p != nullptr) ? this->catalog_.find(p->card_id) : nullptr;
			const std::string_view card_name = (def != nullptr) ? std::string_view(def->name) : std::string_view{};
			const OwnedPagedSpec owned = build_ability_picker_spec(
				card_name,
				this->ability_picker_indices_.size(),
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale);
			if (handle_paged_list_wheel(owned.view_spec(), this->ability_picker_list_, wheel_delta))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			return;
		}
		if (RulesHelpModalData* hm = this->modals_.top_as<RulesHelpModalData>())
		{
			if (handle_rules_help_wheel(*hm, wheel_delta, this->active_mode_row_count()))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
			}
			return;
		}
		if (StackPopupModalData* sp = this->modals_.top_as<StackPopupModalData>())
		{
			const bool trigger_stack = !this->is_spectator_mode() &&
				trigger_targets_stack(this->match_, this->human_seat());
			const OwnedPagedSpec owned = build_stack_spec(
				this->match_.stack.size(),
				this->target_flow_.counter_target_mode() || trigger_stack,
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale,
				trigger_stack && !this->target_flow_.counter_target_mode());
			if (handle_paged_list_wheel(owned.view_spec(), sp->list, wheel_delta))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
		}
		else if (StackPickerModalData* pm = this->modals_.top_as<StackPickerModalData>())
		{
			const OwnedPagedSpec owned = build_picker_spec(
				*pm, this->catalog_,
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale);
			if (handle_paged_list_wheel(owned.view_spec(), pm->list, wheel_delta))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
		}
		else if (GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>())
		{
			const bool modal_gy = this->target_flow_.graveyard_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_gy = !this->is_spectator_mode() &&
				trigger_targets_graveyard(this->match_, this->human_seat());
			const bool targeting_gy = modal_gy || trigger_gy;
			const bool show_exile = this->zone_viewer_show_exile_ && !targeting_gy;
			const std::size_t you_n = show_exile
				? this->match_.players[this->human_seat_idx()].exile.size()
				: this->match_.players[this->human_seat_idx()].graveyard.size();
			const std::size_t opp_n = show_exile
				? this->match_.players[this->opp_seat_idx()].exile.size()
				: this->match_.players[this->opp_seat_idx()].graveyard.size();
			const OwnedPagedSpec owned = build_graveyard_spec(
				you_n, opp_n, gm->list.owner,
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale,
				show_exile, targeting_gy, trigger_gy && !modal_gy);
			if (handle_paged_list_wheel(owned.view_spec(), gm->list, wheel_delta))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
		}
		else if (SupportModalData* sm = this->modals_.top_as<SupportModalData>())
		{
			const bool modal_sup = this->target_flow_.support_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_sup = !this->is_spectator_mode() &&
				trigger_targets_support(this->match_, this->human_seat());
			const bool targeting_sup = modal_sup || trigger_sup;
			const bool support_only = modal_sup
				? this->target_flow_.support_only_target_mode()
				: trigger_targets_only_support(this->match_, this->human_seat());
			const bool is_destroy_sup = targeting_sup &&
				is_destroy_support_targeting(
					this->target_flow_, this->match_, this->catalog_,
					this->human_seat(), this->is_spectator_mode());
			const std::size_t you_n = this->support_perm_ids_for(this->human_seat()).size();
			const std::size_t opp_n = this->support_perm_ids_for(this->opp_seat()).size();
			const OwnedPagedSpec owned = build_support_spec(
				you_n, opp_n, sm->list.owner,
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale,
				targeting_sup, trigger_sup && !modal_sup, support_only, is_destroy_sup);
			if (handle_paged_list_wheel(owned.view_spec(), sm->list, wheel_delta))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
			}
		}
		else if (LogModalData* lm = this->modals_.top_as<LogModalData>())
		{
			const OwnedPagedSpec owned = build_log_spec(
				this->match_.action_log.size(),
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale);
			if (handle_paged_list_wheel(owned.view_spec(), lm->list, wheel_delta))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
		}
	}

	void DuelState::handle_menu_tap(const labrador::Vector2F& pos)
	{
		MenuModalData* menu = this->modals_.top_as<MenuModalData>();
		if (menu == nullptr) return;
		const MenuOverlayLayout ml =
			compute_menu_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		const MenuConfirmLayout cl =
			compute_menu_confirm_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		if (menu->confirm_action != MenuConfirmAction::none)
		{
			if (contains(cl.yes_btn, pos))
			{
				const MenuConfirmAction action = menu->confirm_action;
				menu->confirm_action = MenuConfirmAction::none;
				menu->confirm_cursor = 1;
				this->clear_drag();
				this->session_->stop_rumble();
				if (action == MenuConfirmAction::puzzle_reset)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->modals_.close_kind(DuelModalKind::menu);
					this->start_match(this->seed_);
				}
				else if (action == MenuConfirmAction::restart)
				{
					if (!this->exit_or_push_queued_ && !this->is_bracket_or_limited_mode())
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						++this->seed_;
						this->start_match(this->seed_);
					}
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->modals_.close_kind(DuelModalKind::menu);
					this->match_conceded_ = true;
					this->match_.winner = this->opp_seat();
					this->check_match_finished();
				}
				this->mark_view_cache_dirty();
				return;
			}
			if (contains(cl.cancel_btn, pos) || !contains(cl.frame, pos))
			{
				const bool was_puzzle_reset = (menu->confirm_action == MenuConfirmAction::puzzle_reset);
				menu->confirm_action = MenuConfirmAction::none;
				menu->confirm_cursor = 1;
				if (was_puzzle_reset)
				{
					this->modals_.close_kind(DuelModalKind::menu);
				}
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			return;
		}
		if (contains(ml.buttons[0], pos))
		{
			this->modals_.close_kind(DuelModalKind::menu);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return;
		}
		if (contains(ml.buttons[1], pos))
		{
			if (this->exit_or_push_queued_)
			{
				return;
			}
			this->exit_or_push_queued_ = true;
			this->clear_drag();
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<SettingsState>(
				this->session_, false, std::function<void()>{}, false));
			return;
		}
		if (contains(ml.buttons[2], pos))
		{
			if (this->is_bracket_or_limited_mode())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			menu->confirm_action = this->puzzle_mode_
				? MenuConfirmAction::puzzle_reset
				: MenuConfirmAction::restart;
			menu->confirm_cursor = 1;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			return;
		}
		if (contains(ml.buttons[3], pos))
		{
			if (this->is_spectator_mode())
			{
				this->modals_.close_kind(DuelModalKind::menu);
				this->leave_to_club_hall();
				return;
			}
			menu->confirm_action = MenuConfirmAction::concede;
			menu->confirm_cursor = 1;
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->mark_view_cache_dirty();
		}
	}

	void DuelState::handle_result_tap(const labrador::Vector2F& pos)
	{
		if (this->exit_or_push_queued_)
		{
			return;
		}
		const ResultOverlayLayout rl =
			compute_result_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
		if (this->skirmish_mode_)
		{
			if (contains(rl.retry_seed_btn, pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->start_match(this->seed_);
				return;
			}
			if (contains(rl.new_seed_btn, pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				const std::uint64_t next_seed = this->session_->next_rng_seed();
				this->seed_ = (next_seed == this->seed_) ? (this->seed_ + 1u) : next_seed;
				this->start_match(this->seed_);
				return;
			}
			if (contains(rl.solo_exit_btn, pos))
			{
				this->leave_to_club_hall();
			}
			return;
		}
		if (this->has_next_puzzle_result_action() && contains(rl.next_puzzle_btn, pos))
		{
			this->advance_to_next_puzzle_or_lesson();
			return;
		}
		if (!this->is_result_rematch_disabled() && contains(rl.rematch_btn, pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			++this->seed_;
			this->start_match(this->seed_);
			return;
		}
		if (contains(this->result_exit_btn_rect(), pos))
		{
			this->leave_to_club_hall();
		}
	}

	void DuelState::sync_wrapped_log_cache(const labrador::RenderResources& resources)
	{
		const float cam_scale = this->camera_.scale;
		const bool large_txt = large_text_mode();
		const auto& entries = this->match_.action_log;
		auto& lines = this->view_cache_.wrapped_log_lines;
		auto& source = this->view_cache_.wrapped_log_source;
		const bool format_changed =
			std::abs(this->view_cache_.wrapped_log_camera_scale - cam_scale) > 0.001f ||
			this->view_cache_.wrapped_log_large_text != large_txt ||
			lines.size() != source.size();
		if (format_changed)
		{
			lines.clear();
			source.clear();
			this->view_cache_.wrapped_log_camera_scale = cam_scale;
			this->view_cache_.wrapped_log_large_text = large_txt;
		}
		if (source == entries)
		{
			return;
		}

		bool log_reset = false;
		const std::size_t new_start = find_new_log_start(source, entries, log_reset);
		if (log_reset)
		{
			lines.clear();
		}
		else if (new_start < source.size())
		{
			const std::size_t shift = source.size() - new_start;
			lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(shift));
		}

		const std::size_t wrap_from = log_reset ? 0u : new_start;
		if (wrap_from < entries.size())
		{
			const OwnedPagedSpec owned = build_log_spec(
				entries.size(), this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale);
			const PagedListModalLayout ll = compute_paged_list_layout(owned.view_spec());
			const float max_w = std::max(16.0f, ll.row_area.width - 10.0f);
			const labrador::FontHandle log_font = route_accessible_font(this->session_->small_font);
			lines.reserve(entries.size());
			for (std::size_t i = wrap_from; i < entries.size(); ++i)
			{
				lines.push_back(wrap_ui_text(resources, log_font, entries[i], max_w, cam_scale));
			}
		}
		source = entries;
	}

	std::uint64_t DuelState::compute_view_cache_hash() const noexcept
	{
		std::uint64_t h = 14695981039346656037ULL;
		hash_int(h, this->match_.turn_number);
		hash_int(h, static_cast<int>(this->match_.phase));
		hash_int(h, this->match_.active_player);
		hash_int(h, this->match_.priority_player);
		hash_u64(h, this->match_.next_command_seq);
		hash_bool(h, this->match_.winner.has_value());
		if (this->match_.winner.has_value()) hash_int(h, *this->match_.winner);
		hash_bool(h, this->match_.is_draw);
		hash_int(h, static_cast<int>(this->match_.config.modifier));
		hash_u64(h, static_cast<std::uint64_t>(this->match_.config.effective_modifiers().bits));
		hash_bool(h, this->match_.config.goldfish_mode);
		hash_bool(h, this->match_.combat.prevent_combat_damage);
		for (int s = 0; s < 2; ++s)
		{
			const auto& emblems = this->match_.config.overrides.sides[static_cast<std::size_t>(s)].emblems;
			hash_u64(h, static_cast<std::uint64_t>(emblems.size()));
			for (const rules::EmblemDef& emb : emblems)
			{
				hash_string(h, emb.id);
				hash_string(h, emb.label);
				hash_u64(h, static_cast<std::uint64_t>(emb.static_buffs.size()));
				for (const rules::StaticBuffDef& sb : emb.static_buffs)
				{
					hash_int(h, static_cast<int>(sb.scope));
					hash_string(h, sb.subtype);
					hash_int(h, sb.power_delta);
					hash_int(h, sb.toughness_delta);
					hash_u64(h, static_cast<std::uint64_t>(sb.keywords.bits));
					hash_int(h, sb.ward_delta);
					hash_u64(h, static_cast<std::uint64_t>(sb.protection_colors.bits));
				}
				hash_u64(h, static_cast<std::uint64_t>(emb.triggers.size()));
				for (const rules::TriggerDef& trg : emb.triggers)
				{
					hash_int(h, static_cast<int>(trg.event));
					hash_spell_effect(h, trg.effect);
					hash_u64(h, static_cast<std::uint64_t>(trg.effects.size()));
					for (const rules::SpellEffect& extra : trg.effects)
					{
						hash_spell_effect(h, extra);
					}
				}
			}
		}
		hash_bool(h, this->seat_is_ai_[0]);
		hash_bool(h, this->seat_is_ai_[1]);
		hash_bool(h, this->is_spectator_mode());
		hash_bool(h, this->spectator_paused_);
		hash_int(h, this->spectator_speed_);
		hash_bool(h, this->spectator_peek_hands_);
		hash_bool(h, this->puzzle_mode_);
		hash_bool(h, this->tutorial_mode_);
		hash_bool(h, this->skirmish_mode_);
		hash_bool(h, this->academy_preset_.has_value());
		hash_int(h, this->match_.config.max_creature_slots);
		hash_int(h, this->match_.config.max_support_slots);

		for (int p = 0; p < 2; ++p)
		{
			const auto& ps = this->match_.players[static_cast<std::size_t>(p)];
			hash_int(h, ps.life);
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				hash_int(h, ps.mana_pool.colored[c]);
			}
			hash_int(h, ps.mana_pool.colorless);
			hash_int(h, ps.lands_played_this_turn);
			hash_u64(h, static_cast<std::uint64_t>(ps.manual_tapped_lands.size()));
			hash_u64(h, static_cast<std::uint64_t>(ps.manual_tapped_colors.size()));
			for (const rules::ManaColor mc : ps.manual_tapped_colors)
			{
				hash_int(h, static_cast<int>(mc));
			}
			hash_u64(h, static_cast<std::uint64_t>(ps.undo_stack.size()));
			hash_u64(h, static_cast<std::uint64_t>(ps.phase_stops.my_turn_stops));
			hash_u64(h, static_cast<std::uint64_t>(ps.phase_stops.opp_turn_stops));
			hash_int(h, static_cast<int>(ps.auto_pass_mode));
			hash_u64(h, static_cast<std::uint64_t>(ps.hand.size()));
			for (const std::string& cid : ps.hand) hash_string(h, cid);
			hash_u64(h, static_cast<std::uint64_t>(ps.library.size()));
			hash_u64(h, static_cast<std::uint64_t>(ps.graveyard.size()));
			hash_u64(h, static_cast<std::uint64_t>(ps.graveyard_ids.size()));
			if (!ps.graveyard.empty()) hash_string(h, ps.graveyard.back());
			hash_u64(h, static_cast<std::uint64_t>(ps.exile.size()));
			hash_bool(h, ps.mulligan_kept);
			hash_int(h, ps.bottom_cards_needed);
			hash_int(h, ps.mulligans_taken);
		}

		hash_u64(h, static_cast<std::uint64_t>(this->match_.battlefield.size()));
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			hash_int(h, perm.instance_id);
			hash_string(h, perm.card_id);
			hash_int(h, perm.controller);
			hash_bool(h, perm.tapped);
			hash_bool(h, perm.summoning_sick);
			hash_bool(h, perm.is_token);
			hash_int(h, perm.damage);
			hash_int(h, perm.plus_one_counters);
			hash_int(h, perm.minus_one_counters);
			hash_int(h, perm.shield_counters);
			hash_u64(h, static_cast<std::uint64_t>(perm.keyword_counters.bits));
			hash_int(h, perm.stun_counters);
			hash_int(h, perm.charge_counters);
			hash_u64(h, static_cast<std::uint64_t>(perm.temp_keywords.bits));
			hash_u64(h, static_cast<std::uint64_t>(perm.replacements.size()));
			hash_int(h, perm.temp_power);
			hash_int(h, perm.temp_toughness);
			hash_int(h, perm.attached_to);
			hash_int(h, perm.saga_lore_counters);
		}

		hash_u64(h, static_cast<std::uint64_t>(this->match_.combat.attackers.size()));
		for (const int id : this->match_.combat.attackers) hash_int(h, id);
		hash_u64(h, static_cast<std::uint64_t>(this->match_.combat.blocks.size()));
		for (const auto& b : this->match_.combat.blocks)
		{
			hash_int(h, b.blocker_id);
			hash_int(h, b.attacker_id);
		}
		hash_u64(h, static_cast<std::uint64_t>(this->match_.combat.blocked_attackers.size()));
		for (const int id : this->match_.combat.blocked_attackers) hash_int(h, id);
		hash_bool(h, this->match_.combat.blocker_order_declared);
		hash_u64(h, static_cast<std::uint64_t>(this->match_.combat.unordered_attackers.size()));
		for (const int id : this->match_.combat.unordered_attackers) hash_int(h, id);
		hash_u64(h, static_cast<std::uint64_t>(this->pending_blocker_order_.size()));
		for (const int id : this->pending_blocker_order_) hash_int(h, id);
		hash_bool(h, this->zone_viewer_show_exile_);
		const RulesHelpModalData* hm_hash = this->modals_.find<RulesHelpModalData>();
		hash_int(h, hm_hash != nullptr ? hm_hash->tab : 0);
		hash_int(h, hm_hash != nullptr ? hm_hash->page : 0);
		hash_u64(h, static_cast<std::uint64_t>(this->puzzle_hint_level_));
		hash_bool(h, this->show_puzzle_hint_);
		hash_u64(h, static_cast<std::uint64_t>(this->puzzle_undo_stack_.size()));
		if (this->session_)
		{
			hash_u64(h, this->session_->reload_generation());
			hash_string(h, this->session_->save.equipped_playmat_id);
			hash_string(h, this->session_->save.equipped_card_back_id);
			hash_string(h, this->session_->save.equipped_avatar_id);
			hash_bool(h, this->session_->save.casual_assist);
			hash_u64(h, static_cast<std::uint64_t>(this->session_->save.foil_card_ids.size()));
			for (const std::string& fid : this->session_->save.foil_card_ids)
			{
				hash_string(h, fid);
			}
		}

		hash_u64(h, static_cast<std::uint64_t>(this->match_.stack.size()));
		for (const auto& s : this->match_.stack)
		{
			hash_int(h, s.stack_id);
			hash_string(h, s.card_id);
			hash_int(h, s.controller);
			hash_int(h, static_cast<int>(s.kind));
			hash_int(h, static_cast<int>(s.target.kind));
			hash_int(h, s.target.id);
			hash_int(h, static_cast<int>(s.secondary_target.kind));
			hash_int(h, s.secondary_target.id);
			hash_int(h, s.source_permanent_id);
			hash_int(h, s.chosen_x);
			hash_int(h, s.chosen_mode);
			hash_bool(h, s.from_flashback);
			hash_int(h, s.saga_chapter);
		}
		hash_u64(h, static_cast<std::uint64_t>(this->match_.pending_triggers.size()));
		for (const rules::PendingTrigger& trig : this->match_.pending_triggers)
		{
			hash_int(h, trig.controller);
			hash_string(h, trig.source_card_id);
			hash_int(h, trig.source_permanent_id);
			hash_int(h, static_cast<int>(trig.event));
			hash_int(h, trig.saga_chapter);
			hash_spell_effect(h, trig.effect);
			hash_u64(h, static_cast<std::uint64_t>(trig.extra_effects.size()));
			for (const rules::SpellEffect& extra : trig.extra_effects)
			{
				hash_spell_effect(h, extra);
			}
		}
		hash_bool(h, this->match_.has_pending_choice());
		if (const rules::PendingScry* scry = this->match_.pending_scry())
		{
			hash_int(h, 1);
			hash_int(h, scry->player);
			hash_u64(h, static_cast<std::uint64_t>(scry->cards.size()));
			for (const std::string& cid : scry->cards)
			{
				hash_string(h, cid);
			}
		}
		else if (const rules::PendingDiscard* discard = this->match_.pending_discard())
		{
			hash_int(h, 2);
			hash_int(h, discard->player);
			hash_int(h, discard->remaining);
		}
		else if (const rules::PendingSacrifice* sacrifice = this->match_.pending_sacrifice())
		{
			hash_int(h, 3);
			hash_int(h, sacrifice->player);
			hash_int(h, sacrifice->remaining);
		}
		else if (const rules::PendingLandFetch* fetch = this->match_.pending_land_fetch())
		{
			hash_int(h, 4);
			hash_int(h, fetch->player);
			hash_u64(h, static_cast<std::uint64_t>(fetch->available_colors.size()));
			for (const rules::ManaColor mc : fetch->available_colors)
			{
				hash_int(h, static_cast<int>(mc));
			}
		}
		else if (const rules::PendingTriggerTarget* trig_tgt = this->match_.pending_trigger_target())
		{
			hash_int(h, 5);
			hash_int(h, trig_tgt->player);
			hash_u64(h, static_cast<std::uint64_t>(trig_tgt->trigger_index));
		}
		hash_u64(h, hash_action_log_entries(this->match_.action_log));

		hash_bool(h, this->selected_hand_index_.has_value());
		if (this->selected_hand_index_.has_value()) hash_u64(h, static_cast<std::uint64_t>(*this->selected_hand_index_));
		hash_u64(h, static_cast<std::uint64_t>(this->pending_attackers_.size()));
		for (const int id : this->pending_attackers_) hash_int(h, id);
		hash_u64(h, static_cast<std::uint64_t>(this->pending_blocks_.size()));
		for (const auto& b : this->pending_blocks_)
		{
			hash_int(h, b.blocker_id);
			hash_int(h, b.attacker_id);
		}
		hash_int(h, this->selected_blocker_id_);
		hash_string(h, this->selected_attacker_stack_card_id_);

		hash_int(h, static_cast<int>(this->drag_kind_));
		hash_u64(h, static_cast<std::uint64_t>(this->drag_hand_index_));
		hash_int(h, this->drag_perm_id_);
		hash_int(h, this->drag_hover_attacker_id_);
		hash_bool(h, this->drag_hover_target_.has_value());
		if (this->drag_hover_target_.has_value())
		{
			hash_int(h, static_cast<int>(this->drag_hover_target_->kind));
			hash_int(h, this->drag_hover_target_->id);
		}

		const PendingCastState& pc = this->target_flow_.state();
		hash_bool(h, pc.active);
		hash_int(h, static_cast<int>(pc.mode));
		hash_bool(h, pc.from_graveyard);
		hash_u64(h, static_cast<std::uint64_t>(pc.zone_index));
		hash_int(h, pc.source_perm_id);
		hash_u64(h, static_cast<std::uint64_t>(pc.ability_index));
		hash_int(h, pc.chosen_mode);
		hash_int(h, pc.chosen_x);
		hash_bool(h, pc.x_confirmed);
		hash_int(h, pc.max_x);
		hash_bool(h, pc.awaiting_mode);
		hash_bool(h, pc.awaiting_x);
		hash_bool(h, pc.awaiting_sac_perm);
		hash_bool(h, pc.awaiting_discard_hand);
		hash_bool(h, pc.awaiting_target);
		hash_bool(h, pc.counter_target_mode);
		hash_bool(h, pc.graveyard_target_mode);
		hash_bool(h, pc.support_target_mode);
		hash_bool(h, pc.support_only_target_mode);
		hash_bool(h, pc.land_target_mode);
		hash_int(h, pc.preferred_support_tab);
		hash_int(h, this->ability_picker_perm_id_);
		hash_int(h, static_cast<int>(this->ability_picker_indices_.size()));
		hash_int(h, static_cast<int>(pc.primary_target.kind));
		hash_int(h, pc.primary_target.id);
		hash_int(h, static_cast<int>(pc.secondary_target.kind));
		hash_int(h, pc.secondary_target.id);

		hash_bool(h, this->primary_confirm_active());
		hash_bool(h, this->toast_timer_ > 0.0f);
		if (this->toast_timer_ > 0.0f) hash_string(h, this->toast_text_);
		hash_bool(h, this->modals_.peek_active());
		hash_int(h, static_cast<int>(this->modals_.top_kind()));
		hash_bool(h, this->inspector_allow_foil_);
		if (const InspectorModalData* insp_hash = this->modals_.find<InspectorModalData>())
		{
			hash_string(h, insp_hash->card_id);
			hash_int(h, insp_hash->perm_id);
		}

		hash_float(h, this->view_height_);
		hash_float(h, this->safe_top_);
		hash_float(h, this->safe_bottom_);
		hash_bool(h, this->left_handed_);
		hash_float(h, this->camera_.scale);
		hash_bool(h, large_text_mode());
		hash_bool(h, colorblind_mode());
		hash_bool(h, high_contrast_mode());
		return h;
	}

	void DuelState::refresh_view_cache()
	{
		if (!this->session_ || !this->session_->app)
		{
			return;
		}
		const std::uint64_t next_hash = this->compute_view_cache_hash();
		if (this->view_cache_.valid && !this->view_cache_dirty_ && this->view_cache_.state_hash == next_hash)
		{
			return;
		}

		const labrador::RenderResources* resources = this->session_->app->render_resources();
		if (resources != nullptr)
		{
			this->sync_wrapped_log_cache(*resources);
			if (this->puzzle_mode_)
			{
				this->sync_puzzle_hint_cache(*resources);
			}
			if (rules::match_over(this->match_) &&
				(this->result_quote_large_text_ != large_text_mode() ||
					std::abs(this->result_quote_camera_scale_ - this->camera_.scale) > 0.001f))
			{
				int outcome = 0;
				if (this->match_.winner.has_value())
				{
					outcome = (*this->match_.winner == this->human_seat()) ? 1 : -1;
				}
				const std::string& line = (outcome > 0)
					? this->npc_.victory_line
					: ((outcome < 0) ? this->npc_.defeat_line : std::string{});
				this->result_quote_large_text_ = large_text_mode();
				this->result_quote_camera_scale_ = this->camera_.scale;
				this->result_wrapped_quote_ = line.empty()
					? std::string{}
					: wrap_ui_text(*resources, route_accessible_font(this->session_->small_font), line, 218.0f, this->camera_.scale);
			}
		}

		DuelViewCache& vc = this->view_cache_;
		vc.valid = true;
		vc.state_hash = next_hash;
		this->view_cache_dirty_ = false;

		vc.layout = this->current_layout();
		vc.opp_slot_frames = this->compute_slot_frames(vc.layout.opp_creature_y);
		vc.plr_slot_frames = this->compute_slot_frames(vc.layout.player_creature_y);

		vc.human_needs_trigger = this->human_needs_trigger_target();
		vc.human_needs_sac = this->human_needs_forced_sacrifice();
		vc.human_needs_discard = this->human_needs_forced_discard();
		vc.human_needs_fetch = this->human_needs_land_fetch();
		vc.human_needs_scry = this->human_needs_scry();
		vc.has_flashback = this->has_flashback_in_graveyard();
		vc.primary_confirm_active = this->primary_confirm_active();
		vc.support_targeting_equip =
			(this->target_flow_.active_mode(this->match_, this->human_seat()) == TargetingMode::equip_ability);
		const rules::ModifierFlags eff_mods = this->match_.config.effective_modifiers();
		const int mod_count = eff_mods.count();
		const auto& p_emblems = this->match_.config.overrides.sides[this->human_seat_idx()].emblems;
		const auto& o_emblems = this->match_.config.overrides.sides[this->opp_seat_idx()].emblems;
		vc.plr_emblem_count = static_cast<int>(p_emblems.size());
		vc.opp_emblem_count = static_cast<int>(o_emblems.size());
		const int total_emblems = vc.plr_emblem_count + vc.opp_emblem_count;
		if (mod_count >= 2)
		{
			vc.modifier_short_tag = std::to_string(mod_count) + " MODS";
		}
		else if (mod_count == 1)
		{
			vc.modifier_short_tag = world::format_modifiers_short(eff_mods);
		}
		else if (total_emblems > 0)
		{
			vc.modifier_short_tag = std::to_string(total_emblems) + (total_emblems == 1 ? " EMB" : " EMBS");
		}
		else
		{
			vc.modifier_short_tag.clear();
		}
		vc.active_mode_rows.clear();
		if (mod_count > 0)
		{
			for (const world::ModifierInfo& info : world::all_modifier_flags())
			{
				if (info.flag.has_value() && eff_mods.has(*info.flag))
				{
					vc.active_mode_rows.emplace_back(
						info.short_tag,
						info.label + ": " + info.description);
				}
			}
		}
		if (this->match_.config.goldfish_mode)
		{
			vc.active_mode_rows.emplace_back(
				"FISH",
				"Goldfish: Seat 1 passes cleanly.");
		}
		for (int s = 0; s < 2; ++s)
		{
			const auto& emblems = this->match_.config.overrides.sides[static_cast<std::size_t>(s)].emblems;
			const std::string side_tag = this->is_spectator_mode()
				? (s == 0 ? "S0 EMB" : "S1 EMB")
				: (s == this->human_seat() ? "YOU E" : "OPP E");
			for (const rules::EmblemDef& emb : emblems)
			{
				vc.active_mode_rows.emplace_back(side_tag, format_emblem_summary(emb));
			}
		}
		vc.active_mode_row_views.clear();
		vc.active_mode_row_views.reserve(vc.active_mode_rows.size());
		for (const auto& entry : vc.active_mode_rows)
		{
			vc.active_mode_row_views.push_back(RulesHelpRow{ entry.first.c_str(), entry.second.c_str() });
		}
		auto is_foiled = [&](const std::string& cid) -> bool
		{
			return this->session_ && world::is_card_foiled(this->session_->save, cid);
		};

		const std::optional<std::size_t> drag_hand_idx =
			(this->drag_kind_ == DragKind::hand_card &&
				this->hand_card_needs_drag_target(this->drag_hand_index_))
				? std::optional<std::size_t>(this->drag_hand_index_)
				: std::nullopt;
		vc.is_drag_targeting = drag_hand_idx.has_value();
		vc.is_targeting = this->target_flow_.is_targeting(this->match_, this->human_seat(), drag_hand_idx);
		vc.legal_targets = vc.is_targeting
			? this->target_flow_.legal_targets(this->match_, this->catalog_, this->human_seat(), drag_hand_idx)
			: std::vector<rules::Target>{};
		vc.opp_is_legal_target = contains_target(vc.legal_targets, rules::Target{ rules::TargetKind::player, this->opp_seat() });
		vc.plr_is_legal_target = contains_target(vc.legal_targets, rules::Target{ rules::TargetKind::player, this->human_seat() });
		vc.prompt = this->target_flow_.active_prompt_text(this->match_, this->catalog_, this->human_seat());
		vc.tutorial_hint.clear();
		if (this->puzzle_mode_ && this->academy_preset_.has_value())
		{
			vc.tutorial_hint = academy_lesson_hint_for_state(
				this->academy_preset_->id,
				*this->academy_preset_,
				this->match_,
				this->catalog_,
				vc.is_targeting,
				this->selected_hand_index_.has_value());
		}
		this->sync_pending_blocker_order();

		const auto& p0 = this->match_.players[this->human_seat_idx()];
		const auto& p1 = this->match_.players[this->opp_seat_idx()];

		// Castability diagnostics & mana shortfall for currently selected hand card.
		vc.selected_cast_block_reason = rules::CastBlockReason::none;
		vc.selected_shortfall_label.clear();
		vc.shortfall_pulse_colors = {};
		std::string selected_block_msg;
		if (!this->is_spectator_mode() &&
			this->selected_hand_index_.has_value() && *this->selected_hand_index_ < p0.hand.size() &&
			!vc.is_targeting && !vc.human_needs_trigger && !vc.human_needs_sac &&
			!vc.human_needs_discard && !vc.human_needs_fetch)
		{
			const std::size_t sidx = *this->selected_hand_index_;
			const rules::CardDef* sdef = this->catalog_.find(p0.hand[sidx]);
			if (sdef != nullptr && sdef->type != rules::CardType::land)
			{
				const rules::CastBlockReason reason = rules::diagnose_cast_block(
					this->match_, this->catalog_, this->human_seat(), sidx, false);
				vc.selected_cast_block_reason = reason;
				if (reason != rules::CastBlockReason::none)
				{
					rules::ManaShortfall sf{};
					if (reason == rules::CastBlockReason::insufficient_mana)
					{
						sf = rules::compute_cast_mana_shortfall(
							this->match_, this->catalog_, this->human_seat(), sidx, false);
						vc.selected_shortfall_label = format_mana_shortfall(sf);
						bool need_any_short = false;
						for (std::size_t c = 0; c < rules::mana_color_count; ++c)
						{
							if (sf.colored_short[c] > 0)
							{
								need_any_short = true;
								break;
							}
						}
						if (need_any_short)
						{
							for (const rules::Permanent& perm : this->match_.battlefield)
							{
								if (perm.controller != this->human_seat() || !perm.tapped)
								{
									continue;
								}
								const rules::CardDef* ldef = this->catalog_.find(perm.card_id);
								if (ldef == nullptr || ldef->type != rules::CardType::land)
								{
									continue;
								}
								for (std::size_t c = 0; c < rules::mana_color_count; ++c)
								{
									if (sf.colored_short[c] > 0 && !vc.shortfall_pulse_colors[c] &&
										rules::card_produces_color(*ldef, static_cast<rules::ManaColor>(c)))
									{
										vc.shortfall_pulse_colors[c] = true;
									}
								}
							}
						}
					}
					selected_block_msg = format_cast_block_reason(reason, sf, sdef, this->match_);
				}
			}
		}

		if (vc.human_needs_trigger || vc.human_needs_sac)
		{
			vc.status_line = vc.prompt.text;
			vc.status_accent = vc.prompt.is_accent;
			vc.status_danger = vc.prompt.is_danger;
		}
		else if (vc.human_needs_discard)
		{
			const rules::PendingDiscard* disc = this->match_.pending_discard();
			const int rem = disc != nullptr ? disc->remaining : 1;
			vc.status_line = "DISCARD " + std::to_string(rem) + " - tap hand card";
			vc.status_accent = false;
			vc.status_danger = true;
		}
		else if (vc.human_needs_fetch)
		{
			vc.status_line = "FETCH LAND: pick a color";
			vc.status_accent = true;
			vc.status_danger = false;
		}
		else if (rules::needs_blocker_order(this->match_) && this->match_.active_player == this->human_seat())
		{
			vc.status_line = "ORDER BLOCKERS - tap #1, #2...";
			vc.status_accent = true;
			vc.status_danger = false;
		}
		else if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			vc.status_line = this->toast_text_;
			vc.status_accent = vc.is_targeting;
			vc.status_danger = false;
		}
		else if (!vc.prompt.text.empty())
		{
			vc.status_line = vc.prompt.text;
			vc.status_accent = vc.prompt.is_accent;
			vc.status_danger = vc.prompt.is_danger;
		}
		else if (!selected_block_msg.empty())
		{
			vc.status_line = selected_block_msg;
			vc.status_accent = false;
			vc.status_danger = (vc.selected_cast_block_reason == rules::CastBlockReason::insufficient_mana);
		}
		else if (this->is_spectator_mode())
		{
			const int next_seat = this->active_ai_seat();
			if (this->spectator_paused_)
			{
				vc.status_line = "PAUSED - tap PLAY or STEP";
			}
			else if (next_seat == 0)
			{
				vc.status_line = "Spectating: Seat 0 thinking...";
			}
			else if (next_seat == 1)
			{
				vc.status_line = "Spectating: Seat 1 thinking...";
			}
			else
			{
				vc.status_line = "Spectating AI vs AI";
			}
			vc.status_accent = this->spectator_paused_;
			vc.status_danger = false;
		}
		else if (this->match_.combat.prevent_combat_damage)
		{
			vc.status_line = "Combat damage prevented";
			vc.status_accent = true;
			vc.status_danger = false;
		}
		else if (this->puzzle_mode_ && this->academy_preset_.has_value() &&
			this->match_.priority_player == this->human_seat() && !vc.tutorial_hint.empty())
		{
			vc.status_line = vc.tutorial_hint;
			vc.status_accent = true;
			vc.status_danger = false;
		}
		else
		{
			vc.status_line = (this->match_.priority_player == this->human_seat())
				? "Your priority"
				: "Opponent thinking...";
			vc.status_accent = false;
			vc.status_danger = false;
		}

		vc.preview_blocks = this->pending_blocks_.empty()
			? this->match_.combat.blocks
			: this->pending_blocks_;
		if (this->drag_kind_ == DragKind::blocker &&
			this->drag_perm_id_ >= 0 &&
			this->drag_hover_attacker_id_ >= 0)
		{
			vc.preview_blocks.erase(
				std::remove_if(vc.preview_blocks.begin(), vc.preview_blocks.end(),
					[id = this->drag_perm_id_](const rules::BlockAssignment& b)
					{
						return b.blocker_id == id;
					}),
				vc.preview_blocks.end());
			vc.preview_blocks.push_back(rules::BlockAssignment{
				this->drag_perm_id_,
				this->drag_hover_attacker_id_,
			});
		}
		vc.trade_badges.clear();
		const std::vector<int> auto_tap_preview = this->target_flow_.auto_tap_preview(
			this->match_, this->catalog_, this->human_seat(), this->selected_hand_index_);
		DuelManaSourcesResult opp_mana = collect_duel_mana_sources(
			this->match_, this->catalog_, this->opp_seat(), this->human_seat(), vc.layout, {});
		DuelManaSourcesResult plr_mana = collect_duel_mana_sources(
			this->match_, this->catalog_, this->human_seat(), this->human_seat(), vc.layout, auto_tap_preview);
		vc.opp_lands = std::move(opp_mana.badges);
		vc.plr_lands = std::move(plr_mana.badges);
		for (DuelLandBadge& b : vc.plr_lands)
		{
			b.shortfall_pulse = !b.is_colorless &&
				vc.shortfall_pulse_colors[rules::color_index(b.color)];
		}
		vc.opp_land_totals = opp_mana.totals;
		vc.plr_land_totals = plr_mana.totals;

		// Safe pre-commit undo state & refund color preview.
		vc.can_undo_safe = rules::can_undo_safely(this->match_, this->human_seat());
		vc.undo_kind = rules::next_undo_action_kind(this->match_, this->human_seat());
		vc.undo_refund_color.reset();
		if (vc.can_undo_safe)
		{
			if (!p0.undo_stack.empty())
			{
				const rules::UndoAction& top = p0.undo_stack.back();
				if (top.kind != rules::UndoActionKind::play_land && !top.colors_added.empty())
				{
					vc.undo_refund_color = top.colors_added.front();
				}
			}
			else if (!p0.manual_tapped_colors.empty())
			{
				vc.undo_refund_color = p0.manual_tapped_colors.back();
			}
		}

		// Shared combat outcome preview for trade badges, lethal projection, and unblocked FACE N tags.
		vc.projected_opp_delta = 0;
		vc.projected_plr_delta = 0;
		vc.projected_opp_life = p1.life;
		vc.projected_plr_life = p0.life;
		vc.projected_opp_lethal = false;
		vc.projected_plr_lethal = false;
		vc.face_tags.clear();
		if (this->match_.phase == rules::Phase::combat_attackers ||
			this->match_.phase == rules::Phase::combat_blockers)
		{
			const std::vector<int>& proj_attackers =
				(this->match_.phase == rules::Phase::combat_attackers && !this->pending_attackers_.empty())
					? this->pending_attackers_
					: this->match_.combat.attackers;
			const std::vector<rules::BlockAssignment> empty_blocks;
			const std::vector<rules::BlockAssignment> proj_blocks =
				(this->match_.phase == rules::Phase::combat_blockers)
					? this->filter_illegal_menace_single_blocks(vc.preview_blocks)
					: empty_blocks;
			if (!proj_attackers.empty())
			{
				const auto outcomes = rules::preview_combat_outcomes(
					this->match_, this->catalog_, proj_attackers, proj_blocks);
				if (this->match_.phase == rules::Phase::combat_blockers)
				{
					for (const rules::CombatOutcomePreview& pv : outcomes)
					{
						if (pv.blocker_ids.empty())
						{
							continue;
						}
						const bool kills_any = !pv.dead_blocker_ids.empty();
						const std::string atk_label = format_combat_trade_badge(
							pv.attacker_dies, kills_any, pv.trample_damage_to_player);
						if (!atk_label.empty())
						{
							const rules::Permanent* atk_perm = rules::find_permanent(this->match_, pv.attacker_id);
							const bool human_atk = (atk_perm != nullptr && atk_perm->controller == this->human_seat());
							const bool is_trmp = (pv.trample_damage_to_player > 0);
							const bool is_trade = !is_trmp && pv.attacker_dies && kills_any;
							const bool is_good = (!is_trade && !is_trmp)
								? (human_atk ? kills_any : pv.attacker_dies)
								: (is_trmp && human_atk);
							const bool is_danger = (!is_trade && !is_good);
							vc.trade_badges.push_back(CombatTradeBadge{
								pv.attacker_id, atk_label, is_danger, is_trade, is_good, is_trmp,
								pv.attacker_dies, kills_any, pv.trample_damage_to_player, pv.has_double_strike,
							});
						}
						for (const int blk_id : pv.blocker_ids)
						{
							const bool blk_dies = contains_id(pv.dead_blocker_ids, blk_id);
							const std::string blk_label = format_combat_trade_badge(
								blk_dies, pv.attacker_dies, 0);
							if (!blk_label.empty())
							{
								const rules::Permanent* blk_perm = rules::find_permanent(this->match_, blk_id);
								const bool human_blk = (blk_perm != nullptr && blk_perm->controller == this->human_seat());
								const bool is_trade = blk_dies && pv.attacker_dies;
								const bool is_good = !is_trade && (human_blk ? pv.attacker_dies : blk_dies);
								const bool is_danger = !is_trade && !is_good;
								vc.trade_badges.push_back(CombatTradeBadge{
									blk_id, blk_label, is_danger, is_trade, is_good, false,
									blk_dies, pv.attacker_dies, 0, false,
								});
							}
						}
					}
				}
				if (!this->match_.combat.prevent_combat_damage)
				{
					const bool human_atk = (this->match_.active_player == this->human_seat());
					for (const rules::CombatOutcomePreview& pv : outcomes)
					{
						const int face_dmg = pv.total_player_damage;
						if (human_atk)
						{
							vc.projected_opp_delta -= face_dmg;
							vc.projected_plr_delta += pv.attacker_lifelink_gain;
							vc.projected_opp_delta += pv.blocker_lifelink_gain;
						}
						else
						{
							vc.projected_plr_delta -= face_dmg;
							vc.projected_opp_delta += pv.attacker_lifelink_gain;
							vc.projected_plr_delta += pv.blocker_lifelink_gain;
						}
						if (face_dmg > 0)
						{
							vc.face_tags.push_back(DuelUnblockedFaceTag{
								pv.attacker_id,
								face_dmg,
								pv.has_double_strike,
								!pv.blocker_ids.empty() && pv.trample_damage_to_player > 0,
							});
						}
					}
					vc.projected_opp_life = p1.life + vc.projected_opp_delta;
					vc.projected_plr_life = p0.life + vc.projected_plr_delta;
					vc.projected_opp_lethal = (vc.projected_opp_delta < 0 && vc.projected_opp_life <= 0);
					vc.projected_plr_lethal = (vc.projected_plr_delta < 0 && vc.projected_plr_life <= 0);
				}
			}
		}

		// Blocker order badges for multi-blocked attacker.
		vc.blocker_order_badges.clear();
		if (rules::needs_blocker_order(this->match_) && this->match_.active_player == this->human_seat())
		{
			for (std::size_t i = 0; i < this->pending_blocker_order_.size(); ++i)
			{
				vc.blocker_order_badges.push_back(DuelBlockerOrderBadge{
					this->pending_blocker_order_[i],
					static_cast<int>(i + 1u),
				});
			}
		}

		std::vector<std::pair<int, int>> attachment_counts;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.attached_to == 0)
			{
				continue;
			}
			bool found_host = false;
			for (auto& kv : attachment_counts)
			{
				if (kv.first == perm.attached_to)
				{
					++kv.second;
					found_host = true;
					break;
				}
			}
			if (!found_host)
			{
				attachment_counts.emplace_back(perm.attached_to, 1);
			}
		}
		auto lookup_attached_count = [&attachment_counts](int host_id) noexcept -> int
		{
			for (const auto& kv : attachment_counts)
			{
				if (kv.first == host_id)
				{
					return kv.second;
				}
			}
			return 0;
		};

		const rules::Target active_primary_target = this->target_flow_.primary_target();
		auto populate_slot_row = [&](int controller, float row_y, std::vector<DuelCachedSlotData>& out)
		{
			out.clear();
			const std::vector<BoardSlotItem> raw = this->compute_board_slots(controller, row_y);
			out.reserve(raw.size());
			for (const BoardSlotItem& slot : raw)
			{
				DuelCachedSlotData data;
				data.slot = slot;
				data.representative_perm_id = this->representative_perm_id(slot);
				data.attached_count = (data.representative_perm_id >= 0)
					? lookup_attached_count(data.representative_perm_id)
					: 0;
				if (slot.is_token_stack)
				{
					data.token_visual = this->summarize_token_stack(slot);
					data.stack_summary = this->format_token_stack_summary(slot);
				}
				else if (!this->is_spectator_mode() && controller == this->human_seat() && data.representative_perm_id >= 0)
				{
					data.has_activatable_ability =
						this->first_activatable_ability(data.representative_perm_id).has_value();
				}

				for (const int id : slot.instance_ids)
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, id);
					if (p == nullptr) continue;
					if (vc.is_targeting &&
						contains_target(vc.legal_targets, rules::Target{ rules::TargetKind::permanent, id }))
					{
						data.is_target = true;
					}
					if (controller == this->human_seat() && this->selected_blocker_id_ == id)
					{
						data.is_selected_blocker = true;
					}
					if ((controller == this->human_seat() && contains_id(this->pending_attackers_, id)) ||
						contains_id(this->match_.combat.attackers, id))
					{
						data.is_attacking = true;
					}
					if (!this->is_spectator_mode() &&
						controller == this->human_seat() &&
						rules::needs_attacker_declaration(this->match_) &&
						this->match_.active_player == this->human_seat() &&
						rules::can_attack(this->match_, *p, this->catalog_))
					{
						data.is_can_attack = true;
					}
					if (controller == this->human_seat())
					{
						for (const auto& b : this->pending_blocks_)
						{
							if (b.blocker_id == id) data.is_blocking = true;
						}
						for (const auto& b : this->match_.combat.blocks)
						{
							if (b.blocker_id == id) data.is_blocking = true;
						}
					}
				}
				data.is_selected_stack = controller == this->human_seat() &&
					slot.is_token_stack &&
					rules::needs_attacker_declaration(this->match_) &&
					this->selected_attacker_stack_card_id_ == slot.card_id;
				data.is_primary_fight =
					active_primary_target.kind == rules::TargetKind::permanent &&
					contains_id(slot.instance_ids, active_primary_target.id);
				data.is_sac_candidate =
					(vc.human_needs_sac || this->target_flow_.awaiting_sac_perm()) &&
					controller == this->human_seat();

				if (vc.is_targeting && data.is_target && controller == this->opp_seat())
				{
					if (const rules::Permanent* rep = rules::find_permanent(this->match_, data.representative_perm_id))
					{
						const int ward = rules::effective_ward_cost(this->match_, *rep, this->catalog_);
						if (ward > 0)
						{
							data.ward_label = "+W" + std::to_string(ward);
						}
					}
				}
				if (controller == this->human_seat() && data.representative_perm_id >= 0)
				{
					if (const rules::Permanent* rep = rules::find_permanent(this->match_, data.representative_perm_id))
					{
						data.foiled = !rep->is_token && is_foiled(rep->card_id);
					}
				}
				out.push_back(std::move(data));
			}
		};
		populate_slot_row(this->opp_seat(), vc.layout.opp_creature_y, vc.opp_slots);
		populate_slot_row(this->human_seat(), vc.layout.player_creature_y, vc.plr_slots);

		vc.arrow_groups.clear();
		const auto& active_blocks = this->pending_blocks_.empty()
			? this->match_.combat.blocks
			: this->pending_blocks_;
		for (const auto& b : active_blocks)
		{
			bool player_blk = true;
			int src_idx = find_slot_index(vc.plr_slots, b.blocker_id);
			int dst_idx = find_slot_index(vc.opp_slots, b.attacker_id);
			if (src_idx < 0 || dst_idx < 0)
			{
				player_blk = false;
				src_idx = find_slot_index(vc.opp_slots, b.blocker_id);
				dst_idx = find_slot_index(vc.plr_slots, b.attacker_id);
			}
			if (src_idx < 0 || dst_idx < 0) continue;
			bool merged = false;
			for (DuelArrowGroup& g : vc.arrow_groups)
			{
				if (g.player_blocking == player_blk && g.src_idx == src_idx && g.dst_idx == dst_idx)
				{
					++g.count;
					merged = true;
					break;
				}
			}
			if (!merged)
			{
				vc.arrow_groups.push_back(DuelArrowGroup{ player_blk, src_idx, dst_idx, 1 });
			}
		}

		// Hand layout & playability flags.
		const std::vector<CardLayoutItem> hand_layout = this->compute_hand_layout();
		vc.hand_items.clear();
		vc.hand_items.reserve(hand_layout.size());
		for (const CardLayoutItem& item : hand_layout)
		{
			const rules::CardDef* def = this->catalog_.find(p0.hand[item.hand_index]);
			const bool playable = !this->is_spectator_mode() && def != nullptr && !vc.human_needs_trigger &&
				(rules::can_play_land(this->match_, this->catalog_, this->human_seat(), item.hand_index) ||
					rules::can_cast_card(this->match_, this->catalog_, this->human_seat(), item.hand_index));
			const bool can_cyc = !this->is_spectator_mode() && def != nullptr && def->cycling_cost.has_value() && !vc.human_needs_trigger &&
				rules::can_cycle_card(this->match_, this->catalog_, this->human_seat(), item.hand_index);
			const bool foiled = def != nullptr && is_foiled(def->id);
			vc.hand_items.push_back(DuelCachedHandItem{ item.hand_index, item.rect, playable, can_cyc, foiled });
		}
		vc.mulligan_hand_foiled.clear();
		if (this->match_.phase == rules::Phase::mulligan && !this->is_spectator_mode())
		{
			vc.mulligan_hand_foiled.reserve(p0.hand.size());
			for (const std::string& cid : p0.hand)
			{
				vc.mulligan_hand_foiled.push_back(is_foiled(cid));
			}
		}
		vc.inspector_foiled = false;
		if (const InspectorModalData* insp = this->modals_.find<InspectorModalData>())
		{
			if (const rules::CardDef* idef = this->catalog_.find(insp->card_id))
			{
				const rules::Permanent* iperm = (insp->perm_id >= 0)
					? rules::find_permanent(this->match_, insp->perm_id)
					: nullptr;
				vc.inspector_foiled = (iperm != nullptr)
					? (iperm->controller == this->human_seat() && !iperm->is_token && is_foiled(idef->id))
					: (this->inspector_allow_foil_ && is_foiled(idef->id));
			}
		}

		// Support metadata cache (stacks identical non-creature artifact tokens).
		auto build_support_cache = [&](int owner, std::vector<int>& out_ids, int& out_total_count, std::vector<DuelCachedSupportRow>& out_rows)
		{
			struct SupportGroup
			{
				bool is_token_stack = false;
				std::string card_id;
				std::vector<int> instance_ids;
			};
			std::vector<SupportGroup> groups;
			out_total_count = 0;
			for (const rules::Permanent& perm : this->match_.battlefield)
			{
				if (perm.controller != owner) continue;
				const rules::CardDef* def = this->catalog_.find(perm.card_id);
				if (def == nullptr ||
					(def->type != rules::CardType::artifact &&
						def->type != rules::CardType::enchantment))
				{
					continue;
				}
				++out_total_count;
				if (perm.is_token && def->type == rules::CardType::artifact)
				{
					bool merged = false;
					for (SupportGroup& grp : groups)
					{
						if (grp.is_token_stack && grp.card_id == perm.card_id)
						{
							grp.instance_ids.push_back(perm.instance_id);
							merged = true;
							break;
						}
					}
					if (!merged)
					{
						groups.push_back(SupportGroup{ true, perm.card_id, { perm.instance_id } });
					}
				}
				else
				{
					groups.push_back(SupportGroup{ false, perm.card_id, { perm.instance_id } });
				}
			}

			const bool targeting_sup = this->is_support_targeting_active();
			out_ids.clear();
			out_ids.reserve(groups.size());
			out_rows.clear();
			out_rows.reserve(groups.size());
			for (SupportGroup& grp : groups)
			{
				int pid = grp.instance_ids.front();
				int ready_count = 0;
				int tapped_count = 0;
				int best_score = -1;
				for (const int id : grp.instance_ids)
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, id);
					if (p == nullptr) continue;
					if (p->tapped) ++tapped_count;
					else ++ready_count;
					if (grp.is_token_stack && grp.instance_ids.size() > 1u)
					{
						int score = 0;
						if (targeting_sup &&
							contains_target(vc.legal_targets, rules::Target{ rules::TargetKind::permanent, id }))
						{
							score += 1000;
						}
						if (!this->is_spectator_mode() && owner == this->human_seat() &&
							this->first_activatable_ability(id).has_value())
						{
							score += 100;
						}
						if (!p->tapped) score += 10;
						if (score > best_score || (score == best_score && id < pid))
						{
							best_score = score;
							pid = id;
						}
					}
				}
				out_ids.push_back(pid);

				DuelCachedSupportRow row;
				row.perm_id = pid;
				row.is_token_stack = grp.is_token_stack;
				row.ready_count = ready_count;
				row.tapped_count = tapped_count;
				row.instance_ids = std::move(grp.instance_ids);

				const rules::Permanent* perm = rules::find_permanent(this->match_, pid);
				const rules::CardDef* def = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
				if (perm == nullptr || def == nullptr)
				{
					out_rows.push_back(std::move(row));
					continue;
				}
				const bool is_eq = (def->type == rules::CardType::artifact && def->is_equipment);
				row.is_saga = rules::is_saga(*def);
				row.tag = is_eq
					? "EQP"
					: (def->type == rules::CardType::enchantment
						? (row.is_saga ? "SAGA" : (def->is_aura ? "AURA" : "ENCH"))
						: "ART");
				if (!this->is_spectator_mode() && is_eq && owner == this->human_seat())
				{
					for (const rules::Permanent& cand : this->match_.battlefield)
					{
						if (rules::can_activate_equip(this->match_, this->catalog_, this->human_seat(), pid, cand.instance_id))
						{
							row.can_equip_any = true;
							break;
						}
					}
				}
				const std::vector<std::size_t> ab_list =
					(!this->is_spectator_mode() && owner == this->human_seat())
						? this->activatable_abilities(pid)
						: std::vector<std::size_t>{};
				const bool multi_ab = ab_list.size() > 1u;
				const std::optional<std::size_t> ab_idx = !ab_list.empty()
					? std::optional<std::size_t>(ab_list.front())
					: std::nullopt;
				row.can_activate = !ab_list.empty();

				std::string status = "Unattached";
				if (row.is_token_stack && row.instance_ids.size() > 1u)
				{
					status = std::to_string(row.ready_count) + " rdy";
					if (row.tapped_count > 0)
					{
						status += " | " + std::to_string(row.tapped_count) + " tap";
					}
					if (multi_ab)
					{
						status += " | " + std::to_string(ab_list.size()) + " abil";
					}
					else if (row.can_activate && !def->activated_abilities[*ab_idx].label.empty())
					{
						status += " | " + def->activated_abilities[*ab_idx].label;
					}
				}
				else
				{
					if (row.is_saga)
					{
						const int max_ch = static_cast<int>(def->saga_chapters.size());
						const int cur_ch = std::clamp(perm->saga_lore_counters, 0, max_ch);
						status = "Chapter " + format_roman_numeral(std::max(1, cur_ch)) +
							"/" + format_roman_numeral(max_ch);
					}
					else if (perm->attached_to != 0)
					{
						const rules::Permanent* host = rules::find_permanent(this->match_, perm->attached_to);
						const rules::CardDef* hdef = host != nullptr ? this->catalog_.find(host->card_id) : nullptr;
						status = "On: " + (hdef != nullptr ? hdef->name : ("#" + std::to_string(perm->attached_to)));
					}
					else if (!is_eq && !def->is_aura)
					{
						status = perm->tapped ? "Tapped" : "Active";
					}
					if (multi_ab)
					{
						status = std::to_string(ab_list.size()) + " abilities";
					}
					else if (row.can_activate && !def->activated_abilities[*ab_idx].label.empty())
					{
						status = def->activated_abilities[*ab_idx].label;
					}
					else if (is_eq)
					{
						status += " | Eq:" + rules::format_mana_cost(def->equip_cost);
					}
					const std::string bonus = support_bonus_summary(*def);
					if (!row.can_activate && !bonus.empty() && status.size() < 26)
					{
						status += " " + bonus;
					}
					if (perm->charge_counters > 0) status += " CHG:" + std::to_string(perm->charge_counters);
					if (perm->shield_counters > 0) status += " SHD:" + std::to_string(perm->shield_counters);
					if (perm->stun_counters > 0) status += " STN:" + std::to_string(perm->stun_counters);
				}
				row.status = std::move(status);
				row.right_label = row.is_saga
					? (format_roman_numeral(std::max(1, perm->saga_lore_counters)) + "/" +
						format_roman_numeral(static_cast<int>(def->saga_chapters.size())))
					: (row.can_activate ? (multi_ab ? "ACT+" : "ACT") : (row.can_equip_any ? "EQUIP" : "INFO"));
				out_rows.push_back(std::move(row));
			}
		};
		build_support_cache(this->human_seat(), vc.player_support_ids, vc.player_support_count, vc.player_support_rows);
		build_support_cache(this->opp_seat(), vc.opp_support_ids, vc.opp_support_count, vc.opp_support_rows);

		// Graveyard Flashback eligibility cache.
		vc.player_gy_can_flashback.clear();
		vc.player_gy_can_flashback.reserve(p0.graveyard.size());
		for (std::size_t i = 0; i < p0.graveyard.size(); ++i)
		{
			vc.player_gy_can_flashback.push_back(
				!this->is_spectator_mode() &&
				rules::can_cast_flashback(this->match_, this->catalog_, this->human_seat(), i));
		}

		// Stack target detail cache.
		vc.stack_target_lines.clear();
		vc.stack_target_lines.reserve(this->match_.stack.size());
		for (const rules::StackItem& item : this->match_.stack)
		{
			vc.stack_target_lines.push_back(this->format_stack_target_line(item));
		}

		// Modal choice legality cache.
		const PendingCastState& pc = this->target_flow_.state();
		vc.modal_option_legal.clear();
		if (pc.active && pc.awaiting_mode)
		{
			if (const rules::CardDef* def = this->target_flow_.active_card_def(this->match_, this->catalog_, this->human_seat()))
			{
				vc.modal_option_legal.reserve(def->modal_options.size());
				for (std::size_t i = 0; i < def->modal_options.size(); ++i)
				{
					const auto& opt = def->modal_options[i];
					const auto effs = rules::resolved_effects(opt.effect, opt.effects);
					bool needs_tgt = false;
					for (const auto& e : effs)
					{
						if (rules::effect_requires_target(e)) needs_tgt = true;
					}
					const bool has_legal = !needs_tgt ||
						!rules::legal_targets_for_mode(
							this->match_, this->catalog_, this->human_seat(), *def, static_cast<int>(i)).empty();
					vc.modal_option_legal.push_back(has_legal);
				}
			}
		}

		// X-stepper cost line cache.
		vc.x_preview_land_count = 0;
		vc.x_cost_line.clear();
		if (pc.active && pc.awaiting_x)
		{
			if (const rules::CardDef* def = this->target_flow_.active_card_def(this->match_, this->catalog_, this->human_seat()))
			{
				vc.x_preview_land_count = this->target_flow_.auto_tap_preview(
					this->match_, this->catalog_, this->human_seat(), this->selected_hand_index_).size();
				// Matches DuelTargetFlow::compute_total_cast_cost() (private in duel_target_flow.h):
				// apply flashback base cost, overflow-safe X addition, cost modifiers, and Ward taxes.
				rules::CardDef effective_def = *def;
				if (pc.from_graveyard && def->flashback_cost.has_value())
				{
					effective_def.cost = *def->flashback_cost;
				}
				const int extra_x = std::max(0, pc.chosen_x);
				if (extra_x > 0)
				{
					const std::int64_t generic_sum =
						static_cast<std::int64_t>(effective_def.cost.generic) +
						static_cast<std::int64_t>(extra_x);
					effective_def.cost.generic = static_cast<int>(
						std::min<std::int64_t>(generic_sum, std::numeric_limits<int>::max()));
				}
				const rules::ManaCost total_cost = rules::effective_cast_cost(
					this->match_, this->catalog_, this->human_seat(), effective_def,
					pc.primary_target, pc.secondary_target);
				vc.x_cost_line = "Cost: " + rules::format_mana_cost(total_cost) +
					" | Auto-tap: " + std::to_string(vc.x_preview_land_count) + " land(s)";
			}
		}

		// Scry wrapped rules text cache.
		if (const rules::PendingScry* scry = this->match_.pending_scry();
			vc.human_needs_scry && scry != nullptr && !scry->cards.empty())
		{
			const std::string& cid = scry->cards.front();
			const bool large_txt = large_text_mode();
			if (cid != vc.scry_card_id ||
				std::abs(vc.scry_camera_scale - this->camera_.scale) > 0.001f ||
				vc.scry_large_text != large_txt)
			{
				vc.scry_card_id = cid;
				vc.scry_camera_scale = this->camera_.scale;
				vc.scry_large_text = large_txt;
				const rules::CardDef* def = this->catalog_.find(cid);
				vc.scry_wrapped_rules = (def != nullptr && resources != nullptr)
					? wrap_ui_text(
						*resources,
						route_accessible_font(this->session_->small_font),
						def->rules_text,
						224.0f,
						this->camera_.scale)
					: std::string{};
			}
		}
		else
		{
			vc.scry_card_id.clear();
			vc.scry_wrapped_rules.clear();
			vc.scry_large_text = large_text_mode();
		}

		// Live stack & attachment link arrows (all stack depths, secondary/GY/stack targets, non-creature hosts).
		vc.live_links.clear();
		auto rect_center_f = [](const labrador::RectangleF& r) noexcept
		{
			return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
		};
		const labrador::RectangleF opp_sup_r = duel_opp_sup_rect(vc.layout, !vc.modifier_short_tag.empty());
		auto perm_center_cached = [&](int perm_id, bool* out_is_sup = nullptr, int* out_sup_ctrl = nullptr) -> std::optional<labrador::Vector2F>
		{
			if (out_is_sup != nullptr) *out_is_sup = false;
			if (out_sup_ctrl != nullptr) *out_sup_ctrl = -1;
			for (const DuelCachedSlotData& s : vc.plr_slots)
			{
				if (contains_id(s.slot.instance_ids, perm_id))
				{
					return rect_center_f(s.slot.rect);
				}
			}
			for (const DuelCachedSlotData& s : vc.opp_slots)
			{
				if (contains_id(s.slot.instance_ids, perm_id))
				{
					return rect_center_f(s.slot.rect);
				}
			}
			const rules::Permanent* p = rules::find_permanent(this->match_, perm_id);
			if (p == nullptr) return std::nullopt;
			const rules::CardDef* def = this->catalog_.find(p->card_id);
			if (def != nullptr && def->type == rules::CardType::land)
			{
				const auto& badges = (p->controller == this->human_seat()) ? vc.plr_lands : vc.opp_lands;
				const rules::ManaColorList colors = rules::card_mana_colors(*def);
				if (!colors.empty())
				{
					for (const DuelLandBadge& b : badges)
					{
						if (!b.is_colorless && b.color == colors.front())
						{
							return rect_center_f(b.rect);
						}
					}
				}
				return (p->controller == this->human_seat())
					? rect_center_f(vc.layout.player_land_bar)
					: labrador::Vector2F(logical_width * 0.5f, vc.layout.opp_land_y + 10.0f);
			}
			if (def != nullptr &&
				(def->type == rules::CardType::artifact || def->type == rules::CardType::enchantment))
			{
				if (out_is_sup != nullptr) *out_is_sup = true;
				if (out_sup_ctrl != nullptr) *out_sup_ctrl = p->controller;
				return rect_center_f(p->controller == this->human_seat() ? vc.layout.player_sup_btn_rect : opp_sup_r);
			}
			return std::nullopt;
		};
		auto resolve_stack_target_pt = [&](const rules::Target& tgt, const labrador::Vector2F& stack_pt, std::size_t depth_from_top) -> std::optional<labrador::Vector2F>
		{
			switch (tgt.kind)
			{
			case rules::TargetKind::permanent:
				return perm_center_cached(tgt.id);
			case rules::TargetKind::player:
				return (tgt.id == this->opp_seat())
					? rect_center_f(vc.layout.opp_life_rect)
					: rect_center_f(vc.layout.player_life_rect);
			case rules::TargetKind::graveyard_card:
				for (int p = 0; p < 2; ++p)
				{
					const auto& ps = this->match_.players[static_cast<std::size_t>(p)];
					if (contains_id(ps.graveyard_ids, tgt.id))
					{
						return rect_center_f(p == this->opp_seat() ? vc.layout.opp_gy_btn_rect : vc.layout.player_gy_btn_rect);
					}
				}
				return std::nullopt;
			case rules::TargetKind::stack_item:
			{
				const float off = std::min(12.0f, static_cast<float>(depth_from_top) * 4.0f);
				return labrador::Vector2F(
					std::max(8.0f, vc.layout.stack_badge_rect.x - 10.0f - off),
					stack_pt.y + ((depth_from_top % 2u == 0u) ? 3.0f : -3.0f));
			}
			case rules::TargetKind::none:
				return std::nullopt;
			}
			return std::nullopt;
		};

		const labrador::Vector2F base_stack_pt = rect_center_f(vc.layout.stack_badge_rect);
		for (std::size_t i = 0; i < this->match_.stack.size(); ++i)
		{
			const rules::StackItem& item = this->match_.stack[i];
			const std::size_t depth_from_top = this->match_.stack.size() - 1u - i;
			const bool is_top = (depth_from_top == 0u);
			const labrador::Vector2F stack_pt(
				base_stack_pt.x - std::min(10.0f, static_cast<float>(depth_from_top) * 3.0f),
				base_stack_pt.y);
			const rules::CardDef* tdef = this->catalog_.find(item.card_id);
			const bool harmful = (item.kind == rules::StackItemKind::triggered_ability)
				? is_harmful_effect_kind(item.trigger_effect.kind)
				: (tdef != nullptr && is_harmful_effect_kind(tdef->effect.kind));
			if (item.source_permanent_id > 0)
			{
				if (const auto src_pt = perm_center_cached(item.source_permanent_id))
				{
					vc.live_links.push_back(DuelLiveLinkArrow{ *src_pt, stack_pt, true, false, is_top, false });
				}
			}
			if (const auto dst_pt = resolve_stack_target_pt(item.target, stack_pt, depth_from_top))
			{
				vc.live_links.push_back(DuelLiveLinkArrow{ stack_pt, *dst_pt, true, harmful, is_top, false });
			}
			if (const auto sec_pt = resolve_stack_target_pt(item.secondary_target, stack_pt, depth_from_top))
			{
				vc.live_links.push_back(DuelLiveLinkArrow{ stack_pt, *sec_pt, true, harmful, is_top, true });
			}
		}

		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.attached_to == 0) continue;
			bool host_is_sup = false;
			int host_sup_ctrl = -1;
			auto host_pt = perm_center_cached(perm.attached_to, &host_is_sup, &host_sup_ctrl);
			if (!host_pt.has_value()) continue;
			bool self_is_sup = false;
			int self_sup_ctrl = -1;
			const auto self_pt = perm_center_cached(perm.instance_id, &self_is_sup, &self_sup_ctrl);
			labrador::Vector2F from_pt = self_pt.has_value()
				? *self_pt
				: rect_center_f(perm.controller == this->human_seat() ? vc.layout.player_sup_btn_rect : opp_sup_r);
			if (host_is_sup && (self_is_sup || !self_pt.has_value()) && host_sup_ctrl == perm.controller)
			{
				const labrador::RectangleF& sup_rect = (perm.controller == this->human_seat())
					? vc.layout.player_sup_btn_rect
					: opp_sup_r;
				from_pt = labrador::Vector2F(sup_rect.x + 3.0f, sup_rect.y + 1.0f);
				*host_pt = labrador::Vector2F(sup_rect.x + sup_rect.width - 3.0f, sup_rect.y + 1.0f);
			}
			vc.live_links.push_back(DuelLiveLinkArrow{ from_pt, *host_pt, false, false, true, false });
		}

		// Equipped playmat cosmetic colors.
		vc.has_playmat_cosmetic = false;
		if (this->session_ && !this->session_->save.equipped_playmat_id.empty())
		{
			const world::CosmeticDef* pm = world::find_cosmetic(
				this->session_->pack, this->session_->save.equipped_playmat_id);
			if (pm != nullptr && pm->kind == world::CosmeticKind::playmat)
			{
				const PaletteColours& pal = this->session_->palette;
				vc.has_playmat_cosmetic = true;
				vc.playmat_primary = colour_from_hex_or(pm->primary_hex, pal.panel);
				vc.playmat_secondary = colour_from_hex_or(pm->secondary_hex, pal.bg);
				vc.playmat_accent = colour_from_hex_or(pm->accent_hex, pal.accent);
			}
		}

		// Puzzle / Tutorial / Coach banner cache.
		vc.puzzle_diff_label.clear();
		vc.puzzle_hint_label.clear();
		vc.puzzle_turns_left = 0;
		vc.puzzle_is_survive = false;
		if (!this->puzzle_mode_ || !this->academy_preset_.has_value())
		{
			vc.tutorial_hint.clear();
		}
		vc.coach_hint.clear();
		if (this->puzzle_mode_)
		{
			vc.puzzle_turns_left = std::max(0, this->puzzle_.turn_limit - this->match_.turn_number + 1);
			vc.puzzle_is_survive = (this->puzzle_.goal == rules::PuzzleGoal::survive);
			vc.puzzle_diff_label = std::string(world::to_string(this->puzzle_.difficulty));
			for (char& ch : vc.puzzle_diff_label)
			{
				if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
			}
			if (this->puzzle_hints_.size() > 1u)
			{
				const std::size_t shown = this->show_puzzle_hint_ ? this->puzzle_hint_level_ : 0u;
				vc.puzzle_hint_label = "CLUE " + std::to_string(shown) + "/" +
					std::to_string(this->puzzle_hints_.size());
			}
			else
			{
				vc.puzzle_hint_label = "HINT";
			}
		}
		else if (this->tutorial_mode_ && this->match_.phase != rules::Phase::mulligan)
		{
			vc.tutorial_hint = this->session_
				? tutorial_hint_for_pack(
					this->session_->pack,
					this->match_,
					this->catalog_,
					vc.is_targeting,
					this->selected_hand_index_.has_value())
				: tutorial_hint_for_state(
					this->match_,
					this->catalog_,
					vc.is_targeting,
					this->selected_hand_index_.has_value());
		}
		else if (this->session_ && this->session_->save.casual_assist &&
			this->match_.phase != rules::Phase::mulligan)
		{
			const CoachHintCacheKey key{
				true,
				this->seen_reload_generation_,
				this->human_seat(),
				this->match_.turn_number,
				this->match_.phase,
				this->match_.next_command_seq,
				this->match_.active_player,
				this->match_.priority_player,
				rules::match_over(this->match_),
				this->match_.stack.size(),
				this->match_.pending_triggers.size(),
				rules::needs_attacker_declaration(this->match_),
				rules::needs_blocker_declaration(this->match_),
				rules::needs_blocker_order(this->match_),
				rules::needs_cleanup_discard(this->match_),
				rules::needs_scry_choice(this->match_),
				rules::needs_forced_discard(this->match_),
				rules::needs_forced_sacrifice(this->match_, this->catalog_),
				rules::needs_land_fetch(this->match_),
				rules::needs_trigger_target(this->match_),
			};
			if (!(this->coach_hint_cache_key_ == key))
			{
				this->cached_coach_hint_ = this->compute_coach_hint();
				this->coach_hint_cache_key_ = key;
			}
			vc.coach_hint = this->cached_coach_hint_;
		}

		// Auto-pass / bluff-hold / yield button cache.
		const rules::AutoPassMode ap_mode = p0.auto_pass_mode;
		if (ap_mode == rules::AutoPassMode::hold_priority_once)
		{
			vc.ctrl_label = "HOLD";
			vc.ctrl_active = true;
			vc.ctrl_accent = true;
		}
		else if (ap_mode == rules::AutoPassMode::pass_to_end)
		{
			vc.ctrl_label = "YIELD";
			vc.ctrl_active = true;
			vc.ctrl_accent = false;
		}
		else
		{
			vc.ctrl_label = "AUTO";
			vc.ctrl_active = false;
			vc.ctrl_accent = false;
		}

		// Bottom action bar cache.
		vc.primary_label = this->primary_button_label();
		vc.primary_enabled = this->primary_button_enabled();
		vc.primary_accent = vc.primary_enabled && !pc.active;
		vc.primary_small_font = false;
		vc.left_visible = false;
		vc.left_label.clear();
		vc.left_enabled = false;
		vc.left_active = false;
		vc.mid_visible = false;
		vc.mid_label.clear();
		vc.mid_enabled = false;
		vc.mid_active = false;
		vc.mid_accent = false;
		vc.use_cycle_widths = false;

		if (this->is_spectator_mode())
		{
			vc.left_visible = true;
			vc.left_label = this->spectator_paused_ ? "PLAY" : "PAUSE";
			vc.left_enabled = !rules::match_over(this->match_);
			vc.left_active = !this->spectator_paused_;

			vc.mid_visible = true;
			vc.mid_label = "STEP";
			vc.mid_enabled = !rules::match_over(this->match_);
			vc.mid_active = this->spectator_paused_;
			vc.mid_accent = this->spectator_paused_;

			vc.ctrl_label = std::to_string(this->spectator_speed_) + "x";
			vc.ctrl_active = (this->spectator_speed_ > 1);
			vc.ctrl_accent = (this->spectator_speed_ == 4);

			vc.primary_label = this->spectator_peek_hands_ ? "HIDE HANDS" : "PEEK HANDS";
			vc.primary_enabled = true;
			vc.primary_accent = this->spectator_peek_hands_;
			vc.primary_small_font = true;
		}
		else if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			const std::vector<int> elig = !this->selected_attacker_stack_card_id_.empty()
				? this->eligible_stack_attackers(this->selected_attacker_stack_card_id_)
				: std::vector<int>{};
			if (elig.size() > 1)
			{
				int cur_atk = 0;
				for (const int id : elig)
				{
					if (contains_id(this->pending_attackers_, id)) ++cur_atk;
				}
				vc.left_visible = true;
				vc.left_label = "-1 TKN";
				vc.left_enabled = cur_atk > 0;
				vc.mid_visible = true;
				vc.mid_label = "ALL " + std::to_string(elig.size());
				vc.mid_enabled = true;
				vc.mid_active = cur_atk == static_cast<int>(elig.size());
			}
			else
			{
				vc.left_visible = true;
				vc.left_label = "ALL ATK";
				vc.left_enabled = true;
				if (!this->pending_attackers_.empty())
				{
					vc.mid_visible = true;
					vc.mid_label = "CLEAR";
					vc.mid_enabled = true;
				}
			}
		}
		else if (!this->target_flow_.state().active &&
			this->selected_hand_index_.has_value() && *this->selected_hand_index_ < p0.hand.size())
		{
			const rules::CardDef* sel = this->catalog_.find(p0.hand[*this->selected_hand_index_]);
			const bool is_land = sel != nullptr && sel->type == rules::CardType::land;
			const bool can_act = !vc.human_needs_trigger && (is_land
				? rules::can_play_land(this->match_, this->catalog_, this->human_seat(), *this->selected_hand_index_)
				: rules::can_cast_card(this->match_, this->catalog_, this->human_seat(), *this->selected_hand_index_));
			vc.left_visible = true;
			vc.left_label = is_land ? "PLAY" : "CAST";
			vc.left_enabled = can_act;
			vc.left_active = can_act;
			if (sel != nullptr && sel->cycling_cost.has_value())
			{
				const bool can_cyc = !vc.human_needs_trigger &&
					rules::can_cycle_card(this->match_, this->catalog_, this->human_seat(), *this->selected_hand_index_);
				vc.use_cycle_widths = true;
				vc.mid_visible = true;
				vc.mid_label = "CYC " + rules::format_mana_cost(*sel->cycling_cost);
				vc.mid_enabled = can_cyc;
				vc.mid_accent = can_cyc;
			}
			else
			{
				vc.mid_visible = true;
				vc.mid_label = "INFO";
				vc.mid_enabled = true;
			}
		}
	}

	void DuelState::update(float dt)
	{
		if (this->exit_or_push_queued_)
		{
			return;
		}
		this->session_->poll_audio(dt);
		this->sync_pack_reload();
		this->focus_pulse_ += dt;

		if (this->toast_timer_ > 0.0f)
		{
			const bool was_visible = true;
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
			if (was_visible && this->toast_timer_ <= 0.0f)
			{
				this->mark_view_cache_dirty();
			}
		}
		if (this->session_->save.reduce_motion)
		{
			this->player_life_flash_ = 0.0f;
			this->opp_life_flash_ = 0.0f;
			this->perm_flashes_.clear();
			this->perm_pop_ins_.clear();
			this->trigger_pulses_.clear();
		}
		else
		{
			this->player_life_flash_ = std::max(0.0f, this->player_life_flash_ - dt * 2.5f);
			this->opp_life_flash_ = std::max(0.0f, this->opp_life_flash_ - dt * 2.5f);
			decay_anim_list(this->perm_flashes_, dt);
			decay_anim_list(this->perm_pop_ins_, dt);
			decay_anim_list(this->trigger_pulses_, dt);
		}

		if (this->selected_hand_index_.has_value() &&
			*this->selected_hand_index_ >= this->match_.players[this->human_seat_idx()].hand.size())
		{
			this->selected_hand_index_.reset();
			this->mark_view_cache_dirty();
		}

		if (this->modals_.has(DuelModalKind::stack_popup) && this->match_.stack.empty())
		{
			this->modals_.close_kind(DuelModalKind::stack_popup);
			if (this->target_flow_.counter_target_mode())
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Counter cancelled"));
			}
			else
			{
				this->mark_view_cache_dirty();
			}
		}
		if (!this->selected_attacker_stack_card_id_.empty() &&
			(!rules::needs_attacker_declaration(this->match_) ||
				this->match_.active_player != this->human_seat()))
		{
			this->selected_attacker_stack_card_id_.clear();
			this->mark_view_cache_dirty();
		}

		if (this->ability_picker_perm_id_ >= 0)
		{
			const auto ab_list = this->activatable_abilities(this->ability_picker_perm_id_);
			if (rules::match_over(this->match_) || ab_list.empty())
			{
				this->close_ability_picker();
			}
			else
			{
				this->ability_picker_indices_ = ab_list;
			}
		}

		this->modals_.sync_choice_overlay(this->active_choice_overlay());

		const labrador::Keyboard& keyboard = *this->session_->app->keyboard();
		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->session_->app->mouse(), *this->session_->app->touch(),
			this->camera_, this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);
		this->update_foil_tilt(dt, ptr, ui);

		bool consumed_peek_release = false;
		if (!ptr.held && this->modals_.release_peek_hold())
		{
			this->session_->audio.play_sfx(SfxId::ui_back, 0.7f);
			this->mark_view_cache_dirty();
			consumed_peek_release = true;
		}

		// Keyboard-only duel convenience shortcuts.
		UiInputSnapshot effective_ui = ui;
		auto suppress_nav_action = [&effective_ui](UiNavAction action) noexcept
		{
			effective_ui.pressed[static_cast<std::size_t>(action)] = false;
			effective_ui.any_nav_input = false;
			for (const bool p : effective_ui.pressed)
			{
				if (p)
				{
					effective_ui.any_nav_input = true;
					break;
				}
			}
			if (!effective_ui.any_nav_input)
			{
				for (const bool h : effective_ui.held)
				{
					if (h)
					{
						effective_ui.any_nav_input = true;
						break;
					}
				}
			}
		};
		if (keyboard.pressed(labrador::Key::c) &&
			!this->is_spectator_mode() &&
			this->match_.phase != rules::Phase::mulligan &&
			this->can_toggle_utility_modal() &&
			!rules::match_over(this->match_))
		{
			this->cycle_auto_pass_mode();
		}
		if (keyboard.pressed(labrador::Key::z) &&
			this->puzzle_mode_ &&
			this->modals_.empty() &&
			!rules::match_over(this->match_))
		{
			(void)this->pop_puzzle_undo_snapshot();
			suppress_nav_action(UiNavAction::alt_x);
		}
		if (keyboard.pressed(labrador::Key::r) &&
			this->modals_.top_kind() == DuelModalKind::inspector)
		{
			this->inspector_show_reminders_ = !this->inspector_show_reminders_;
			this->clamp_inspector_scroll();
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		if (keyboard.pressed(labrador::Key::i))
		{
			(void)this->inspect_focused_target();
		}
		if (keyboard.pressed(labrador::Key::p) &&
			this->modals_.empty() &&
			this->active_choice_overlay() != ChoiceOverlayKind::none)
		{
			this->modals_.toggle_peek();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->mark_view_cache_dirty();
			suppress_nav_action(UiNavAction::start);
		}
		if (this->can_toggle_utility_modal())
		{
			if (keyboard.pressed(labrador::Key::h))
			{
				this->toggle_rules_help();
			}
			else if (keyboard.pressed(labrador::Key::l) &&
				this->match_.phase != rules::Phase::mulligan)
			{
				if (this->modals_.has(DuelModalKind::log))
				{
					this->modals_.close_kind(DuelModalKind::log);
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->mark_view_cache_dirty();
				}
				else
				{
					this->open_log_modal();
				}
			}
			else if (keyboard.pressed(labrador::Key::g) &&
				this->match_.phase != rules::Phase::mulligan)
			{
				if (this->modals_.has(DuelModalKind::graveyard))
				{
					this->modals_.close_kind(DuelModalKind::graveyard);
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->mark_view_cache_dirty();
				}
				else
				{
					this->open_graveyard_modal(this->human_seat());
				}
			}
		}
		if (const int digit = pressed_digit_hotkey(keyboard); digit > 0)
		{
			(void)this->handle_digit_hotkey(digit);
		}

		if (this->primary_confirm_armed_)
		{
			this->primary_confirm_timer_ = std::max(0.0f, this->primary_confirm_timer_ - dt);
			this->primary_confirm_debounce_timer_ = std::max(0.0f, this->primary_confirm_debounce_timer_ - dt);
			if (this->primary_confirm_timer_ <= 0.0f || !this->primary_confirm_active())
			{
				this->clear_primary_confirm();
				this->mark_view_cache_dirty();
			}
		}
		if (this->self_target_confirm_armed_)
		{
			this->self_target_confirm_timer_ = std::max(0.0f, this->self_target_confirm_timer_ - dt);
			this->self_target_confirm_debounce_timer_ = std::max(0.0f, this->self_target_confirm_debounce_timer_ - dt);
			if (this->self_target_confirm_timer_ <= 0.0f || !this->target_flow_.awaiting_target())
			{
				this->clear_self_target_confirm();
			}
		}

		if (this->sync_forced_prompt_cursor())
		{
			suppress_nav_action(UiNavAction::confirm);
		}
		const bool nav_moved = effective_ui.any_nav_input &&
			(effective_ui.is_pressed(UiNavAction::left) || effective_ui.is_pressed(UiNavAction::right) ||
				effective_ui.is_pressed(UiNavAction::up) || effective_ui.is_pressed(UiNavAction::down) ||
				effective_ui.is_pressed(UiNavAction::tab_prev) || effective_ui.is_pressed(UiNavAction::tab_next) ||
				effective_ui.is_pressed(UiNavAction::back) || effective_ui.is_pressed(UiNavAction::confirm));
		const bool nav_handled = this->handle_ui_nav(effective_ui);
		if (this->exit_or_push_queued_)
		{
			return;
		}

		// Forward mouse wheel to any active PagedListModal.
		if (!nav_handled && (!this->modals_.empty() || this->ability_picker_perm_id_ >= 0))
		{
			this->handle_modal_wheel(ptr.wheel_delta);
		}

		bool right_handled = false;
		if (!nav_handled && ptr.right_pressed)
		{
			this->handle_right_click(ptr.pos);
			right_handled = true;
		}

		const ChoiceOverlayKind active_choice = this->active_choice_overlay();
		const DuelModalKind top_modal = this->modals_.top_kind();
		const bool tap_only_mode = this->session_->save.tap_only_mode;
		const bool tap_rel = effective_tap_released(ptr, tap_only_mode);
		const labrador::Vector2F tap_pos = effective_tap_pos(ptr, tap_only_mode);

		// Press-and-hold on PEEK button temporarily collapses the active choice modal.
		if (!nav_handled && !right_handled && !consumed_peek_release &&
			top_modal == DuelModalKind::none &&
			this->ability_picker_perm_id_ < 0 &&
			active_choice != ChoiceOverlayKind::none &&
			!this->modals_.peek_active() &&
			ptr.long_pressed)
		{
			const labrador::RectangleF peek_btn =
				choice_peek_btn_rect(active_choice, this->view_height_, this->safe_top_, this->safe_bottom_);
			if (contains(peek_btn, ptr.pos))
			{
				this->modals_.set_peek(true, true);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
				consumed_peek_release = true;
			}
		}

		if (nav_handled || right_handled || consumed_peek_release)
		{
		}
		else if (top_modal == DuelModalKind::inspector)
		{
			if (!tap_only_mode && ptr.dragging && std::abs(ptr.drag_step.y) > 0.01f)
			{
				this->inspector_scroll_ -= ptr.drag_step.y;
				this->clamp_inspector_scroll();
			}
			else if (tap_rel)
			{
				const InspectorModalData* insp = this->modals_.top_as<InspectorModalData>();
				const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
				const labrador::RectangleF act_btn(24.0f, frame_y + 332.0f, 240.0f, 34.0f);
				const labrador::RectangleF rem_btn = inspector_rem_btn_rect(this->view_height_);
				const int insp_pid = (insp != nullptr) ? insp->perm_id : -1;
				const bool can_activate_from_insp =
					!this->target_flow_.state().active && !this->human_needs_trigger_target();
				const std::vector<std::size_t> ab_list = (insp_pid >= 0 && can_activate_from_insp)
					? this->activatable_abilities(insp_pid)
					: std::vector<std::size_t>{};
				if (contains(rem_btn, tap_pos))
				{
					this->inspector_show_reminders_ = !this->inspector_show_reminders_;
					this->clamp_inspector_scroll();
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (!ab_list.empty() && contains(act_btn, tap_pos))
				{
					this->close_inspector();
					(void)this->activate_or_pick_ability(insp_pid);
				}
				else
				{
					this->close_inspector();
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
			}
		}
		else if (this->ability_picker_perm_id_ >= 0 && this->modals_.empty())
		{
			if (tap_rel) this->handle_ability_picker_tap(tap_pos);
		}
		else if (top_modal == DuelModalKind::menu)
		{
			if (tap_rel) this->handle_menu_tap(tap_pos);
		}
		else if (rules::match_over(this->match_))
		{
			if (tap_rel) this->handle_result_tap(tap_pos);
		}
		else if (top_modal == DuelModalKind::rules_help)
		{
			if (tap_rel)
			{
				if (RulesHelpModalData* hm = this->modals_.top_as<RulesHelpModalData>())
				{
					const RulesHelpLayout hl =
						compute_rules_help_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
					const RulesHelpAction act = handle_rules_help_tap(
						hl, *hm, tap_pos, this->active_mode_row_count());
					if (act == RulesHelpAction::closed)
					{
						this->modals_.close_kind(DuelModalKind::rules_help);
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->mark_view_cache_dirty();
					}
					else if (act != RulesHelpAction::none)
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->mark_view_cache_dirty();
					}
				}
			}
		}
		else if (top_modal == DuelModalKind::log)
		{
			if (tap_rel) this->handle_log_tap(tap_pos);
		}
		else if (top_modal == DuelModalKind::support)
		{
			if (tap_rel) this->handle_support_tap(tap_pos);
		}
		else if (top_modal == DuelModalKind::graveyard)
		{
			if (tap_rel) this->handle_graveyard_tap(tap_pos);
		}
		else if (top_modal == DuelModalKind::stack_popup)
		{
			if (tap_rel) this->handle_stack_popup_tap(tap_pos);
		}
		else if (top_modal == DuelModalKind::stack_picker)
		{
			if (tap_rel) this->handle_stack_picker_tap(tap_pos);
		}
		else if (active_choice == ChoiceOverlayKind::scry)
		{
			if (tap_rel) this->handle_scry_tap(tap_pos);
		}
		else if (active_choice == ChoiceOverlayKind::land_fetch)
		{
			if (tap_rel) this->handle_land_fetch_tap(tap_pos);
		}
		else if (this->human_needs_forced_sacrifice())
		{
			if (tap_rel)
			{
				if (contains(this->current_layout().menu_btn_rect, tap_pos))
				{
					this->modals_.open_menu();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->mark_view_cache_dirty();
				}
				else
				{
					this->dispatch_target_tap(tap_pos);
				}
			}
		}
		else if (this->human_needs_forced_discard())
		{
			if (tap_rel)
			{
				if (contains(this->current_layout().menu_btn_rect, tap_pos))
				{
					this->modals_.open_menu();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->mark_view_cache_dirty();
				}
				else
				{
					const auto layout = this->compute_hand_layout();
					if (const std::optional<std::size_t> hit = this->hit_test_hand_card(layout, tap_pos))
					{
						(void)this->execute_forced_discard(*hit);
					}
				}
			}
		}
		else if (active_choice == ChoiceOverlayKind::modal_choice)
		{
			if (tap_rel) this->handle_modal_picker_tap(tap_pos);
		}
		else if (active_choice == ChoiceOverlayKind::x_stepper)
		{
			if (tap_rel) this->handle_x_stepper_tap(tap_pos);
		}
		else if (this->target_flow_.awaiting_sac_perm())
		{
			if (tap_rel)
			{
				if (contains(this->current_layout().pass_btn, tap_pos))
				{
					this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
				}
				else
				{
					this->handle_additional_cost_sac_tap(tap_pos);
				}
			}
		}
		else if (this->target_flow_.awaiting_discard_hand())
		{
			if (tap_rel)
			{
				if (contains(this->current_layout().pass_btn, tap_pos))
				{
					this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
				}
				else
				{
					this->handle_additional_cost_discard_tap(tap_pos);
				}
			}
		}
		else if (this->match_.phase == rules::Phase::mulligan && !this->is_spectator_mode())
		{
			if (tap_rel) this->handle_mulligan_tap(tap_pos);
		}
		else if (this->is_spectator_mode())
		{
			if (ptr.long_pressed)
			{
				this->handle_long_press(ptr.pos);
			}
			else if (tap_rel)
			{
				const DuelLayoutRects layout = this->current_layout();
				if (contains(layout.menu_btn_rect, tap_pos))
				{
					this->clear_drag();
					this->session_->stop_rumble();
					this->modals_.open_menu(MenuConfirmAction::none, 1);
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->mark_view_cache_dirty();
				}
				else if (contains(layout.help_btn_rect, tap_pos))
				{
					this->toggle_rules_help();
				}
				else if (!this->view_cache_.modifier_short_tag.empty() &&
					contains(layout.modifier_badge_rect, tap_pos))
				{
					this->toggle_rules_help(3);
				}
				else if (contains(layout.log_btn_rect, tap_pos))
				{
					this->open_log_modal();
				}
				else if (contains(layout.opp_gy_btn_rect, tap_pos))
				{
					this->open_graveyard_modal(this->opp_seat());
				}
				else if (contains(layout.opp_exile_rect, tap_pos))
				{
					this->open_exile_modal(this->opp_seat());
				}
				else if (contains(duel_opp_sup_rect(layout, !this->view_cache_.modifier_short_tag.empty()), tap_pos))
				{
					this->open_support_modal(this->opp_seat());
				}
				else if (contains(layout.player_gy_btn_rect, tap_pos))
				{
					this->open_graveyard_modal(this->human_seat());
				}
				else if (contains(layout.player_exile_rect, tap_pos))
				{
					this->open_exile_modal(this->human_seat());
				}
				else if (contains(layout.player_sup_btn_rect, tap_pos))
				{
					this->open_support_modal(this->human_seat());
				}
				else if (!this->match_.stack.empty() && contains(layout.stack_badge_rect, tap_pos))
				{
					this->modals_.open_stack_popup();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->mark_view_cache_dirty();
				}
				else if (this->handle_spectator_tap(tap_pos))
				{
				}
				else
				{
					(void)this->inspect_card_at(tap_pos);
				}
			}
		}
		else
		{
			if (tap_only_mode && this->drag_kind_ != DragKind::none)
			{
				this->clear_drag();
			}
			if (!tap_only_mode && ptr.drag_started)
			{
				this->handle_drag_started(ptr);
			}
			else if (this->drag_kind_ != DragKind::none)
			{
				if (ptr.dragging) this->handle_drag_move(ptr);
				if (ptr.drag_released) this->handle_drag_released(ptr);
				else if (!ptr.held) this->clear_drag();
			}
			else if (ptr.long_pressed)
			{
				this->handle_long_press(ptr.pos);
			}
			else if (tap_rel)
			{
				const DuelLayoutRects layout = this->current_layout();
				const bool has_selected_cycling =
					this->selected_hand_index_.has_value() &&
					!rules::needs_attacker_declaration(this->match_) &&
					this->match_.players[this->human_seat_idx()].hand.size() > *this->selected_hand_index_ &&
					this->catalog_.find(this->match_.players[this->human_seat_idx()].hand[*this->selected_hand_index_]) != nullptr &&
					this->catalog_.find(this->match_.players[this->human_seat_idx()].hand[*this->selected_hand_index_])->cycling_cost.has_value();
				if (this->handle_puzzle_hud_tap(tap_pos))
				{
				}
				else if (contains(layout.menu_btn_rect, tap_pos))
				{
					this->clear_primary_confirm();
					this->clear_drag();
					this->session_->stop_rumble();
					this->modals_.open_menu(MenuConfirmAction::none, 1);
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->mark_view_cache_dirty();
				}
				else if (contains(layout.help_btn_rect, tap_pos))
				{
					this->toggle_rules_help();
				}
				else if (!this->view_cache_.modifier_short_tag.empty() &&
					contains(layout.modifier_badge_rect, tap_pos))
				{
					this->toggle_rules_help(3);
				}
				else if (contains(layout.log_btn_rect, tap_pos))
				{
					this->open_log_modal();
				}
				else if (contains(layout.opp_gy_btn_rect, tap_pos))
				{
					this->open_graveyard_modal(this->opp_seat());
				}
				else if (contains(layout.opp_exile_rect, tap_pos))
				{
					this->open_exile_modal(this->opp_seat());
				}
				else if (contains(duel_opp_sup_rect(layout, !this->view_cache_.modifier_short_tag.empty()), tap_pos))
				{
					this->open_support_modal(this->opp_seat());
				}
				else if (contains(layout.player_gy_btn_rect, tap_pos))
				{
					this->open_graveyard_modal(this->human_seat());
				}
				else if (contains(layout.player_exile_rect, tap_pos))
				{
					this->open_exile_modal(this->human_seat());
				}
				else if (contains(layout.player_sup_btn_rect, tap_pos))
				{
					this->open_support_modal(this->human_seat());
				}
				else if (!this->match_.stack.empty() && contains(layout.stack_badge_rect, tap_pos))
				{
					this->modals_.open_stack_popup();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->mark_view_cache_dirty();
				}
				else if (this->handle_phase_pip_tap(tap_pos))
				{
				}
				else if (contains(layout.ctrl_btn, tap_pos))
				{
					this->cycle_auto_pass_mode();
				}
				else if (!this->puzzle_mode_ && !this->tutorial_mode_ &&
					!this->view_cache_.coach_hint.empty() &&
					contains(layout.tutorial_banner_rect, tap_pos))
				{
					this->show_toast(this->view_cache_.coach_hint, 3.0f);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (this->human_needs_trigger_target())
				{
					if (!contains(layout.bottom_bar, tap_pos))
					{
						this->dispatch_target_tap(tap_pos);
					}
				}
				else if (contains(layout.pass_btn, tap_pos) && this->primary_button_enabled())
				{
					this->trigger_primary_action();
				}
				else if (this->target_flow_.is_targeting(this->match_, this->human_seat()))
				{
					if (!contains(layout.bottom_bar, tap_pos))
					{
						this->dispatch_target_tap(tap_pos);
					}
				}
				else if (has_selected_cycling && !this->target_flow_.state().active &&
					contains(layout.cycle_mid_btn, tap_pos))
				{
					this->try_cycle_selected_card();
				}
				else if (has_selected_cycling && !this->target_flow_.state().active &&
					contains(layout.cycle_left_btn, tap_pos))
				{
					this->try_play_or_begin_targeting(*this->selected_hand_index_);
				}
				else if (!has_selected_cycling && !this->target_flow_.state().active &&
					contains(layout.mid_action_btn, tap_pos))
				{
					this->execute_bottom_mid_action();
				}
				else if (!has_selected_cycling && !this->target_flow_.state().active &&
					contains(layout.left_action_btn, tap_pos))
				{
					this->execute_bottom_left_action();
				}
				else if (in_duel_hand_band(layout, tap_pos.y))
				{
					this->handle_hand_tap(tap_pos);
				}
				else if (contains(layout.bottom_bar, tap_pos))
				{
					// Swallow taps in bottom-bar gaps or on disabled bottom-bar buttons.
				}
				else
				{
					this->handle_board_tap(tap_pos);
				}
			}
		}

		if (this->exit_or_push_queued_)
		{
			return;
		}

		// Re-sync peek state if choice overlay opened or closed during input.
		this->modals_.sync_choice_overlay(this->active_choice_overlay());
		if (this->show_puzzle_hint_ &&
			(!this->modals_.empty() ||
				this->ability_picker_perm_id_ >= 0 ||
				this->active_choice_overlay() != ChoiceOverlayKind::none ||
				rules::match_over(this->match_)))
		{
			this->show_puzzle_hint_ = false;
			this->mark_view_cache_dirty();
		}

		const bool modal_open =
			!this->modals_.empty() ||
			this->ability_picker_perm_id_ >= 0 ||
			this->target_flow_.awaits_modal_overlay();

		this->vfx_.update(dt, this->session_->save.reduce_motion);
		this->transition_.update(dt, this->session_->save.reduce_motion);
		if (modal_open || rules::match_over(this->match_) ||
			this->match_.phase == rules::Phase::mulligan)
		{
			this->clear_drag();
		}

		// Time-sliced AI stepping using AiThinkJob (supports AI-vs-AI Spectator mode via seat_is_ai_[2]).
		if (!modal_open && !rules::match_over(this->match_))
		{
			const int ai_seat = this->active_ai_seat();
			const bool spectator = this->is_spectator_mode();
			const bool spec_can_step = !spectator || !this->spectator_paused_ || this->spectator_step_requested_;

			if (ai_seat >= 0)
			{
				if (spec_can_step)
				{
					const rules::AiDifficulty tier = this->seat_ai_tiers_[static_cast<std::size_t>(ai_seat)];
					const float speed_div = spectator ? static_cast<float>(std::max(1, this->spectator_speed_)) : 1.0f;
					const float delay = this->current_ai_step_delay() / speed_div;
					this->ai_timer_ -= dt;
					const bool job_stale =
						!this->ai_think_job_.active ||
						this->ai_think_job_.ai_player != ai_seat ||
						this->ai_think_job_.difficulty != tier ||
						this->ai_think_job_.turn_number != this->match_.turn_number ||
						this->ai_think_job_.phase != this->match_.phase ||
						this->ai_think_job_.active_player != this->match_.active_player ||
						this->ai_think_job_.priority_player != this->match_.priority_player ||
						this->ai_think_job_.command_seq != this->match_.next_command_seq ||
						this->ai_think_job_.stack_size != this->match_.stack.size();
					if (job_stale)
					{
						rules::begin_ai_think(this->ai_think_job_, this->match_, ai_seat, tier);
					}
					if (!this->ai_think_job_.ready)
					{
						(void)rules::step_ai_think(
							this->ai_think_job_, this->match_, this->catalog_,
							this->spectator_step_requested_ ? 16 : ai_sims_per_tick);
					}
					if ((this->spectator_step_requested_ || this->ai_timer_ <= 0.0f) && this->ai_think_job_.ready)
					{
						std::string summary;
						bool complete = false;
						if (rules::step_ai_budgeted(
							this->match_, this->catalog_, ai_seat,
							this->ai_think_job_, ai_sims_per_tick, &summary, tier, &complete))
						{
							if (this->spectator_step_requested_)
							{
								this->spectator_step_requested_ = false;
							}
							if (!summary.empty() && summary != "AI waits")
							{
								this->show_toast(
									spectator ? ("S" + std::to_string(ai_seat) + ": " + summary) : summary,
									1.4f);
							}
							this->enforce_puzzle_turn_limit();
							this->check_match_finished();
							this->mark_view_cache_dirty();
						}
						this->ai_timer_ = delay;
						this->auto_pass_timer_ = this->current_auto_pass_delay();
					}
				}
			}
			else
			{
				if (this->ai_think_job_.active)
				{
					this->ai_think_job_.reset();
				}
				if (!spectator &&
					!this->target_flow_.is_busy(this->match_, this->human_seat()) &&
					rules::should_auto_pass(this->match_, this->catalog_, this->human_seat(), false))
				{
					this->auto_pass_timer_ -= dt;
					if (this->auto_pass_timer_ <= 0.0f)
					{
						rules::pass_priority(this->match_, this->catalog_, this->human_seat());
						this->ai_timer_ = this->current_ai_step_delay();
						this->auto_pass_timer_ = this->current_auto_pass_delay();
						this->enforce_puzzle_turn_limit();
						this->check_match_finished();
						this->mark_view_cache_dirty();
					}
				}
				else
				{
					this->auto_pass_timer_ = this->current_auto_pass_delay();
				}
			}
		}

		(void)this->sync_forced_prompt_cursor();
		this->observe_match_feedback();
		this->refresh_view_cache();
		this->announce_aria_if_needed(nav_moved);
	}

	void DuelState::on_window_size_changed(int, int)
	{
		if (this->session_)
		{
			this->session_->sync_post_fx();
		}
		this->refresh_view();
		this->refresh_view_cache();
	}

	void DuelState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours& pal = this->session_->palette;
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const labrador::FontHandle list_small_font = route_accessible_font(small_font);
		const labrador::FontHandle scry_name_font = route_accessible_font(mono_font);
		const bool reduce_motion = this->session_->save.reduce_motion;
		const PackAssets* assets = &this->session_->assets;

		list.set_viewport(this->viewport_);
		const labrador::Vector2F shake = this->vfx_.shake_offset(reduce_motion);
		labrador::Camera shaken_cam = this->camera_;
		shaken_cam.translation = labrador::Vector2F(
			this->camera_.translation.x + shake.x,
			this->camera_.translation.y + shake.y);
		list.set_camera(shaken_cam);
		list.set_filter(labrador::TextureFilter::point);

		const float cam_scale = this->camera_.scale;
		const DuelViewCache& vc = this->view_cache_;
		const DuelLayoutRects& layout = vc.layout;
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			pal.bg);

		const auto& p0 = this->match_.players[this->human_seat_idx()];
		const auto& p1 = this->match_.players[this->opp_seat_idx()];
		const bool peek_active = this->modals_.peek_active();
		const ChoiceOverlayKind active_choice = this->active_choice_overlay();

		// === Equipped Playmat Surface ===
		if (vc.has_playmat_cosmetic)
		{
			const float mat_top = layout.opp_bar.y + layout.opp_bar.height;
			const float mat_h = std::max(0.0f, layout.player_land_bar.y - mat_top);
			if (mat_h > 8.0f)
			{
				const float tint = high_contrast_mode() ? 0.25f : 0.65f;
				const labrador::RectangleF mat_rect(2.0f, mat_top + 1.0f, logical_width - 4.0f, mat_h - 2.0f);
				list.draw_rect(mat_rect, vc.playmat_secondary.premultiplied(tint));
				draw_panel(list, mat_rect, vc.playmat_accent.premultiplied(0.45f),
					vc.playmat_primary.premultiplied(tint * 0.6f), 1.0f);
				const float inner_pad = 6.0f;
				draw_outline_rect(list,
					labrador::RectangleF(mat_rect.x + inner_pad, mat_rect.y + inner_pad,
						mat_rect.width - inner_pad * 2.0f, mat_rect.height - inner_pad * 2.0f),
					vc.playmat_accent.premultiplied(0.22f), 1.0f);
			}
		}

		// === Opponent Top Bar ===
		const bool show_gy_modal = this->modals_.find<GraveyardModalData>() != nullptr;
		const int gy_owner = show_gy_modal
			? modal_tab_to_seat(this->modals_.find<GraveyardModalData>()->list.owner, this->human_seat())
			: -1;
		const bool show_exile_view = show_gy_modal && this->zone_viewer_show_exile_ &&
			!this->target_flow_.graveyard_target_mode() &&
			!(!this->is_spectator_mode() && trigger_targets_graveyard(this->match_, this->human_seat()));
		draw_duel_top_bar(list, resources, mono_font, small_font, assets, layout, pal,
			DuelHudTopBarModel{
				this->npc_.name,
				this->npc_.portrait,
				p1.life,
				static_cast<int>(p1.hand.size()),
				static_cast<int>(p1.library.size()),
				static_cast<int>(p1.graveyard.size()),
				static_cast<int>(p1.exile.size()),
				vc.opp_is_legal_target,
				!reduce_motion && (this->opp_life_flash_ > 0.05f),
				this->modals_.has(DuelModalKind::rules_help),
				this->modals_.has(DuelModalKind::log),
				this->modals_.has(DuelModalKind::menu),
				!show_exile_view && gy_owner == this->opp_seat(),
				vc.modifier_short_tag,
				vc.opp_lands,
				cam_scale,
				vc.opp_support_count,
				this->modals_.find<SupportModalData>() != nullptr &&
					modal_tab_to_seat(this->modals_.find<SupportModalData>()->list.owner, this->human_seat()) == this->opp_seat(),
				show_exile_view && gy_owner == this->opp_seat(),
				vc.projected_opp_delta,
				vc.projected_opp_life,
				vc.projected_opp_lethal,
				this->focus_pulse_,
				reduce_motion,
				vc.opp_emblem_count,
				this->is_spectator_mode(),
			});

		// === Opponent & Player Creature Slots (single shared deferred text flush) ===
		for (const labrador::RectangleF& frame : vc.opp_slot_frames)
		{
			draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f), 1.0f);
		}
		for (const labrador::RectangleF& frame : vc.plr_slot_frames)
		{
			draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f), 1.0f);
		}

		this->scratch_slot_overlays_.clear();
		this->scratch_deferred_text_.clear();
		auto populate_and_draw_slots = [&](int controller, const std::vector<DuelCachedSlotData>& slots)
		{
			this->scratch_slot_batch_.clear();
			this->scratch_slot_batch_.reserve(slots.size());
			const std::size_t overlay_start = this->scratch_slot_overlays_.size();
			this->scratch_slot_overlays_.reserve(overlay_start + slots.size());

			for (const DuelCachedSlotData& data : slots)
			{
				const BoardSlotItem& slot = data.slot;
				const rules::Permanent* perm = rules::find_permanent(this->match_, data.representative_perm_id);
				const rules::CardDef* def = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
				if (perm == nullptr || def == nullptr)
				{
					continue;
				}

				float pop = 0.0f;
				float hit_flash = 0.0f;
				float trig_pulse = 0.0f;
				if (!reduce_motion)
				{
					for (const int id : slot.instance_ids)
					{
						pop = std::max(pop, anim_ratio(this->perm_pop_ins_, id));
						hit_flash = std::max(hit_flash, anim_ratio(this->perm_flashes_, id) * 0.65f);
						trig_pulse = std::max(trig_pulse, anim_ratio(this->trigger_pulses_, id));
					}
				}

				TileHighlight hl = TileHighlight::normal;
				if (data.is_sac_candidate) hl = TileHighlight::danger;
				else if (data.is_primary_fight) hl = TileHighlight::selected;
				else if (data.is_target) hl = TileHighlight::target;
				else if (data.is_selected_blocker || data.is_selected_stack) hl = TileHighlight::selected;
				else if (data.is_attacking) hl = TileHighlight::attacking;
				else if (data.is_can_attack) hl = TileHighlight::playable;
				else if (data.is_blocking) hl = TileHighlight::blocking;

				const float pop_offset_y = reduce_motion
					? 0.0f
					: ((controller == this->human_seat() ? 1.0f : -1.0f) * std::round(pop * 6.0f));
				const labrador::Vector2F lunge = this->vfx_.lunge_offset(
					data.representative_perm_id, reduce_motion);
				const labrador::RectangleF draw_rect(
					slot.rect.x + lunge.x, slot.rect.y + pop_offset_y + lunge.y, slot.rect.width, slot.rect.height);
				const float flash_alpha = reduce_motion ? 0.0f : std::max(hit_flash, pop * 0.42f);

				if (!reduce_motion && trig_pulse > 0.02f)
				{
					const float expand = 2.0f + std::round(trig_pulse * 2.0f);
					list.draw_rect(
						labrador::RectangleF(
							draw_rect.x - expand, draw_rect.y - expand,
							draw_rect.width + expand * 2.0f, draw_rect.height + expand * 2.0f),
						pal.accent.premultiplied(trig_pulse * 0.85f));
				}

				this->scratch_slot_batch_.push_back(CompactCreatureTileItem{
					draw_rect,
					perm,
					def,
					hl,
					flash_alpha,
					slot.is_token_stack ? &data.token_visual : nullptr,
					data.attached_count,
					!slot.is_token_stack && data.has_activatable_ability,
					data.foiled,
					this->foil_tilt_,
				});
				this->scratch_slot_overlays_.push_back(SlotOverlayEntry{ &data, draw_rect });
			}

			draw_compact_creature_tiles_batched(
				list, resources, small_font, this->scratch_slot_batch_, pal, assets,
				&this->match_, &this->catalog_, this->focus_pulse_,
				reduce_motion, &this->scratch_deferred_text_);
		};

		populate_and_draw_slots(this->opp_seat(), vc.opp_slots);
		const std::size_t plr_overlay_start = this->scratch_slot_overlays_.size();
		populate_and_draw_slots(this->human_seat(), vc.plr_slots);
		flush_deferred_ui_text(list, resources, this->scratch_deferred_text_);

		// === Center Phase Bar ===
		draw_duel_center_bar(list, resources, mono_font, small_font, layout, pal,
			DuelHudCenterBarModel{
				this->match_.turn_number,
				this->match_.active_player == this->human_seat(),
				this->match_.phase,
				vc.status_line,
				vc.status_accent || vc.human_needs_trigger,
				vc.status_danger,
				this->match_.stack.size(),
				cam_scale,
				this->match_.priority_player == this->human_seat(),
				p0.phase_stops,
				this->is_spectator_mode(),
			});

		auto draw_slot_overlays = [&](int controller, std::size_t begin_idx, std::size_t end_idx)
		{
			const float ward_min_y = layout.opp_bar.y + layout.opp_bar.height + 1.0f;
			for (std::size_t ov_i = begin_idx; ov_i < end_idx; ++ov_i)
			{
				const SlotOverlayEntry& ov = this->scratch_slot_overlays_[ov_i];
				const DuelCachedSlotData& data = *ov.data;
				const BoardSlotItem& slot = data.slot;
				const labrador::RectangleF& draw_rect = ov.draw_rect;

				if (!data.ward_label.empty())
				{
					const float ww = std::max(22.0f, measure_ui_text(resources, small_font, data.ward_label, cam_scale).x + 6.0f);
					const labrador::RectangleF wbox(
						draw_rect.x + draw_rect.width - ww - 1.0f,
						std::max(ward_min_y, draw_rect.y - 9.0f),
						ww, 10.0f);
					draw_ward_shield_badge(list, resources, small_font, wbox, data.ward_label, pal);
				}

				for (const CombatTradeBadge& tb : vc.trade_badges)
				{
					if (!contains_id(slot.instance_ids, tb.perm_id)) continue;
					const float bw = std::min(
						draw_rect.width + 6.0f,
						std::max(30.0f, measure_ui_text(resources, small_font, tb.label, cam_scale).x + 6.0f));
					const float badge_y = (controller == this->opp_seat())
						? (draw_rect.y + draw_rect.height - 1.0f)
						: std::min(layout.player_land_bar.y - 10.5f, draw_rect.y - 9.5f);
					const labrador::RectangleF bbox(
						std::floor(draw_rect.x + (draw_rect.width - bw) * 0.5f),
						badge_y, bw, 9.5f);
					draw_combat_trade_badge(list, resources, small_font, bbox,
						tb.self_dies, tb.opp_dies, tb.trample_damage, pal);
					if (tb.has_double_strike)
					{
						draw_double_strike_pill(list, resources, small_font, bbox, ward_min_y, pal);
					}
					break;
				}

				for (const DuelUnblockedFaceTag& ft : vc.face_tags)
				{
					if (!contains_id(slot.instance_ids, ft.perm_id)) continue;
					if (ft.is_trample) break; // Trample overflow already shown by combat trade badge.
					const std::string flbl = "FACE " + std::to_string(ft.damage);
					const float fw = std::min(
						draw_rect.width + 8.0f,
						std::max(30.0f, measure_ui_text(resources, small_font, flbl, cam_scale).x + 6.0f));
					const float fy = (controller == this->human_seat())
						? std::max(layout.center_bar.y + layout.center_bar.height + 1.0f, draw_rect.y - 10.0f)
						: std::min(layout.center_bar.y - 10.0f, draw_rect.y + draw_rect.height - 1.0f);
					const labrador::RectangleF fbox(
						std::floor(draw_rect.x + (draw_rect.width - fw) * 0.5f), fy, fw, 9.5f);
					draw_panel(list, fbox,
						(colorblind_mode() || high_contrast_mode()) ? labrador::Colour(8, 10, 14) : pal.danger,
						pal.danger, 1.0f);
					draw_centered_text(list, resources, small_font, fbox, flbl,
						contrasting_ink(pal.danger));
					break;
				}

				for (const DuelBlockerOrderBadge& ob : vc.blocker_order_badges)
				{
					if (!contains_id(slot.instance_ids, ob.perm_id)) continue;
					const labrador::RectangleF obox(draw_rect.x + 2.0f, draw_rect.y + 2.0f, 18.0f, 13.0f);
					draw_panel(list, obox, pal.bg, pal.accent, 1.0f);
					draw_centered_text(list, resources, small_font, obox,
						"#" + std::to_string(ob.order_rank), contrasting_ink(pal.accent));
					break;
				}
			}
		};

		draw_slot_overlays(this->opp_seat(), 0u, plr_overlay_start);
		draw_slot_overlays(this->human_seat(), plr_overlay_start, this->scratch_slot_overlays_.size());

		// === Attack / Block Arrows ===
		for (const DuelArrowGroup& g : vc.arrow_groups)
		{
			const labrador::RectangleF& br = g.player_blocking
				? vc.plr_slots[static_cast<std::size_t>(g.src_idx)].slot.rect
				: vc.opp_slots[static_cast<std::size_t>(g.src_idx)].slot.rect;
			const labrador::RectangleF& ar = g.player_blocking
				? vc.opp_slots[static_cast<std::size_t>(g.dst_idx)].slot.rect
				: vc.plr_slots[static_cast<std::size_t>(g.dst_idx)].slot.rect;
			const labrador::Vector2F from(
				br.x + br.width * 0.5f,
				g.player_blocking ? br.y : (br.y + br.height));
			const labrador::Vector2F to(
				ar.x + ar.width * 0.5f,
				g.player_blocking ? (ar.y + ar.height) : ar.y);
			const labrador::Colour col = g.player_blocking ? pal.mana_colors[1] : pal.danger;
			draw_pixel_arrow(list, from, to, col, 2.5f);
			if (g.count > 1)
			{
				const std::string mult = "x" + std::to_string(g.count);
				const float mw = std::max(16.0f, measure_ui_text(resources, small_font, mult, cam_scale).x + 6.0f);
				const labrador::RectangleF pill(
					std::floor((from.x + to.x - mw) * 0.5f),
					std::floor((from.y + to.y - 10.0f) * 0.5f),
					mw, 10.0f);
				if (colorblind_mode()) draw_panel(list, pill, labrador::Colour(8, 10, 14), col, 1.0f);
				else list.draw_rect(pill, col);
				draw_centered_text(list, resources, small_font, pill, mult, contrasting_ink(col));
			}
		}

		// === Live Stack & Attachment Link Arrows ===
		for (const DuelLiveLinkArrow& lk : vc.live_links)
		{
			const float alpha = lk.is_stack
				? (lk.is_top_stack ? (lk.is_secondary ? 0.65f : 0.80f) : (lk.is_secondary ? 0.32f : 0.42f))
				: 0.58f;
			const labrador::Colour base_col = lk.is_stack
				? (lk.is_harmful ? pal.danger : (lk.is_secondary ? pal.mana_colors[1] : pal.accent))
				: pal.mana_colors[4];
			const float width = (lk.is_stack && lk.is_top_stack && !lk.is_secondary) ? 1.5f : 1.0f;
			draw_pixel_arrow(list, lk.from, lk.to, base_col.premultiplied(alpha), width);
		}

		// === Player Grouped Lands & Floating Mana ===
		draw_duel_land_strip(list, resources, small_font, layout, pal,
			DuelHudLandStripModel{
				vc.plr_lands,
				&p0.mana_pool,
				vc.can_undo_safe,
				vc.plr_land_totals.total,
				vc.plr_land_totals.untapped,
				vc.plr_land_totals.has_any_dual,
				vc.undo_kind,
				vc.undo_refund_color,
				this->focus_pulse_,
				this->session_->save.reduce_motion,
				vc.opp_emblem_count,
				this->is_spectator_mode(),
			});

		// === Player Status Strip ===
		const std::string_view equipped_avatar = this->session_->save.equipped_avatar_id;
		draw_duel_player_bar(list, resources, mono_font, small_font, layout, pal,
			DuelHudPlayerBarModel{
				p0.life,
				static_cast<int>(p0.hand.size()),
				static_cast<int>(p0.library.size()),
				vc.player_support_count,
				static_cast<int>(p0.exile.size()),
				static_cast<int>(p0.graveyard.size()),
				vc.plr_is_legal_target,
				!reduce_motion && (this->player_life_flash_ > 0.05f),
				this->modals_.has(DuelModalKind::support) || vc.support_targeting_equip,
				!show_exile_view && gy_owner == this->human_seat(),
				vc.has_flashback,
				show_exile_view && gy_owner == this->human_seat(),
				vc.projected_plr_delta,
				vc.projected_plr_life,
				vc.projected_plr_lethal,
				this->focus_pulse_,
				reduce_motion,
				this->session_->save.equipped_card_back_id,
				assets,
				equipped_avatar,
				this->is_spectator_mode() ? "S0" : "YOU",
				!equipped_avatar.empty() ? &draw_duel_avatar_chip : nullptr,
				&this->session_->pack,
				vc.plr_emblem_count,
				this->is_spectator_mode(),
			});

		// === Puzzle / Tutorial / Coach Banner Strip (or Seat 1 revealed hand in Spectator mode) ===
		if (this->is_spectator_mode() && this->spectator_peek_hands_)
		{
			draw_panel(list, layout.banner_strip, pal.accent, pal.panel_alt, 1.0f);
			draw_ui_text(list, small_font, "S1:",
				labrador::Vector2F(layout.banner_strip.x + 4.0f, layout.banner_strip.y + 7.0f),
				pal.accent);
			if (!p1.hand.empty())
			{
				const SpectatorHandChipLayout chips =
					compute_spectator_hand_chips(layout.banner_strip, p1.hand.size());
				float x = chips.start_x;
				for (std::size_t i = 0; i < chips.visible_count; ++i)
				{
					const rules::CardDef* hdef = this->catalog_.find(p1.hand[i]);
					const labrador::RectangleF chip(
						x, layout.banner_strip.y + 2.0f, chips.chip_w, layout.banner_strip.height - 4.0f);
					const labrador::Colour accent = hdef != nullptr ? card_accent_colour(*hdef, pal) : pal.border;
					draw_panel(list, chip, accent, pal.bg, 1.0f);
					draw_centered_text(list, resources, small_font, chip,
						truncate_text(resources, small_font, hdef != nullptr ? hdef->name : p1.hand[i], chip.width - 4.0f, cam_scale),
						pal.text);
					x += chips.chip_w + chips.chip_gap;
				}
				if (chips.has_overflow)
				{
					const labrador::RectangleF ov_chip(
						x, layout.banner_strip.y + 2.0f, chips.chip_w, layout.banner_strip.height - 4.0f);
					draw_panel(list, ov_chip, pal.accent, pal.panel_alt, 1.0f);
					draw_centered_text(list, resources, small_font, ov_chip,
						"+" + std::to_string(chips.overflow_count),
						pal.accent);
				}
			}
			else
			{
				draw_centered_text(list, resources, small_font, layout.banner_strip, "Empty hand", pal.text_muted);
			}
		}
		else
		{
			draw_duel_banner_strip(list, resources, small_font, layout, pal,
				DuelHudBannerModel{
					this->puzzle_mode_,
					vc.puzzle_turns_left,
					!this->puzzle_hints_.empty(),
					this->show_puzzle_hint_,
					vc.puzzle_diff_label,
					this->tutorial_mode_ && this->match_.phase != rules::Phase::mulligan,
					vc.tutorial_hint,
					cam_scale,
					vc.puzzle_hint_label,
					!this->puzzle_undo_stack_.empty(),
					!this->puzzle_mode_ && !this->tutorial_mode_ && !vc.coach_hint.empty(),
					vc.coach_hint,
					vc.puzzle_is_survive,
				});
		}

		// === Focus-Spread / Anti-Crowding Hand Fan (hidden card backs in Spectator mode unless PEEK HANDS) ===
		if (this->is_spectator_mode() && !this->spectator_peek_hands_)
		{
			for (const DuelCachedHandItem& item : vc.hand_items)
			{
				draw_card_back(list, resources, item.rect, pal, this->session_->save.equipped_card_back_id, assets);
			}
			if (!vc.hand_items.empty())
			{
				const labrador::RectangleF pill(
					std::floor((logical_width - 112.0f) * 0.5f),
					layout.hand_area.y + std::floor((layout.hand_area.height - 16.0f) * 0.5f),
					112.0f, 16.0f);
				draw_panel(list, pill, pal.border, pal.bg.premultiplied(0.90f), 1.0f);
				draw_centered_text(list, resources, small_font, pill, "HANDS HIDDEN", pal.text_muted);
			}
		}
		else
		{
			this->scratch_hand_batch_.clear();
			this->scratch_hand_batch_.reserve(vc.hand_items.size());
			for (const DuelCachedHandItem& item : vc.hand_items)
			{
				const rules::CardDef* def = this->catalog_.find(p0.hand[item.hand_index]);
				if (def == nullptr) continue;
				const bool selected = this->selected_hand_index_.has_value() &&
					*this->selected_hand_index_ == item.hand_index;
				this->scratch_hand_batch_.push_back(HandCardTileItem{
					item.rect,
					def,
					item.playable,
					selected,
					item.foiled,
					this->foil_tilt_,
				});
			}
			draw_hand_card_tiles_batched(
				list, resources, small_font, this->scratch_hand_batch_, pal, assets,
				this->focus_pulse_, reduce_motion, this->foil_tilt_);
		}

		// === Bottom Action Bar ===
		draw_duel_bottom_bar(list, resources, mono_font, small_font, layout, pal,
			DuelHudBottomBarModel{
				vc.left_visible,
				vc.left_label,
				vc.left_enabled,
				vc.left_active,
				vc.mid_visible,
				vc.mid_label,
				vc.mid_enabled,
				vc.mid_active,
				vc.mid_accent,
				vc.use_cycle_widths,
				vc.ctrl_active,
				vc.primary_label,
				vc.primary_enabled,
				vc.primary_accent,
				vc.ctrl_label,
				vc.ctrl_accent,
				vc.selected_shortfall_label,
				vc.primary_small_font,
			});
		if (vc.primary_confirm_active)
		{
			draw_outline_rect(list, layout.pass_btn, pal.danger, 2.0f);
		}

		// === Mulligan Overlay ===
		if (this->match_.phase == rules::Phase::mulligan && !this->is_spectator_mode())
		{
			const MulliganOverlayLayout ml =
				compute_mulligan_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.75f));
			draw_panel(list, ml.frame, pal.accent, pal.panel, 2.0f);
			const std::string hdr = !p0.mulligan_kept
				? "OPENING HAND"
				: (p0.bottom_cards_needed > 0
					? "BOTTOM " + std::to_string(p0.bottom_cards_needed) + " CARD(S)"
					: "WAITING...");
			draw_centered_text(list, resources, title_font, ml.header_rect, hdr, pal.accent);
			draw_centered_text(list, resources, small_font, ml.subheader_rect,
				p0.mulligan_kept ? "Tap card to put on bottom" : "Tap card to inspect",
				pal.text_muted);

			this->scratch_hand_batch_.clear();
			this->scratch_hand_batch_.reserve(p0.hand.size());
			const bool can_bottom = p0.mulligan_kept && p0.bottom_cards_needed > 0;
			for (std::size_t i = 0; i < p0.hand.size(); ++i)
			{
				const rules::CardDef* def = this->catalog_.find(p0.hand[i]);
				if (def == nullptr) continue;
				this->scratch_hand_batch_.push_back(HandCardTileItem{
					ml.card_rect(i, p0.hand.size()),
					def,
					can_bottom,
					false,
					(i < vc.mulligan_hand_foiled.size()) && vc.mulligan_hand_foiled[i],
					this->foil_tilt_,
				});
			}
			draw_hand_card_tiles_batched(
				list, resources, small_font, this->scratch_hand_batch_, pal, assets,
				this->focus_pulse_, reduce_motion, this->foil_tilt_);

			if (!p0.mulligan_kept)
			{
				draw_button(list, resources, mono_font, ml.keep_btn, "KEEP", pal, true, false, true);
				draw_button(list, resources, mono_font, ml.redraw_btn,
					"MULL (" + std::to_string(p0.mulligans_taken) + ")", pal);
			}

			if (this->tutorial_mode_)
			{
				const std::string hint = this->session_
					? tutorial_hint_for_pack(
						this->session_->pack,
						this->match_,
						this->catalog_,
						false,
						false)
					: tutorial_hint_for_state(
						this->match_,
						this->catalog_,
						false,
						false);
				draw_panel(list, ml.hint_rect, pal.accent, pal.bg, 1.0f);
				draw_centered_text(list, resources, small_font, ml.hint_rect,
					truncate_text(resources, small_font, hint, ml.hint_rect.width - 10.0f, cam_scale),
					pal.accent);
			}

			draw_button(list, resources, small_font, layout.menu_btn_rect, "MENU",
				pal, true, this->modals_.has(DuelModalKind::menu));
		}

		// === Puzzle Hint Overlay (below choice overlays and modals) ===
		if (this->puzzle_mode_ && this->show_puzzle_hint_ && !this->puzzle_wrapped_hints_.empty() &&
			this->modals_.empty() && this->ability_picker_perm_id_ < 0 &&
			active_choice == ChoiceOverlayKind::none && !rules::match_over(this->match_))
		{
			const std::size_t idx = std::clamp(
				this->puzzle_hint_level_ > 0 ? this->puzzle_hint_level_ - 1u : 0u,
				std::size_t{ 0 }, this->puzzle_wrapped_hints_.size() - 1u);
			const labrador::RectangleF& ho = layout.puzzle_hint_overlay;
			draw_panel(list, ho, pal.accent, pal.panel, 2.0f);
			const std::string hdr = (this->puzzle_wrapped_hints_.size() > 1u)
				? ("CLUE " + std::to_string(idx + 1u) + "/" + std::to_string(this->puzzle_wrapped_hints_.size()))
				: std::string("PUZZLE HINT");
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(ho.x, ho.y + 6.0f, ho.width, 18.0f),
				hdr, pal.accent);
			draw_clipped_text(
				list, list_small_font, this->puzzle_wrapped_hints_[idx],
				labrador::RectangleF(ho.x + 8.0f, ho.y + 26.0f, ho.width - 16.0f, ho.height - 46.0f),
				labrador::Vector2F(std::floor(ho.x + 10.0f), std::floor(ho.y + 28.0f)),
				pal.text);
			const char* hint_footer = (idx + 1u < this->puzzle_wrapped_hints_.size())
				? "Tap CLUE: next | tap box: close"
				: "Tap hint to close";
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(ho.x, ho.y + ho.height - 18.0f, ho.width, 14.0f),
				hint_footer, pal.text_muted);
		}

		// === Forced Discard / Sacrifice Banners (below all modals) ===
		if (this->modals_.empty() && this->ability_picker_perm_id_ < 0 &&
			active_choice == ChoiceOverlayKind::none && !rules::match_over(this->match_))
		{
			if (vc.human_needs_discard)
			{
				const int rem = this->match_.pending_discard()->remaining;
				const labrador::RectangleF banner(24.0f, layout.hand_area.y + 38.0f, 240.0f, 26.0f);
				draw_panel(list, banner, pal.danger, pal.bg, 1.5f);
				draw_centered_text(list, resources, mono_font, banner,
					"DISCARD " + std::to_string(rem) + " CARD(S) - TAP HAND", pal.danger);
			}

			if (vc.human_needs_sac)
			{
				const int rem = this->match_.pending_sacrifice()->remaining;
				const labrador::RectangleF banner(18.0f, layout.hand_area.y + 38.0f, 252.0f, 26.0f);
				draw_panel(list, banner, pal.danger, pal.bg, 1.5f);
				draw_centered_text(list, resources, mono_font, banner,
					"SACRIFICE " + std::to_string(rem) + " - TAP BOARD", pal.danger);
			}
		}

		// === Scry Overlay with Board-Peek ===
		if (this->modals_.empty() && this->ability_picker_perm_id_ < 0 &&
			!rules::match_over(this->match_) && active_choice == ChoiceOverlayKind::scry)
		{
			if (peek_active)
			{
				draw_choice_peek_banner(list, resources, mono_font, small_font, pal, layout,
					choice_peek_title(active_choice), cam_scale);
			}
			else
			{
				const ScryOverlayLayout sl =
					compute_scry_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				const auto& scry = *this->match_.pending_scry();
				const std::string& cid = scry.cards.front();
				list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.70f));
				draw_panel(list, sl.frame, pal.accent, pal.panel, 2.0f);
				draw_choice_header_with_peek(list, resources, mono_font, small_font, pal,
					sl.title_rect, sl.peek_btn,
					"SCRY (" + std::to_string(scry.cards.size()) + " LEFT)", cam_scale);
				if (const rules::CardDef* def = this->catalog_.find(cid))
				{
					draw_panel(list, sl.art_box, card_accent_colour(*def, pal), pal.bg, 1.5f);
					assets->draw_card_art(list, resources, !def->art.empty() ? def->art : def->id,
						labrador::RectangleF(sl.art_box.x + 2.0f, sl.art_box.y + 2.0f,
							sl.art_box.width - 4.0f, sl.art_box.height - 4.0f));
					draw_centered_text(list, resources, mono_font, sl.name_rect,
						truncate_text(resources, scry_name_font, def->name, sl.name_rect.width - 8.0f, cam_scale),
						pal.text);
					const float scry_rules_h = std::max(0.0f, (sl.keep_btn.y - 4.0f) - sl.rules_pos.y);
					const labrador::RectangleF scry_rules_clip(
						sl.rules_pos.x, sl.rules_pos.y,
						std::max(0.0f, sl.frame.width - 28.0f), scry_rules_h);
					draw_clipped_text(
						list, list_small_font, vc.scry_wrapped_rules,
						scry_rules_clip, sl.rules_pos, pal.text_muted);
				}
				draw_button(list, resources, mono_font, sl.keep_btn, "KEEP TOP", pal, true, false, true);
				draw_button(list, resources, mono_font, sl.bottom_btn, "BOTTOM", pal, true, false, false);
				draw_button(list, resources, small_font, layout.menu_btn_rect, "MENU",
					pal, true, this->modals_.has(DuelModalKind::menu));
			}
		}

		// === Land Fetch Overlay with Board-Peek ===
		if (this->modals_.empty() && this->ability_picker_perm_id_ < 0 &&
			!rules::match_over(this->match_) && active_choice == ChoiceOverlayKind::land_fetch)
		{
			if (peek_active)
			{
				draw_choice_peek_banner(list, resources, mono_font, small_font, pal, layout,
					choice_peek_title(active_choice), cam_scale);
			}
			else
			{
				const LandFetchLayout fl =
					compute_land_fetch_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.70f));
				draw_panel(list, fl.frame, pal.accent, pal.panel, 2.0f);
				draw_choice_header_with_peek(list, resources, mono_font, small_font, pal,
					fl.title_rect, fl.peek_btn, "FETCH BASIC LAND", cam_scale);
				draw_centered_text(list, resources, small_font, fl.subtitle_rect,
					"Enters tapped onto battlefield", pal.text_muted);

				const auto& colors = this->match_.pending_land_fetch()->available_colors;
				const int n = static_cast<int>(colors.size());
				for (int i = 0; i < n; ++i)
				{
					const rules::ManaColor mc = colors[static_cast<std::size_t>(i)];
					const labrador::Colour col = pal.mana_colors[rules::color_index(mc)];
					const labrador::RectangleF pip_rect = fl.pip_rect(i, n);
					draw_panel(list, pip_rect, pal.text, col, 1.5f);
					draw_centered_text(list, resources, title_font, pip_rect,
						std::string(1, rules::to_char(mc)), contrasting_ink(col));
				}
				draw_button(list, resources, small_font, layout.menu_btn_rect, "MENU",
					pal, true, this->modals_.has(DuelModalKind::menu));
			}
		}

		// === Modal ("Choose One") Overlay with Board-Peek ===
		if (this->modals_.empty() && this->ability_picker_perm_id_ < 0 &&
			!rules::match_over(this->match_) && active_choice == ChoiceOverlayKind::modal_choice)
		{
			if (peek_active)
			{
				draw_choice_peek_banner(list, resources, mono_font, small_font, pal, layout,
					choice_peek_title(active_choice), cam_scale);
			}
			else if (const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, this->human_seat());
				def != nullptr && !def->modal_options.empty())
			{
				const ModalChoiceLayout ml =
					compute_modal_choice_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				list.draw_rect(
					labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.76f));
				draw_panel(list, ml.frame, pal.accent, pal.panel, 2.0f);
				draw_choice_header_with_peek(list, resources, mono_font, small_font, pal,
					ml.title_rect, ml.peek_btn, "CHOOSE ONE", cam_scale);
				draw_centered_text(list, resources, small_font, ml.subtitle_rect,
					truncate_text(resources, small_font, def->name, 224.0f, cam_scale), pal.text_muted);

				const int count = static_cast<int>(def->modal_options.size());
				for (int i = 0; i < count; ++i)
				{
					const auto& opt = def->modal_options[static_cast<std::size_t>(i)];
					const bool has_legal = (static_cast<std::size_t>(i) < vc.modal_option_legal.size())
						? vc.modal_option_legal[static_cast<std::size_t>(i)]
						: true;
					const labrador::RectangleF btn = ml.option_rect(i, count);
					draw_button(list, resources, small_font, btn,
						truncate_text(resources, small_font, opt.label, btn.width - 14.0f, cam_scale),
						pal, has_legal, false, has_legal);
				}
				draw_button(list, resources, small_font, ml.cancel_btn, "CANCEL", pal);
			}
		}

		// === X-Cost Stepper Overlay with Board-Peek ===
		if (this->modals_.empty() && this->ability_picker_perm_id_ < 0 &&
			!rules::match_over(this->match_) && active_choice == ChoiceOverlayKind::x_stepper)
		{
			if (peek_active)
			{
				draw_choice_peek_banner(list, resources, mono_font, small_font, pal, layout,
					choice_peek_title(active_choice), cam_scale);
			}
			else if (const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, this->human_seat()))
			{
				const PendingCastState& pc = this->target_flow_.state();
				const XStepperLayout xl =
					compute_x_stepper_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				list.draw_rect(
					labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.72f));
				draw_panel(list, xl.frame, pal.accent, pal.panel, 2.0f);
				draw_choice_header_with_peek(list, resources, mono_font, small_font, pal,
					xl.title_rect, xl.peek_btn, "CHOOSE X", cam_scale);
				draw_centered_text(list, resources, small_font, xl.subtitle_rect,
					truncate_text(resources, small_font, def->name, 220.0f, cam_scale), pal.text_muted);

				draw_button(list, resources, mono_font, xl.minus_btn, "-", pal, pc.chosen_x > 0);
				draw_panel(list, xl.value_box, pal.accent, pal.bg, 1.5f);
				draw_centered_text(list, resources, title_font, xl.value_box,
					std::to_string(pc.chosen_x), pal.accent);
				draw_button(list, resources, mono_font, xl.plus_btn, "+", pal, pc.chosen_x < pc.max_x);
				draw_button(list, resources, small_font, xl.max_btn, "MAX", pal, pc.chosen_x < pc.max_x);
				draw_centered_text(list, resources, small_font, xl.cost_rect, vc.x_cost_line, pal.text_muted);
				draw_button(list, resources, small_font, xl.cast_btn,
					"CAST X=" + std::to_string(pc.chosen_x), pal, true, false, true);
				draw_button(list, resources, small_font, xl.cancel_btn, "CANCEL", pal);
			}
		}

		// === Shared PagedListModal Overlays ===
		if (const StackPopupModalData* sp = this->modals_.find<StackPopupModalData>();
			sp != nullptr && !this->match_.stack.empty())
		{
			const bool trigger_stack = !this->is_spectator_mode() &&
				trigger_targets_stack(this->match_, this->human_seat());
			const bool counter_mode = this->target_flow_.counter_target_mode() || trigger_stack;
			const OwnedPagedSpec owned = build_stack_spec(
				this->match_.stack.size(), counter_mode,
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale,
				trigger_stack && !this->target_flow_.counter_target_mode());
			draw_paged_list_modal(list, resources, mono_font, small_font, pal, owned.view_spec(), sp->list,
				[&](std::size_t item_index, const labrador::RectangleF& row_rect)
				{
					const std::size_t idx = this->match_.stack.size() - 1u - item_index;
					const rules::StackItem& item = this->match_.stack[idx];
					const rules::CardDef* def = this->catalog_.find(item.card_id);
					const bool is_trigger = (item.kind == rules::StackItemKind::triggered_ability);
					const bool is_activated = (item.kind == rules::StackItemKind::activated_ability);
					const bool is_equip = is_activated && (item.ability_index < 0);
					const bool can_counter_row = counter_mode && item.kind == rules::StackItemKind::spell;
					const std::string kind_tag = is_trigger
						? trigger_tag_text(item.trigger_event)
						: (is_activated ? (is_equip ? "[EQUIP]" : "[ABIL]") : "[SPELL]");
					const std::string line1 =
						std::to_string(item_index + 1u) + ". " + kind_tag + " " +
						(def != nullptr ? def->name : item.card_id) +
						(item.controller == this->human_seat() ? " [YOU]" : " [OPP]");
					const std::string_view line2 = (idx < vc.stack_target_lines.size())
						? std::string_view(vc.stack_target_lines[idx])
						: std::string_view{};

					draw_panel(list, row_rect,
						(can_counter_row || is_trigger) ? pal.accent : pal.border,
						pal.panel_alt,
						can_counter_row ? 2.0f : 1.0f);
					draw_ui_text(list, list_small_font,
						truncate_text(resources, list_small_font, line1, can_counter_row ? 182.0f : 220.0f, cam_scale),
						labrador::Vector2F(row_rect.x + 6.0f, row_rect.y + 6.0f),
						(can_counter_row || is_trigger) ? pal.accent : pal.text);
					if (!line2.empty())
					{
						draw_ui_text(list, list_small_font,
							truncate_text(resources, list_small_font, line2, can_counter_row ? 182.0f : 220.0f, cam_scale),
							labrador::Vector2F(row_rect.x + 6.0f, row_rect.y + 22.0f),
							pal.text_muted);
					}
					if (can_counter_row)
					{
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(row_rect.x + row_rect.width - 42.0f, row_rect.y, 38.0f, row_rect.height),
							"CNTR", pal.accent);
					}
				});
		}

		if (const StackPickerModalData* pm = this->modals_.find<StackPickerModalData>();
			pm != nullptr && !pm->ids.empty())
		{
			const rules::CardDef* tdef = this->catalog_.find(pm->card_id);
			const OwnedPagedSpec owned = build_picker_spec(
				*pm, this->catalog_,
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale);
			draw_paged_list_modal(list, resources, mono_font, small_font, pal, owned.view_spec(), pm->list,
				[&](std::size_t item_index, const labrador::RectangleF& r)
				{
					const int pid = pm->ids[item_index];
					const rules::Permanent* p = rules::find_permanent(this->match_, pid);
					if (p == nullptr) return;
					draw_panel(list, r, pal.border, pal.panel_alt, 1.0f);

					if (pm->mode == StackPickerMode::land_tap)
					{
						const rules::CardDef* ldef = this->catalog_.find(p->card_id);
						std::string cols;
						if (ldef != nullptr)
						{
							for (const rules::ManaColor mc : rules::card_mana_colors(*ldef))
							{
								cols.push_back(rules::to_char(mc));
							}
						}
						const bool is_dual = cols.size() >= 2u;
						draw_ui_text(list, list_small_font,
							truncate_text(resources, list_small_font,
								ldef != nullptr ? ldef->name : p->card_id, 158.0f, cam_scale),
							labrador::Vector2F(r.x + 8.0f, r.y + 6.0f), pal.text);
						draw_ui_text(list, list_small_font,
							(is_dual ? "DUAL: " : "MANA: ") + cols,
							labrador::Vector2F(r.x + 8.0f, r.y + 20.0f),
							is_dual ? pal.accent : pal.text_muted);
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(r.x + r.width - 52.0f, r.y, 46.0f, r.height),
							"TAP", pal.accent);
						return;
					}
					std::string label = "#" + std::to_string(pid);
					if (tdef != nullptr)
					{
						label += "  " + std::to_string(rules::effective_power(this->match_, *p, this->catalog_)) + "/" +
							std::to_string(rules::effective_toughness(this->match_, *p, this->catalog_));
					}
					std::string flags;
					if (p->plus_one_counters > 0) flags += "+" + std::to_string(p->plus_one_counters) + "ctr ";
					if (p->minus_one_counters > 0) flags += "-" + std::to_string(p->minus_one_counters) + "/-" + std::to_string(p->minus_one_counters) + " ";
					if (p->shield_counters > 0) flags += "SHD" + std::to_string(p->shield_counters) + " ";
					if (p->stun_counters > 0) flags += "STN" + std::to_string(p->stun_counters) + " ";
					if (p->charge_counters > 0) flags += "CHG" + std::to_string(p->charge_counters) + " ";
					if (p->damage > 0) flags += "-" + std::to_string(p->damage) + "dmg ";
					if (p->tapped) flags += "TAP ";
					if (p->summoning_sick && !rules::effective_keywords(this->match_, *p, this->catalog_).has(rules::Keyword::haste))
					{
						flags += "SICK ";
					}
					if (contains_id(this->match_.combat.attackers, pid)) flags += "ATK ";
					for (const auto& b : this->match_.combat.blocks)
					{
						if (b.blocker_id == pid) { flags += "BLK "; break; }
					}
					if (flags.empty()) flags = "Ready";

					draw_ui_text(list, list_small_font, label,
						labrador::Vector2F(r.x + 8.0f, r.y + 6.0f), pal.text);
					draw_ui_text(list, list_small_font,
						truncate_text(resources, list_small_font, flags, 160.0f, cam_scale),
						labrador::Vector2F(r.x + 8.0f, r.y + 20.0f), pal.text_muted);
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(r.x + r.width - 52.0f, r.y, 46.0f, r.height),
						"PICK", pal.accent);
				});
		}

		if (const SupportModalData* sm = this->modals_.find<SupportModalData>())
		{
			const bool modal_sup = this->target_flow_.support_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_sup = !this->is_spectator_mode() &&
				trigger_targets_support(this->match_, this->human_seat());
			const bool targeting_sup = modal_sup || trigger_sup;
			const bool support_only = modal_sup
				? this->target_flow_.support_only_target_mode()
				: trigger_targets_only_support(this->match_, this->human_seat());
			const bool is_destroy_sup = targeting_sup &&
				is_destroy_support_targeting(
					this->target_flow_, this->match_, this->catalog_,
					this->human_seat(), this->is_spectator_mode());
			const auto& rows = (modal_tab_to_seat(sm->list.owner, this->human_seat()) == this->opp_seat())
				? vc.opp_support_rows
				: vc.player_support_rows;
			const OwnedPagedSpec owned = build_support_spec(
				vc.player_support_ids.size(), vc.opp_support_ids.size(),
				sm->list.owner,
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale,
				targeting_sup, trigger_sup && !modal_sup, support_only, is_destroy_sup);
			draw_paged_list_modal(list, resources, mono_font, small_font, pal, owned.view_spec(), sm->list,
				[&](std::size_t item_index, const labrador::RectangleF& r)
				{
					if (item_index >= rows.size()) return;
					const DuelCachedSupportRow& row = rows[item_index];
					const rules::Permanent* perm = rules::find_permanent(this->match_, row.perm_id);
					const rules::CardDef* def = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
					if (perm == nullptr || def == nullptr) return;
					const bool is_legal_tgt = targeting_sup &&
						contains_target(vc.legal_targets, rules::Target{ rules::TargetKind::permanent, row.perm_id });
					const labrador::Colour accent = card_accent_colour(*def, pal);
					const bool hi = is_legal_tgt || (!targeting_sup && (row.can_activate || row.can_equip_any));
					draw_panel(list, r, hi ? pal.accent : pal.border, pal.panel_alt, is_legal_tgt ? 2.0f : 1.0f);
					list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 5.0f, r.height - 4.0f), accent);
					std::string title = "[" + row.tag + "] " + def->name;
					if (row.is_token_stack && row.instance_ids.size() > 1u)
					{
						title += " x" + std::to_string(row.instance_ids.size());
					}
					draw_ui_text(list, list_small_font,
						truncate_text(resources, list_small_font, title, 168.0f, cam_scale),
						labrador::Vector2F(r.x + 11.0f, r.y + 5.0f), pal.text);
					draw_ui_text(list, list_small_font,
						truncate_text(resources, list_small_font, row.status, 168.0f, cam_scale),
						labrador::Vector2F(r.x + 11.0f, r.y + 19.0f), pal.text_muted);
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(r.x + r.width - 50.0f, r.y, 46.0f, r.height),
						targeting_sup ? (is_legal_tgt ? "PICK" : "--") : row.right_label,
						(is_legal_tgt || (!targeting_sup && (row.is_saga || row.can_activate || row.can_equip_any)))
							? pal.accent : pal.text_muted);
				});
		}

		if (const GraveyardModalData* gm = this->modals_.find<GraveyardModalData>())
		{
			const bool modal_gy = this->target_flow_.graveyard_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_gy = !this->is_spectator_mode() &&
				trigger_targets_graveyard(this->match_, this->human_seat());
			const bool targeting_gy = modal_gy || trigger_gy;
			const bool show_exile = this->zone_viewer_show_exile_ && !targeting_gy;
			const int owner_seat = modal_tab_to_seat(gm->list.owner, this->human_seat());
			const auto& owner_ps = this->match_.players[static_cast<std::size_t>(owner_seat)];
			const auto& zone = show_exile ? owner_ps.exile : owner_ps.graveyard;
			const OwnedPagedSpec owned = build_graveyard_spec(
				show_exile ? p0.exile.size() : p0.graveyard.size(),
				show_exile ? p1.exile.size() : p1.graveyard.size(),
				gm->list.owner,
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale,
				show_exile, targeting_gy, trigger_gy && !modal_gy);
			const PagedListModalSpec g_spec = owned.view_spec();
			const PagedListModalLayout g_layout = compute_paged_list_layout(g_spec);
			draw_paged_list_modal(list, resources, mono_font, small_font, pal, g_spec, gm->list,
				[&](std::size_t item_index, const labrador::RectangleF& r)
				{
					if (item_index >= zone.size()) return;
					const std::size_t card_idx = zone.size() - 1u - item_index;
					const std::string& cid = zone[card_idx];
					const rules::CardDef* def = this->catalog_.find(cid);
					const bool is_legal_gy = targeting_gy &&
						card_idx < owner_ps.graveyard_ids.size() &&
						contains_target(vc.legal_targets,
							rules::Target{ rules::TargetKind::graveyard_card, owner_ps.graveyard_ids[card_idx] });
					const bool can_fb = !show_exile && !targeting_gy && !this->is_spectator_mode() &&
						(owner_seat == this->human_seat()) &&
						card_idx < vc.player_gy_can_flashback.size() &&
						vc.player_gy_can_flashback[card_idx];
					const labrador::Colour accent = def != nullptr ? card_accent_colour(*def, pal) : pal.border;
					draw_panel(list, r, (is_legal_gy || can_fb) ? pal.accent : pal.border,
						pal.panel_alt, (is_legal_gy || can_fb) ? 1.5f : 1.0f);
					list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 5.0f, r.height - 4.0f), accent);
					draw_ui_text(list, list_small_font,
						truncate_text(resources, list_small_font, def != nullptr ? def->name : cid, 152.0f, cam_scale),
						labrador::Vector2F(r.x + 12.0f, r.y + 6.0f), pal.text);
					if (def != nullptr)
					{
						std::string meta(rules::to_string(def->type));
						if (def->type == rules::CardType::creature)
						{
							meta = std::to_string(def->power) + "/" + std::to_string(def->toughness) + " crtr";
						}
						meta += " | " + std::string(rarity_letter(def->rarity));
						draw_ui_text(list, list_small_font, meta,
							labrador::Vector2F(r.x + 12.0f, r.y + 19.0f), pal.text_muted);
						const std::string right_lbl = targeting_gy
							? (is_legal_gy ? "PICK" : "--")
							: (can_fb && def->flashback_cost.has_value()
								? ("FB " + rules::format_mana_cost(*def->flashback_cost))
								: "INSPECT");
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(r.x + r.width - 58.0f, r.y, 52.0f, r.height),
							right_lbl, can_fb ? pal.success : pal.accent);
					}
				});
			if (!targeting_gy)
			{
				draw_button(list, resources, small_font, zone_viewer_toggle_rect(g_layout),
					show_exile ? "GY" : "EXILE", pal, true, show_exile, true);
			}
		}

		// === Action Log Modal (pre-wrapped lines via DuelViewCache) ===
		if (const LogModalData* lm = this->modals_.find<LogModalData>())
		{
			const auto& entries = this->match_.action_log;
			const OwnedPagedSpec owned = build_log_spec(
				entries.size(),
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale);
			draw_paged_list_modal(list, resources, mono_font, small_font, pal, owned.view_spec(), lm->list,
				[&](std::size_t item_index, const labrador::RectangleF& r)
				{
					const std::size_t src_idx = entries.size() - 1u - item_index;
					const std::string& raw = entries[src_idx];
					const std::string_view wrapped = (src_idx < vc.wrapped_log_lines.size())
						? std::string_view(vc.wrapped_log_lines[src_idx])
						: std::string_view(raw);
					const bool is_trig = raw.find("Trigger") != std::string::npos ||
						raw.find("trigger") != std::string::npos;
					draw_panel(list, r, is_trig ? pal.accent : pal.border, pal.panel_alt, 1.0f);
					draw_clipped_text(
						list, list_small_font, wrapped,
						labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, r.width - 4.0f, r.height - 4.0f),
						labrador::Vector2F(std::floor(r.x + 5.0f), std::floor(r.y + 4.0f)),
						is_trig ? pal.accent : pal.text);
				});
		}

		// === Paginated 4-Tab Rules & Controls Help Overlay ===
		if (const RulesHelpModalData* hm = this->modals_.find<RulesHelpModalData>())
		{
			const std::vector<RulesHelpRow>& extra_rows = this->active_mode_row_views();
			draw_rules_help_overlay(
				list, resources, title_font, mono_font, small_font,
				pal, *hm, this->view_height_, this->safe_top_, this->safe_bottom_,
				cam_scale, extra_rows);
		}

		// === Duel Menu & Confirmation Modal ===
		if (const MenuModalData* menu = this->modals_.find<MenuModalData>())
		{
			const MenuOverlayLayout ml =
				compute_menu_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			const MenuConfirmLayout cl =
				compute_menu_confirm_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.72f));
			if (menu->confirm_action != MenuConfirmAction::puzzle_reset)
			{
				draw_panel(list, ml.frame, pal.accent, pal.panel, 2.0f);
				draw_centered_text(list, resources, title_font, ml.title_rect, "DUEL MENU", pal.accent);
				draw_button(list, resources, mono_font, ml.buttons[0], "RESUME", pal, true, false, true);
				draw_button(list, resources, small_font, ml.buttons[1], "AUDIO / SETTINGS", pal);
				draw_button(list, resources, mono_font, ml.buttons[2],
					this->puzzle_mode_ ? "RESET" : "RESTART", pal, !this->is_bracket_or_limited_mode());
				draw_button(list, resources, mono_font, ml.buttons[3],
					this->is_spectator_mode() ? "LEAVE" : "CONCEDE", pal);
			}

			if (menu->confirm_action != MenuConfirmAction::none)
			{
				const bool is_puzzle_reset = (menu->confirm_action == MenuConfirmAction::puzzle_reset);
				const bool is_restart = (menu->confirm_action == MenuConfirmAction::restart);
				const bool is_limited = (this->resume_kind_ == DuelResumeKind::limited);
				const bool is_cup = (this->resume_kind_ == DuelResumeKind::tournament);
				std::string confirm_msg;
				if (is_puzzle_reset) confirm_msg = "Reset this puzzle to its starting board?";
				else if (is_restart) confirm_msg = "Restart this duel from opening hands?";
				else if (is_limited) confirm_msg = "Counts as a loss in your active Limited run!";
				else if (is_cup) confirm_msg = "Eliminates you from your active Cup bracket!";
				else if (this->tutorial_mode_ || this->puzzle_mode_) confirm_msg = "End this duel as a loss?";
				else confirm_msg = "Forfeit this duel and record a loss?";

				list.draw_rect(
					labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.55f));
				draw_panel(list, cl.frame, pal.danger, pal.panel, 2.0f);
				draw_centered_text(list, resources, mono_font, cl.title_rect,
					is_puzzle_reset ? "RESET PUZZLE?" : (is_restart ? "RESTART DUEL?" : "CONCEDE DUEL?"),
					pal.danger);
				const std::string wrapped_msg = wrap_ui_text(
					resources, list_small_font, confirm_msg, cl.frame.width - 24.0f, cam_scale);
				draw_clipped_text(
					list, list_small_font, wrapped_msg, cl.body_clip,
					labrador::Vector2F(std::floor(cl.body_clip.x + 2.0f), std::floor(cl.body_clip.y + 2.0f)),
					pal.text);
				draw_button(list, resources, mono_font, cl.yes_btn,
					is_puzzle_reset ? "RESET" : (is_restart ? "RESTART" : "CONCEDE"), pal);
				draw_outline_rect(list, cl.yes_btn, pal.danger, 1.0f);
				draw_button(list, resources, mono_font, cl.cancel_btn, "CANCEL", pal, true, false, true);
			}
		}

		// === Match Result Overlay ===
		if (rules::match_over(this->match_))
		{
			const ResultOverlayLayout rl =
				compute_result_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			const float res_y = rl.frame.y;
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.78f));
			draw_panel(list, rl.frame, pal.accent, pal.panel, 2.5f);
			const bool won = this->match_.winner.has_value() && *this->match_.winner == this->human_seat();
			const std::string heading = this->match_.is_draw
				? "DRAW"
				: (this->is_spectator_mode()
					? (won ? "SEAT 0 WINS" : "SEAT 1 WINS")
					: (won ? "VICTORY!" : "DEFEAT"));
			draw_centered_text(list, resources, title_font, rl.title_rect,
				heading, (this->is_spectator_mode() || this->match_.is_draw) ? pal.accent : (won ? pal.success : pal.danger));
			draw_centered_text(list, resources, small_font, rl.subtitle_rect,
				(this->rematch_mode_ ? "REMATCH * vs " : "vs ") + this->npc_.name +
					(this->skirmish_mode_ ? ("  Seed " + format_seed_hex(this->seed_)) : std::string{}),
				pal.text_muted);

			if (!this->result_wrapped_quote_.empty())
			{
				draw_panel(list, rl.quote_box, pal.border, pal.panel_alt, 1.0f);
				draw_clipped_text(
					list, list_small_font, this->result_wrapped_quote_,
					labrador::RectangleF(
						rl.quote_box.x + 2.0f, rl.quote_box.y + 2.0f,
						rl.quote_box.width - 4.0f, rl.quote_box.height - 4.0f),
					labrador::Vector2F(std::floor(rl.quote_box.x + 6.0f), std::floor(rl.quote_box.y + 6.0f)),
					pal.text);
			}

			auto draw_progression_lines = [&](float rel_y, float step_y)
			{
				float row_y = res_y + rel_y;
				if (!this->last_progression_.achievements.newly_unlocked_ids.empty())
				{
					const auto& ids = this->last_progression_.achievements.newly_unlocked_ids;
					const world::AchievementDef* adef =
						world::find_achievement(ids.front(), this->session_->pack.pack_achievements);
					std::string ach_line = "Ach: " + (adef != nullptr ? adef->name : ids.front());
					if (ids.size() > 1u) ach_line += " (+" + std::to_string(ids.size() - 1u) + ")";
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(20.0f, row_y, 248.0f, 16.0f),
						truncate_text(resources, small_font, ach_line, 236.0f, cam_scale), pal.success);
					row_y += step_y;
				}
				if (this->last_progression_.bounties.completed_count > 0)
				{
					const int bc = this->last_progression_.bounties.completed_count;
					const int br = this->last_progression_.bounties.total_reward_currency;
					const std::string bounty_line = (bc > 1)
						? ("Bounties (" + std::to_string(bc) + "): +" + std::to_string(br) + " - claim at Board")
						: ("Bounty: +" + std::to_string(br) + " - claim at Board");
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(20.0f, row_y, 248.0f, 16.0f),
						truncate_text(resources, small_font, bounty_line, 236.0f, cam_scale), pal.accent);
				}
			};

			if (this->is_spectator_mode())
			{
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(20.0f, res_y + 132.0f, 248.0f, 22.0f),
					"Seed " + format_seed_hex(this->seed_), pal.accent);
			}
			else if (won)
			{
				if (this->puzzle_mode_)
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, res_y + 124.0f, 248.0f, 22.0f),
						this->last_reward_.currency_earned > 0
							? ("+" + std::to_string(this->last_reward_.currency_earned) + " " +
								this->session_->pack.currency_name)
							: std::string(this->puzzle_.goal == rules::PuzzleGoal::survive ? "Survived!" : "Already solved!"),
						pal.success);
					if (this->puzzle_.par_actions > 0)
					{
						const bool met_par = (this->puzzle_action_count_ <= this->puzzle_.par_actions);
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(20.0f, res_y + 146.0f, 248.0f, 16.0f),
							"Steps: " + std::to_string(this->puzzle_action_count_) +
								" / Par " + std::to_string(this->puzzle_.par_actions) +
								(met_par ? "  [PAR!]" : ""),
							met_par ? pal.accent : pal.text_muted);
					}
					draw_progression_lines(164.0f, 18.0f);
				}
				else if (this->tutorial_mode_)
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, res_y + 132.0f, 248.0f, 24.0f),
						"Practice Complete!", pal.success);
				}
				else if (this->skirmish_mode_)
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, res_y + 126.0f, 248.0f, 18.0f),
						"Skirmish Complete!", pal.success);
					draw_progression_lines(148.0f, 16.0f);
				}
				else
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, res_y + 122.0f, 248.0f, 18.0f),
						"+" + std::to_string(this->last_reward_.currency_earned) + " " +
						this->session_->pack.currency_name, pal.accent);
					float rel_y = 142.0f;
					if (this->last_reward_.new_badge_name.has_value())
					{
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(20.0f, res_y + rel_y, 248.0f, 16.0f),
							truncate_text(resources, small_font,
								"Badge: " + *this->last_reward_.new_badge_name, 236.0f, cam_scale),
							pal.success);
						rel_y += 17.0f;
					}
					if (!this->result_bonus_pack_name_.empty())
					{
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(20.0f, res_y + rel_y, 248.0f, 16.0f),
							truncate_text(resources, small_font,
								"Bonus Pack: " + this->result_bonus_pack_name_, 236.0f, cam_scale),
							pal.accent);
						rel_y += 17.0f;
					}
					draw_progression_lines(rel_y, 17.0f);
				}
			}
			else
			{
				const std::string pz_lose_line = (this->puzzle_.goal == rules::PuzzleGoal::survive)
					? (this->match_conceded_
						? std::string("Conceded. Retry!")
						: ("Defeated before turn " + std::to_string(this->puzzle_.turn_limit) + " ended!"))
					: (this->match_conceded_
						? std::string("Conceded. Retry!")
						: ((this->match_.turn_number > this->puzzle_.turn_limit)
							? ((this->match_.players[this->opp_seat_idx()].life > 0)
								? ("Turn limit! Opp had " + std::to_string(this->match_.players[this->opp_seat_idx()].life) + " life left")
								: std::string("Turn limit reached. Retry!"))
							: (this->match_.is_draw
								? ("Draw! Opp had " + std::to_string(this->match_.players[this->opp_seat_idx()].life) + " life left")
								: ((this->match_.players[this->human_seat_idx()].library.empty() &&
									this->match_.players[this->human_seat_idx()].life > 0)
									? std::string("Decked out! Try a faster line")
									: ("Defeated! Opp had " + std::to_string(this->match_.players[this->opp_seat_idx()].life) + " life left")))));
				const bool show_defeat_coins =
					!this->puzzle_mode_ && !this->tutorial_mode_ && this->last_reward_.currency_earned > 0;
				const float lose_sub_y = this->skirmish_mode_
					? (show_defeat_coins ? 120.0f : 126.0f)
					: (show_defeat_coins ? 122.0f : 130.0f);
				const float lose_sub_h = this->skirmish_mode_
					? (show_defeat_coins ? 14.0f : 18.0f)
					: (show_defeat_coins ? 16.0f : 22.0f);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(20.0f, res_y + lose_sub_y, 248.0f, lose_sub_h),
					this->puzzle_mode_
						? pz_lose_line
						: (this->match_.is_draw ? "Even match! Rematch?" : "Adjust your deck and try again!"),
					pal.text_muted);
				if (show_defeat_coins)
				{
					const float coin_y = this->skirmish_mode_ ? 135.0f : 140.0f;
					const float coin_h = this->skirmish_mode_ ? 15.0f : 18.0f;
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, res_y + coin_y, 248.0f, coin_h),
						"+" + std::to_string(this->last_reward_.currency_earned) + " " +
						this->session_->pack.currency_name,
						pal.accent);
				}
				if (!this->tutorial_mode_)
				{
					if (this->skirmish_mode_)
					{
						draw_progression_lines(show_defeat_coins ? 150.0f : 148.0f, show_defeat_coins ? 15.0f : 16.0f);
					}
					else
					{
						draw_progression_lines(show_defeat_coins ? 162.0f : 160.0f, show_defeat_coins ? 17.0f : 18.0f);
					}
				}
			}

			const bool is_cup = (this->resume_kind_ == DuelResumeKind::tournament);
			const bool is_limited = (this->resume_kind_ == DuelResumeKind::limited);
			if (this->skirmish_mode_)
			{
				draw_button(list, resources, small_font, rl.retry_seed_btn, "RETRY SEED", pal, true, false, true);
				draw_button(list, resources, small_font, rl.new_seed_btn, "NEW SEED", pal, true, false, false);
				draw_button(list, resources, mono_font, rl.solo_exit_btn, "SKIRMISH", pal);
			}
			else
			{
				const bool has_next_puzzle = this->has_next_puzzle_result_action();
				if (has_next_puzzle)
				{
					draw_button(
						list, resources, mono_font, rl.next_puzzle_btn,
						this->academy_preset_.has_value() ? "NEXT LESSON" : "NEXT PUZZLE",
						pal, true, false, true);
				}
				if (!this->is_result_rematch_disabled())
				{
					draw_button(list, resources, mono_font, rl.rematch_btn,
						this->puzzle_mode_ ? "RETRY" : "REMATCH", pal, true, false, !has_next_puzzle);
				}
				const char* exit_lbl = this->puzzle_mode_
					? (this->academy_preset_.has_value() ? "ACADEMY" : "PUZZLES")
					: (this->tutorial_mode_
						? "TITLE"
						: (is_cup
							? "CUP BRACKET"
							: (is_limited ? "LIMITED RUN" : "CLUB HALL")));
				draw_button(list, resources, mono_font, this->result_exit_btn_rect(), exit_lbl, pal);
			}
		}

		this->vfx_.draw(list, resources, small_font, mono_font, pal, this->session_->save.reduce_motion);

		// === Live Drag Previews ===
		if (this->drag_kind_ == DragKind::hand_card)
		{
			const bool over_hand = in_duel_hand_band(layout, this->drag_pos_.y);
			const bool above_hand = this->drag_pos_.y < layout.hand_area.y;
			const bool cast_zone_ok = vc.is_drag_targeting ? !over_hand : above_hand;
			const rules::CardDef* def = this->catalog_.find(this->drag_card_id_);
			const bool is_land_card = (def != nullptr && def->type == rules::CardType::land);
			const bool armed = cast_zone_ok && (!vc.is_drag_targeting || this->drag_hover_target_.has_value());
			const std::string drop_label = !cast_zone_ok
				? (vc.is_drag_targeting
					? "DRAG TO TARGET"
					: (is_land_card ? "DRAG ABOVE TO PLAY" : "DRAG ABOVE TO CAST"))
				: (vc.is_drag_targeting
					? (this->drag_hover_target_.has_value() ? "RELEASE ON TARGET" : "AIM AT LEGAL TARGET")
					: (is_land_card ? "RELEASE TO PLAY" : "RELEASE TO CAST"));
			draw_drag_drop_divider(
				list, resources, small_font, layout.hand_area.y, drop_label,
				armed ? pal.accent : pal.border,
				pal.accent.premultiplied(0.08f),
				layout.player_creature_y - 2.0f,
				cast_zone_ok, cam_scale);
			if (vc.is_drag_targeting && this->drag_hover_target_.has_value())
			{
				const rules::Target& ht = *this->drag_hover_target_;
				labrador::RectangleF ring_rect{};
				bool has_ring = false;
				if (ht.kind == rules::TargetKind::player)
				{
					ring_rect = (ht.id == this->opp_seat()) ? layout.opp_life_rect : layout.player_life_rect;
					has_ring = true;
				}
				else if (ht.kind == rules::TargetKind::permanent)
				{
					if (const rules::Permanent* tp = rules::find_permanent(this->match_, ht.id))
					{
						const auto& slots = (tp->controller == this->human_seat()) ? vc.plr_slots : vc.opp_slots;
						const int sidx = find_slot_index(slots, ht.id);
						if (sidx >= 0)
						{
							ring_rect = slots[static_cast<std::size_t>(sidx)].slot.rect;
							has_ring = true;
						}
					}
				}
				if (has_ring)
				{
					draw_panel(list,
						labrador::RectangleF(ring_rect.x - 2.0f, ring_rect.y - 2.0f,
							ring_rect.width + 4.0f, ring_rect.height + 4.0f),
						pal.accent, labrador::Colour::black.premultiplied(0.0f), 2.5f);
					draw_pixel_arrow(list, this->drag_pos_,
						labrador::Vector2F(ring_rect.x + ring_rect.width * 0.5f,
							ring_rect.y + ring_rect.height * 0.5f),
						pal.accent, 2.5f);
				}
			}

			constexpr float gw = 44.0f;
			constexpr float gh = 62.0f;
			const labrador::RectangleF ghost_rect(
				std::floor(this->drag_pos_.x - gw * 0.5f),
				std::floor(this->drag_pos_.y - gh * 0.5f),
				gw, gh);
			const bool ready_to_release = armed;
			const labrador::Colour ghost_border = ready_to_release ? pal.accent : pal.border;
			list.draw_rect(
				labrador::RectangleF(ghost_rect.x + 2.0f, ghost_rect.y + 4.0f, gw, gh),
				labrador::Colour::black.premultiplied(0.38f));
			draw_panel(list, ghost_rect, ghost_border, pal.panel.premultiplied(0.94f), 2.0f);
			if (def != nullptr)
			{
				const labrador::Colour card_col = card_accent_colour(*def, pal);
				list.draw_rect(
					labrador::RectangleF(ghost_rect.x + 2.0f, ghost_rect.y + 2.0f, gw - 4.0f, 18.0f),
					card_col.premultiplied(0.85f));
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(ghost_rect.x + 2.0f, ghost_rect.y + 22.0f, gw - 4.0f, 16.0f),
					truncate_text(resources, small_font, def->name, gw - 6.0f, cam_scale), pal.text);
				const std::string tag = !cast_zone_ok
					? "CANCEL"
					: (vc.is_drag_targeting
						? (this->drag_hover_target_.has_value() ? "CAST" : "TARGET")
						: (def->type == rules::CardType::land ? "PLAY" : "CAST"));
				const labrador::RectangleF pill(
					std::floor(ghost_rect.x + (gw - 40.0f) * 0.5f), ghost_rect.y - 13.0f, 40.0f, 11.0f);
				const labrador::Colour pill_bg = !cast_zone_ok
					? pal.panel_alt
					: (ready_to_release ? pal.accent : pal.border);
				list.draw_rect(pill, pill_bg);
				draw_centered_text(list, resources, small_font, pill, tag, contrasting_ink(pill_bg));
			}
		}
		else if (this->drag_kind_ == DragKind::attacker)
		{
			const bool armed = (this->drag_pos_.y < layout.drag_attack_threshold_y);
			const labrador::Colour arrow_col = armed ? pal.danger : pal.text_muted;
			draw_drag_drop_divider(
				list, resources, small_font, layout.drag_attack_threshold_y,
				armed ? "RELEASE TO ATTACK" : "DRAG ABOVE TO ATTACK",
				arrow_col, pal.danger.premultiplied(0.09f),
				layout.opp_creature_y - 2.0f, armed, cam_scale);
			draw_pixel_arrow(list, this->drag_origin_, this->drag_pos_, arrow_col, 2.5f);
			const labrador::RectangleF pill(
				std::floor(this->drag_pos_.x - 20.0f), std::floor(this->drag_pos_.y - 18.0f), 40.0f, 12.0f);
			list.draw_rect(pill, arrow_col);
			draw_centered_text(list, resources, small_font, pill, armed ? "ATK" : "HOLD", contrasting_ink(arrow_col));
		}
		else if (this->drag_kind_ == DragKind::blocker)
		{
			const bool valid_hover = (this->drag_hover_attacker_id_ >= 0);
			labrador::Vector2F end_pt = this->drag_pos_;
			if (valid_hover)
			{
				const int sidx = find_slot_index(vc.opp_slots, this->drag_hover_attacker_id_);
				if (sidx >= 0)
				{
					const labrador::RectangleF& sr = vc.opp_slots[static_cast<std::size_t>(sidx)].slot.rect;
					end_pt = labrador::Vector2F(sr.x + sr.width * 0.5f, sr.y + sr.height);
					draw_panel(list,
						labrador::RectangleF(sr.x - 2.0f, sr.y - 2.0f, sr.width + 4.0f, sr.height + 4.0f),
						pal.accent, labrador::Colour::black.premultiplied(0.0f), 2.5f);
				}
			}
			draw_pixel_arrow(list, this->drag_origin_, end_pt,
				valid_hover ? pal.accent : pal.mana_colors[1], 2.5f);
		}

		if (this->ability_picker_perm_id_ >= 0)
		{
			const rules::Permanent* p = rules::find_permanent(this->match_, this->ability_picker_perm_id_);
			const rules::CardDef* def = (p != nullptr) ? this->catalog_.find(p->card_id) : nullptr;
			if (p != nullptr && def != nullptr)
			{
				const OwnedPagedSpec owned = build_ability_picker_spec(
					def->name,
					this->ability_picker_indices_.size(),
					this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale);
				draw_paged_list_modal(
					list, resources, mono_font, small_font, pal,
					owned.view_spec(), this->ability_picker_list_,
					[&](std::size_t item_index, const labrador::RectangleF& r)
					{
						if (item_index >= this->ability_picker_indices_.size()) return;
						const std::size_t ab_idx = this->ability_picker_indices_[item_index];
						if (ab_idx >= def->activated_abilities.size()) return;
						const rules::ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
						draw_panel(list, r, pal.accent, pal.panel_alt, 1.0f);
						const std::string title = "[" + std::to_string(item_index + 1u) + "] " +
							(ab.label.empty() ? ("Ability " + std::to_string(ab_idx + 1u)) : ab.label);
						const std::string detail = format_ability_picker_detail(ab);
						draw_ui_text(list, list_small_font,
							truncate_text(resources, list_small_font, title, 184.0f, cam_scale),
							labrador::Vector2F(r.x + 8.0f, r.y + 6.0f), pal.text);
						draw_ui_text(list, list_small_font,
							truncate_text(resources, list_small_font, detail, 184.0f, cam_scale),
							labrador::Vector2F(r.x + 8.0f, r.y + 20.0f), pal.text_muted);
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(r.x + r.width - 44.0f, r.y, 38.0f, r.height),
							"USE", pal.accent);
					});
			}
		}

		if (const InspectorModalData* insp = this->modals_.find<InspectorModalData>())
		{
			if (const rules::CardDef* def = this->catalog_.find(insp->card_id))
			{
				const rules::Permanent* perm = (insp->perm_id >= 0)
					? rules::find_permanent(this->match_, insp->perm_id)
					: nullptr;
				const bool insp_foiled = vc.inspector_foiled;
				draw_card_inspector_overlay(
					list, resources, title_font, mono_font, small_font,
					*def, perm, insp->wrapped_rules, insp->wrapped_flavor,
					pal, true, "Tap/Esc close | R reminders", assets,
					insp->stack_summary, &this->match_, &this->catalog_,
					insp->attached_summary, this->view_height_,
					this->inspector_scroll_, this->inspector_show_reminders_,
					insp_foiled, this->focus_pulse_, this->session_->save.reduce_motion,
					this->foil_tilt_);
				draw_button(list, resources, small_font, inspector_rem_btn_rect(this->view_height_),
					this->inspector_show_reminders_ ? "REM ON" : "REM OFF",
					pal, true, this->inspector_show_reminders_, this->inspector_show_reminders_);
				if (perm != nullptr && perm->controller == this->human_seat() &&
					!this->target_flow_.state().active && !this->human_needs_trigger_target())
				{
					const std::vector<std::size_t> ab_list = this->activatable_abilities(perm->instance_id);
					if (!ab_list.empty())
					{
						const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
						const labrador::RectangleF act_btn(24.0f, frame_y + 332.0f, 240.0f, 34.0f);
						const std::string btn_label = (ab_list.size() > 1u)
							? ("ABILITIES (" + std::to_string(ab_list.size()) + ")")
							: ("ACTIVATE: " + (def->activated_abilities[ab_list.front()].label.empty()
								? std::string("USE")
								: def->activated_abilities[ab_list.front()].label));
						draw_button(list, resources, mono_font, act_btn,
							truncate_text(resources, mono_font, btn_label, 228.0f, cam_scale),
							pal, true, false, true);
					}
				}
			}
		}

		this->draw_nav_focus_ring(list);

		this->transition_.draw(
			list, logical_width, this->view_height_, this->session_->save.reduce_motion);

		this->session_->draw_status_banner(list, resources, this->view_height_);
	}

	DuelState::ControlList DuelState::build_control_entries() const noexcept
	{
		ControlList out;
		const bool cache_ready = this->view_cache_.valid && !this->view_cache_dirty_;
		const DuelLayoutRects layout = cache_ready ? this->view_cache_.layout : this->current_layout();
		if (this->is_spectator_mode())
		{
			out.push(ControlId::spectator_peek, layout.pass_btn);
			out.push(ControlId::spectator_speed, layout.ctrl_btn);
			out.push(ControlId::spectator_pause, layout.left_action_btn);
			out.push(ControlId::spectator_step, layout.mid_action_btn);
			if (!this->match_.stack.empty())
			{
				out.push(ControlId::stack, layout.stack_badge_rect);
			}
			out.push(ControlId::supports, layout.player_sup_btn_rect);
			out.push(ControlId::graveyard, layout.player_gy_btn_rect);
			out.push(ControlId::exile, layout.player_exile_rect);
			out.push(ControlId::help, layout.help_btn_rect);
			out.push(ControlId::log, layout.log_btn_rect);
			out.push(ControlId::menu, layout.menu_btn_rect);
			return out;
		}

		out.push(ControlId::primary, layout.pass_btn);
		out.push(ControlId::ctrl, layout.ctrl_btn);
		if (this->view_cache_.left_visible)
		{
			out.push(ControlId::left_action,
				this->view_cache_.use_cycle_widths ? layout.cycle_left_btn : layout.left_action_btn);
		}
		if (this->view_cache_.mid_visible)
		{
			out.push(ControlId::mid_action,
				this->view_cache_.use_cycle_widths ? layout.cycle_mid_btn : layout.mid_action_btn);
		}
		if (rules::can_undo_safely(this->match_, this->human_seat()))
		{
			out.push(ControlId::undo_tap, layout.undo_tap_rect);
		}
		if (this->puzzle_mode_)
		{
			if (!this->puzzle_hints_.empty())
			{
				out.push(ControlId::puzzle_hint, layout.puzzle_hint_btn);
			}
			if (!this->puzzle_undo_stack_.empty())
			{
				out.push(ControlId::puzzle_undo, duel_puzzle_undo_rect(layout, true));
			}
			out.push(ControlId::puzzle_reset, layout.puzzle_reset_btn);
		}
		if (!this->match_.stack.empty())
		{
			out.push(ControlId::stack, layout.stack_badge_rect);
		}
		out.push(ControlId::supports, layout.player_sup_btn_rect);
		out.push(ControlId::graveyard, layout.player_gy_btn_rect);
		out.push(ControlId::exile, layout.player_exile_rect);
		out.push(ControlId::help, layout.help_btn_rect);
		out.push(ControlId::log, layout.log_btn_rect);
		out.push(ControlId::menu, layout.menu_btn_rect);
		const auto pip_rects = duel_phase_pip_rects(layout);
		for (std::size_t i = 0; i < duel_phase_pip_count; ++i)
		{
			out.push(ControlId::phase_pip, pip_rects[i], i);
		}
		return out;
	}

	void DuelState::execute_bottom_left_action()
	{
		if (this->view_cache_.use_cycle_widths && this->selected_hand_index_.has_value())
		{
			this->try_play_or_begin_targeting(*this->selected_hand_index_);
			return;
		}
		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			if (!this->selected_attacker_stack_card_id_.empty() &&
				this->eligible_stack_attackers(this->selected_attacker_stack_card_id_).size() > 1)
			{
				this->adjust_attacker_stack(this->selected_attacker_stack_card_id_, -1, false);
			}
			else
			{
				this->selected_attacker_stack_card_id_.clear();
				this->pending_attackers_.clear();
				for (const rules::Permanent& perm : this->match_.battlefield)
				{
					if (rules::can_attack(this->match_, perm, this->catalog_))
					{
						this->pending_attackers_.push_back(perm.instance_id);
					}
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("All eligible selected");
				this->mark_view_cache_dirty();
			}
		}
		else if (this->selected_hand_index_.has_value())
		{
			this->try_play_or_begin_targeting(*this->selected_hand_index_);
		}
	}

	void DuelState::execute_bottom_mid_action()
	{
		if (this->view_cache_.use_cycle_widths && this->selected_hand_index_.has_value())
		{
			this->try_cycle_selected_card();
			return;
		}
		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == this->human_seat())
		{
			if (!this->selected_attacker_stack_card_id_.empty())
			{
				const auto elig = this->eligible_stack_attackers(this->selected_attacker_stack_card_id_);
				if (elig.size() > 1)
				{
					this->adjust_attacker_stack(this->selected_attacker_stack_card_id_, 0, true);
				}
			}
			else if (!this->pending_attackers_.empty())
			{
				this->pending_attackers_.clear();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Attackers cleared");
				this->mark_view_cache_dirty();
			}
		}
		else if (this->selected_hand_index_.has_value())
		{
			const auto& hand = this->match_.players[this->human_seat_idx()].hand;
			if (*this->selected_hand_index_ < hand.size())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(hand[*this->selected_hand_index_]);
			}
			else
			{
				this->selected_hand_index_.reset();
				this->mark_view_cache_dirty();
			}
		}
	}

	std::size_t DuelState::cursor_zone_count(CursorZone zone) const
	{
		const bool cache_ready = this->view_cache_.valid && !this->view_cache_dirty_;
		if (cache_ready)
		{
			const DuelViewCache& vc = this->view_cache_;
			switch (zone)
			{
			case CursorZone::hand:
				return vc.hand_items.size();
			case CursorZone::lands:
				return vc.plr_lands.size();
			case CursorZone::player_board:
				return vc.plr_slots.size() + ((vc.is_targeting && vc.plr_is_legal_target) ? 1u : 0u);
			case CursorZone::opp_board:
				return vc.opp_slots.size() + ((vc.is_targeting && vc.opp_is_legal_target) ? 1u : 0u);
			case CursorZone::controls:
				return this->build_control_entries().count;
			}
			return 0u;
		}

		const DuelLayoutRects layout = this->current_layout();
		const bool targeting_player = this->target_flow_.is_targeting(this->match_, this->human_seat());
		const std::vector<rules::Target> legal = targeting_player
			? this->target_flow_.legal_targets(this->match_, this->catalog_, this->human_seat())
			: std::vector<rules::Target>{};

		switch (zone)
		{
		case CursorZone::hand:
			return this->match_.players[this->human_seat_idx()].hand.size();
		case CursorZone::lands:
			return this->compute_land_badges(this->human_seat(), layout).size();
		case CursorZone::player_board:
		{
			std::size_t n = this->compute_board_slots(this->human_seat(), layout.player_creature_y).size();
			if (targeting_player && contains_target(legal, rules::Target{ rules::TargetKind::player, this->human_seat() })) ++n;
			return n;
		}
		case CursorZone::opp_board:
		{
			std::size_t n = this->compute_board_slots(this->opp_seat(), layout.opp_creature_y).size();
			if (targeting_player && contains_target(legal, rules::Target{ rules::TargetKind::player, this->opp_seat() })) ++n;
			return n;
		}
		case CursorZone::controls:
			return this->build_control_entries().count;
		}
		return 0u;
	}

	void DuelState::clamp_cursor_index()
	{
		const std::size_t count = this->cursor_zone_count(this->cursor_zone_);
		if (count == 0u) this->cursor_index_ = 0u;
		else if (this->cursor_index_ >= count) this->cursor_index_ = count - 1u;
	}

	std::optional<labrador::RectangleF> DuelState::focused_main_rect() const
	{
		const bool cache_ready = this->view_cache_.valid && !this->view_cache_dirty_;
		if (cache_ready)
		{
			const DuelViewCache& vc = this->view_cache_;
			switch (this->cursor_zone_)
			{
			case CursorZone::hand:
				if (vc.hand_items.empty()) return std::nullopt;
				return vc.hand_items[std::min(this->cursor_index_, vc.hand_items.size() - 1u)].rect;
			case CursorZone::lands:
				if (vc.plr_lands.empty()) return std::nullopt;
				return vc.plr_lands[std::min(this->cursor_index_, vc.plr_lands.size() - 1u)].rect;
			case CursorZone::player_board:
			{
				const bool can_target_self = vc.is_targeting && vc.plr_is_legal_target;
				const std::size_t total = vc.plr_slots.size() + (can_target_self ? 1u : 0u);
				if (total == 0u) return std::nullopt;
				const std::size_t idx = std::min(this->cursor_index_, total - 1u);
				if (idx < vc.plr_slots.size()) return vc.plr_slots[idx].slot.rect;
				return vc.layout.player_life_rect;
			}
			case CursorZone::opp_board:
			{
				const bool can_target_opp = vc.is_targeting && vc.opp_is_legal_target;
				const std::size_t total = vc.opp_slots.size() + (can_target_opp ? 1u : 0u);
				if (total == 0u) return std::nullopt;
				const std::size_t idx = std::min(this->cursor_index_, total - 1u);
				if (idx < vc.opp_slots.size()) return vc.opp_slots[idx].slot.rect;
				return vc.layout.opp_life_rect;
			}
			case CursorZone::controls:
			{
				const ControlList controls = this->build_control_entries();
				if (controls.count == 0u) return std::nullopt;
				return controls.items[std::min(this->cursor_index_, controls.count - 1u)].rect;
			}
			}
			return std::nullopt;
		}

		const DuelLayoutRects layout = this->current_layout();
		const bool targeting_player = this->target_flow_.is_targeting(this->match_, this->human_seat());
		const std::vector<rules::Target> legal = targeting_player
			? this->target_flow_.legal_targets(this->match_, this->catalog_, this->human_seat())
			: std::vector<rules::Target>{};

		switch (this->cursor_zone_)
		{
		case CursorZone::hand:
		{
			const auto hand_layout = this->compute_hand_layout();
			if (hand_layout.empty()) return std::nullopt;
			const std::size_t idx = std::min(this->cursor_index_, hand_layout.size() - 1u);
			return hand_layout[idx].rect;
		}
		case CursorZone::lands:
		{
			const auto land_badges = this->compute_land_badges(this->human_seat(), layout);
			if (land_badges.empty()) return std::nullopt;
			const std::size_t idx = std::min(this->cursor_index_, land_badges.size() - 1u);
			return land_badges[idx].rect;
		}
		case CursorZone::player_board:
		{
			const auto slots = this->compute_board_slots(this->human_seat(), layout.player_creature_y);
			const bool can_target_self = targeting_player &&
				contains_target(legal, rules::Target{ rules::TargetKind::player, this->human_seat() });
			const std::size_t total = slots.size() + (can_target_self ? 1u : 0u);
			if (total == 0u) return std::nullopt;
			const std::size_t idx = std::min(this->cursor_index_, total - 1u);
			if (idx < slots.size()) return slots[idx].rect;
			return layout.player_life_rect;
		}
		case CursorZone::opp_board:
		{
			const auto slots = this->compute_board_slots(this->opp_seat(), layout.opp_creature_y);
			const bool can_target_opp = targeting_player &&
				contains_target(legal, rules::Target{ rules::TargetKind::player, this->opp_seat() });
			const std::size_t total = slots.size() + (can_target_opp ? 1u : 0u);
			if (total == 0u) return std::nullopt;
			const std::size_t idx = std::min(this->cursor_index_, total - 1u);
			if (idx < slots.size()) return slots[idx].rect;
			return layout.opp_life_rect;
		}
		case CursorZone::controls:
		{
			const ControlList controls = this->build_control_entries();
			if (controls.count == 0u) return std::nullopt;
			return controls.items[std::min(this->cursor_index_, controls.count - 1u)].rect;
		}
		}
		return std::nullopt;
	}

	bool DuelState::handle_ui_nav(const UiInputSnapshot& ui)
	{
		if (!ui.any_nav_input)
		{
			return false;
		}

		auto rect_center = [](const labrador::RectangleF& r) noexcept
		{
			return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
		};
		auto wrap_i = [](int cur, int delta, int count) noexcept
		{
			if (count <= 0) return 0;
			int next = (cur + delta) % count;
			return next < 0 ? next + count : next;
		};
		auto wrap_sz = [](std::size_t cur, int delta, std::size_t count) noexcept -> std::size_t
		{
			if (count == 0u) return 0u;
			const int n = static_cast<int>(count);
			int next = (static_cast<int>(cur) + delta) % n;
			if (next < 0) next += n;
			return static_cast<std::size_t>(next);
		};

		const bool left = ui.is_pressed(UiNavAction::left);
		const bool right = ui.is_pressed(UiNavAction::right);
		const bool up = ui.is_pressed(UiNavAction::up);
		const bool down = ui.is_pressed(UiNavAction::down);
		const bool confirm = ui.is_pressed(UiNavAction::confirm);
		const bool cancel = ui.is_pressed(UiNavAction::cancel);
		const bool alt_x = ui.is_pressed(UiNavAction::alt_x);
		const bool alt_y = ui.is_pressed(UiNavAction::alt_y);
		const bool tab_prev = ui.is_pressed(UiNavAction::tab_prev);
		const bool tab_next = ui.is_pressed(UiNavAction::tab_next);
		const bool back = ui.is_pressed(UiNavAction::back);
		const bool start = ui.is_pressed(UiNavAction::start);
		const bool shift_held = this->session_->app->keyboard()->state().is_down(labrador::Key::shift);

		if (!left && !right && !up && !down && !confirm && !cancel &&
			!alt_x && !alt_y && !tab_prev && !tab_next && !back && !start)
		{
			return false;
		}

		const DuelModalKind top_modal = this->modals_.top_kind();
		ChoicePromptCursors& pc_cur = this->modals_.prompt_cursors();

		// 1. Card Inspector overlay
		if (top_modal == DuelModalKind::inspector)
		{
			if (cancel || alt_y)
			{
				this->close_inspector();
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (alt_x)
			{
				this->inspector_show_reminders_ = !this->inspector_show_reminders_;
				this->clamp_inspector_scroll();
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (up)
			{
				this->inspector_scroll_ -= 18.0f;
				this->clamp_inspector_scroll();
			}
			else if (down)
			{
				this->inspector_scroll_ += 18.0f;
				this->clamp_inspector_scroll();
			}
			else if (confirm || start)
			{
				const InspectorModalData* insp = this->modals_.top_as<InspectorModalData>();
				const int insp_pid = (insp != nullptr) ? insp->perm_id : -1;
				const bool can_activate_from_insp =
					!this->target_flow_.state().active && !this->human_needs_trigger_target();
				const std::vector<std::size_t> ab_list = (insp_pid >= 0 && can_activate_from_insp)
					? this->activatable_abilities(insp_pid)
					: std::vector<std::size_t>{};
				this->close_inspector();
				if (!ab_list.empty()) (void)this->activate_or_pick_ability(insp_pid);
				else this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return true;
		}

		// 2. Duel Menu overlay
		if (top_modal == DuelModalKind::menu)
		{
			MenuModalData* menu = this->modals_.top_as<MenuModalData>();
			if (menu == nullptr) return false;
			const MenuOverlayLayout ml =
				compute_menu_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			const MenuConfirmLayout cl =
				compute_menu_confirm_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			if (menu->confirm_action != MenuConfirmAction::none)
			{
				if (cancel || alt_y)
				{
					const bool was_puzzle_reset = (menu->confirm_action == MenuConfirmAction::puzzle_reset);
					menu->confirm_action = MenuConfirmAction::none;
					menu->confirm_cursor = 1;
					if (was_puzzle_reset) this->modals_.close_kind(DuelModalKind::menu);
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->mark_view_cache_dirty();
				}
				else if (left || right || up || down)
				{
					menu->confirm_cursor = 1 - std::clamp(menu->confirm_cursor, 0, 1);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (confirm || start)
				{
					this->handle_menu_tap(rect_center(
						menu->confirm_cursor == 0 ? cl.yes_btn : cl.cancel_btn));
				}
				return true;
			}
			if (cancel || alt_y)
			{
				this->modals_.close_kind(DuelModalKind::menu);
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			else if (up)
			{
				do
				{
					menu->cursor = wrap_i(menu->cursor, -1, 4);
				} while (this->is_bracket_or_limited_mode() && menu->cursor == 2);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down)
			{
				do
				{
					menu->cursor = wrap_i(menu->cursor, 1, 4);
				} while (this->is_bracket_or_limited_mode() && menu->cursor == 2);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm || start)
			{
				const int idx = std::clamp(menu->cursor, 0, 3);
				if (!(this->is_bracket_or_limited_mode() && idx == 2))
				{
					this->handle_menu_tap(rect_center(ml.buttons[static_cast<std::size_t>(idx)]));
				}
			}
			return true;
		}

		// 3. Result screen
		if (rules::match_over(this->match_))
		{
			const ResultOverlayLayout rl =
				compute_result_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			if (this->skirmish_mode_)
			{
				pc_cur.result = std::clamp(pc_cur.result, 0, 2);
				if (cancel)
				{
					this->leave_to_club_hall();
				}
				else if (left || right || up || down)
				{
					const int delta = (left || up) ? -1 : 1;
					pc_cur.result = wrap_i(pc_cur.result, delta, 3);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (confirm || start)
				{
					const labrador::RectangleF target = (pc_cur.result == 0)
						? rl.retry_seed_btn
						: (pc_cur.result == 1 ? rl.new_seed_btn : rl.solo_exit_btn);
					this->handle_result_tap(rect_center(target));
				}
				return true;
			}
			const bool no_rematch = this->is_result_rematch_disabled();
			if (this->has_next_puzzle_result_action())
			{
				const int count = no_rematch ? 2 : 3;
				pc_cur.result = std::clamp(pc_cur.result, 0, count - 1);
				if (cancel)
				{
					this->leave_to_club_hall();
				}
				else if (left || right || up || down)
				{
					const int delta = (left || up) ? -1 : 1;
					pc_cur.result = wrap_i(pc_cur.result, delta, count);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (confirm || start)
				{
					const labrador::RectangleF target = (pc_cur.result == 0)
						? rl.next_puzzle_btn
						: ((!no_rematch && pc_cur.result == 1)
							? rl.rematch_btn
							: this->result_exit_btn_rect());
					this->handle_result_tap(rect_center(target));
				}
				return true;
			}
			if (no_rematch) pc_cur.result = 1;
			if (cancel)
			{
				this->leave_to_club_hall();
			}
			else if (!no_rematch && (left || right || up || down))
			{
				pc_cur.result = 1 - std::clamp(pc_cur.result, 0, 1);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm || start)
			{
				this->handle_result_tap(rect_center(
					(no_rematch || pc_cur.result != 0) ? this->result_exit_btn_rect() : rl.rematch_btn));
			}
			return true;
		}

		// 3b. Multi-ability picker overlay
		if (this->ability_picker_perm_id_ >= 0 && this->modals_.empty())
		{
			const rules::Permanent* p = rules::find_permanent(this->match_, this->ability_picker_perm_id_);
			const rules::CardDef* def = (p != nullptr) ? this->catalog_.find(p->card_id) : nullptr;
			if (p == nullptr || def == nullptr)
			{
				this->close_ability_picker();
				return true;
			}
			const OwnedPagedSpec owned = build_ability_picker_spec(
				def->name,
				this->ability_picker_indices_.size(),
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale);
			this->apply_ability_picker_action(handle_paged_list_nav(
				owned.view_spec(), this->ability_picker_list_, ui, shift_held));
			return true;
		}

		// 4-9. Open utility modals (dispatch before peek restore and underlying
		// choice/sacrifice/discard states so modals like stack_picker are never shadowed).
		if (RulesHelpModalData* hm = this->modals_.top_as<RulesHelpModalData>())
		{
			const RulesHelpAction act = handle_rules_help_nav(*hm, ui, this->active_mode_row_count());
			if (act == RulesHelpAction::closed)
			{
				this->modals_.close_kind(DuelModalKind::rules_help);
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			else if (act != RulesHelpAction::none)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
			}
			return true;
		}
		if (LogModalData* lm = this->modals_.top_as<LogModalData>())
		{
			const OwnedPagedSpec owned = build_log_spec(
				this->match_.action_log.size(),
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale);
			this->apply_log_action(handle_paged_list_nav(owned.view_spec(), lm->list, ui, shift_held));
			return true;
		}
		if (SupportModalData* sm = this->modals_.top_as<SupportModalData>())
		{
			const bool modal_sup = this->target_flow_.support_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_sup = !this->is_spectator_mode() &&
				trigger_targets_support(this->match_, this->human_seat());
			const bool targeting_sup = modal_sup || trigger_sup;
			const bool support_only = modal_sup
				? this->target_flow_.support_only_target_mode()
				: trigger_targets_only_support(this->match_, this->human_seat());
			const bool is_destroy_sup = targeting_sup &&
				is_destroy_support_targeting(
					this->target_flow_, this->match_, this->catalog_,
					this->human_seat(), this->is_spectator_mode());
			const std::size_t you_n = this->support_perm_ids_for(this->human_seat()).size();
			const std::size_t opp_n = this->support_perm_ids_for(this->opp_seat()).size();
			const OwnedPagedSpec owned = build_support_spec(
				you_n, opp_n, sm->list.owner,
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale,
				targeting_sup, trigger_sup && !modal_sup, support_only, is_destroy_sup);
			this->apply_support_action(handle_paged_list_nav(owned.view_spec(), sm->list, ui, shift_held));
			return true;
		}
		if (GraveyardModalData* gm = this->modals_.top_as<GraveyardModalData>())
		{
			const bool modal_gy = this->target_flow_.graveyard_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_gy = !this->is_spectator_mode() &&
				trigger_targets_graveyard(this->match_, this->human_seat());
			const bool targeting_gy = modal_gy || trigger_gy;
			const bool show_exile = this->zone_viewer_show_exile_ && !targeting_gy;
			const std::size_t you_n = show_exile
				? this->match_.players[this->human_seat_idx()].exile.size()
				: this->match_.players[this->human_seat_idx()].graveyard.size();
			const std::size_t opp_n = show_exile
				? this->match_.players[this->opp_seat_idx()].exile.size()
				: this->match_.players[this->opp_seat_idx()].graveyard.size();
			const OwnedPagedSpec owned = build_graveyard_spec(
				you_n, opp_n, gm->list.owner,
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale,
				show_exile, targeting_gy, trigger_gy && !modal_gy);
			this->apply_graveyard_action(handle_paged_list_nav(owned.view_spec(), gm->list, ui, shift_held));
			return true;
		}
		if (StackPopupModalData* sp = this->modals_.top_as<StackPopupModalData>())
		{
			const bool trigger_stack = !this->is_spectator_mode() &&
				trigger_targets_stack(this->match_, this->human_seat());
			const OwnedPagedSpec owned = build_stack_spec(
				this->match_.stack.size(),
				this->target_flow_.counter_target_mode() || trigger_stack,
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale,
				trigger_stack && !this->target_flow_.counter_target_mode());
			this->apply_stack_popup_action(handle_paged_list_nav(owned.view_spec(), sp->list, ui, shift_held));
			return true;
		}
		if (StackPickerModalData* pm = this->modals_.top_as<StackPickerModalData>())
		{
			const OwnedPagedSpec owned = build_picker_spec(
				*pm, this->catalog_,
				this->view_height_, this->safe_top_, this->safe_bottom_, this->camera_.scale);
			this->apply_stack_picker_action(handle_paged_list_nav(owned.view_spec(), pm->list, ui, shift_held));
			return true;
		}

		// If currently peeking a choice modal, cancel/confirm/alt_y restores the modal.
		const ChoiceOverlayKind active_choice = this->active_choice_overlay();
		if (top_modal == DuelModalKind::none &&
			active_choice != ChoiceOverlayKind::none &&
			this->modals_.peek_active())
		{
			if (cancel || confirm || alt_y || start)
			{
				this->modals_.set_peek(false, false);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
			}
			return true;
		}

		// 4. Scry overlay
		if (active_choice == ChoiceOverlayKind::scry)
		{
			const ScryOverlayLayout sl =
				compute_scry_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			if (left || right)
			{
				pc_cur.scry = wrap_i(pc_cur.scry, right ? 1 : -1, 3); // 0=keep, 1=bottom, 2=peek
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (up || down)
			{
				pc_cur.scry = (pc_cur.scry == 2) ? 0 : 2;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (start)
			{
				this->handle_scry_tap(rect_center(sl.keep_btn));
			}
			else if (confirm)
			{
				if (pc_cur.scry == 2) this->handle_scry_tap(rect_center(sl.peek_btn));
				else this->handle_scry_tap(rect_center(pc_cur.scry == 0 ? sl.keep_btn : sl.bottom_btn));
			}
			else if (cancel || alt_y)
			{
				this->session_->stop_rumble();
				this->modals_.open_menu();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
			}
			return true;
		}

		// 5. Land fetch modal
		if (active_choice == ChoiceOverlayKind::land_fetch)
		{
			const auto& colors = this->match_.pending_land_fetch()->available_colors;
			const int n = static_cast<int>(colors.size());
			if (n <= 0) return false;
			const int total = n + 1; // last = PEEK
			pc_cur.fetch = std::clamp(pc_cur.fetch, 0, total - 1);
			const LandFetchLayout fl =
				compute_land_fetch_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			if (cancel || alt_y)
			{
				this->session_->stop_rumble();
				this->modals_.open_menu();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
			}
			else if (left)
			{
				pc_cur.fetch = wrap_i(pc_cur.fetch, -1, total);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				pc_cur.fetch = wrap_i(pc_cur.fetch, 1, total);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (up || down)
			{
				pc_cur.fetch = (pc_cur.fetch == n) ? 0 : n;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm || start)
			{
				if (pc_cur.fetch == n) this->handle_land_fetch_tap(rect_center(fl.peek_btn));
				else this->handle_land_fetch_tap(rect_center(fl.pip_rect(pc_cur.fetch, n)));
			}
			return true;
		}

		// 6. Forced sacrifice
		if (this->human_needs_forced_sacrifice())
		{
			if (cancel || alt_y)
			{
				this->session_->stop_rumble();
				this->modals_.open_menu();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
				return true;
			}
			if (this->cursor_zone_ != CursorZone::player_board)
			{
				this->cursor_zone_ = CursorZone::player_board;
				this->cursor_index_ = 0u;
				this->mark_view_cache_dirty();
				return true;
			}
			const DuelLayoutRects layout = this->current_layout();
			const auto slots = this->compute_board_slots(this->human_seat(), layout.player_creature_y);
			if (slots.empty()) return true;
			if (this->cursor_index_ >= slots.size()) this->cursor_index_ = slots.size() - 1u;
			if (left)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, -1, slots.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, 1, slots.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x)
			{
				const int rep_id = this->representative_perm_id(slots[this->cursor_index_]);
				if (const rules::Permanent* p = rules::find_permanent(this->match_, rep_id))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, rep_id);
				}
			}
			else if (confirm)
			{
				this->dispatch_target_tap(rect_center(slots[this->cursor_index_].rect));
			}
			return true;
		}

		// 7. Forced discard
		if (this->human_needs_forced_discard())
		{
			if (cancel || alt_y)
			{
				this->session_->stop_rumble();
				this->modals_.open_menu();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
				return true;
			}
			if (this->cursor_zone_ != CursorZone::hand)
			{
				this->cursor_zone_ = CursorZone::hand;
				this->cursor_index_ = 0u;
				this->mark_view_cache_dirty();
				return true;
			}
			const auto& hand = this->match_.players[this->human_seat_idx()].hand;
			if (hand.empty()) return true;
			if (this->cursor_index_ >= hand.size()) this->cursor_index_ = hand.size() - 1u;
			if (left)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, -1, hand.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, 1, hand.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(hand[this->cursor_index_]);
			}
			else if (confirm)
			{
				(void)this->execute_forced_discard(this->cursor_index_);
			}
			return true;
		}

		// 8. Modal ("Choose One") picker
		if (active_choice == ChoiceOverlayKind::modal_choice)
		{
			const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, this->human_seat());
			if (def == nullptr || def->modal_options.empty())
			{
				this->apply_target_flow_result(this->target_flow_.cancel());
				return true;
			}
			const int count = static_cast<int>(def->modal_options.size());
			const int total = count + 2; // count=CANCEL, count+1=PEEK
			pc_cur.modal = std::clamp(pc_cur.modal, 0, total - 1);
			const ModalChoiceLayout ml =
				compute_modal_choice_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			if (cancel || alt_y)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			}
			else if (up)
			{
				pc_cur.modal = wrap_i(pc_cur.modal, -1, total);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down)
			{
				pc_cur.modal = wrap_i(pc_cur.modal, 1, total);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm)
			{
				const labrador::RectangleF target = (pc_cur.modal == count + 1)
					? ml.peek_btn
					: ((pc_cur.modal < count) ? ml.option_rect(pc_cur.modal, count) : ml.cancel_btn);
				this->handle_modal_picker_tap(rect_center(target));
			}
			return true;
		}

		// 9. X-Stepper modal (full 6-button focus ring: -, +, MAX, CAST, CANCEL, PEEK)
		if (active_choice == ChoiceOverlayKind::x_stepper)
		{
			const XStepperLayout xl =
				compute_x_stepper_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			int& xc = pc_cur.x_stepper;
			xc = std::clamp(xc, 0, 5);
			if (cancel)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			}
			else if (alt_y)
			{
				this->handle_x_stepper_tap(rect_center(xl.max_btn));
			}
			else if (start)
			{
				this->handle_x_stepper_tap(rect_center(xl.cast_btn));
			}
			else if (left)
			{
				if (xc == DuelModalHost::x_cursor_minus) xc = DuelModalHost::x_cursor_max;
				else if (xc == DuelModalHost::x_cursor_plus) xc = DuelModalHost::x_cursor_minus;
				else if (xc == DuelModalHost::x_cursor_max) xc = DuelModalHost::x_cursor_plus;
				else if (xc == DuelModalHost::x_cursor_cast) xc = DuelModalHost::x_cursor_cancel;
				else if (xc == DuelModalHost::x_cursor_cancel) xc = DuelModalHost::x_cursor_cast;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				if (xc == DuelModalHost::x_cursor_minus) xc = DuelModalHost::x_cursor_plus;
				else if (xc == DuelModalHost::x_cursor_plus) xc = DuelModalHost::x_cursor_max;
				else if (xc == DuelModalHost::x_cursor_max) xc = DuelModalHost::x_cursor_minus;
				else if (xc == DuelModalHost::x_cursor_cast) xc = DuelModalHost::x_cursor_cancel;
				else if (xc == DuelModalHost::x_cursor_cancel) xc = DuelModalHost::x_cursor_cast;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (up)
			{
				if (xc == DuelModalHost::x_cursor_cast) xc = DuelModalHost::x_cursor_minus;
				else if (xc == DuelModalHost::x_cursor_cancel) xc = DuelModalHost::x_cursor_max;
				else if (xc <= DuelModalHost::x_cursor_max) xc = DuelModalHost::x_cursor_peek;
				else xc = DuelModalHost::x_cursor_cast;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down)
			{
				if (xc == DuelModalHost::x_cursor_peek) xc = DuelModalHost::x_cursor_max;
				else if (xc == DuelModalHost::x_cursor_minus || xc == DuelModalHost::x_cursor_plus) xc = DuelModalHost::x_cursor_cast;
				else if (xc == DuelModalHost::x_cursor_max) xc = DuelModalHost::x_cursor_cancel;
				else xc = DuelModalHost::x_cursor_peek;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm)
			{
				this->handle_x_stepper_tap(rect_center(xl.cursor_rect(xc)));
			}
			return true;
		}

		// 10. Additional-cost sacrifice
		if (this->target_flow_.awaiting_sac_perm())
		{
			if (cancel || alt_y)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
				return true;
			}
			if (this->cursor_zone_ != CursorZone::player_board)
			{
				this->cursor_zone_ = CursorZone::player_board;
				this->cursor_index_ = 0u;
				this->mark_view_cache_dirty();
				return true;
			}
			const DuelLayoutRects layout = this->current_layout();
			const auto slots = this->compute_board_slots(this->human_seat(), layout.player_creature_y);
			if (slots.empty()) return true;
			if (this->cursor_index_ >= slots.size()) this->cursor_index_ = slots.size() - 1u;
			if (left) { this->cursor_index_ = wrap_sz(this->cursor_index_, -1, slots.size()); this->session_->audio.play_sfx(SfxId::ui_tap); }
			else if (right) { this->cursor_index_ = wrap_sz(this->cursor_index_, 1, slots.size()); this->session_->audio.play_sfx(SfxId::ui_tap); }
			else if (alt_x)
			{
				const int rep_id = this->representative_perm_id(slots[this->cursor_index_]);
				if (const rules::Permanent* p = rules::find_permanent(this->match_, rep_id))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, rep_id);
				}
			}
			else if (confirm) this->handle_additional_cost_sac_tap(rect_center(slots[this->cursor_index_].rect));
			return true;
		}

		// 11. Additional-cost discard
		if (this->target_flow_.awaiting_discard_hand())
		{
			if (cancel || alt_y)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
				return true;
			}
			if (this->cursor_zone_ != CursorZone::hand)
			{
				this->cursor_zone_ = CursorZone::hand;
				this->cursor_index_ = 0u;
				this->mark_view_cache_dirty();
				return true;
			}
			const auto hand_layout = this->compute_hand_layout();
			if (hand_layout.empty()) return true;
			if (this->cursor_index_ >= hand_layout.size()) this->cursor_index_ = hand_layout.size() - 1u;
			if (left) { this->cursor_index_ = wrap_sz(this->cursor_index_, -1, hand_layout.size()); this->session_->audio.play_sfx(SfxId::ui_tap); }
			else if (right) { this->cursor_index_ = wrap_sz(this->cursor_index_, 1, hand_layout.size()); this->session_->audio.play_sfx(SfxId::ui_tap); }
			else if (alt_x)
			{
				const std::size_t hidx = hand_layout[this->cursor_index_].hand_index;
				if (hidx < this->match_.players[this->human_seat_idx()].hand.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(this->match_.players[this->human_seat_idx()].hand[hidx]);
				}
			}
			else if (confirm) this->commit_additional_cost_discard(hand_layout[this->cursor_index_].hand_index);
			return true;
		}

		// 18. Mulligan overlay
		if (this->match_.phase == rules::Phase::mulligan && !this->is_spectator_mode())
		{
			const MulliganOverlayLayout ml =
				compute_mulligan_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			auto& p0 = this->match_.players[this->human_seat_idx()];
			const int card_count = static_cast<int>(p0.hand.size());
			const int total = 2 + card_count;
			if (p0.mulligan_kept && pc_cur.mulligan < 2)
			{
				pc_cur.mulligan = card_count > 0 ? 2 : 0;
			}
			pc_cur.mulligan = std::clamp(pc_cur.mulligan, 0, std::max(0, total - 1));

			if (cancel || alt_y)
			{
				this->clear_drag();
				this->session_->stop_rumble();
				this->modals_.open_menu();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
			}
			else if (start && !p0.mulligan_kept)
			{
				this->handle_mulligan_tap(rect_center(ml.keep_btn));
			}
			else if (left)
			{
				pc_cur.mulligan = wrap_i(pc_cur.mulligan, -1, total);
				if (p0.mulligan_kept && pc_cur.mulligan < 2 && card_count > 0) pc_cur.mulligan = total - 1;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				pc_cur.mulligan = wrap_i(pc_cur.mulligan, 1, total);
				if (p0.mulligan_kept && pc_cur.mulligan < 2 && card_count > 0) pc_cur.mulligan = 2;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (up)
			{
				if (pc_cur.mulligan < 2) pc_cur.mulligan = card_count > 0 ? (total - 1) : pc_cur.mulligan;
				else if (pc_cur.mulligan - 2 >= 4) pc_cur.mulligan -= 4;
				else if (!p0.mulligan_kept) pc_cur.mulligan = 0;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down)
			{
				if (pc_cur.mulligan < 2) pc_cur.mulligan = card_count > 0 ? 2 : pc_cur.mulligan;
				else if (pc_cur.mulligan - 2 + 4 < card_count) pc_cur.mulligan += 4;
				else if (!p0.mulligan_kept) pc_cur.mulligan = 0;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x && pc_cur.mulligan >= 2)
			{
				const std::size_t idx = static_cast<std::size_t>(pc_cur.mulligan - 2);
				if (idx < p0.hand.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p0.hand[idx]);
				}
			}
			else if (confirm)
			{
				if (!p0.mulligan_kept && pc_cur.mulligan == 0) this->handle_mulligan_tap(rect_center(ml.keep_btn));
				else if (!p0.mulligan_kept && pc_cur.mulligan == 1) this->handle_mulligan_tap(rect_center(ml.redraw_btn));
				else if (pc_cur.mulligan >= 2)
				{
					this->handle_mulligan_tap(rect_center(ml.card_rect(
						static_cast<std::size_t>(pc_cur.mulligan - 2), p0.hand.size())));
				}
			}
			return true;
		}

		// 19. Active Duel zones
		const bool is_targeting = this->target_flow_.is_targeting(this->match_, this->human_seat());
		if (cancel)
		{
			if (this->puzzle_mode_ && this->show_puzzle_hint_)
			{
				this->show_puzzle_hint_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			else if (this->target_flow_.state().active)
			{
				this->close_top_modal();
			}
			else if (this->selected_hand_index_.has_value())
			{
				this->selected_hand_index_.reset();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->mark_view_cache_dirty();
			}
			else
			{
				this->clear_drag();
				this->session_->stop_rumble();
				this->modals_.open_menu();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
			}
			return true;
		}
		if (alt_y)
		{
			if (is_targeting && !this->human_needs_trigger_target())
			{
				const TargetingMode mode = this->target_flow_.state().mode;
				const char* msg = (mode == TargetingMode::activated_ability)
					? "Ability cancelled"
					: ((mode == TargetingMode::equip_ability) ? "Equip cancelled" : "Cast cancelled");
				this->apply_target_flow_result(this->target_flow_.cancel(msg));
			}
			else
			{
				this->clear_drag();
				this->session_->stop_rumble();
				this->modals_.open_menu();
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->mark_view_cache_dirty();
			}
			return true;
		}
		if (start && !is_targeting)
		{
			if (this->is_spectator_mode())
			{
				if (!rules::match_over(this->match_))
				{
					this->set_spectator_paused(!this->spectator_paused_);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
			}
			else
			{
				this->trigger_primary_action();
			}
			return true;
		}

		auto cycle_zone = [&](int delta)
		{
			constexpr std::array<CursorZone, 5> order = {{
				CursorZone::hand,
				CursorZone::lands,
				CursorZone::player_board,
				CursorZone::opp_board,
				CursorZone::controls,
			}};
			int cur = 0;
			for (int i = 0; i < 5; ++i)
			{
				if (order[static_cast<std::size_t>(i)] == this->cursor_zone_) { cur = i; break; }
			}
			for (int step = 0; step < 5; ++step)
			{
				cur = wrap_i(cur, delta, 5);
				const CursorZone candidate = order[static_cast<std::size_t>(cur)];
				if (this->cursor_zone_count(candidate) > 0u)
				{
					this->cursor_zone_ = candidate;
					this->cursor_index_ = 0u;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					return;
				}
			}
		};

		if (tab_next || (back && !shift_held)) { cycle_zone(1); return true; }
		if (tab_prev || (back && shift_held)) { cycle_zone(-1); return true; }
		if (up) { cycle_zone(1); return true; }
		if (down) { cycle_zone(-1); return true; }

		this->clamp_cursor_index();
		const std::size_t zone_count = this->cursor_zone_count(this->cursor_zone_);
		if (left && zone_count > 0u)
		{
			this->cursor_index_ = wrap_sz(this->cursor_index_, -1, zone_count);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return true;
		}
		if (right && zone_count > 0u)
		{
			this->cursor_index_ = wrap_sz(this->cursor_index_, 1, zone_count);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return true;
		}
		if (alt_x)
		{
			bool inspected_or_opened = false;
			if (this->cursor_zone_ == CursorZone::hand)
			{
				if (!this->is_spectator_mode() || this->spectator_peek_hands_)
				{
					const auto& hand = this->match_.players[this->human_seat_idx()].hand;
					if (this->cursor_index_ < hand.size())
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->open_inspector(hand[this->cursor_index_]);
						inspected_or_opened = true;
					}
				}
			}
			else if (this->cursor_zone_ == CursorZone::lands)
			{
				if (!this->is_spectator_mode())
				{
					const DuelLayoutRects layout = this->current_layout();
					const auto badges = this->compute_land_badges(this->human_seat(), layout);
					if (this->cursor_index_ < badges.size())
					{
						if (badges[this->cursor_index_].is_colorless)
						{
							this->open_support_modal(this->human_seat());
						}
						else
						{
							this->open_land_tap_picker(badges[this->cursor_index_].color);
						}
						inspected_or_opened = true;
					}
				}
			}
			else if (this->cursor_zone_ == CursorZone::player_board ||
				this->cursor_zone_ == CursorZone::opp_board)
			{
				const DuelLayoutRects layout = this->current_layout();
				const int ctrl = (this->cursor_zone_ == CursorZone::player_board) ? this->human_seat() : this->opp_seat();
				const float row_y = (ctrl == this->human_seat()) ? layout.player_creature_y : layout.opp_creature_y;
				const auto slots = this->compute_board_slots(ctrl, row_y);
				if (this->cursor_index_ < slots.size())
				{
					const int rep_id = this->representative_perm_id(slots[this->cursor_index_]);
					if (const rules::Permanent* p = rules::find_permanent(this->match_, rep_id))
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->open_inspector(p->card_id, rep_id);
						inspected_or_opened = true;
					}
				}
			}
			if (!inspected_or_opened && this->is_spectator_mode() && !rules::match_over(this->match_))
			{
				this->trigger_spectator_step();
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			return true;
		}
		if (confirm)
		{
			const std::optional<labrador::RectangleF> rect = this->focused_main_rect();
			if (this->cursor_zone_ == CursorZone::controls)
			{
				const ControlList controls = this->build_control_entries();
				if (controls.count == 0u) return false;
				const ControlEntry& entry = controls.items[std::min(this->cursor_index_, controls.count - 1u)];
				if (!this->is_spectator_mode() && this->human_needs_trigger_target() && entry.id == ControlId::primary)
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Pick trigger target first");
					return true;
				}
				switch (entry.id)
				{
				case ControlId::spectator_peek:
					this->toggle_spectator_peek_hands();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					break;
				case ControlId::spectator_speed:
					this->cycle_spectator_speed();
					this->session_->audio.play_sfx(SfxId::ui_tap);
					break;
				case ControlId::spectator_pause:
					if (!rules::match_over(this->match_))
					{
						this->set_spectator_paused(!this->spectator_paused_);
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->show_toast(this->spectator_paused_ ? "Spectator paused" : "Spectator resumed", 1.2f);
					}
					break;
				case ControlId::spectator_step:
					if (!rules::match_over(this->match_))
					{
						this->trigger_spectator_step();
						this->session_->audio.play_sfx(SfxId::ui_tap);
					}
					break;
				case ControlId::primary:
					if (this->primary_button_enabled()) this->trigger_primary_action();
					break;
				case ControlId::ctrl:
					this->cycle_auto_pass_mode();
					break;
				case ControlId::left_action:
					if (!this->target_flow_.state().active) this->execute_bottom_left_action();
					break;
				case ControlId::mid_action:
					if (!this->target_flow_.state().active) this->execute_bottom_mid_action();
					break;
				case ControlId::undo_tap:
					this->handle_board_tap(rect_center(entry.rect));
					break;
				case ControlId::puzzle_hint:
					this->toggle_puzzle_hint();
					break;
				case ControlId::puzzle_undo:
					(void)this->pop_puzzle_undo_snapshot();
					break;
				case ControlId::puzzle_reset:
					this->modals_.open_menu(MenuConfirmAction::puzzle_reset, 1);
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->mark_view_cache_dirty();
					break;
				case ControlId::stack:
					if (!this->match_.stack.empty())
					{
						this->modals_.open_stack_popup();
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->mark_view_cache_dirty();
					}
					break;
				case ControlId::supports:
					this->open_support_modal(this->human_seat());
					break;
				case ControlId::graveyard:
					this->open_graveyard_modal(this->human_seat());
					break;
				case ControlId::exile:
					this->open_exile_modal(this->human_seat());
					break;
				case ControlId::help:
					this->toggle_rules_help();
					break;
				case ControlId::log:
					this->open_log_modal();
					break;
				case ControlId::menu:
					this->clear_drag();
					this->session_->stop_rumble();
					this->modals_.open_menu(MenuConfirmAction::none, 1);
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->mark_view_cache_dirty();
					break;
				case ControlId::phase_pip:
					(void)this->handle_phase_pip_tap(rect_center(duel_phase_pip_hit_rects(this->current_layout())[entry.sub_index]));
					break;
				}
				return true;
			}
			if (this->is_spectator_mode())
			{
				if (this->cursor_zone_ == CursorZone::hand)
				{
					if (this->spectator_peek_hands_)
					{
						const auto hand_layout = this->compute_hand_layout();
						const auto& hand = this->match_.players[this->human_seat_idx()].hand;
						if (!hand_layout.empty())
						{
							const std::size_t idx = std::min(this->cursor_index_, hand_layout.size() - 1u);
							const std::size_t hidx = hand_layout[idx].hand_index;
							if (hidx < hand.size())
							{
								this->session_->audio.play_sfx(SfxId::ui_tap);
								this->open_inspector(
									hand[hidx],
									-1,
									"Seat " + std::to_string(this->human_seat()) + " hand",
									false);
							}
						}
					}
				}
				else if (rect.has_value())
				{
					(void)this->inspect_card_at(rect_center(*rect));
				}
				return true;
			}
			if (this->target_flow_.is_targeting(this->match_, this->human_seat()))
			{
				if (rect.has_value()) this->dispatch_target_tap(rect_center(*rect));
			}
			else if (this->cursor_zone_ == CursorZone::hand)
			{
				const auto hand_layout = this->compute_hand_layout();
				if (!hand_layout.empty())
				{
					const std::size_t idx = std::min(this->cursor_index_, hand_layout.size() - 1u);
					const std::size_t hidx = hand_layout[idx].hand_index;
					if (this->selected_hand_index_.has_value() && *this->selected_hand_index_ == hidx)
					{
						if (rules::needs_cleanup_discard(this->match_) &&
							this->match_.active_player == this->human_seat())
						{
							this->trigger_primary_action();
						}
						else
						{
							this->try_play_or_begin_targeting(hidx);
						}
					}
					else
					{
						this->clear_primary_confirm();
						this->selected_hand_index_ = hidx;
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->mark_view_cache_dirty();
					}
				}
			}
			else if (this->cursor_zone_ == CursorZone::lands ||
				this->cursor_zone_ == CursorZone::player_board ||
				this->cursor_zone_ == CursorZone::opp_board)
			{
				if (rect.has_value()) this->handle_board_tap(rect_center(*rect));
			}
			return true;
		}
		return false;
	}

	void DuelState::draw_nav_focus_ring(labrador::DrawList& list) const
	{
		if (!this->session_->last_ui_input().show_focus_ring())
		{
			return;
		}
		const PaletteColours& pal = this->session_->palette;
		const float pulse = this->session_->save.reduce_motion ? 0.0f : this->focus_pulse_;
		const float cam_scale = this->camera_.scale;
		const DuelModalKind top_modal = this->modals_.top_kind();
		const ChoicePromptCursors& pc_cur = this->modals_.prompt_cursors();
		const ChoiceOverlayKind active_choice = this->active_choice_overlay();

		if (top_modal == DuelModalKind::inspector)
		{
			const InspectorModalData* insp = this->modals_.top_as<InspectorModalData>();
			if (insp != nullptr && insp->perm_id >= 0 &&
				!this->target_flow_.state().active && !this->human_needs_trigger_target() &&
				!this->activatable_abilities(insp->perm_id).empty())
			{
				const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
				draw_focus_ring(list, labrador::RectangleF(24.0f, frame_y + 332.0f, 240.0f, 34.0f), pal, pulse);
			}
			return;
		}
		if (this->ability_picker_perm_id_ >= 0 && this->modals_.empty())
		{
			const rules::Permanent* p = rules::find_permanent(this->match_, this->ability_picker_perm_id_);
			const rules::CardDef* def = (p != nullptr) ? this->catalog_.find(p->card_id) : nullptr;
			if (p != nullptr && def != nullptr)
			{
				const OwnedPagedSpec owned = build_ability_picker_spec(
					def->name,
					this->ability_picker_indices_.size(),
					this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale);
				draw_paged_list_focus_ring(list, owned.view_spec(), this->ability_picker_list_, pal, pulse);
			}
			return;
		}
		if (top_modal == DuelModalKind::menu)
		{
			const MenuModalData* menu = this->modals_.top_as<MenuModalData>();
			if (menu == nullptr) return;
			if (menu->confirm_action != MenuConfirmAction::none)
			{
				const MenuConfirmLayout cl =
					compute_menu_confirm_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				draw_focus_ring(list, menu->confirm_cursor == 0 ? cl.yes_btn : cl.cancel_btn, pal, pulse);
				return;
			}
			const MenuOverlayLayout ml =
				compute_menu_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			draw_focus_ring(list, ml.buttons[static_cast<std::size_t>(std::clamp(menu->cursor, 0, 3))], pal, pulse);
			return;
		}
		if (rules::match_over(this->match_))
		{
			const ResultOverlayLayout rl =
				compute_result_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			if (this->skirmish_mode_)
			{
				const int rc = std::clamp(pc_cur.result, 0, 2);
				draw_focus_ring(list,
					rc == 0 ? rl.retry_seed_btn : (rc == 1 ? rl.new_seed_btn : rl.solo_exit_btn),
					pal, pulse);
				return;
			}
			const bool no_rematch = this->is_result_rematch_disabled();
			if (this->has_next_puzzle_result_action())
			{
				const int rc = std::clamp(pc_cur.result, 0, no_rematch ? 1 : 2);
				const labrador::RectangleF target = (rc == 0)
					? rl.next_puzzle_btn
					: ((!no_rematch && rc == 1) ? rl.rematch_btn : this->result_exit_btn_rect());
				draw_focus_ring(list, target, pal, pulse);
				return;
			}
			const labrador::RectangleF target =
				(no_rematch || pc_cur.result != 0)
					? this->result_exit_btn_rect()
					: rl.rematch_btn;
			draw_focus_ring(list, target, pal, pulse);
			return;
		}
		if (this->modals_.empty() && active_choice != ChoiceOverlayKind::none && this->modals_.peek_active())
		{
			draw_focus_ring(list,
				compute_choice_peek_banner_layout(this->view_cache_.layout).show_btn, pal, pulse);
			return;
		}
		if (this->modals_.empty() && active_choice == ChoiceOverlayKind::scry)
		{
			const ScryOverlayLayout sl =
				compute_scry_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			const labrador::RectangleF target = (pc_cur.scry == 2)
				? sl.peek_btn
				: (pc_cur.scry == 0 ? sl.keep_btn : sl.bottom_btn);
			draw_focus_ring(list, target, pal, pulse);
			return;
		}
		if (this->modals_.empty() && active_choice == ChoiceOverlayKind::land_fetch)
		{
			const auto& colors = this->match_.pending_land_fetch()->available_colors;
			if (!colors.empty())
			{
				const LandFetchLayout fl =
					compute_land_fetch_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				const int n = static_cast<int>(colors.size());
				const int idx = std::clamp(pc_cur.fetch, 0, n);
				draw_focus_ring(list, idx == n ? fl.peek_btn : fl.pip_rect(idx, n), pal, pulse);
			}
			return;
		}
		if (this->modals_.empty() && active_choice == ChoiceOverlayKind::modal_choice)
		{
			if (const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, this->human_seat());
				def != nullptr && !def->modal_options.empty())
			{
				const ModalChoiceLayout ml =
					compute_modal_choice_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				const int count = static_cast<int>(def->modal_options.size());
				const int idx = std::clamp(pc_cur.modal, 0, count + 1);
				const labrador::RectangleF target = (idx == count + 1)
					? ml.peek_btn
					: (idx < count ? ml.option_rect(idx, count) : ml.cancel_btn);
				draw_focus_ring(list, target, pal, pulse);
			}
			return;
		}
		if (this->modals_.empty() && active_choice == ChoiceOverlayKind::x_stepper)
		{
			const XStepperLayout xl =
				compute_x_stepper_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			draw_focus_ring(list, xl.cursor_rect(std::clamp(pc_cur.x_stepper, 0, 5)), pal, pulse);
			return;
		}
		if (const RulesHelpModalData* hm = this->modals_.find<RulesHelpModalData>())
		{
			if (top_modal == DuelModalKind::rules_help)
			{
				const RulesHelpLayout hl =
					compute_rules_help_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
				draw_rules_help_focus_ring(list, hl, *hm, pal, pulse);
				return;
			}
		}
		if (const LogModalData* lm = this->modals_.find<LogModalData>())
		{
			const OwnedPagedSpec owned = build_log_spec(
				this->match_.action_log.size(),
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale);
			draw_paged_list_focus_ring(list, owned.view_spec(), lm->list, pal, pulse);
			return;
		}
		if (const SupportModalData* sm = this->modals_.find<SupportModalData>())
		{
			const bool modal_sup = this->target_flow_.support_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_sup = !this->is_spectator_mode() &&
				trigger_targets_support(this->match_, this->human_seat());
			const bool targeting_sup = modal_sup || trigger_sup;
			const bool support_only = modal_sup
				? this->target_flow_.support_only_target_mode()
				: trigger_targets_only_support(this->match_, this->human_seat());
			const bool is_destroy_sup = targeting_sup &&
				is_destroy_support_targeting(
					this->target_flow_, this->match_, this->catalog_,
					this->human_seat(), this->is_spectator_mode());
			const std::size_t you_n = this->support_perm_ids_for(this->human_seat()).size();
			const std::size_t opp_n = this->support_perm_ids_for(this->opp_seat()).size();
			const OwnedPagedSpec owned = build_support_spec(
				you_n, opp_n, sm->list.owner,
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale,
				targeting_sup, trigger_sup && !modal_sup, support_only, is_destroy_sup);
			draw_paged_list_focus_ring(list, owned.view_spec(), sm->list, pal, pulse);
			return;
		}
		if (const GraveyardModalData* gm = this->modals_.find<GraveyardModalData>())
		{
			const bool modal_gy = this->target_flow_.graveyard_target_mode() &&
				this->target_flow_.awaiting_target();
			const bool trigger_gy = !this->is_spectator_mode() &&
				trigger_targets_graveyard(this->match_, this->human_seat());
			const bool targeting_gy = modal_gy || trigger_gy;
			const bool show_exile = this->zone_viewer_show_exile_ && !targeting_gy;
			const std::size_t you_n = show_exile
				? this->match_.players[this->human_seat_idx()].exile.size()
				: this->match_.players[this->human_seat_idx()].graveyard.size();
			const std::size_t opp_n = show_exile
				? this->match_.players[this->opp_seat_idx()].exile.size()
				: this->match_.players[this->opp_seat_idx()].graveyard.size();
			const OwnedPagedSpec owned = build_graveyard_spec(
				you_n, opp_n, gm->list.owner,
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale,
				show_exile, targeting_gy, trigger_gy && !modal_gy);
			draw_paged_list_focus_ring(list, owned.view_spec(), gm->list, pal, pulse);
			return;
		}
		if (const StackPopupModalData* sp = this->modals_.find<StackPopupModalData>())
		{
			const bool trigger_stack = !this->is_spectator_mode() &&
				trigger_targets_stack(this->match_, this->human_seat());
			const OwnedPagedSpec owned = build_stack_spec(
				this->match_.stack.size(),
				this->target_flow_.counter_target_mode() || trigger_stack,
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale,
				trigger_stack && !this->target_flow_.counter_target_mode());
			draw_paged_list_focus_ring(list, owned.view_spec(), sp->list, pal, pulse);
			return;
		}
		if (const StackPickerModalData* pm = this->modals_.find<StackPickerModalData>())
		{
			const OwnedPagedSpec owned = build_picker_spec(
				*pm, this->catalog_,
				this->view_height_, this->safe_top_, this->safe_bottom_, cam_scale);
			draw_paged_list_focus_ring(list, owned.view_spec(), pm->list, pal, pulse);
			return;
		}
		if (this->match_.phase == rules::Phase::mulligan && !this->is_spectator_mode())
		{
			const MulliganOverlayLayout ml =
				compute_mulligan_overlay_layout(this->view_height_, this->safe_top_, this->safe_bottom_);
			const auto& p0 = this->match_.players[this->human_seat_idx()];
			if (pc_cur.mulligan == 0 && !p0.mulligan_kept) draw_focus_ring(list, ml.keep_btn, pal, pulse);
			else if (pc_cur.mulligan == 1 && !p0.mulligan_kept) draw_focus_ring(list, ml.redraw_btn, pal, pulse);
			else if (p0.mulligan_kept && pc_cur.mulligan < 2 && !p0.hand.empty()) draw_focus_ring(list, ml.card_rect(0, p0.hand.size()), pal, pulse);
			else if (pc_cur.mulligan >= 2)
			{
				const std::size_t idx = static_cast<std::size_t>(pc_cur.mulligan - 2);
				if (idx < p0.hand.size()) draw_focus_ring(list, ml.card_rect(idx, p0.hand.size()), pal, pulse);
			}
			return;
		}

		if (const std::optional<labrador::RectangleF> rect = this->focused_main_rect())
		{
			draw_focus_ring(list, *rect, pal, pulse);
		}
	}
}
